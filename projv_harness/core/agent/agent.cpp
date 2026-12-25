#include "core/agent/agent.h"
#include "core/context/prompts.h"
#include "core/runtime/help_text.h"
#include "core/agent/wish_tool.h"
#include "json.hpp"
#include "common/debug_log.h"
#include "core/store/snapshot.h"
#include "core/tool/diff_capture.h"
#include <cstdio>
#include <algorithm>
#include <chrono>
#include "client/api_errors.h"
#include <ctime>
#include "platform/fs_compat.h"
#include <iterator>
#include <sstream>
#include <set>
#include <unordered_map>
#include "core/agent/agent_internal.h"

// ============================================================================
// Templates & error strings
// ============================================================================
// Wording rule for this file: a system message may tell the model what is true
// and what to do next; it may never order it to stop. The old texts ("Keep
// responses very concise", "Give your final answer now. Do not use more tools")
// were read as "wrap up", and on a long task wrapping up is the one thing the
// user does not want (design 08.7 section 1).
// /help is generated from the shared command table (core/help_text.h): the "/"
// menu, the F1 panel and this message must not be able to disagree. The old
// QUICK_HELP string was a second copy and had already lost /approval and
// /workspace.
namespace {

// The state row stores lists as JSON arrays (design 02, 3.2): an empty list and "no
// list" are different, and a JSON array keeps both without a second column.
std::string joinJsonArray(const std::vector<std::string>& items) {
    nlohmann::json a = nlohmann::json::array();
    for (const auto& s : items)
        a.push_back(s);
    return a.dump();
}

std::vector<std::string> splitJsonArray(const std::string& text) {
    std::vector<std::string> out;
    if (text.empty()) return out;
    try {
        const auto j = nlohmann::json::parse(text);
        if (j.is_array())
            for (const auto& e : j)
                if (e.is_string()) out.push_back(e.get<std::string>());
    } catch (const std::exception&) {
        // A row written by an older build: an empty list is a defensible reading.
    }
    return out;
}

} // namespace

// ============================================================================
// Agent
// ============================================================================

Agent::Agent(DeepSeekClient& client, ToolRegistry& tools) : client(client), toolRegistry(tools) {
    // The tools are NOT registered here (design "Agent factory", section 5.4): a constructor
    // that installs them into whatever table it was handed is what let a helper take
    // update_todo/wish_decide away from the agent that owned that table. The factory
    // calls installStateTools() on the agent's OWN table; a caller that shares a table
    // has to say so.
    contextBudget = Session::computeContextBudget(effectiveContextWindow(), configMaxTokens);
}

void Agent::installStateTools() {
    registerTodoTool(toolRegistry, &todoData, &todoMutex);
    registerWishTools(toolRegistry, &todoData, &todoMutex, &wish_, &wishMutex_);
}

Agent::~Agent() {
    cancel();
}

void Agent::addPersistedMessage(const Message& msg) {
    session.addMessage(msg);
    contextTokensDirty_ = true;
    if (sink_ && sink_->isOpen()) {
        Message copy = msg;
        auto write = [s = sink_, c = std::move(copy)]() mutable { s->appendMessage(c); };
        if (enqueueWrite)
            enqueueWrite(std::move(write));
        else
            write();
    }
}

