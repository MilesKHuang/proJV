// proJV -- Engine implementation (design 08).
//
// Almost every body here is a move, not a rewrite: the code lived in
// src/tui/app_tui.cpp and worked. Two things changed on the way in:
//   * `chatHistory.push_back(bubble)` became `notice(...)` -- an event plus a
//     callback, which is exactly what a system line in the chat always was;
//   * `agent->startTurn(...) + launchAgentThread()` became `pendingTurn_ + run()`,
//     so a headless caller and the TUI drive the same code.
#include "core/runtime/engine.h"

#include "core/store/config.h"
#include "core/context/asset_reader.h"
#include "core/context/context_assembler.h"
#include "core/context/image_input.h"
#include "core/context/prompts.h"
#include "core/context/project_context.h"
#include "core/runtime/squad_trigger.h"
#include "core/agent/agent_archetypes.h"
#include "core/store/snapshot.h"
#include "platform/app/terminal_status.h"
#include "common/json_utils.h"
#include "core/context/memory.h"
#include "common/debug_log.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include "platform/fs_compat.h"
#include <utility>
#include "platform/app/paths.h"


Engine::Engine() : sink_(&storage_) {}

Engine::~Engine() {
    shutdown();
}

// ---- events out ---------------------------------------------------------

void Engine::emit(events::Event e) {
    if (onEvent) onEvent(e);
}

void Engine::notice(const std::string& text) {
    events::Event e(events::Kind::Notice, nextSeq());
    e.text = text;
    emit(e);
    if (onNotice) onNotice(text);
}

// ---- tools --------------------------------------------------------------

void Engine::setWorkspace(const std::string& dir) {
    // Stored, not applied: initialize() builds paths_ from it, so calling this
    // after initialize() would leave the tools on the old root. That is why the
    // header says "before initialize()".
    workspace_ = dir;
}

// ---- initialize ---------------------------------------------------------

bool Engine::initialize() {
    loadTomlConfig(config_, "");
    client_.setConfig(config_);
    return initializeCore();
}

// The SDK's way in: the caller already decided every value, so config.toml is not
// read at all (E1, row 6). Everything after this line is the same function the app
// runs -- one assembly, two ways to fill AppConfig.
bool Engine::initializeWithConfig(const AppConfig& cfg) {
    config_ = cfg;
    client_.setConfig(config_);
    return initializeCore();
}

