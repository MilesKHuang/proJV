// proJV -- Engine: the whole orchestration, with no view attached (08).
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
#include "core/runtime/turn_driver.h"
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

class Engine {
  public:
    Engine();
    ~Engine();

    // --- the SDK assembly surface (design "SDK / HarnessCore") -------------
    //
    // Everything in this block must be set BEFORE initialize(): initialize() reads
    // it once and builds paths_, the tool table and the agent from it (W3). None of
    // it changes what a front-end does -- a front-end sets nothing here, and then
    // every value below falls back to exactly the path or policy it had.

    // Where the parts of the install live. `configured == false` (the default, and
    // what the TUI and the studio leave it at) derives every path from the exe, as
    // it always did. `configured == true` means "use exactly these, and an empty
    // field is a subsystem that is OFF" -- which is what makes an embedded session
    // independent of the directory the host binary happens to sit in (W5).
    struct Directories {
        bool configured = false;
        std::string root;       // the projv_files folder itself: the writable install
                                // root, and the path named in [ENVIRONMENT]
        std::string prompts;    // role prompt files; "" = no prompts, empty system prompt
        std::string squads;     // squad folders; "" = no squads
        std::string skills;     // skill folders; "" = none indexed
        std::string pytool;     // python tool folders; "" = none registered
        std::string sessions;   // session databases; "" = none created
        std::string mcpFile;    // mcp.json; "" = no MCP manager at all
        std::string memoryFile; // memory.md; "" = no memory block, no update_memory
    };
    void setDirectories(Directories d) { dirs_ = std::move(d); }
    const Directories& directories() const { return dirs_; }
    // false = nothing is written to a session database: the agent is handed
    // persist::NullSink, no database is lazily created and no sessions directory is
    // made (W4). A turn still runs and still emits its events -- the conversation
    // just lives in memory.
    void setPersistToDisk(bool on) { persistToDisk_ = on; }

    // /undo for this session. False leaves snapshotStore_ = kNoStore: no baseline
    // scan, no per-turn copy. The SDK's default.
    void setSnapshotsEnabled(bool on) { snapshotsEnabled_ = on; }

    // Which built-in tools the table carries. Off/partial is applied while the table
    // is built, so the capability map and the request prefix really lose them.
    // NoShell = everything that works in-process; no exec_shell, task_output,
    // format_file or pytool (each of those needs a child process).
    enum class BuiltinTools { All, NoShell, ReadOnly, None };
    void setBuiltinTools(BuiltinTools k) { builtin_ = k; }
    // The host's write veto (PlatformHooks::canWrite). Empty = the roots decide
    // alone. Handed to the agent, which installs it on the turn thread for the
    // length of a turn.
    using HostWriteHook = std::function<bool(const std::string&)>;
    void setHostCanWrite(HostWriteHook hook) { hostCanWrite_ = std::move(hook); }
    // The host's reader for read-only resources inside its own package
    // (PlatformHooks::readAsset). Empty = none.
    void setAssetReader(std::function<std::string(const std::string&)> reader);
    // The [MEMORY] block's prompt text; empty = the built-in header.
    void setMemoryPrompt(const std::string& prompt) { memoryPrompt_ = prompt; }
    // A host capability: a plain function the model can call. Not a plugin -- it is
    // registered into THIS session's table by the host that owns the process (section 6.3).
    struct CustomTool {
        ToolDefinition def;
        ToolExecutor run;
    };
    void setCustomTools(std::vector<CustomTool> tools) { customTools_ = std::move(tools); }
    // Add ONE host tool to the live table. Idle only: ToolRegistry's maps are read by
    // the turn thread without a lock, so the caller must be between turns (the SDK's
    // Harness::use() checks that and says so).
    void addCustomTool(const CustomTool& tool);
    // Scripted replies for a squad's workers, by agent id (design "SDK", 2.1 "no key"
    // strategy). The engine's own tests drive a squad this way; here it is reachable
    // from an embedding host, so "the whole chain runs without an API key" covers the
    // squad phase too and not just the main turn. Empty (the app) changes nothing.
    using SquadResponder =
        std::function<ToolCall(const std::string& verb, const std::vector<Message>& session)>;
    using SquadTextResponder =
        std::function<std::string(const std::string& verb, const std::vector<Message>& session)>;
    void setSquadResponders(std::vector<std::pair<std::string, SquadResponder>> responders,
                            std::vector<std::pair<std::string, SquadTextResponder>> text = {});
    // Where a squad worker's tools come from (design "SDK", 6.3):
    //   false (default) -- path A: each worker's table is rebuilt at its own boundary,
    //                      so it does NOT inherit this session's customTools;
    //   true            -- path B: the workers forward this session's table, so they do.
    // A product choice, not a hidden switch: a host that supplies one tool table wants
    // B, and the app wants A.
    void setShareToolsWithChildren(bool on) { shareToolsWithChildren_ = on; }