void Agent::loadFromStorage() {
    if (!sink_ || !sink_->isOpen()) return;
    // Design 02, 3.3: the load point is the compaction cursor, not row 0. Everything
    // before the cursor is still in the database (audit, /undo) but already
    // summarized, so it must not come back into memory.
    const persist::State st = sink_->state();
    std::vector<Message> msgs = sink_->messagesSince(st.compactUptoId);
    // The summary is not a message row; it lives in the state row and is rebuilt here,
    // right after the fixed system prefix -- the same place applyCompaction() put it,
    // so the KV prefix cache sees the same shape.
    if (!st.compactSummary.empty() && st.compactUptoId <= 0) {
        // A state row from 0.8.8's first build: the summary was written before the
        // cursor could be (in-memory ids were 0). Stacking it on a full history would
        // count the same tokens twice, so the summary is ignored and the raw rows win.
        debugLogWarn("[Session] compaction summary without a cursor: ignored, the history "
                     "is loaded whole");
    } else if (!st.compactSummary.empty()) {
        size_t sysCount = 0;
        while (sysCount < msgs.size() && msgs[sysCount].role == "system")
            ++sysCount;
        msgs.insert(msgs.begin() + static_cast<std::ptrdiff_t>(sysCount),
                    Message::System(Session::compactionMessage(st.compactSummary)));
    }
    session.loadMessages(std::move(msgs));
    // The rest of the state row is memory again: a restarted session must know its
    // TODO and its wish, or the dock comes up empty and /wish forgets why it ran.
    {
        std::lock_guard<std::mutex> lk(todoMutex);
        todoData.pendingTodo = st.todoPending;
        todoData.overviewSummary = splitJsonArray(st.todoOverview);
        todoData.decisions = splitJsonArray(st.todoDecisions);
        todoData.activeUserPrompt = st.todoActivePrompt;
    }
    if (!st.wishState.empty()) {
        try {
            const auto j = nlohmann::json::parse(st.wishState);
            std::lock_guard<std::mutex> lk(wishMutex_);
            wish_.active = j.value("active", false);
            wish_.objective = j.value("objective", std::string());
            wish_.passes = j.value("passes", 0);
            wish_.idleRounds = j.value("idleRounds", 0);
            wish_.decisions = j.value("decisions", 0);
            wish_.blocked = j.value("blocked", false);
            wish_.blockReason = j.value("blockReason", std::string());
            wish_.sawTodo = j.value("sawTodo", false);
            wish_.progressedThisPass = false;
        } catch (const std::exception& e) {
            debugLogWarnf("[Agent] wish state in the session row is unreadable: %s", e.what());
        }
    }
    contextTokensDirty_ = true;
}

void Agent::persistStateRow() {
    if (!sink_ || !sink_->isOpen()) return;
    {
        std::lock_guard<std::mutex> lk(todoMutex);
        sink_->commitTodo(todoData.pendingTodo, joinJsonArray(todoData.overviewSummary),
                          joinJsonArray(todoData.decisions), todoData.activeUserPrompt);
    }
    std::string wishJson;
    {
        std::lock_guard<std::mutex> lk(wishMutex_);
        if (wish_.active || wish_.decisions > 0 || !wish_.objective.empty()) {
            nlohmann::json j;
            j["active"] = wish_.active;
            j["objective"] = wish_.objective;
            j["passes"] = wish_.passes;
            j["idleRounds"] = wish_.idleRounds;
            j["decisions"] = wish_.decisions;
            j["blocked"] = wish_.blocked;
            j["blockReason"] = wish_.blockReason;
            j["sawTodo"] = wish_.sawTodo;
            wishJson = j.dump();
        }
    }
    if (!wishJson.empty()) sink_->commitWish(wishJson);
}

std::string joinJsonArray(const std::vector<std::string>& items) {
    nlohmann::json a = nlohmann::json::array();
    for (const auto& s : items)
        a.push_back(s);
    return a.dump();
}

std::vector<std::string> splitJsonArray(const std::string& text) {
    std::vector<std::string> out;
    if (text.empty()) return out;
    try {
        const auto j = nlohmann::json::parse(text);
        if (j.is_array())
            for (const auto& e : j)
                if (e.is_string()) out.push_back(e.get<std::string>());
    } catch (const std::exception&) {
        // A row written by an older build: an empty list is a defensible reading.
    }
    return out;
}

// ========== Lifecycle: startTurn + run ==========

