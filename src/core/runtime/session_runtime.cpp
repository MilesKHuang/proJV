// SessionRuntime: the shell of one pane (design 02). Every method here decides something an
// application decides, or forwards to the engine. Nothing in this file runs a turn, owns a
// tool table or opens a database -- that is the Harness's job now.
//
// The approval rendezvous lives here, not in the engine: the engine asks (onApprovalAnswer,
// called on the turn thread) and this class parks that question until the front-end answers
// it through approveTool(). That is what keeps the TUI's per-frame "is anything waiting?"
// loop working without the engine knowing what a dialog is.
#include "core/runtime/session_runtime.h"

#include "common/debug_log.h"
#include "core/context/prompts.h"
#include "core/context/skill_index.h"
#include "core/store/config.h"
#include "platform/app/paths.h"

#include <projv/sdk.h>

#include <algorithm>
#include <filesystem>

namespace fs = std::filesystem;

namespace {

projv::ApprovalMode toSdk(::ApprovalMode m) {
    switch (m) {
    case ::ApprovalMode::Strict:
        return projv::ApprovalMode::Strict;
    case ::ApprovalMode::Loose:
        return projv::ApprovalMode::Loose;
    case ::ApprovalMode::Balanced:
    default:
        return projv::ApprovalMode::Balanced;
    }
}

// An explicit mapping, not a cast: the two enums list the same kinds in a DIFFERENT
// order (projv::EventKind is the SDK's public order), and a cast silently relabels every
// event after the second one.
events::Kind toEvents(projv::EventKind k) {
    switch (k) {
    case projv::EventKind::TurnStart:
        return events::Kind::TurnStart;
    case projv::EventKind::TurnEnd:
        return events::Kind::TurnEnd;
    case projv::EventKind::TextDelta:
        return events::Kind::TextDelta;
    case projv::EventKind::ThinkingDelta:
        return events::Kind::ThinkingDelta;
    case projv::EventKind::ToolCall:
        return events::Kind::ToolCall;
    case projv::EventKind::ToolResult:
        return events::Kind::ToolResult;
    case projv::EventKind::Diff:
        return events::Kind::Diff;
    case projv::EventKind::Notice:
        return events::Kind::Notice;
    case projv::EventKind::Phase:
        return events::Kind::Phase;
    case projv::EventKind::Usage:
        return events::Kind::Usage;
    case projv::EventKind::Error:
        return events::Kind::Error;
    case projv::EventKind::Task:
        return events::Kind::Task;
    case projv::EventKind::SquadEvent:
        return events::Kind::SquadEvent;
    }
    return events::Kind::Notice;
}

} // namespace

SessionRuntime::SessionRuntime(Options options) : options_(std::move(options)) {}

SessionRuntime::~SessionRuntime() { shutdown(); }

std::string SessionRuntime::projvRoot() const {
    return options_.projvRoot.empty() ? getProjvDir() : options_.projvRoot;
}

std::string SessionRuntime::sessionsDir() const {
    if (!options_.sessionsDir.empty()) return options_.sessionsDir;
    const std::string root = projvRoot();
    return root.empty() ? std::string() : (fs::path(root) / "sessions").string();
}

std::string SessionRuntime::activePromptContent() const {
    if (activePromptIndex_ < 0 || activePromptIndex_ >= static_cast<int>(promptFiles_.size()))
        return std::string();
    return loadPromptFile(promptFiles_[static_cast<size_t>(activePromptIndex_)],
                          (fs::path(projvRoot()) / "prompts").string());
}

