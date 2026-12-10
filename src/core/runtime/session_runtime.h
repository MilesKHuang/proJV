// proJV -- SessionRuntime: the whole orchestration, with no view attached (08).
//
// Before this class, the turn loop, the slash-command dispatch, the squad phase,
// the MCP tool-table sync and the session bookkeeping all lived in TuiApp, so
// "run one turn" was only reachable through a terminal. Everything that is not
// drawing now lives here:
//
//     submit(text)  -> dispatch one user line (commands, @images, squad trigger)
//     run()         -> do the work, blocking, on the calling thread
//     cancel()      -> Esc / Ctrl+C / shutdown
//     onEvent       -> the only way out (events.h)
//
// A front-end (TuiApp, the `run` subcommand, a future GUI) owns no logic: it
// submits lines, calls run() or startAsync(), and renders the events.
//
// Threading: run() and startAsync() never overlap (one `busy_` latch). Callbacks
// fire on the thread that runs the turn -- a front-end must not touch its widget
// tree from inside them, only queue a redraw.
#pragma once

#include "client/models.h"
#include "core/store/config.h"
#include "core/context/skill_index.h"
#include "core/agent/storage_sink.h"
#include "core/store/storage.h"
#include "core/agent/agent.h"
#include "core/runtime/events.h"
#include "core/mcp/mcp_manager.h"
#include "core/agent/squad_runner.h"
#include "core/runtime/task_registry.h"
#include "core/agent/turn_requests.h"
#include "core/runtime/worker_wait.h"
#include "core/tool/registry.h"
#include "core/tool/tool_paths.h"
#include "core/store/session_info.h"

#include <atomic>
#include <chrono>
#include <functional>
#include <memory>

// Owned as a shared_ptr so this header never needs the definition:
// a shared_ptr captures its deleter, so an incomplete type is enough
// (design 11, P3: a header must not drag tools/ into core).
class PythonToolManager;
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

class IProcessRunner;

class SessionRuntime {
  public:
    SessionRuntime();
    ~SessionRuntime();

    // Platform layer: one process runner for the whole process (see
    // iprocess_runner.h). Must be set before initialize().
    void setProcessRunner(IProcessRunner* r) { procRunner_ = r; }

    // The workspace this session's tools resolve against. Must be called before
    // initialize(); the default is the launch directory (getWorkspaceDir), so the
    // TUI and `projv run` keep exactly the behaviour they had.
    //
    // One window can host several sessions rooted in different directories, which
    // is why this is a member and not a process-wide read: `chdir` would move every
    // other session's tools (and its snapshot store) with it.
    void setWorkspace(const std::string& dir);
    const std::string& workspace() const { return workspace_; }

    // Where this session writes its databases (default: projv_files/sessions).
    // Must be called before initialize(), like setWorkspace(): the lazy-create in
    // ensureStorage() builds the path once. The studio's daily pane points it at
    // projv_files/daily/db, so even a stray lazy-create lands there instead of in
    // the user's session list.
    void setSessionsDir(const std::string& dir) { sessionsDirOverride_ = dir; }

    // The resident daily pane: owns projv_files/daily (writable root), keeps no
    // /undo snapshot store, and is the only session that may see that directory.
    // Must be called before initialize().
    //
    // The three effects are named here rather than left as three bare
    // `if (resident_)` in different places (design 12, stage 2a): "what does
    // resident change?" used to be a grep question, and a fourth effect would have
    // been invisible.
    struct Capabilities {
        bool dailyRoot = false;    // projv_files/daily is a writable root
        bool snapshots = true;     // /undo on
        bool absorbReport = false; // the report-removing tool exists
    };
    void setResident(bool on) {
        capabilities_ = on ? Capabilities{true, false, true} : Capabilities{};
    }
    bool resident() const { return capabilities_.dailyRoot; }
    const Capabilities& capabilities() const { return capabilities_; }