bool Engine::initializeCore() {
    setupTools();
    // A finished background task files its id here from the registry's monitor
    // thread. Nothing else happens in this hook: Agent belongs to the turn thread,
    // and this is not it. The reporting happens at a round boundary, or in a turn
    // of its own when the session is idle (wakeForFinishedTasks).
    taskRegistry_.setOnFinished([this](int id) {
        {
            std::lock_guard<std::mutex> lk(taskReportMutex_);
            taskReport_.push_back(id);
        }
        // And ask for a frame. FTXUI renders only when something invalidates the
        // frame (external/FTXUI-7.0.3/src/ftxui/component/app.cpp:993-996), so a
        // terminal that is sitting idle would never reach the per-frame housekeeping
        // that reports this id -- the wake would wait for the next keystroke. This
        // is the repaint callback streaming already uses; a windowed front-end runs
        // its own fixed-rate loop (30 fps in the studio) and leaves it unset.
        if (onStreamingTick) onStreamingTick();
    });
    squadsDir_ = squadsDirPath();
    if (!squadsDir_.empty()) SquadRunner::ensureDefaultSquads(squadsDir_);
    // Market-style skills live next door, in projv_files/skills/<name>/SKILL.md.
    // Scanned once: a folder without SKILL.md is simply not a skill, so the two
    // species cannot be confused, and a miss costs no I/O on any later turn.
    if (const std::string skills = skillsDirPath(); !skills.empty())
        skillDocs_ = skill_index::scan(skills);
    if (!skillDocs_.empty()) debugLogf("[Skill] %zu market skill(s) indexed", skillDocs_.size());
    // projv_files/memory.md: seed the three headings on a fresh install, never
    // overwrite. Every session does this, so the file exists before the first
    // turn can read it; the content is empty until update_memory writes an item.
    if (!memoryFilePath().empty()) memory::ensureMemoryFile(memoryFilePath());

    // The main agent is built by the factory like every other one (design "Agent
    // 工厂化", Phase 1). It is the plan's one borrowing case (§5.2): the session owns
    // the table -- MCP syncs into it, the capability map describes it -- so the handle
    // holds a reference and frees nothing.
    agent_archetype::Spec mainSpec;
    mainSpec.kind =
        capabilities_.dailyRoot ? agent_archetype::Kind::Daily : agent_archetype::Kind::Main;
    mainSpec.workspace = paths_.workspace();
    mainHandle_ = agent_archetype::create(client_, mainSpec, tools_);
    agent_ = mainHandle_.agent.get();
    agent_->setSnapshotStore(snapshotStore_);
    agent_->onTokenUsage = [this](int p, int c) {
        totalPromptTokens_.fetch_add(p, std::memory_order_relaxed);
        totalCompletionTokens_.fetch_add(c, std::memory_order_relaxed);
        events::Event e(events::Kind::Usage, nextSeq());
        e.prompt = p;
        e.completion = c;
        emit(e);
    };
    agent_->onStreamingTick = [this] {
        if (onStreamingTick) onStreamingTick();
    };
    // The stream itself (design 08.7 section 3): text_delta / thinking_delta were the
    // kinds `run` printed and nothing produced, so the headless transcript had no
    // body. This is its only source -- the deltas never reach the database.
    agent_->onDelta = [this](const std::string& text, bool thinking) {
        // ask() reads the turn as one string; thinking is not part of the answer.
        if (captureAnswer_ && !thinking) answer_ += text;
        events::Event e(thinking ? events::Kind::ThinkingDelta : events::Kind::TextDelta,
                        nextSeq());
        e.text = text;
        emit(e);
    };
    agent_->onToolCallStart = [this](const ToolCall& call) {
        events::Event e(events::Kind::ToolCall, nextSeq());
        e.id = call.id;
        e.name = call.name;
        e.text = events::toolArgsHead(call.arguments);
        emit(e);
    };
    agent_->onToolResultDone = [this](const ToolCall& call, const ToolResult& r) {
        events::Event e(events::Kind::ToolResult, nextSeq());
        e.id = call.id;
        e.name = r.name.empty() ? call.name : r.name;
        e.ok = !r.isError;
        // The diff itself travels in its own event: the same text twice would
        // double the traffic of every edit.
        e.hasDiff = !r.diff.empty();
        emit(e);
        if (!r.diff.empty()) {
            events::Event d(events::Kind::Diff, nextSeq());
            d.id = call.id;
            const size_t plus = r.diff.find("+++ b/");
            if (plus != std::string::npos) {
                const size_t end = r.diff.find('\n', plus);
                d.path = r.diff.substr(plus + 6, end == std::string::npos ? std::string::npos
                                                                          : end - plus - 6);
            }
            d.text = r.diff;
            emit(d);
        }
    };
    // Mirror the agent loop outward: one event for every front-end, plus the
    // optional host-terminal record the TUI installs through onPhase.
    agent_->setPhaseCallback([this](AgentPhase p, const std::string& msg) {
        const char* name = "idle";
        switch (p) {
        case AgentPhase::Streaming:
            name = "streaming";
            break;
        case AgentPhase::ExecutingTools:
            name = "executing_tools";
            break;
        case AgentPhase::AwaitApproval:
            name = "await_approval";
            break;
        case AgentPhase::Error:
            name = "error";
            break;
        case AgentPhase::Idle:
        default:
            name = "idle";
            break;
        }
        events::Event e(events::Kind::Phase, nextSeq());
        e.phase = name;
        e.text = msg;
        emit(e);
        if (onPhase) onPhase(p, msg);
        if (onStreamingTick) onStreamingTick(); // wake the UI thread
    });
    agent_->setRequestParams(config_.maxTokens, config_.temperature);
    agent_->setReasoningEffort(config_.reasoningEffort);
    // The declaration this pane runs under: the resident daily pane approves nothing --
    // nobody is there to answer a dialog -- while every other session asks the user.
    // Both keep publishing and the plugin steps. (The kind was applied when the factory
    // built the agent; see above.)
    agent_->setApprovalMode(config_.approvalMode);
    agent_->setPersistentGrants(config_.approvalGrants);
    // ALWAYS -> write it into config.toml. Core has no config access; the runtime
    // owns the single AppConfig copy, so persistence happens here.
    // Never for an embedded session (dirs_.configured): its config came from the
    // host's code, so there is no file of ours to write and the user's own
    // config.toml must not learn about a library's approval grants.
    agent_->onGrantPersist = [this](const std::string& cmd) {
        if (std::find(config_.approvalGrants.begin(), config_.approvalGrants.end(), cmd) ==
            config_.approvalGrants.end())
            config_.approvalGrants.push_back(cmd);
        if (configWrites_ && !dirs_.configured) saveConfig(config_);
        debugLogf("[Runtime] approval grant persisted: %s", cmd.c_str());
    };
    agent_->setWorkspacePath(paths_.describe());
    agent_->setModel(config_.model);
    agent_->setContextWindow(config_.contextWindow);
    // The host's write veto travels with the agent; runTurnLoop installs it on
    // the turn thread for each turn (empty = the desktop, nothing installed).
    agent_->setHostCanWrite(hostCanWrite_);
    agent_->setMaxToolIters(maxToolIters_);
    agent_->setContextNotices(contextNotices_);

    // Prompt files from projv_files/prompts/.
    // ensureDefaultPrompts() is the ONLY thing that creates that directory and
    // seeds the default role, so it must run before anything reads the list.
    // No prompts directory (an SDK session with an empty `prompts` field) is not an
    // error: promptFiles_ stays empty, activePromptContent() returns an empty system
    // prompt, and the turn runs with every tool allowed -- the documented fallback.
    // A host that supplied the role as TEXT skips the scan entirely: its text wins and
    // nothing is seeded on disk (design 02, 3.8).
    if (roleText_.empty()) {
        if (const std::string pdir = promptsDir(); !pdir.empty())
            promptFiles_ = ensureDefaultPrompts(pdir);
        // compactor.md is the /compress prompt, not a role. Every other file here is
        // a role, whatever it is called -- no name is reserved.
        promptFiles_.erase(std::remove(promptFiles_.begin(), promptFiles_.end(), "compactor.md"),
                           promptFiles_.end());
        activePromptIndex_ = defaultPromptIndex(promptFiles_);
    }
    agent_->setSystemPrompt(activePromptContent());

    // Sessions dir (lazy-create DB on first message). Without this assignment the
    // directory name is empty: the DB path collapses to "/session_<ts>.db" (the
    // root of the current drive on Windows) and listSessions() iterates "" -- so
    // F4/Open came up blank and a new conversation was never persisted.
    sessionsDir_ = sessionsDirOverride_.empty()
                       ? (dirs_.configured ? dirs_.sessions : getSessionsDir())
                       : sessionsDirOverride_;
    std::error_code ec;
    if (persistToDisk_ && !sessionsDir_.empty()) {
        fs::create_directories(sessionsDir_, ec);
        if (ec) {
            debugLogWarnf("[Runtime] Failed to create sessions dir '%s': %s", sessionsDir_.c_str(),
                          ec.message().c_str());
        }
    }

    // A session that does not persist hands its agent the no-op sink and never
    // installs the lazy-create below: "no database" is the sink and the missing
    // hook together, not a flag every consumer has to remember (W4).
    if (!persistToDisk_) agent_->setSink(&nullSink_);
    agent_->ensureStorage = [this]() {
        if (!persistToDisk_ || sessionsDir_.empty()) return;
        if (storage_.isOpen()) return;
        auto now = std::time(nullptr);
        char tsBuf[64];
        tm local;
#ifdef _MSC_VER
        localtime_s(&local, &now);
#else
        localtime_r(&now, &local);
#endif
        strftime(tsBuf, sizeof(tsBuf), "%Y%m%d_%H%M%S", &local);
        // The timestamp is a starting name, not a key: a "new chat" that starts
        // its first turn inside the same second as the previous one must not land
        // in the previous conversation's file (newChat followed at once by a send
        // did exactly that -- one database for two conversations).
        std::string dbPath = sessionsDir_ + "/session_" + tsBuf + ".db";
        for (int n = 2; fs::exists(dbPath); ++n)
            dbPath = sessionsDir_ + "/session_" + tsBuf + "_" + std::to_string(n) + ".db";
        if (storage_.createDatabase(dbPath)) {
            agent_->setSink(&sink_);
            debugLogf("[Runtime] Lazy-created database: %s", dbPath.c_str());
            for (const auto& msg : agent_->getSession().getContextMessages()) {
                if (msg.role == "system") storage_.insertMessage(msg);
            }
        } else {
            debugLogErrf("[Runtime] Failed to lazy-create database: %s", dbPath.c_str());
        }
    };

    // Inject system prompt as first session message: P0 (role), so the fixed
    // prefix is exactly three system messages. The index is what buildChatRequest
    // and applyCompaction rely on to keep P0/P1/P2 at [0, 3) -- with this line
    // missing the prefix shrank to two, and the capability map plus the compaction
    // summary were inserted one slot early.
    agent_->addPersistedMessage(Message::System(activePromptContent()));

    // Fixed prefix: P1 [ENVIRONMENT] + P2 [PROJECT] right after the role prompt.
    // The same call the F3 path uses, so a conversation always starts
    // with the same three system messages.
    injectFixedBlocks();

    // MCP: read projv_files/mcp.json and spawn every enabled + trusted server.
    // Spawning happens on per-server worker threads, so nothing here blocks; tools
    // are registered at the first turn boundary (see runTurnLoop), which is also
    // where the capability map that names them is built.
    // No mcp.json path (an SDK session with an empty `mcp_file`) means no manager at
    // all: every use of mcpManager_ is null-guarded, so the feature is off rather
    // than pointed at somebody else's file.
    if (const std::string mcpFile = mcpFilePath(); !mcpFile.empty()) {
        mcpManager_ = std::make_unique<mcp::Manager>();
        mcpManager_->setWorkDir(workspace_);
        mcp::ensureConfigFile(mcpFile);
        if (!mcpManager_->loadFromJson(mcpFile))
            debugLogWarnf("[Runtime] mcp.json: %s", mcpManager_->configError().c_str());
        mcpManager_->startEnabled();
    }

    return true;
}