bool SessionRuntime::initialize() {
    if (initialized_) return true;
    // The app's config file first: the engine is built FROM it (model, approval mode,
    // limits), so it cannot be read after the engine exists.
    loadTomlConfig(config_, "");
    config_.loaded = true;

    // --- the role prompt (app policy) --------------------------------------
    // ensureDefaultPrompts() is the only thing that creates the prompts directory and
    // seeds the default role, so it runs before anything reads the list.
    const std::string root = projvRoot();
    const std::string promptsDir = root.empty() ? std::string() : (fs::path(root) / "prompts").string();
    if (!promptsDir.empty()) promptFiles_ = ensureDefaultPrompts(promptsDir);
    promptFiles_.erase(std::remove(promptFiles_.begin(), promptFiles_.end(), "compactor.md"),
                       promptFiles_.end());
    activePromptIndex_ = defaultPromptIndex(promptFiles_);

    const std::string skillsDir = root.empty() ? std::string() : (fs::path(root) / "skills").string();
    if (!skillsDir.empty()) skillDocs_ = skill_index::scan(skillsDir);

    // --- the engine --------------------------------------------------------
    projv::HarnessConfig cfg;
    cfg.workspace = options_.workspace;
    cfg.model = config_.model;
    cfg.apiKey = config_.apiKey;
    cfg.baseUrl = config_.baseUrl;
    cfg.maxTokens = config_.maxTokens;
    cfg.temperature = config_.temperature;
    cfg.reasoningEffort = config_.reasoningEffort;
    cfg.contextWindow = config_.contextWindow;
    cfg.cppCompilerPath = config_.cppCompilerPath;
    cfg.pythonPath = config_.pythonPath;
    cfg.clangFormatPath = config_.clangFormatPath;
    cfg.approvalMode = toSdk(config_.approvalMode);
    cfg.approvalGrants = config_.approvalGrants;
    // Where an "always allow" survives the process: the app's own file, not config.toml.
    cfg.rememberGrantsIn =
        root.empty() ? std::string() : (fs::path(root) / "approval_grants.txt").string();
    cfg.persistToDisk = true;
    cfg.snapshots = options_.snapshots && !options_.resident;
    cfg.dailyPane = options_.resident;
    cfg.role = activePromptContent();
    cfg.builtin = projv::BuiltinTools::All;
    // A shell paints a transcript: it wants every delta. (The SDK defaults to off so a
    // library that only counts turns does not pay for a callback per token.)
    cfg.stream = true;
    cfg.runner = options_.runner;
    cfg.terminalStatus = options_.terminalStatus;
    cfg.dirs.root = root;
    cfg.dirs.prompts_dir = promptsDir;
    cfg.dirs.squads_dir = root.empty() ? std::string() : (fs::path(root) / "squads").string();
    cfg.dirs.skills_dir = skillsDir;
    cfg.dirs.pytool_dir = root.empty() ? std::string() : (fs::path(root) / "pytool").string();
    cfg.dirs.sessions_dir = sessionsDir();
    cfg.dirs.mcp_file = root.empty() ? std::string() : (fs::path(root) / "mcp.json").string();
    cfg.dirs.memory_file = root.empty() ? std::string() : (fs::path(root) / "memory.md").string();

    harness_ = std::make_unique<Harness>(cfg);
    if (!harness_->ok()) {
        debugLogWarnf("[Shell] engine did not initialize: %s", harness_->error().c_str());
        harness_.reset();
        return false;
    }

    // --- the engine's callbacks, forwarded --------------------------------
    harness_->onEvent = [this](const projv::Event& e) {
        if (!onEvent) return;
        events::Event out(toEvents(e.kind), e.seq);
        out.turn = e.turn;
        out.session = e.session;
        out.model = e.model;
        out.text = e.text;
        out.name = e.name;
        out.role = e.role;
        out.sub = e.sub;
        out.id = e.id;
        out.phase = e.phase;
        out.reason = e.reason;
        out.path = e.path;
        out.cmd = e.cmd;
        out.activity = e.activity;
        out.ok = e.ok;
        out.hasDiff = e.hasDiff;
        out.hasExit = e.hasExit;
        out.exitCode = e.exitCode;
        out.prompt = e.prompt;
        out.completion = e.completion;
        onEvent(out);
    };
    harness_->onNotice = [this](const std::string& text) {
        if (onNotice) onNotice(text);
    };
    harness_->onTurnComplete = [this] {
        if (onTurnComplete) onTurnComplete();
    };
    harness_->onPhase = [this](const std::string& phase, const std::string& msg) {
        AgentPhase p = AgentPhase::Idle;
        if (phase == "streaming")
            p = AgentPhase::Streaming;
        else if (phase == "executing_tools")
            p = AgentPhase::ExecutingTools;
        else if (phase == "await_approval")
            p = AgentPhase::AwaitApproval;
        else if (phase == "error")
            p = AgentPhase::Error;
        if (onPhase) onPhase(p, msg);
        if (onStreamingTick) onStreamingTick();
    };
    harness_->onState = [this](const projv::HarnessState&) {
        if (onStreamingTick) onStreamingTick();
    };
    harness_->onRequestBody = [this](const std::string& body) {
        if (onRequestBody) onRequestBody(body);
    };
    // The verdict: park the question, wake a frame, wait for approveTool().
    harness_->onApprovalAnswer = [this](const projv::ApprovalRequest& req) {
        std::unique_lock<std::mutex> lk(approvalMutex_);
        approval_ = PendingApproval{req.command, req.summary, canAlways_};
        approvalAnswered_ = false;
        approvalAnswer_ = projv::ApprovalAnswer::Deny;
        lk.unlock();
        if (onStreamingTick) onStreamingTick();
        lk.lock();
        approvalCv_.wait(lk, [this] { return approvalAnswered_ || shuttingDown_; });
        approval_.reset();
        return approvalAnswer_;
    };

    mcpServers_ = harness_->mcpServers();
    toolPaths_ = ToolPaths::forSession(options_.workspace.empty() ? getWorkspaceDir()
                                                                  : options_.workspace,
                                       root, false);
    canAlways_ = true;
    initialized_ = true;
    return true;
}

