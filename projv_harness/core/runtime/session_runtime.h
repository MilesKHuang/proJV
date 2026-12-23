// proJV -- SessionRuntime: the SHELL of one pane (design 02, section 1.2).
//
// This class used to be the engine. It is now the application layer of one pane: it owns
// a Harness (the engine's only door), decides the things an app decides -- which role
// prompt, where config.toml lives, whether this pane is the resident assistant, what F3
// means -- and hands everything else straight through. The front-ends talk to THIS class
// and never to the engine, which is what makes "one engine, N shells" true rather than a
// diagram.
//
// The split, in one line each:
//   Harness (engine)  a turn loop, a tool table, a database, events, approval, tasks.
//   SessionRuntime    which pane this is, which prompt it carries, which config file it
//                     saves to, and how a key press becomes one of the engine's verbs.
//
// Threading is the engine's: turn callbacks fire on the harness's worker, so a front-end
// still only queues a redraw from inside them.
#pragma once

#include "client/models.h"
#include "core/agent/agent_types.h"
#include "core/context/skill_index.h"
#include "core/context/todo.h"
#include "core/runtime/task_registry.h"
#include "core/runtime/events.h"
#include "core/store/config.h"
#include "core/store/session_info.h"
#include "core/tool/tool_paths.h"

#include <projv/sdk.h>

#include <condition_variable>
#include <functional>
#include <mutex>
#include <optional>
#include <memory>
#include <string>
#include <vector>

// The engine's value types and its door, aliased: this header reads like a shell instead of
// a namespace exercise, and there is still exactly one definition of each.
using Harness = projv::Harness;
using HarnessState = projv::HarnessState;
using TaskState = projv::TaskState;
using ChatItem = projv::ChatItem;
using SquadAgentState = projv::SquadAgentState;
using PendingApproval = projv::PendingApproval;
using TodoView = projv::TodoView;
using McpServerState = projv::McpServerState;
using SquadRunView = projv::SquadRunView;
using WishView = projv::WishView;
class SessionRuntime {
  public:
    // What a pane is. The workspace is the instance identity (one pane = one workspace =
    // one engine); `resident` marks the daily assistant, which owns the daily root and
    // keeps no /undo store.
    struct Options {
        std::string workspace;   // "" = the launch directory
        std::string sessionsDir; // "" = <projv root>/sessions
        std::string projvRoot;   // "" = the root next to the exe
        bool resident = false;
        bool snapshots = true;
        // A borrowed process runner (main owns one per process, the studio one per pane).
        ::IProcessRunner* runner = nullptr;
        bool terminalStatus = true;
        // Tests only: a canned model instead of HTTP, so a shell test needs no key.
        std::function<projv::TestReply(const std::vector<projv::TestMessage>&)> testResponder;
    };

    explicit SessionRuntime(Options options);
    ~SessionRuntime();
    SessionRuntime(const SessionRuntime&) = delete;
    SessionRuntime& operator=(const SessionRuntime&) = delete;

    bool initialize();
    void shutdown();
    // Closing the window with a turn still running: the engine's destructor waits for its
    // worker, so this is the same path (see the deviation list in docs/archive/02).
    void emergencyShutdown();
    const std::string& workspace() const;
    bool resident() const { return options_.resident; }

    // The engine, for a host that wants its primitives directly. A front-end does not.
    Harness& harness();

    // --- one turn in (the engine's queue, not a second one) ------------------
    // True when a turn (or a queued line) was accepted. A quick command such as /help
    // also returns true: its answer is this turn's notice.
    bool submit(const std::string& text);
    // Kept for the frame loops that used to drive turns. Both are no-ops now -- the pump
    // inside Harness is the only thing that starts a turn.
    void startAsync();
    void drainPendingQueue();
    void wakeForFinishedTasks();
    size_t pendingCount() const;
    bool isBusy() const;
    // Wait until the engine's queue is empty and no turn is running. A blocking host
    // (the `run` subcommand) waits here instead of driving the pump itself.
    void waitIdle();
    void cancel();