void Agent::startTurn(const std::string& text, std::vector<ImageAttachment> images) {
    debugLogf("[Agent] startTurn: \"%s\" (%zu image(s))", truncateForLog(text, 200).c_str(),
              images.size());
    if (phase_.load() != AgentPhase::Idle) {
        cancel();
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    if (ensureStorage) ensureStorage();
    {
        std::lock_guard<std::mutex> lk(todoMutex);
        todoData.incomingUserPrompt = text;
    }
    cancelRequested_.store(false, std::memory_order_release);
    // Persist the user message synchronously (main thread) so the frontend can
    // display it immediately on the next redraw, instead of waiting for the
    // background agent thread's run() to reach it.
    Message msg = Message::User(text);
    msg.images = std::move(images);
    addPersistedMessage(msg);
    approvalDone_ = false;
}

std::string Agent::sessionId() const {
    if (sink_ && sink_->isOpen()) {
        const std::string id = sink_->sessionId();
        if (!id.empty()) return id;
    }
    // No database yet (lazy creation): one stable id per process, so /undo
    // still works inside this run.
    static const std::string fallback = [] {
        const std::time_t t = std::time(nullptr);
        std::tm tm{};
#ifdef _WIN32
        localtime_s(&tm, &t);
#else
        localtime_r(&t, &tm);
#endif
        char buf[40];
        std::strftime(buf, sizeof(buf), "session_%Y%m%d_%H%M%S", &tm);
        return std::string(buf);
    }();
    return fallback;
}

std::string Agent::approvalSummary() const {
    std::lock_guard<std::mutex> lk(approvalMutex_);
    if (!pendingApproval_) return "approval needed";
    const ToolCall& c = *pendingApproval_;
    std::string detail = oneLine(firstJsonValue(c.arguments), 80);
    std::string s = "approve " + c.name;
    if (!detail.empty()) s += ": " + detail;
    return oneLine(s, 120);
}

std::optional<ToolCall> Agent::pendingApproval() const {
    std::lock_guard<std::mutex> lk(approvalMutex_);
    return pendingApproval_;
}

void Agent::setPhase(AgentPhase p, const std::string& msgIn) {
    phase_.store(p);
    if (!phaseCallback_) return;
    std::string msg = msgIn;
    if (msg.empty()) {
        switch (p) {
        case AgentPhase::Streaming:
            msg = "thinking";
            break;
        case AgentPhase::ExecutingTools: {
            const auto st = loadStatus();
            msg = st->currentToolName.empty() ? "tool" : ("tool: " + st->currentToolName);
            break;
        }
        case AgentPhase::AwaitApproval:
            msg = approvalSummary();
            break;
        case AgentPhase::Error: {
            std::string e = loadStatus()->errorMessage;
            const size_t nl = e.find('\n');
            if (nl != std::string::npos) e = e.substr(0, nl);
            msg = e.empty() ? "error" : oneLine(e);
            break;
        }
        case AgentPhase::Idle:
            msg = "turn finished";
            break;
        }
    }
    phaseCallback_(p, msg);
}

// ========== Public API ==========

void Agent::approveTool(int action) {
    std::string toPersist;
    {
        std::lock_guard<std::mutex> lk(approvalMutex_);
        // "Always" binds to the exact command text of the call on screen, and is
        // refused in Strict mode: that mode exists so nothing can be remembered.
        if (action == 2 && pendingApproval_ && approvalMode() != ApprovalMode::Strict) {
            const std::string cmd = commandOf(*pendingApproval_);
            if (!cmd.empty() && std::find(grants_.begin(), grants_.end(), cmd) == grants_.end()) {
                grants_.push_back(cmd);
                toPersist = cmd;
            }
        }
        approvalAction_ = action;
        approvalDone_ = true;
        approvalGranted_ = (action != 0);
    }
    // Outside the lock: the callback writes config.toml, which must never run while
    // the agent thread is waiting on approvalMutex_.
    if (!toPersist.empty() && onGrantPersist) onGrantPersist(toPersist);
    approvalCv_.notify_one();
}

void Agent::cancel() {
    cancelRequested_.store(true, std::memory_order_release);
    client.cancel();
    toolRegistry.cancelAll();
    {
        std::lock_guard<std::mutex> lk(approvalMutex_);
        approvalDone_ = true;
        approvalGranted_ = false;
    }
    approvalCv_.notify_one();
}

void Agent::newTurn() {
    cancelRequested_.store(false, std::memory_order_release);
    toolRegistry.resetCancel();
    turnFailed_ = false;
    turnError_.clear();
    // Defensive: a turn-end request raised by a tool must never leak into the
    // next turn (e.g. the turn was cancelled before it could be honoured).
    (void)toolRegistry.consumeTurnEndRequest();
    {
        std::lock_guard<std::mutex> lk(approvalMutex_);
        approvalDone_ = false;
        approvalGranted_ = false;
    }
    currentToolCalls_.clear();
    pendingToolCalls_.clear();
    toolResults_.clear();
    currentContent_.clear();
    currentReasoning_.clear();
    // Same second-writer rule as clearSession(): publish an Idle snapshot, never
    // touch `statusDraft_` (the turn thread owns it).
    publishIdleStatus();
}

AgentStatus Agent::getStatus() const {
    // One atomic load, no lock: the pointer is a frozen snapshot, so the copy below
    // cannot tear even while the turn thread publishes a newer one.
    AgentStatus out = *loadStatus();
    // The flag is atomic and the status line wants the freshest value, not the one
    // from the last publish.
    out.cancelling = cancelRequested_.load(std::memory_order_acquire);
    return out;
}

void Agent::clearSession() {
    cancel();
    session.clear();
    contextTokensDirty_ = true;
    {
        std::lock_guard<std::mutex> lk(wishMutex_);
        // A new chat ends the wish but keeps nothing: the TODO is reset below with the
        // rest of the session state.
        wish_.clear();
    }
    {
        std::lock_guard<std::mutex> lk(approvalMutex_);
        // Grants are policy, not session state: they live in config.toml now, so
        // A new chat must not silently revoke what the user allowed forever.
        pendingApproval_.reset();
    }
    setPhase(AgentPhase::Idle);
    {
        // R2: new session must not carry over overview/TODO/user-request context.
        // Previously only the message session was cleared; todoData survived and
        // kept injecting [OVERVIEW]/[TODO]/[USER REQUEST] system messages via
        // buildChatRequest(). Reset it here so new chat / open dialog / a new session
        // all start with a clean todo state.
        std::lock_guard<std::mutex> lk(todoMutex);
        todoData = TodoData{};
    }
    // The second status writer (design 01, 4.2.2): a new chat runs on the control
    // thread with no turn in flight, so it publishes a fresh Idle snapshot and
    // leaves the turn thread's draft alone.
    publishIdleStatus();
    // The state row is part of the session (design 02, 3.4): a new conversation starts
    // with no compaction cursor, no TODO and no wish. The title stays -- it names the
    // file.
    if (sink_ && sink_->isOpen()) sink_->clearState();
}

bool Agent::replaceEnvironmentBlock(const std::string& text) {
    const std::string marker = "[ENVIRONMENT]";
    auto msgs = session.getContextMessages();
    for (auto& msg : msgs) {
        if (msg.role != "system") continue;
        if (msg.content.compare(0, marker.size(), marker) != 0) continue;
        if (msg.content == text) return true; // nothing moved: keep the bytes
        msg.content = text;
        session.loadMessages(std::move(msgs));
        contextTokensDirty_ = true;
        return true;
    }
    return false;
}

void Agent::replaceSystemPrompt(const std::string& newPrompt) {
    systemPrompt_ = newPrompt;
    reloadAllowedTools();

    auto msgs = session.getContextMessages();
    for (auto& msg : msgs) {
        if (msg.role == "system") {
            msg.content = newPrompt;
            session.loadMessages(std::move(msgs));
            contextTokensDirty_ = true;
            return;
        }
    }
    // No existing system message -- add one (shouldn't normally happen)
    addPersistedMessage(Message::System(newPrompt));
}

// ========== Streaming callbacks ==========

// ========== Compaction ==========

// The API has already rejected the request as too big, so this is not the place
// to be gentle: the summary is a bonus, shrinking is the job. Compaction first
// (it keeps the meaning), then the prune, whatever the summary did.

namespace {
// The tool schemas travel with every request and are not part of the conversation,
// so the estimate used to forget them entirely. Twenty tools -- plus whatever MCP
// servers are enabled -- add several thousand tokens, and the send ceiling is a
// hard line now, not a hint. Counting them keeps the status bar, the pressure
// warning and the gate on the same number.
} // namespace

// ========== Tool execution ==========
ToolResult Agent::executeTool(const ToolCall& call) {
    // One funnel, two projections: the tool row the UI shows and the headless
    // event stream. Both callbacks are optional and both are unset in the TUI and
    // the studio, which is why they cost a null check and nothing else.
    if (onToolCallStart) onToolCallStart(call);
    ToolResult r = executeToolInner(call);
    if (onToolResultDone) onToolResultDone(call, r);
    return r;
}

ToolResult Agent::executeToolInner(const ToolCall& call) {
    ToolResult r;
    r.toolCallId = call.id;
    r.name = call.name;
    // Drop anything a previous call left behind on this thread before the tool
    // runs (the writing tools record into a thread_local slot). Reset before the
    // allowlist check as well, so the early returns stay clean.
    diff_capture::reset();
    // Host-side interception first (design 12, stage 1). Empty means "not mine"; a
    // hook installed for one name only sees that call. It runs BEFORE the two
    // allowlists because a host-answered tool (`request_agent`) is not a registry
    // tool at all: the host is the implementation, so no whitelist can grant it and
    // none may refuse it.
    if (toolInterceptor_ && (interceptorTool_.empty() || interceptorTool_ == call.name)) {
        const std::string handled = toolInterceptor_(call.name, call.arguments);
        if (!handled.empty()) {
            r.content = handled;
            r.isError = (handled.compare(0, 6, "Error:") == 0);
            return r;
        }
    }
    // A role turn's whitelist is enforced HERE, in the one execution funnel, for the
    // duration of that turn: the loop is shared now, so "which tools may this turn
    // call" cannot live in a second copy of the tool step.
    if (roleMode_ && std::find(roleWhitelist_.begin(), roleWhitelist_.end(), call.name) ==
                         roleWhitelist_.end()) {
        r.content = "Error: tool '" + call.name + "' not allowed";
        r.isError = true;
        return r;
    }
    if (!isToolAllowed(call.name)) {
        r.content = "Error: Tool '" + call.name + "' not allowed.";
        r.isError = true;
        return r;
    }

    // Wall time of the call itself: the chat puts "12.4s" on the tool row, and the
    // model never sees it (to_json writes its keys explicitly).
    const auto startedAt = std::chrono::steady_clock::now();
    r.content = toolRegistry.execute(call.name, call.arguments);
    r.durationMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                       std::chrono::steady_clock::now() - startedAt)
                       .count();
    r.isError = (r.content.compare(0, 6, "Error:") == 0);
    // A wish pass counts as progress only when a WORK tool succeeded -- reading,
    // grepping, editing, running commands. The bookkeeping tools change no work
    // product (see wish_mode::isWorkTool), and a refused call ("Error: ...") did
    // nothing either. Counting every tool call was how "update_todo pass, empty pass,
    // update_todo pass ..." kept idleRounds at 0 until the 50-pass ceiling.
    if (wish_mode::countsAsProgress(call.name, r.isError)) {
        std::lock_guard<std::mutex> lk(wishMutex_);
        if (wish_.active) wish_.progressedThisPass = true;
    }
    if (toolRegistry.isCancelled()) r.isCancelled = true;
    // A file-writing tool leaves the unified diff of what it changed here. It
    // rides on the ToolResult and the tool row, never inside `content`.
    diff_capture::Entry captured = diff_capture::take();
    if (!captured.unified.empty()) r.diff = std::move(captured.unified);
    return r;
}