    // The roots this session may touch. The studio's file tree marks rows outside
    // them, so a refusal is visible before the click instead of after.
    const ToolPaths& toolPaths() const { return paths_; }

    // Register the capability tools (files, shell, web, memory) into `reg`, against
    // `paths` and `runner`. One implementation, two callers: the session's own table,
    // and each squad worker's private table -- which is where that worker gets its own
    // process runner (design "Agent 工厂化", §5.2.2). Public because the squad runner
    // is handed this as a callback; only this translation unit may name tools/.
    void registerCapabilityTools(ToolRegistry& reg, const ToolPaths& paths, IProcessRunner* runner);
    // Everything TuiApp::initialize() used to do, minus the theme, the terminal
    // status channel and the model list refresh trigger.
    bool initialize();

    // --- the three entry points (design 08) -------------------------------
    // Dispatch one user line. Returns true when a turn is now pending, i.e. the
    // caller should follow with run() (headless) or startAsync() (a UI).
    // Every slash command and the @image markers are handled HERE: a front-end
    // that re-implements them would be the second source of truth.
    bool submit(const std::string& text);

    // Run the pending turn to completion on the calling thread. No-op when
    // nothing is pending or another runner is active.
    void run();

    // Same as run(), on a worker thread; onTurnComplete fires when it returns.
    void startAsync();

    // Start an installed squad as its own phase ("/<squad> <topic>").
    void startSquad(const std::string& name, const std::string& topic,
                    const std::string& rawInput = std::string());

    void cancel();
    bool isBusy() const { return busy_.load(); }
    size_t pendingCount() const;
    // Pop one queued user line and start it. A front-end calls this once the
    // previous turn is over (TuiApp does it from its per-frame sync).
    void drainPendingQueue();

    // Idle housekeeping, called from the same per-frame place as
    // drainPendingQueue: a background task finished and nothing else is going on,
    // so start a turn for it -- the model reads the output and carries the work
    // on. Silent while a turn runs (that turn reports at its own round boundary)
    // and while a user line is queued (the user's turn carries the report).
    void wakeForFinishedTasks();

    // --- events out -------------------------------------------------------
    std::function<void(const events::Event&)> onEvent;
    // A one-line system message for the chat (a slash-command reply, an error
    // summary). Fires on the turn thread; the TUI appends it to its bubbles.
    std::function<void(const std::string&)> onNotice;
    std::function<void()> onTurnComplete;
    std::function<void()> onStreamingTick;
    std::function<void()> onModelsUpdated;
    // The visible history must be rebuilt from scratch (new chat / switch).
    std::function<void()> onSessionReset;
    // Terminal phase changes, for a host that paints a status line (OSC 7501).
    // Headless leaves it unset.
    std::function<void(AgentPhase, const std::string&)> onPhase;

    // --- state, read-only or forwarded ------------------------------------
    Agent* agent() { return agent_; }
    const Agent* agent() const { return agent_; }
    AppConfig& config() { return config_; }
    const AppConfig& config() const { return config_; }
    mcp::Manager* mcpManager() { return mcpManager_.get(); }
    const std::vector<std::string>& promptFiles() const { return promptFiles_; }
    int activePromptIndex() const { return activePromptIndex_; }
    // Whether /undo can work in this session's workspace (see snapshot.h).
    bool snapshotsAvailable() const { return snapshot::isAvailable(snapshotStore_); }
    const std::string& squadsDir() const { return squadsDir_; }
    std::vector<bg_task::Snapshot> taskSnapshots() const;
    // Market skills, as scanned at start-up. The "/skill" menu and the composer's
    // insert selector both list these, so the list leaves by one door instead of two
    // scans that can disagree (a skill installed mid-run shows up in neither).
    const std::vector<skill_index::Doc>& skillDocs() const { return skillDocs_; }
    std::vector<std::string> installedSquads() const;
    std::string squadStatus() const;
    std::vector<AgentStatus> squadAgentStatuses() const;
    // Saved sessions, newest first. `title` is the database's (may be empty);
    // view_model::formatSessionRow decides what a picker shows, so the TUI and the
    // studio cannot drift on it.
    std::vector<SessionInfo> listSessions() const;