// ---- submit: every user line enters here --------------------------------

// ---- run: the blocking body --------------------------------------------

void Engine::run() {
    if (busy_.exchange(true)) return; // one runner at a time
    doWork();
    busy_.store(false);
}

void Engine::startAsync() {
    if (busy_.exchange(true)) return;
    joinAgentThread();
    agentLatch_.reset();
    agentThread_ = std::thread([this] {
        doWork();
        busy_.store(false);
        if (onTurnComplete) onTurnComplete();
        // Last statement of the worker: an exit waiting on this latch now knows the
        // turn really finished instead of guessing with a timeout.
        agentLatch_.signal();
    });
}

// ---- squad phase --------------------------------------------------------

// ---- front-end actions --------------------------------------------------

void Engine::cancel() {
    std::shared_ptr<SquadRunner> runner;
    {
        std::lock_guard<std::mutex> lk(squadMutex_);
        pendingQueue_.clear();
        pendingSquad_.reset(); // drop a queued-but-not-started squad
        pendingImages_.reset();
        pendingSquadRun_.reset();
        turnRequest_.release();
        // Take a reference, cancel OUTSIDE the lock: cancel() reaches into every
        // sub-agent's HTTP call, and holding squadMutex_ while doing that is how an
        // ESC on the UI thread ended up waiting behind a status publish.
        runner = squadRunner_;
    }
    if (runner) runner->cancel();
    pendingTurn_.reset();
    if (agent_) agent_->cancel();
}