std::string Agent::commandOf(const ToolCall& call) {
    try {
        return nlohmann::json::parse(call.arguments).value("command", "");
    } catch (...) {
        return std::string();
    }
}

bool Agent::hasGrant(const std::string& command) const {
    if (command.empty()) return false;
    std::lock_guard<std::mutex> lk(approvalMutex_);
    return std::find(grants_.begin(), grants_.end(), command) != grants_.end();
}

delete_guard::Verdict Agent::evaluateCommandPolicy(const std::string& command) const {
    delete_guard::Verdict v;
    const std::string& cmd = command;
    if (cmd.empty()) return v;
    v = delete_guard::evaluate(cmd);
    if (v.decision == delete_guard::Decision::Ask && v.needsExistenceCheck) {
        // `cp a b` only overwrites when b is already there. The classifier is
        // pure, so the stat happens here; a relative path resolves against the
        // shell's working directory, which is the process CWD (the workspace).
        std::error_code ec;
        fs::path target(v.checkTarget);
        if (target.is_relative()) target = fs::current_path(ec) / target;
        if (!ec && !fs::exists(target, ec)) v.decision = delete_guard::Decision::Allow;
    }
    return v;
}

bool Agent::policyNeedsApproval(const delete_guard::Verdict& v, const std::string& command) const {
    if (v.decision != delete_guard::Decision::Ask) return false;
    // A command the user allowed forever never asks again, in any mode.
    if (hasGrant(command)) return false;
    switch (approvalMode()) {
    case ApprovalMode::Strict:
        // Every Ask asks. Nothing is offered to remember.
        return true;
    case ApprovalMode::Loose:
        // Only the red line (Deny) is refused; it never reaches this point.
        debugLogf("[Agent] approval_mode=loose: %s", command.c_str());
        return false;
    case ApprovalMode::Balanced:
    default:
        // Functional overwrites (`build > log.txt`) run; destructive ones ask.
        if (v.kind == delete_guard::Kind::Functional) {
            debugLogf("[Agent] approval_mode=balanced: %s", command.c_str());
            return false;
        }
        return true;
    }
}