    TodoData copyTodoData() const { return agent_ ? agent_->copyTodoData() : TodoData{}; }
    AgentStatus status() const { return agent_ ? agent_->getStatus() : AgentStatus{}; }
    AgentPhase phase() const { return agent_ ? agent_->getPhase() : AgentPhase::Idle; }
    int promptTokens() const { return totalPromptTokens_.load(std::memory_order_relaxed); }
    int completionTokens() const { return totalCompletionTokens_.load(std::memory_order_relaxed); }

    // --- actions a front-end drives ---------------------------------------
    void approveTool(int action);
    void saveApiKeyAndConnect(const std::string& apiKey);
    void saveFullConfig(const AppConfig& next);
    void switchPrompt(int index);
    // newChat / switchToDialog / setModel change the live session or the model, so
    // they do nothing while a turn runs: they call cancel() or close the database,
    // and a third caller must not be able to race the worker. The front-end refuses
    // first (it has the sentence to show); the guard here is the backstop.
    void newChat();
    void switchToDialog(const std::string& dbPath);
    // Give the session a fixed database file, creating it when it is not there.
    // The headless `run --session` front-end needs one session across two
    // processes: the snapshot index and /undo are keyed on the database name, so
    // without this a second run cannot undo the first one's turn.
    bool useSessionFile(const std::string& dbPath);
    void setModel(const std::string& model);
    void setMcpEnabled(const std::string& name, bool enabled);
    void refreshModels();
    std::vector<ModelInfo> getAvailableModels() const;
    bool modelsLoading() const { return modelsLoading_.load(); }
    void refreshEnvironmentBlock();

    void shutdown();
    void emergencyShutdown();

    // Headless: `run` must never paint the host terminal (its OSC sequences would
    // land in the middle of the JSONL stream).
    void setTerminalStatusEnabled(bool on) { terminalStatusEnabled_ = on; }

  private:
    void setupTools();
    std::string activePromptContent() const;
    void injectFixedBlocks();
    // The three messages at the head of a session (role, [ENVIRONMENT], [PROJECT])
    // are configuration, not conversation history. Opening or creating a database
    // file clears the session, so useSessionFile() takes them first and puts them
    // back when the new session has none -- otherwise the turn runs with no role
    // prompt at all, which is what happened to the daily pane (whose role no prompt
    // file knows about, so it cannot be rebuilt from disk).
    std::vector<Message> takeFixedPrefix() const;
    void restoreFixedPrefix(const std::vector<Message>& prefix);
    void refreshCapabilitiesBlock();
    // [MEMORY]: read projv_files/memory.md, trim it, hand the block to the Agent.
    void refreshMemoryBlock();
    void applyConfigToAgent();
    void reinitConversation();
    void runTurnLoop();
    void doWork();
    bool runSquadBlocking(const std::string& name, const std::string& topic,
                          const std::string& rawInput);
    void joinAgentThread();
    void joinModelsThread();
    // Exit decision, not a deadline: join the worker when it has already finished,
    // otherwise detach it and return false -- the caller then cleans up NOTHING.
    bool stopAgentThread();
    std::string buildSharedContext();

    // Event + notice plumbing. notice() is what the old code did with a
    // bubble_model::Bubble push; the front-end turns it into a bubble.
    void emit(events::Event e);
    void notice(const std::string& text);
    int nextSeq() { return ++seq_; }

    // Turn finished ids into the one block the model reads: the events the stream
    // carries, the chat line, and the System message. Called from the turn thread
    // only -- either at a round boundary or at the start of a wake turn.
    void reportFinishedTasks(const std::vector<int>& ids);
    // The accumulated ids, taken out in one go (the slot maps 1:1 onto a batch).
    std::vector<int> takeTaskReport();