size_t Engine::pendingCount() const {
    std::lock_guard<std::mutex> lk(squadMutex_);
    return pendingQueue_.size();
}

void Engine::drainPendingQueue() {
    if (busy_.load()) return;
    std::string next;
    {
        std::lock_guard<std::mutex> lk(squadMutex_);
        if (pendingQueue_.empty()) return;
        next = pendingQueue_.front();
        pendingQueue_.erase(pendingQueue_.begin());
    }
    if (submit(next)) startAsync();
}

// ---- finished background tasks -----------------------------------------
//
// One slot, two consumers, and only ever one of them awake: a running turn takes
// the whole batch at its round boundary, an idle session starts a turn for it. The
// two never race because the idle path refuses to run while busy_.

std::vector<int> Engine::takeTaskReport() {
    std::vector<int> out;
    std::lock_guard<std::mutex> lk(taskReportMutex_);
    out.swap(taskReport_);
    return out;
}

void Engine::reportFinishedTasks(const std::vector<int>& ids) {
    if (ids.empty()) return;
    const auto snaps = taskRegistry_.snapshots();
    for (int id : ids) {
        events::Event e(events::Kind::Task, nextSeq());
        e.id = "bg#" + std::to_string(id);
        for (const auto& s : snaps) {
            if (s.id != id) continue;
            e.activity = bg_task::stateLabel(s.state);
            e.exitCode = s.exitCode;
            e.hasExit = true; // exit 0 is meaningful for a process
            e.bytes = static_cast<int>(s.outputBytes);
            e.cmd = s.command;
        }
        emit(e);
    }
    const std::string msg = bg_task::finishedReportText(ids, snaps);
    notice(msg);
    if (agent_) agent_->addPersistedMessage(Message::System(msg));
}

