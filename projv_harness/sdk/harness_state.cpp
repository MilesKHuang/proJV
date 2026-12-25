// The harness's session-face methods: sessions, approval grants, the state snapshot and
// background tasks (design 02, 3.3/3.5/3.6/3.7).
//
// The engine already produces all of this; the point of the file is WHO OWNS THE
// CONTRACT. A host should not have to know that sessions come from a directory scan, or
// that tokens are two atomics, or that a finished task needs a per-frame wake-up call.
//
//   sessions()/openSession()/canUndo()  <- listSessions / useSessionFile / snapshotsAvailable
//   grants()/clearGrants()              <- Agent's grant table (exact command text)
//   state()                             <- status() + phase() + two token counters + TODO/wish
//   tasks()                             <- taskSnapshots()
//
// Everything here is a value: nothing hands out a reference into the engine, so a host
// that keeps a snapshot cannot be broken by a turn that runs while it draws.
#include "sdk/harness_impl.h"

#include "core/agent/agent.h"
#include "core/context/todo.h"
#include "core/store/session_info.h"
#include "core/runtime/task_registry.h"

#include <algorithm>
#include <fstream>
#include <iterator>
#include "platform/fs_compat.h"

namespace projv {

namespace {

// The one place that turns the engine's live state into the flat snapshot a host paints.
// Called on the thread that owns the turn (and once at the end of it), never concurrently
// with itself: every field it reads is either an atomic or guarded inside the engine.
HarnessState snapshotOf(Engine& rt) {
    HarnessState s;
    if (!rt.agent()) return s;
    const AgentStatus st = rt.status();
    s.phase = "idle";
    switch (rt.phase()) {
    case AgentPhase::Streaming:
        s.phase = "streaming";
        break;
    case AgentPhase::ExecutingTools:
        s.phase = "executing_tools";
        break;
    case AgentPhase::AwaitApproval:
        s.phase = "await_approval";
        break;
    case AgentPhase::Error:
        s.phase = "error";
        break;
    case AgentPhase::Idle:
    default:
        break;
    }
    s.activity = st.statusMessage;
    s.messageCount = static_cast<int>(rt.agent()->getSession().messageCount());
    // One pass over the context, no translation: what the panel counts.
    for (const Message& m : rt.agent()->getSession().getContextMessages())
        if (m.role == "tool") ++s.toolMessageCount;
    s.streamingText = st.streamingText;
    s.reasoningText = st.reasoningText;
    s.errorText = st.errorMessage;
    s.toolName = st.currentToolName;
    s.toolProgressCurrent = st.toolProgressCurrent;
    s.toolProgressTotal = st.toolProgressTotal;
    s.cancelling = st.cancelling;
    s.promptTokens = rt.promptTokens();
    s.completionTokens = rt.completionTokens();
    s.busy = rt.isBusy();
    const TodoData todo = rt.copyTodoData();
    // "Open" counts [ ] and [*]: what a checklist still owes, which is the number a
    // status line shows. `todoTotal` is the list's size, so a host can draw 3/7.
    size_t first = 0;
    while (first != std::string::npos && first < todo.pendingTodo.size()) {
        const size_t nl = todo.pendingTodo.find('\n', first);
        const std::string line = todo.pendingTodo.substr(
            first, nl == std::string::npos ? std::string::npos : nl - first);
        if (line.find("- [ ]") != std::string::npos || line.find("- [*]") != std::string::npos)
            ++s.todoOpen;
        if (line.find("- [") != std::string::npos) ++s.todoTotal;
        if (nl == std::string::npos) break;
        first = nl + 1;
    }
    s.wishActive = rt.agent()->wishSnapshot().active;
    // The context gauge: the engine already answers these three, and two front-ends must
    // not derive a pressure level from a token count on their own.
    s.pressure = static_cast<int>(rt.agent()->getContextPressure());
    s.estimatedTokens = rt.agent()->getEstimatedContextTokens();
    s.windowTokens = rt.agent()->getContextWindowSize();
    return s;
}

} // namespace

std::vector<SessionEntry> Harness::sessions() const {
    std::vector<SessionEntry> out;
    if (!impl_->ok) return out;
    // A harness that does not persist has no sessions of its own, even when the directory
    // it was pointed at holds somebody else's: listing those would invite a host to open a
    // database this session never wrote.
    if (!impl_->cfg.persistToDisk) return out;
    for (const SessionInfo& info : impl_->rt.listSessions())
        out.push_back(SessionEntry{info.path, info.title, info.updatedAt});
    return out;
}

bool Harness::openSession(const std::string& dbPath) {
    if (!impl_->ok || dbPath.empty()) return false;
    if (!impl_->cfg.persistToDisk) {
        impl_->askError = "openSession needs persistToDisk = true";
        return false;
    }
    return impl_->rt.useSessionFile(dbPath);
}

bool Harness::canUndo() const {
    return impl_->ok && impl_->rt.snapshotsAvailable();
}

int Harness::turns() const {
    std::lock_guard<std::mutex> lk(impl_->mutex);
    return impl_->turnsDone;
}

std::vector<std::string> Harness::grants() const {
    if (!impl_->ok || !impl_->rt.agent()) return {};
    return impl_->rt.agent()->grants();
}

void Harness::clearGrants() {
    if (!impl_->ok || !impl_->rt.agent()) return;
    impl_->rt.agent()->clearGrants();
    // The file, when the host asked for one, is the record -- so clearing must empty it
    // too, or the next start would bring every grant back.
    if (!impl_->cfg.rememberGrantsIn.empty()) {
        std::error_code ec;
        fs::remove(impl_->cfg.rememberGrantsIn, ec);
    }
}

HarnessState Harness::state() const {
    return snapshotOf(impl_->rt);
}
std::vector<TaskState> Harness::tasks() const {
    std::vector<TaskState> out;
    if (!impl_->ok) return out;
    for (const bg_task::Snapshot& s : impl_->rt.taskSnapshots()) {
        TaskState t;
        t.id = s.id;
        t.state = bg_task::stateLabel(s.state);
        t.exitCode = s.exitCode;
        t.hasExit = s.exitCode >= 0;
        t.bytes = static_cast<int>(s.outputBytes);
        t.command = s.command;
        out.push_back(std::move(t));
    }
    return out;
}

// The transcript, as rows a host paints. The engine already hands out "messages after id";
// this copies the fields a chat view reads and stops there -- a host never holds a Message,
// so a turn that appends to the session cannot invalidate what it is drawing.
WishView Harness::wish() const {
    WishView out;
    if (!impl_->ok || !impl_->rt.agent()) return out;
    const Wish w = impl_->rt.agent()->wishSnapshot();
    out.active = w.active;
    out.blocked = w.blocked;
    out.blockReason = w.blockReason;
    out.objective = w.objective;
    out.passes = w.passes;
    out.idleRounds = w.idleRounds;
    out.decisions = w.decisions;
    return out;
}

std::vector<ChatItem> Harness::transcriptSince(long long afterId) const {
    std::vector<ChatItem> out;
    if (!impl_->ok || !impl_->rt.agent()) return out;
    for (const Message& m : impl_->rt.agent()->getNewMessagesSince(afterId)) {
        ChatItem c;
        c.id = m.id;
        c.role = m.role;
        c.text = m.content;
        c.name = m.name;
        c.toolCallId = m.toolCallId;
        c.reasoning = m.reasoningContent;
        c.diff = m.diff;
        c.squadRunId = m.squadRunId;
        c.durationMs = static_cast<int>(m.durationMs);
        for (const ToolCall& call : m.toolCalls)
            c.calls.push_back(ScriptedCall{call.name, call.arguments});
        for (const ImageAttachment& img : m.images)
            c.images.push_back(ChatItem::Image{img.path, img.mime, img.detail});
        out.push_back(std::move(c));
    }
    return out;
}

PendingApproval Harness::pendingApproval() const {
    PendingApproval out;
    if (!impl_->ok || !impl_->rt.agent()) return out;
    // The engine formats it: command text plus the one-line reason, the same pair
    // awaitApproval hands a callback. Filling `command` with the raw arguments JSON (the
    // first version of this) put `{"command":...}` in front of the user.
    const auto req = impl_->rt.agent()->pendingApprovalRequest();
    if (!req) return out;
    out.command = req->command;
    out.summary = req->summary;
    out.canAlways = impl_->rt.agent()->canAlways();
    return out;
}

TodoView Harness::todo() const {
    TodoView out;
    if (!impl_->ok) return out;
    const TodoData d = impl_->rt.copyTodoData();
    out.pending = d.pendingTodo;
    out.briefs = d.pendingBriefs;
    for (const std::string& line : d.overviewSummary)
        out.overview += line + "\n";
    return out;
}

std::vector<SquadAgentState> Harness::squadAgents() const {
    std::vector<SquadAgentState> out;
    if (!impl_->ok) return out;
    for (const AgentStatus& s : impl_->rt.squadAgentStatuses()) {
        SquadAgentState row;
        row.id = s.id;
        row.name = s.displayName;
        row.message = s.statusMessage;
        row.messages = s.msgCount;
        switch (s.activity) {
        case AgentActivity::Working:
            row.activity = "working";
            break;
        case AgentActivity::Error:
            row.activity = "error";
            break;
        case AgentActivity::Idle:
        default:
            row.activity = "idle";
            break;
        }
        out.push_back(std::move(row));
    }
    return out;
}

std::string Harness::squadStatus() const {
    return impl_->rt.squadStatus();
}

SquadRunView Harness::squadRun() const {
    SquadRunView out;
    if (!impl_ || !impl_->ok) return out;
    const Engine::SquadRunSnapshot s = impl_->rt.squadRun();
    out.running = s.running;
    out.name = s.name;
    out.topic = s.topic;
    out.runId = s.runId;
    return out;
}

std::vector<std::string> Harness::installedSquads() const {
    return impl_->rt.installedSquads();
}

std::vector<McpServerState> Harness::mcpServers() const {
    std::vector<McpServerState> out;
    if (!impl_->ok || !impl_->rt.mcpManager()) return out;
    mcp::Manager* m = impl_->rt.mcpManager();
    const std::vector<int> pids = m->serverPids();
    // serverNames() is the CONFIGURED list: a disabled server is still a row, which is what
    // a dialog needs to switch it back on. `enabled`/`trusted` come from the manager -- the
    // first version of this filled them with `true`, so every toggle wrote "disable" and the
    // server disappeared after one Enter.
    size_t i = 0;
    for (const std::string& name : m->serverNames()) {
        McpServerState s;
        s.name = name;
        s.description = m->descriptionOf(name);
        s.enabled = m->enabledOf(name);
        s.trusted = m->trustedOf(name);
        s.protocol = m->protocolOf(name);
        s.connState = mcp::connStateName(m->connState(name));
        s.lastError = m->lastError(name);
        s.tools = m->toolNames(name);
        if (i < pids.size()) s.pid = pids[i];
        ++i;
        out.push_back(std::move(s));
    }
    return out;
}

void Harness::setMcpEnabled(const std::string& name, bool enabled) {
    if (impl_->ok) impl_->rt.setMcpEnabled(name, enabled);
}

bool Harness::restartMcp(const std::string& name) {
    if (!impl_->ok || name.empty() || impl_->rt.isBusy()) return false;
    if (!impl_->rt.mcpManager()) return false;
    impl_->rt.mcpManager()->restart(name);
    return true;
}

bool Harness::startSquad(const std::string& name, const std::string& topic,
                         const std::string& rawInput) {
    if (!impl_->ok || name.empty()) return false;
    impl_->rt.startSquad(name, topic, rawInput);
    return true;
}

bool Harness::setRole(const std::string& text) {
    if (!impl_->ok || !impl_->rt.agent()) return false;
    if (impl_->rt.isBusy()) return false;
    impl_->rt.setRoleText(text);
    impl_->rt.agent()->replaceSystemPrompt(text);
    return true;
}

bool Harness::setModel(const std::string& model) {
    if (!impl_->ok || model.empty() || impl_->rt.isBusy()) return false;
    impl_->rt.setModel(model);
    return true;
}

bool Harness::setApprovalMode(ApprovalMode mode) {
    if (!impl_->ok || !impl_->rt.agent()) return false;
    impl_->rt.agent()->setApprovalMode(toEngine(mode));
    return true;
}

std::vector<std::string> Harness::models() const {
    std::vector<std::string> out;
    if (!impl_->ok) return out;
    for (const ModelInfo& m : impl_->rt.getAvailableModels())
        out.push_back(m.id);
    return out;
}

void Harness::refreshModels() {
    if (impl_->ok) impl_->rt.refreshModels();
}

bool Harness::modelsLoading() const {
    return impl_->ok && impl_->rt.modelsLoading();
}

std::vector<std::string> readGrantFile(const std::string& path) {
    std::vector<std::string> out;
    if (path.empty()) return out;
    std::ifstream in(path);
    if (!in) return out;
    std::string line;
    while (std::getline(in, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' '))
            line.pop_back();
        if (!line.empty()) out.push_back(line);
    }
    return out;
}

void appendGrantFile(const std::string& path, const std::string& command) {
    if (path.empty() || command.empty()) return;
    std::error_code ec;
    const fs::path p(path);
    if (p.has_parent_path()) fs::create_directories(p.parent_path(), ec);
    std::ofstream out(path, std::ios::app | std::ios::binary);
    if (!out) return;
    out << command << '\n';
}

} // namespace projv