    // The SDK's way in: take the AppConfig that was handed over and do NOT read
    // config.toml (W5/E1). initialize() is the app's way in and still reads it.
    bool initializeWithConfig(const AppConfig& cfg);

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
    // process runner (design "Agent factory", section 5.2.2). Public because the squad runner
    // is handed this as a callback; only this translation unit may name tools/.
    void registerCapabilityTools(ToolRegistry& reg, const ToolPaths& paths, IProcessRunner* runner);
    // Everything TuiApp::initialize() used to do, minus the theme, the terminal
    // status channel and the model list refresh trigger.
    bool initialize();

    // --- the SDK's assembly surface (design 02) ---------------------------
    // A host supplies text, not files: the role prompt, the fixed blocks after it, and
    // whether the per-turn derived blocks are built at all. The engine keeps the ORDER
    // (that is the cache-stable prefix); the host owns the words.
    void setRoleText(const std::string& text) { roleText_ = text; }
    void addContextBlock(std::string name, std::string text) {
        contextBlocks_.push_back({std::move(name), std::move(text)});
    }
    void setDynamicBlocks(bool on) { dynamicBlocks_ = on; }
    // Per-turn tool-call budget (0 = none) and the context-pressure notices:
    // both default to the desktop behaviour, so an SDK host opts in by setting them.
    void setMaxToolIters(int n) { maxToolIters_ = n < 0 ? 0 : n; }
    void setContextNotices(bool on) { contextNotices_ = on; }
    // A host's per-request text (the SDK's HarnessConfig::turnBlock): injected with the
    // capability block every turn, request-only, so a resumed session still sees it.
    void setHostTurnBlock(std::string t) { hostTurnBlock_ = std::move(t); }
    // A host that owns its configuration does not want the engine writing config.toml
    // for it (an "always allow" grant is the one place the engine used to do that).
    void setConfigWrites(bool on) { configWrites_ = on; }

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

    // One conversation turn, blocking, WITHOUT the slash-command layer (W1): the
    // text goes into the turn as a user message, so a question that starts with '/'
    // is a question. Returns the assistant prose of the whole turn, concatenated
    // across its rounds (a turn that called tools has text before and after them).
    // Empty when the turn failed, produced no text, or was refused -- `askError()`
    // says which.
    std::string ask(const std::string& text, std::vector<ImageAttachment> images = {});
    const std::string& askError() const { return askError_; }

    // Start an installed squad as its own phase ("/<squad> <topic>").
    void startSquad(const std::string& name, const std::string& topic,
                    const std::string& rawInput = std::string());

    void cancel();
    bool isBusy() const { return busy_.load(); }
    size_t pendingCount() const;
    // A host that keeps its OWN input queue (the SDK harness) tells the engine when a
    // line was queued while a turn chain is running: the wish loop leaves at the next
    // pass boundary instead of holding the queue until it ends. Thread-safe; the flag
    // is consumed by the next driveQueue() and cleared when a line is submitted.
    void noteHostPendingInput() { pendingInput_.store(true, std::memory_order_release); }
    // Pop one queued user line and start it. A front-end calls this once the
    // previous turn is over (TuiApp does it from its per-frame sync).
    void drainPendingQueue();