void SessionRuntime::shutdown() {
    {
        std::lock_guard<std::mutex> lk(approvalMutex_);
        shuttingDown_ = true;
    }
    approvalCv_.notify_all();
    harness_.reset();
    initialized_ = false;
}

void SessionRuntime::emergencyShutdown() { shutdown(); }

const std::string& SessionRuntime::workspace() const {
    static const std::string kEmpty;
    if (harness_) return harness_->workspace();
    return options_.workspace.empty() ? kEmpty : options_.workspace;
}

Harness& SessionRuntime::harness() { return *harness_; }

// ---- one turn in ---------------------------------------------------------

bool SessionRuntime::submit(const std::string& text) {
    if (!harness_ || text.empty()) return false;
    harness_->submitAsync(text);
    return true; // accepted; the engine decides whether it becomes a request
}

// The engine's pump starts every queued line by itself, so a frame loop that used to call
// these has nothing left to do. Kept as no-ops so the front-ends stay unchanged.
void SessionRuntime::startAsync() {}
void SessionRuntime::drainPendingQueue() {}
void SessionRuntime::wakeForFinishedTasks() {}

size_t SessionRuntime::pendingCount() const { return harness_ ? harness_->pendingCount() : 0; }
bool SessionRuntime::isBusy() const { return harness_ && harness_->isBusy(); }

void SessionRuntime::waitIdle() {
    if (harness_) harness_->waitIdle();
}

void SessionRuntime::cancel() {
    if (!harness_) return;
    harness_->cancel();
    {
        std::lock_guard<std::mutex> lk(approvalMutex_);
        approvalAnswered_ = true; // a cancel answers the parked question with "no"
        approvalAnswer_ = projv::ApprovalAnswer::Deny;
    }
    approvalCv_.notify_all();
}

// ---- state ---------------------------------------------------------------

HarnessState SessionRuntime::state() const {
    return harness_ ? harness_->state() : HarnessState{};
}

TodoView SessionRuntime::todo() const { return harness_ ? harness_->todo() : TodoView{}; }

std::vector<TaskState> SessionRuntime::tasks() const {
    return harness_ ? harness_->tasks() : std::vector<TaskState>{};
}

std::vector<ChatItem> SessionRuntime::transcriptSince(long long afterId) const {
    return harness_ ? harness_->transcriptSince(afterId) : std::vector<ChatItem>{};
}

// The engine hands out value rows (ChatItem); the view model already speaks Message, and
// this shell is core, so the conversion happens once, here, instead of in two front-ends.
std::vector<Message> SessionRuntime::messagesSince(long long afterId) const {
    std::vector<Message> out;
    for (const ChatItem& c : transcriptSince(afterId)) {
        Message m;
        m.id = c.id;
        m.role = c.role;
        m.content = c.text;
        m.name = c.name;
        m.toolCallId = c.toolCallId;
        m.reasoningContent = c.reasoning;
        m.diff = c.diff;
        m.squadRunId = c.squadRunId;
        m.durationMs = c.durationMs;
        for (const projv::ScriptedCall& call : c.calls) {
            ToolCall tc;
            tc.name = call.name;
            tc.arguments = call.arguments;
            m.toolCalls.push_back(std::move(tc));
        }
        out.push_back(std::move(m));
    }
    return out;
}