void Engine::wakeForFinishedTasks() {
    if (!agent_ || busy_.load()) return; // a running turn reports at its boundary
    if (pendingCount() > 0) return;      // the user's line goes first -- and carries this
    {
        std::lock_guard<std::mutex> lk(taskReportMutex_);
        if (taskReport_.empty()) return;
    }
    // doWork() takes the slot before the first round, so the batch is never lost if
    // startAsync refuses (busy_ became true in between): it stays for the next turn.
    startAsync();
}

void Engine::approveTool(int action) {
    if (agent_) agent_->approveTool(action);
}

std::vector<bg_task::Snapshot> Engine::taskSnapshots() const {
    return taskRegistry_.snapshots();
}

std::vector<std::string> Engine::installedSquads() const {
    return SquadRunner::listSquads(squadsDir_);
}

std::string Engine::squadStatus() const {
    std::lock_guard<std::mutex> lk(squadMutex_);
    return squadStatus_;
}

Engine::SquadRunSnapshot Engine::squadRun() const {
    std::lock_guard<std::mutex> lk(squadMutex_);
    SquadRunSnapshot out;
    out.running = squadRunning_;
    out.name = squadName_;
    out.topic = squadTopic_;
    out.runId = squadRunId_;
    return out;
}

void Engine::clearSquadRun() {
    std::lock_guard<std::mutex> lk(squadMutex_);
    squadRunning_ = false;
    squadName_.clear();
    squadTopic_.clear();
    squadRunId_.clear();
}

std::vector<AgentStatus> Engine::squadAgentStatuses() const {
    std::lock_guard<std::mutex> lk(squadMutex_);
    if (!squadRunner_) return {};
    return squadRunner_->agentStatuses();
}

// The main session rendered as reference material for squad agents.
std::string Engine::buildSharedContext() {
    if (!agent_) return std::string();
    // A digest, not the transcript. The full conversation used to be pasted into
    // every sub-agent's prompt -- in a long session that is hundreds of thousands of
    // tokens per agent. The digest reuses the compactor (same prompt, same
    // overview + todo + slice input) and never touches the session.
    const std::string digest = agent_->summarizeConversationForSharing();
    if (digest.empty()) return std::string();
    return "[SHARED SESSION CONTEXT - a summary of the main agent's session so far, not the raw "
           "log. Reference material only; use it to resolve vague references.]\n\n" +
           digest;
}