    // --- state, as values ---------------------------------------------------
    HarnessState state() const;
    TodoView todo() const;
    std::vector<TaskState> tasks() const;
    std::vector<ChatItem> transcriptSince(long long afterId) const;
    // The same rows as the core message type, for the view model that already speaks it.
    // A front-end paints these; the shell is core, so it may name Message (a host may not).
    std::vector<Message> messagesSince(long long afterId) const;
    bool wishActive() const;
    WishView wish() const;
    // The role prompt as text (the daily pane reads its own prompt.md).
    void setRoleText(const std::string& text);
    // The old value shapes, built from the engine's snapshot. The view model and the status
    // line already speak these, and a shell is the right place to keep one adapter rather
    // than teach two front-ends a second vocabulary.
    AgentStatus status() const;
    TodoData copyTodoData() const;
    std::vector<bg_task::Snapshot> taskSnapshots() const;
    std::vector<AgentStatus> squadAgentStatuses() const;
    std::string squadsDir() const;
    std::vector<SquadAgentState> squadAgents() const;
    std::string squadStatus() const;
    // The squad run this session is executing right now (running / name / topic / runId).
    SquadRunView squadRun() const;
    std::vector<std::string> installedSquads() const;
    const std::vector<skill_index::Doc>& skillDocs() const { return skillDocs_; }
    const ToolPaths& toolPaths() const { return toolPaths_; }

    // --- approval -----------------------------------------------------------
    PendingApproval pendingApproval() const;
    bool canAlways() const;
    // 0 = deny, 1 = this once, 2 = always (remembered by the engine, persisted by us).
    void approveTool(int action);
    void clearGrants();
    std::vector<std::string> grants() const;

    // --- sessions -----------------------------------------------------------
    std::vector<SessionInfo> listSessions() const;
    void newChat();
    void switchToDialog(const std::string& dbPath);
    bool useSessionFile(const std::string& dbPath);
    bool snapshotsAvailable() const;

    // --- role prompt (app policy: the files are the app's) ------------------
    const std::vector<std::string>& promptFiles() const { return promptFiles_; }
    int activePromptIndex() const { return activePromptIndex_; }
    void switchPrompt(int index);

    // --- configuration (app policy: config.toml is the app's file) ----------
    AppConfig& config() { return config_; }
    const AppConfig& config() const { return config_; }
    void saveApiKeyAndConnect(const std::string& apiKey);
    void saveFullConfig(const AppConfig& next);
    void setModel(const std::string& model);
    void refreshModels();
    std::vector<ModelInfo> getAvailableModels() const;
    bool modelsLoading() const;
    std::vector<McpServerState> mcpServers() const { return mcpServers_; }
    void setMcpEnabled(const std::string& name, bool enabled);
    bool restartMcp(const std::string& name);
    bool startSquad(const std::string& name, const std::string& topic,
                    const std::string& rawInput = std::string());

    // --- events out (the engine's, forwarded unchanged) ---------------------
    std::function<void(const events::Event&)> onEvent;
    std::function<void(const std::string&)> onNotice;
    std::function<void()> onTurnComplete;
    std::function<void()> onStreamingTick;
    std::function<void(const AgentPhase, const std::string&)> onPhase;
    std::function<void()> onModelsUpdated;
    std::function<void()> onSessionReset;
    // Debug seam: the request body of every model call (headless --dump-request).
    std::function<void(const std::string&)> onRequestBody;

  private:
    void loadConfig();
    void applyConfigToEngine();
    std::string activePromptContent() const;
    std::string projvRoot() const;
    std::string sessionsDir() const;

    Options options_;
    std::unique_ptr<Harness> harness_;
    AppConfig config_;
    std::vector<std::string> promptFiles_;
    int activePromptIndex_ = -1;
    std::vector<skill_index::Doc> skillDocs_;
    std::vector<McpServerState> mcpServers_;
    ToolPaths toolPaths_;
    bool initialized_ = false;
    // The approval rendezvous (see the .cpp): the engine asks on the turn thread, this
    // parks the question, and approveTool() answers it from the UI thread.
    mutable std::mutex approvalMutex_;
    std::condition_variable approvalCv_;
    std::optional<PendingApproval> approval_;
    projv::ApprovalAnswer approvalAnswer_ = projv::ApprovalAnswer::Deny;
    bool approvalAnswered_ = false;
    bool canAlways_ = true;
    bool shuttingDown_ = false;
};