bool Agent::policyNeedsApproval(const std::string& command) const {
    return policyNeedsApproval(evaluateCommandPolicy(command), command);
}

// ========== Build request ==========

bool Agent::isToolAllowed(const std::string& name) const {
    // Auto-registered tools (MCP) win first: they are not in the prompt and
    // never will be.
    if (autoToolNames_.count(name)) return true;
    // Then the old rule, unchanged: an empty allowlist means "no restriction".
    if (allowedTools_.empty()) return true;
    return std::find(allowedTools_.begin(), allowedTools_.end(), name) != allowedTools_.end();
}

void Agent::addAutoTools(const std::vector<std::string>& names) {
    for (const auto& n : names)
        if (!n.empty()) autoToolNames_.insert(n);
}

void Agent::removeAutoTools(const std::vector<std::string>& names) {
    for (const auto& n : names)
        autoToolNames_.erase(n);
}

std::vector<ToolDefinition> Agent::getFilteredToolDefinitions() const {
    auto all = toolRegistry.getToolDefinitions();
    // ToolRegistry iterates an unordered_map, so this order used to change when MCP
    // rehashed it -- which breaks the request prefix cache for no benefit. Sort
    // once here, at the single read point, instead of relying on the map.
    std::sort(all.begin(), all.end(),
              [](const ToolDefinition& a, const ToolDefinition& b) { return a.name < b.name; });
    // /wish tools exist only in /wish mode. Filtered, not unregistered: the registry
    // is read by the agent thread and written by syncTools on a turn boundary, so
    // registering and unregistering at runtime would need a lock it does not have.
    if (!wishSnapshot().active) {
        all.erase(std::remove_if(all.begin(), all.end(),
                                 [](const ToolDefinition& d) {
                                     return d.name == "wish_decide" || d.name == "wish_block";
                                 }),
                  all.end());
    }
    // Fast path: nothing is restricted and nothing was auto-registered, so the
    // whole registry goes out (the pre-MCP behaviour).
    if (allowedTools_.empty() && autoToolNames_.empty()) return all;
    std::vector<ToolDefinition> f;
    for (auto& d : all)
        if (isToolAllowed(d.name)) f.push_back(d);
    return f;
}