    // Idle housekeeping, called from the same per-frame place as drainPendingQueue:
    // a background task finished and nothing else is going on, so start a turn for
    // it -- the model reads the output and carries the work on. Silent while a turn
    // runs (that turn reports at its own round boundary) and while a user line is
    // queued (the user's turn carries the report).
    void wakeForFinishedTasks();
    // Whether a finished background task is waiting to be reported. A host that owns the
    // turn pump (the SDK) asks this instead of calling wakeForFinishedTasks(), because
    // it runs the report turn itself on its own thread (design 02, 3.7).
    bool hasTaskReport() const {
        std::lock_guard<std::mutex> lk(taskReportMutex_);
        return !taskReport_.empty();
    }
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
    // Test seam: each read-only helper a dispatch_agents batch builds, handed over
    // before its turn starts. A helper is a private Agent -- its own client, its own
    // table -- so the main turn's turnResponder and a squad's responders never reach
    // it; a test that scripts the helper's replies installs them here
    // (Agent::setRoleResponder / setRoleResponderText). Empty (the app): no change.
    std::function<void(Agent&)> onSubagent;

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
    // The squad run this session is executing right now (read-only snapshot): the
    // identity runSquadBlocking stamps on every message of the run. `running` is true
    // from the moment the run starts until the same locked block that resets the
    // runner; name / topic / runId are what the run was started with and are empty
    // while nothing runs. One struct so the four fields are read at one instant.
    struct SquadRunSnapshot {
        bool running = false;
        std::string name;  // installed squad folder name ("bigbang")
        std::string topic; // the topic this run was started with
        std::string runId; // "squad-<epoch-ms>", the id stamped on the run's messages
    };
    SquadRunSnapshot squadRun() const;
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
    bool initializeCore();
    // The path of one install part: what the caller configured, else the classic
    // derivation from the exe. One function per part, so "configured" is decided in
    // one place and a new consumer cannot invent a third rule.
    std::string promptsDir() const;
    std::string squadsDirPath() const;
    std::string skillsDirPath() const;
    std::string pytoolDirPath() const;
    std::string mcpFilePath() const;
    std::string memoryFilePath() const;
    std::string installRoot() const;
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
    // --- the turn chain (design "SDK", 7.0; turn_driver.h) -----------------
    //
    // One driver per reason a turn continues, walked in Order order by runTurnLoop.
    // Each is a straight move of one `if` block that used to sit inline, so the
    // behaviour is identical by construction and the four baselines are the proof.
    // Adding a sixth reason = one more method + one more row in driverChain().
    using DriverDecision = turn_driver::Decision;
    struct DriverStep {
        turn_driver::Order order;
        DriverDecision (Engine::*drive)();
    };
    static const std::vector<DriverStep>& driverChain();
    DriverDecision driveImage();
    DriverDecision driveSquad();
    DriverDecision driveTask();
    DriverDecision driveQueue();
    DriverDecision driveWish();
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
    // "Agent factory", section 5.3). Rebound, not rebuilt, when the session file
    // changes: an agent is reused across panes.
    persist::StorageSink sink_;
    Agent* agent_ = nullptr;
    // The main agent's handle (design "Agent factory", Phase 1): the agent is built by
    // the factory, and this is what owns it. The table it borrows is `tools_`, below.
    agent_archetype::AgentHandle mainHandle_;
    IProcessRunner* procRunner_ = nullptr;
    // Declared BEFORE taskRegistry_ on purpose: the registry's monitor thread
    // calls the finish hook, so the slot it writes into must outlive that thread.
    mutable std::mutex taskReportMutex_;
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
    // --- the SDK assembly surface (see the public block above) ---------------
    Directories dirs_;
    bool persistToDisk_ = true;
    bool snapshotsEnabled_ = true;
    BuiltinTools builtin_ = BuiltinTools::All;
    std::vector<CustomTool> customTools_;
    std::vector<std::pair<std::string, SquadResponder>> squadResponders_;
    std::vector<std::pair<std::string, SquadTextResponder>> squadTextResponders_;
    bool shareToolsWithChildren_ = false;
    // Host-supplied context: text, not files, and whether the derived per-turn blocks
    // are built at all (design 02, 3.8).
    std::string roleText_;
    std::vector<std::pair<std::string, std::string>> contextBlocks_;
    bool dynamicBlocks_ = true;
    int maxToolIters_ = 0;
    bool contextNotices_ = true;
    std::string hostTurnBlock_;
    // A host's per-turn write veto and the [MEMORY] prompt text (design 07 / 08).
    HostWriteHook hostCanWrite_;
    std::string memoryPrompt_;
    // False = this session never writes config.toml (an SDK host owns its config).
    bool configWrites_ = true;
    // The sink a non-persisting session hands its agent: every write is dropped and
    // every read says "nothing there", so the agent's own logic runs unchanged.
    persist::NullSink nullSink_;
    // ask(): the turn thread appends the assistant prose here, the caller reads it
    // after run(). Only while a capture is armed, so a normal turn pays one bool.
    bool captureAnswer_ = false;
    std::string answer_;
    std::string askError_;
    std::vector<std::string> promptFiles_;
    int activePromptIndex_ = 0;

    std::vector<std::string> pendingQueue_;
    // Set by a host that queues its own input (see noteHostPendingInput): a line is
    // waiting, so the wish loop must leave at the next pass boundary.
    std::atomic<bool> pendingInput_{false};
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
    // What runSquadBlocking is executing right now (design 05, P1). Set under
    // squadMutex_ right before the runner is published, cleared in the same locked
    // block that resets the runner -- and by the scope guard for any exit that skips
    // that block. Identity only: no events, no state stream.
    bool squadRunning_ = false;
    std::string squadName_;
    std::string squadTopic_;
    std::string squadRunId_;
    // Clears the four fields above under squadMutex_ (idempotent).
    void clearSquadRun();

    std::vector<ModelInfo> availableModels_;
    mutable std::mutex modelsMutex_;
    std::atomic<bool> modelsLoading_{false};
    std::thread modelsThread_;

    std::atomic<int> totalPromptTokens_{0};
    std::atomic<int> totalCompletionTokens_{0};
    int seq_ = 0;
    int turnSeq_ = 0;
};