    struct PendingTurn {
        std::string text;
        std::vector<ImageAttachment> images;
    };
    std::optional<PendingTurn> pendingTurn_;
    // A user-triggered squad ("/<squad> <topic>"): submit() only records it and
    // doWork() runs it, so the headless path and the TUI share one code path.
    struct PendingSquadRun {
        std::string name;
        std::string topic;
        std::string rawInput;
    };
    std::optional<PendingSquadRun> pendingSquadRun_;
    AppConfig config_;
    DeepSeekClient client_;
    ToolRegistry tools_;
    ToolPaths paths_;
    std::string workspace_;                              // setWorkspace() or the launch directory
    snapshot::Store snapshotStore_ = snapshot::kNoStore; // this workspace's /undo store
    std::shared_ptr<PythonToolManager> pytoolMgr_;
    std::unique_ptr<mcp::Manager> mcpManager_;
    std::atomic<bool> toolsReloadRequested_{false};
    Storage storage_;
    // The one Sink every agent in this session writes through (design
    // "Agent 工厂化", §5.3). Rebound, not rebuilt, when the session file
    // changes: an agent is reused across panes.
    persist::StorageSink sink_;
    Agent* agent_ = nullptr;
    // The main agent's handle (design "Agent 工厂化", Phase 1): the agent is built by
    // the factory, and this is what owns it. The table it borrows is `tools_`, below.
    agent_archetype::AgentHandle mainHandle_;
    IProcessRunner* procRunner_ = nullptr;
    // Declared BEFORE taskRegistry_ on purpose: the registry's monitor thread
    // calls the finish hook, so the slot it writes into must outlive that thread.
    std::mutex taskReportMutex_;
    std::vector<int> taskReport_;
    TaskRegistry taskRegistry_;

    std::string squadsDir_;
    // Market-style skills: projv_files/skills/*/SKILL.md, scanned once at startup.
    // Empty on a fresh install, and then every turn costs exactly what it did before.
    std::vector<skill_index::Doc> skillDocs_;
    // Skills this session has already injected, as "name (path)". The body enters the
    // conversation once; this note is what survives compaction, because the [Skills]
    // line is rebuilt from it every turn and never stored as a message.
    std::vector<std::string> usedSkills_;
    std::string sessionsDir_;         // where the DBs go (override, else sessions/)
    std::string sessionsDirOverride_; // setSessionsDir(); "" = projv_files/sessions
    Capabilities capabilities_;       // setResident() sets all three at once
    std::vector<std::string> promptFiles_;
    int activePromptIndex_ = 0;

    std::vector<std::string> pendingQueue_;
    std::thread agentThread_;
    // Signalled by the worker as its last statement, so an exit can tell "finished"
    // from "stuck" instead of blocking in join() forever.
    worker_wait::Latch agentLatch_;
    std::atomic<bool> busy_{false};
    std::atomic<bool> terminalStatusEnabled_{true};

    // Squad requested by the run_squad tool during the current turn.
    struct PendingSquad {
        std::string name;
        std::string topic;
    };
    std::optional<PendingSquad> pendingSquad_;
    struct PendingImages {
        std::vector<ImageAttachment> images;
    };
    std::optional<PendingImages> pendingImages_;
    turn_requests::State turnRequest_;
    int squadCallsThisTurn_ = 0;
    std::string lastSquadThisTurn_;

    std::shared_ptr<SquadRunner> squadRunner_;
    std::string squadStatus_;
    mutable std::mutex squadMutex_;

    std::vector<ModelInfo> availableModels_;
    mutable std::mutex modelsMutex_;
    std::atomic<bool> modelsLoading_{false};
    std::thread modelsThread_;

    std::atomic<int> totalPromptTokens_{0};
    std::atomic<int> totalCompletionTokens_{0};
    int seq_ = 0;
    int turnSeq_ = 0;
};