bool SessionRuntime::wishActive() const { return harness_ && state().wishActive; }

WishView SessionRuntime::wish() const { return harness_ ? harness_->wish() : WishView{}; }

void SessionRuntime::setRoleText(const std::string& text) {
    if (harness_) harness_->setRole(text);
}

AgentStatus SessionRuntime::status() const {
    AgentStatus st;
    if (!harness_) return st;
    const HarnessState s = harness_->state();
    // The state snapshot is the truth; these four mappings are the only translation left
    // between the engine's vocabulary and the one the status line already paints.
    if (s.phase == "error")
        st.state = AgentState::Error;
    else if (s.phase == "idle")
        st.state = AgentState::Idle;
    else if (s.phase == "await_approval")
        st.state = AgentState::AwaitingApproval;
    else if (s.phase == "executing_tools")
        st.state = AgentState::ExecutingTool;
    else
        st.state = AgentState::Thinking;
    st.statusMessage = s.activity;
    st.streamingText = s.streamingText;
    st.reasoningText = s.reasoningText;
    st.errorMessage = s.errorText;
    st.currentToolName = s.toolName;
    st.toolProgressCurrent = s.toolProgressCurrent;
    st.toolProgressTotal = s.toolProgressTotal;
    st.cancelling = s.cancelling;
    return st;
}

TodoData SessionRuntime::copyTodoData() const {
    TodoData d;
    if (!harness_) return d;
    const TodoView t = harness_->todo();
    d.pendingTodo = t.pending;
    d.pendingBriefs = t.briefs;
    d.overviewSummary.push_back(t.overview);
    return d;
}

AgentPhase SessionRuntime::phase() const {
    if (!harness_) return AgentPhase::Idle;
    const std::string p = harness_->state().phase;
    if (p == "error") return AgentPhase::Error;
    if (p == "await_approval") return AgentPhase::AwaitApproval;
    if (p == "executing_tools") return AgentPhase::ExecutingTools;
    if (p == "streaming") return AgentPhase::Streaming;
    return AgentPhase::Idle;
}

std::vector<AgentStatus> SessionRuntime::squadAgentStatuses() const {
    std::vector<AgentStatus> out;
    for (const SquadAgentState& s : squadAgents()) {
        AgentStatus st;
        st.id = s.id;
        st.displayName = s.name;
        st.statusMessage = s.message;
        st.msgCount = s.messages;
        st.activity = s.activity == "working" ? AgentActivity::Working
                       : s.activity == "error" ? AgentActivity::Error
                                                : AgentActivity::Idle;
        out.push_back(std::move(st));
    }
    return out;
}

std::string SessionRuntime::squadsDir() const {
    const std::string root = projvRoot();
    return root.empty() ? std::string() : (fs::path(root) / "squads").string();
}

int SessionRuntime::promptTokens() const { return harness_ ? harness_->state().promptTokens : 0; }

int SessionRuntime::completionTokens() const {
    return harness_ ? harness_->state().completionTokens : 0;
}

std::vector<bg_task::Snapshot> SessionRuntime::taskSnapshots() const {    std::vector<bg_task::Snapshot> out;
    for (const TaskState& t : tasks()) {
        bg_task::Snapshot s;
        s.id = t.id;
        s.exitCode = t.exitCode;
        s.outputBytes = static_cast<size_t>(t.bytes);
        s.command = t.command;
        if (t.state == "running")
            s.state = bg_task::State::Running;
        else if (t.state == "done")
            s.state = bg_task::State::Done;
        else if (t.state == "failed")
            s.state = bg_task::State::Failed;
        else
            s.state = bg_task::State::Killed;
        out.push_back(std::move(s));
    }
    return out;
}

std::vector<SquadAgentState> SessionRuntime::squadAgents() const {
    return harness_ ? harness_->squadAgents() : std::vector<SquadAgentState>{};
}

std::string SessionRuntime::squadStatus() const {
    return harness_ ? harness_->squadStatus() : std::string();
}

std::vector<std::string> SessionRuntime::installedSquads() const {
    return harness_ ? harness_->installedSquads() : std::vector<std::string>{};
}

// ---- approval ------------------------------------------------------------

PendingApproval SessionRuntime::pendingApproval() const {
    std::lock_guard<std::mutex> lk(approvalMutex_);
    return approval_ ? *approval_ : PendingApproval{};
}