void Agent::repairSession() {
    session.repairOrphanedToolCalls();
}

// ========== Misc ==========

std::vector<Message> Agent::getNewMessagesSince(int64_t id) const {
    return (sink_ && sink_->isOpen()) ? sink_->messagesSince(id) : std::vector<Message>{};
}

void Agent::setModel(const std::string& m) {
    model_ = m;
    contextBudget = Session::computeContextBudget(effectiveContextWindow(), configMaxTokens);
}
Session::PressureLevel Agent::getContextPressure() const {
    return contextBudget.getPressure(getEstimatedContextTokens());
}

size_t Agent::getEstimatedContextTokens() const {
    if (contextTokensDirty_) {
        size_t t = 0;
        auto msgs = session.getContextMessages();
        for (auto& m : msgs) {
            t += Session::estimateTokens(m.content) + Session::estimateTokens(m.reasoningContent);
            t += Session::estimateImageTokens(m.images.size());
            for (auto& tc : m.toolCalls)
                t += Session::estimateTokens(tc.name) + Session::estimateTokens(tc.arguments);
        }
        // Same schema overhead the sender pays: without it the status bar reports a
        // number the gate would refuse, which is the drift this budget just lost.
        t += estimateToolTokens(getFilteredToolDefinitions());
        cachedContextTokens_ = t;
        contextTokensDirty_ = false;
    }
    return cachedContextTokens_;
}