// ---- fixed context blocks ----------------------------------------------

void Engine::injectFixedBlocks() {
    if (!agent_) return;
    const std::string ws = workspace_;
    const std::string projv = installRoot();
    // P1: fixed for the session. Written even when every field is empty (the
    // builder always emits every line), because the fixed prefix must keep a
    // constant message count -- a varying count moves the compaction summary and
    // the per-turn block, and breaks the request prefix cache.
    const std::string env = ctx::buildEnvironment(ws, projv, ws, config_.cppCompilerPath,
                                                  config_.pythonPath, config_.clangFormatPath);
    agent_->addPersistedMessage(Message::System(env));
    // P2: directory tree + AGENTS.md, one message, same reason.
    const std::string project = buildProjectBlock(ws);
    agent_->addPersistedMessage(Message::System(project));
    // The host's own blocks, in the order it gave them, right after the two the engine
    // owns. Positions belong to the engine (they are the cache-stable prefix); the text
    // belongs to the host (design 02, 3.8).
    for (const auto& [name, text] : contextBlocks_) {
        std::string block = text;
        if (!name.empty() && block.rfind(name, 0) != 0) block = name + " " + block;
        agent_->addPersistedMessage(Message::System(block));
    }
    debugLogf("[Runtime] fixed blocks: environment %s, project %s", ctx::describe(env).c_str(),
              ctx::describe(project).c_str());
}

void Engine::refreshEnvironmentBlock() {
    if (!agent_) return;
    const std::string ws = workspace_;
    const std::string env = ctx::buildEnvironment(ws, installRoot(), ws, config_.cppCompilerPath,
                                                  config_.pythonPath, config_.clangFormatPath);
    if (agent_->replaceEnvironmentBlock(env))
        debugLogf("[Runtime] environment block refreshed (%s)", ctx::describe(env).c_str());
}

void Engine::refreshCapabilitiesBlock() {
    if (!agent_) return;
    ctx::CapabilityInputs in;
    in.tools = tools_.getToolDefinitions();
    in.allowed = agent_->getAllowedTools();
    in.squads = SquadRunner::listSquads(squadsDir_);
    in.squadsDir = squadsDir_;
    if (mcpManager_) {
        for (const auto& purpose : mcpManager_->serverPurposes())
            in.mcp.push_back(ctx::McpServerInfo{purpose.name, purpose.description, purpose.tools});
    }
    std::string cap = ctx::buildCapabilities(in);
    // A host's per-request text goes first: the location of THIS turn outranks an old
    // [LOCATION] block a resumed session still carries in its stored prefix.
    std::string block = hostTurnBlock_;
    if (!block.empty() && !cap.empty()) block += "\n\n";
    block += cap;
    // P3 is never persisted, so this log line is its only observable output.
    debugLogf("[Runtime] capabilities block: %s", ctx::describe(block).c_str());
    agent_->setCapabilitiesBlock(std::move(block));
}

void Engine::setAssetReader(std::function<std::string(const std::string&)> reader) {
    // Process-wide by design (asset_reader.h): reading a packaged resource is a
    // pure lookup, and one host process ships one package.
    asset_reader::set(std::move(reader));
}

void Engine::refreshMemoryBlock() {
    if (!agent_) return;
    // Read once per turn, straight from projv_files/memory.md: the model may have
    // rewritten it during the previous turn, and a cached copy would then describe
    // a user that no longer exists. buildMemoryBlock() trims to the size caps and
    // is byte-stable for an unchanged file, which is what keeps the prefix cache
    // hitting on a turn that did not touch it.
    // No memory file (an SDK session with an empty `memory_file`) means no block at
    // all -- an empty string inserts nothing, so the request is the one it always was.
    const std::string memoryFile = memoryFilePath();
    std::string block =
        memoryFile.empty() ? std::string()
                           : memory::buildMemoryBlock(memoryFile, memoryPrompt_);
    if (block.empty()) {
        agent_->setMemoryBlock(std::string());
        return;
    }
    debugLogf("[Runtime] memory block: %s", ctx::describe(block).c_str());
    agent_->setMemoryBlock(std::move(block));
}