bool SessionRuntime::canAlways() const { return canAlways_; }

void SessionRuntime::approveTool(int action) {
    {
        std::lock_guard<std::mutex> lk(approvalMutex_);
        if (!approval_) return;
        approvalAnswer_ = action <= 0 ? projv::ApprovalAnswer::Deny
                                      : (action >= 2 ? projv::ApprovalAnswer::Always
                                                     : projv::ApprovalAnswer::Once);
        approvalAnswered_ = true;
    }
    approvalCv_.notify_all();
    if (onStreamingTick) onStreamingTick();
}

void SessionRuntime::clearGrants() {
    if (harness_) harness_->clearGrants();
}

std::vector<std::string> SessionRuntime::grants() const {
    return harness_ ? harness_->grants() : std::vector<std::string>{};
}

// ---- sessions ------------------------------------------------------------

std::vector<SessionInfo> SessionRuntime::listSessions() const {
    std::vector<SessionInfo> out;
    if (!harness_) return out;
    for (const projv::SessionEntry& e : harness_->sessions()) {
        SessionInfo info;
        info.path = e.path;
        info.title = e.title;
        info.updatedAt = e.updatedAt;
        out.push_back(std::move(info));
    }
    return out;
}

void SessionRuntime::newChat() {
    if (!harness_) return;
    harness_->newChat();
    if (onSessionReset) onSessionReset();
}

void SessionRuntime::switchToDialog(const std::string& dbPath) {
    if (!harness_) return;
    harness_->openSession(dbPath);
    if (onSessionReset) onSessionReset();
}

bool SessionRuntime::useSessionFile(const std::string& dbPath) {
    return harness_ && harness_->openSession(dbPath);
}

bool SessionRuntime::snapshotsAvailable() const { return harness_ && harness_->canUndo(); }

// ---- the role prompt -----------------------------------------------------

void SessionRuntime::switchPrompt(int index) {
    if (index < 0 || index >= static_cast<int>(promptFiles_.size())) return;
    if (index == activePromptIndex_ || !harness_ || isBusy()) return;
    activePromptIndex_ = index;
    // The engine rewrites the first system message; the history stays.
    harness_->setRole(activePromptContent());
}

// ---- configuration -------------------------------------------------------

void SessionRuntime::saveApiKeyAndConnect(const std::string& apiKey) {
    config_.apiKey = apiKey;
    config_.loaded = true;
    config_.loadError.clear();
    if (!saveApiKey(config_.apiKey)) config_.loadError = "Failed to save API key";
}

void SessionRuntime::saveFullConfig(const AppConfig& next) {
    applyEditableConfig(config_, next);
    config_.loaded = true;
    if (!saveConfig(config_, config_.configPath))
        config_.loadError = "Failed to save config file!";
    if (harness_) {
        harness_->setModel(config_.model);
        harness_->setApprovalMode(toSdk(config_.approvalMode));
    }
}

void SessionRuntime::setModel(const std::string& model) {
    if (isBusy()) return;
    config_.model = model;
    if (harness_) harness_->setModel(model);
    saveConfig(config_);
}

void SessionRuntime::refreshModels() {
    if (!harness_) return;
    harness_->refreshModels();
    if (onModelsUpdated) onModelsUpdated();
}

std::vector<ModelInfo> SessionRuntime::getAvailableModels() const {
    std::vector<ModelInfo> out;
    if (!harness_) return out;
    for (const std::string& id : harness_->models()) {
        ModelInfo m;
        m.id = id;
        out.push_back(std::move(m));
    }
    return out;
}

bool SessionRuntime::modelsLoading() const { return harness_ && harness_->modelsLoading(); }

bool SessionRuntime::restartMcp(const std::string& name) {
    if (!harness_) return false;
    const bool ok = harness_->restartMcp(name);
    mcpServers_ = harness_->mcpServers();
    return ok;
}

void SessionRuntime::setMcpEnabled(const std::string& name, bool enabled) {
    if (!harness_) return;
    harness_->setMcpEnabled(name, enabled);
    mcpServers_ = harness_->mcpServers();
}

bool SessionRuntime::startSquad(const std::string& name, const std::string& topic,
                                const std::string& rawInput) {
    return harness_ && harness_->startSquad(name, topic, rawInput);
}