void Agent::setRequestParams(int mt, double t) {
    configMaxTokens = mt;
    configTemperature = t;
}

// ========== /wish ==========

bool Agent::handleQuickCommand(const std::string& input) {
    std::string c = input;
    auto s = c.find_first_not_of(" \t\r\n");
    if (s == std::string::npos) return false;
    auto e = c.find_last_not_of(" \t\r\n");
    c = c.substr(s, e - s + 1);
    if (c == "/help") {
        addPersistedMessage(Message::Assistant(help_text::commandHelp()));
        return true;
    }
    if (c == "/undo" || c == "/undo!") {
        const bool force = (c == "/undo!");
        const snapshot::Report r = snapshot::undoLast(snapshotStore_, sessionId(), force);
        addPersistedMessage(Message::System(snapshotReportText("/undo", r)));
        return true;
    }
    if (c.rfind("/restore", 0) == 0) {
        std::istringstream iss(c.substr(std::string("/restore").size()));
        int turn = -1;
        iss >> turn;
        bool confirm = false;
        std::string word;
        while (iss >> word)
            if (word == "confirm") confirm = true;
        if (turn < 0) {
            addPersistedMessage(
                Message::System("[Snapshot] Usage: /restore <turn> confirm -- see /help."));
            return true;
        }
        const snapshot::Report r = snapshot::restoreTo(snapshotStore_, sessionId(), turn, confirm);
        addPersistedMessage(Message::System(snapshotReportText("/restore", r)));
        return true;
    }
    return false;
}