void Engine::applyConfigToAgent() {
    if (!agent_) return;
    // The toolchain paths are part of P1 now, so refresh that message: it is
    // persisted, and a saved config must not leave a stale path until the next F3.
    refreshEnvironmentBlock();
    agent_->setRequestParams(config_.maxTokens, config_.temperature);
    agent_->setReasoningEffort(config_.reasoningEffort);
    agent_->setApprovalMode(config_.approvalMode);
    agent_->setPersistentGrants(config_.approvalGrants);
    agent_->setModel(config_.model);
    // 0 already means "auto-detect"; passing a literal 0 here reset an explicit
    // context_window on every save, so the F2 field never survived a save.
    agent_->setContextWindow(config_.contextWindow);
}

// ---- session lifecycle --------------------------------------------------

void Engine::joinModelsThread() {
    if (modelsThread_.joinable()) {
        try {
            modelsThread_.join();
        } catch (...) {
        }
    }
}

void Engine::joinAgentThread() {
    if (agentThread_.joinable()) {
        try {
            agentThread_.join();
        } catch (...) {
        }
    }
}

bool Engine::stopAgentThread() {
    // No deadline. Either the worker has finished (then it is joined and the caller
    // may clean up), or it has not -- and then the caller must skip every cleanup
    // step, because the thread may still be writing the session database. Walking
    // away is safe; closing the database under a live writer is not.
    const bool finished = worker_wait::tryJoin(agentThread_, agentLatch_);
    if (!finished) debugLogWarn("[runtime] worker still running at exit; leaving without cleanup");
    return finished;
}

void Engine::shutdown() {
    std::shared_ptr<SquadRunner> runner;
    {
        std::lock_guard<std::mutex> lk(squadMutex_);
        runner = squadRunner_;
    }
    if (runner) runner->cancel();
    if (agent_) agent_->cancel();
    // ONE question, no deadline: has the worker finished? If it has, everything
    // below is safe. If it has not, NONE of it is safe -- the thread may be writing
    // the session database, and deleting the agent or closing the DB under it is a
    // use-after-free. So: leave the process to the OS, which reclaims the address
    // space atomically, and let SQLite replay its write-ahead log next start.
    if (!stopAgentThread()) return;
    // Detached children: kill them and join their monitor thread. A background build
    // that outlives the process would keep writing to a file nobody reads. The Job
    // Object (KILL_ON_JOB_CLOSE) is the second line of defence for a hard crash.
    joinModelsThread();
    taskRegistry_.shutdown();
    // MCP last: killing servers is only safe once no callTool can be in flight,
    // and every server's worker thread is joined here (never detached).
    if (mcpManager_) mcpManager_->shutdownAll();
    tools_.setProcessRunner(nullptr); // detach before main deletes the runner
    // The handle owns the agent now; dropping it is the delete. The table itself is
    // the session's (`tools_`), so it stays.
    mainHandle_ = agent_archetype::AgentHandle{};
    agent_ = nullptr;
    // Explicitly close the DB and checkpoint the WAL on exit.
    storage_.closeDatabase();
    if (terminalStatusEnabled_) terminal_status::shutdown();
}

void Engine::emergencyShutdown() {
    std::shared_ptr<SquadRunner> runner;
    {
        std::lock_guard<std::mutex> lk(squadMutex_);
        runner = squadRunner_;
    }
    if (runner) runner->cancel();
    if (agent_) agent_->cancel();
    // Closing the window is a request to leave, not to wait. If the worker is still
    // unwinding there is nothing safe to do except go: no DB close, no agent delete.
    if (!stopAgentThread()) return;
    // It DID finish, so the clean path is available (and free): checkpoint the WAL
    // and leave `error` as the last record instead of a silent clear, so an
    // interrupted run stays visible in the host's list.
    storage_.closeDatabase();
    if (terminalStatusEnabled_) terminal_status::abandon("interrupted");
}
