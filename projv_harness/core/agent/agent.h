#pragma once
#include "core/agent/agent_types.h"
#include "client/models.h"
#include "core/context/session.h"
#include "core/agent/persist_sink.h"
#include "core/store/snapshot.h"
#include "core/tool/delete_guard.h"
#include "core/tool/tool_paths.h"
#include "client/deepseek.h"
#include "core/tool/registry.h"
#include "core/context/todo.h"
#include "core/agent/wish.h"
#include "core/context/prompts.h"
#include <functional>
#include <thread>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <condition_variable>
#include <set>
#include <vector>
#include <optional>

// Is this request allowed to ask DeepSeek for a conversation title?
//
// Two conditions, both cheap and both outside the request builder so the rule can
// be tested without a live turn:
//   - `titleWanted`: the session database has no title yet (the runtime reads it,
//     so reopening an old session tomorrow never asks again);
//   - the conversation has not been answered yet: the FIRST request is the only
//     one. Round 2 of the same turn already carries an assistant message, and
//     asking there would change that round's sampling parameters and add up to
//     five seconds of waiting for a title nobody needs twice.
inline bool requestWantsTitle(bool titleWanted, const std::vector<Message>& messages) {
    if (!titleWanted) return false;
    for (const auto& m : messages) {
        if (m.role == "assistant") return false;
    }
    return true;
}

class Agent {
  public:
    Agent(DeepSeekClient& client, ToolRegistry& tools);
    ~Agent();

    // Put this agent's own state tools (update_todo, wish_decide/wish_block) into the
    // table it was built with. The factory calls this once, on a table nobody else
    // holds (design "Agent 工厂�?, §5.4); a caller that hands Agent a SHARED table
    // has to call it too -- and then it owns the consequence, which is that the tools
    // now point at this agent's state for everyone using that table.
    void installStateTools();

    // The only door to the database (design "Agent 工厂�?, §5.3). The runtime owns
    // a Storage-backed sink; a dispatched helper gets a no-op one, so "a helper
    // cannot write to the session's database" is structural, not a promise.
    void setSink(persist::Sink* s) { sink_ = s; }
    persist::Sink* sink() const { return sink_; }
    // The workspace's snapshot store (see snapshot.h): one per workspace, shared
    // by every session in it. kNoStore leaves /undo off and nothing else.
    void setSnapshotStore(snapshot::Store s) { snapshotStore_ = s; }
    std::function<void(std::function<void()>)> enqueueWrite;
    std::function<void()> ensureStorage;
    void addPersistedMessage(const Message& msg);
    // Load from the compaction cursor, not row 0 (design 02, 3.3): the summarized
    // rows stay in the database, but they are already summarized, and loading them is
    // what made every reopened session blow its budget on its first turn.
    void loadFromStorage();

    // `images` are vision attachments parsed from the user's "@path" markers.
    // They are persisted with the message row (paths only); an empty vector
    // keeps the plain-text behavior.
    void startTurn(const std::string& text, std::vector<ImageAttachment> images = {});
    void run();

    // One-shot System message injected at the start of the NEXT turn. Used after
    // a squad phase to tell the model "the squad finished, report it now".
    // Persisted as a System message (invisible in the chat), so it survives the
    // HTTP retry path and is visible in later turns too.
    void setTurnNudge(const std::string& nudge) { turnNudge_ = nudge; }

    // A system block that rides along with THIS turn's request and is never written
    // to the conversation (design 13, section 7.2). A market skill's body goes here:
    // persisting it would put a whole document into the transcript, where it would be
    // re-sent on every later turn and never leave -- the opposite of "a miss costs
    // nothing". Unlike setTurnNudge, nothing here survives the turn.
    void setTurnSkillBlock(const std::string& block) { turnSkillBlock_ = block; }

    void approveTool(int action);
    // The host answers with three states instead of clicking: Deny / Once / Always. An
    // Always answer records this exact command here before the turn continues, so the
    // second identical command never reaches the dialog again (design 02, 3.3). Set on
    // the turn thread; `onApprovalRequest` is the older two-state form.
    std::function<ApprovalAnswer(const ApprovalRequest&)> onApprovalAnswer;
    // Record one command as allowed forever (exact text). Public because the host that
    // answered Always owns the record: the engine stores it, the host decides whether it
    // survives the process.
    void rememberGrant(const std::string& command) {
        if (command.empty() || !canAlways()) return;
        bool known = false;
        {
            std::lock_guard<std::mutex> lk(approvalMutex_);
            for (const std::string& g : grants_)
                if (g == command) known = true;
            if (!known) grants_.push_back(command);
        }
        if (!known && onGrantPersist) onGrantPersist(command);
    }
    // Who answers "may this command run" when the policy asks (design 01 SDK, 3.6).
    // Called on the TURN thread, synchronously: the turn is blocked until it returns,
    // so a host must not do UI work here -- answer and return. Unset (the TUI, the
    // studio, every test that drives approveTool) keeps the dialog rendezvous below,
    // byte for byte.
    std::function<bool(const ApprovalRequest&)> onApprovalRequest;
    // Scripted reply for the MAIN turn (design 01 SDK, "no key" strategy). A role turn
    // already had one (setRoleResponderText); the main path had none, so an example or
    // a test without an API key could not run a single turn. Empty = the real stream.
    // The text is what the assistant says; the calls are what it asks to run, so an
    // example can exercise a tool and its approval, not just prose.
    struct ScriptedReply {
        std::string text;
        std::vector<ToolCall> calls;
    };
    void setTurnResponder(std::function<ScriptedReply(const std::vector<Message>&)> cb) {
        turnResponder_ = std::move(cb);
    }
    // --- role mode (design 12, stage 2b; one class since design 01) -------
    // A role is this same class with a private conversation, a local tool table and
    // a submit tool. Nothing here reads or writes the main turn's state: a role turn
    // is the same loop with different strategy values (TurnPolicy).
    void setRoleName(std::string name) { roleName_ = std::move(name); }
    // The role's identity inside its squad: the roster id ("worker_1") and the name
    // the user sees ("Penny"). Both ride on the status snapshot, which is the dock's
    // one input (design 01, 4.4).
    void setRoleIdentity(std::string id, std::string displayName) {
        roleId_ = std::move(id);
        roleName_ = std::move(displayName);
    }
    // This role's cell in the dock, as the same AgentStatus the main agent publishes:
    // id, name, message count and activity come from the live members (a role
    // publishes sparsely, so the snapshot alone is not enough), the text comes from
    // the published narration.
    AgentStatus roleStatus() const;
    // The role's system prompt goes in as the first message of this agent's own
    // conversation -- the seed a role turn starts from.
    void setRoleSystemPrompt(const std::string& prompt);
    void setRoleTools(std::vector<ToolDefinition> defs, std::vector<std::string> whitelist,
                      int maxIters);
    void setRoleThinking(bool on) { roleThinking_ = on; }
    void
    setRoleResponder(std::function<ToolCall(const std::string&, const std::vector<Message>&)> cb) {
        roleResponder_ = std::move(cb);
    }
    void setRoleResponderMulti(
        std::function<std::vector<ToolCall>(const std::string&, const std::vector<Message>&)> cb) {
        roleMultiResponder_ = std::move(cb);
    }
    void setRoleResponderText(
        std::function<std::string(const std::string&, const std::vector<Message>&)> cb) {
        roleTextResponder_ = std::move(cb);
    }
    void setRoleMaxParallel(int n) { roleMaxParallel_ = n < 1 ? 1 : n; }
    void setRoleMaxIters(int n) { roleMaxIters_ = n < 1 ? 1 : n; }
    // A conversational turn's tool budget (0 = none, the desktop default) and the
    // context-pressure notices (checkpoint / warning messages). Both reach the loop
    // through the agent so an SDK host sets them in one place.
    void setMaxToolIters(int n) { mainMaxIters_ = n < 0 ? 0 : n; }
    void setContextNotices(bool on) { contextNotices_ = on; }
    void setRoleSubmitReserve(int n) { roleSubmitReserve_ = n < 0 ? 0 : n; }
    void setRoleFinishFlag(const std::string& name) { roleFinishFlag_ = name; }

    // --- the strategy slots this agent runs with (design 01, 4.2.1/4.3) ---
    // Declared once, at assembly time (agent_archetypes.h), and read by both entry
    // points: run() forces reportProtocol=false, runRoleTurn() forces it true -- the
    // entry point says "this is a role turn", the declaration says how it behaves.
    void setTurnPolicy(const TurnPolicy& p) {
        turnPolicy_ = p;
        turnPolicyDeclared_ = true;
    }
    // The policy this turn runs with: the declaration if there is one, otherwise the
    // well-known row for the entry point (a role turn with no declaration is still a
    // role turn -- silently running it as the main agent would publish its stream and
    // open approval dialogs nobody asked for).
    TurnPolicy policyFor(bool reportTurn) const {
        TurnPolicy p = turnPolicy_;
        if (!turnPolicyDeclared_) {
            p.approval = reportTurn ? ApprovalPath::Auto : ApprovalPath::Dialog;
            p.publishStream = !reportTurn;
            p.plugins = !reportTurn;
        }
        p.reportProtocol = reportTurn;
        return p;
    }
    // One turn of a role: returns what the caller reads ([no report] / [error]
    // contract included). The main turn's run() is untouched by this.
    TurnResult runRoleTurn(const std::string& message, const TurnParams& params);
    bool roleBusy() const { return roleBusy_.load(std::memory_order_relaxed); }
    std::string roleNarration() const;
    int roleLastIterations() const { return roleLastIters_; }
    bool roleLastWasReport() const { return !roleLastMarker_; }
    bool roleLastFinishFlag() const { return roleLastFinishFlag_; }
    int roleMessageCount() const { return static_cast<int>(session.messageCount()); }
    std::string roleFirstToolName() const {
        return roleToolDefs_.empty() ? std::string() : roleToolDefs_.front().name;
    }
    // The schemas a report turn shows the model. Read-only view: the point of the list
    // is that it equals what the role may call, and a test has to be able to see it.
    const std::vector<ToolDefinition>& roleToolDefs() const { return roleToolDefs_; }
    void addRoleUserNudge(const std::string& text) { session.addMessage(Message::User(text)); }

    // Host-side interception of a tool call (design 12, stage 1).
    //
    // Consulted inside executeToolInner() AFTER the whitelist check and BEFORE the
    // registry runs anything. Returning a non-empty string means "the host answered
    // this call"; an empty string means "not mine, run the tool". A role's
    // `request_agent` dispatch is the only user today, and nothing sets it on the
    // main agent -- so with no hook installed this path is exactly what it was.
    //
    // The name-taking form is the one to prefer: `tool` is the one call this hook
    // answers, so a host that owns request_agent cannot swallow the role's other
    // tools now that both go through the same execution funnel.
    void setToolInterceptor(std::function<std::string(const std::string&, const std::string&)> cb) {
        toolInterceptor_ = std::move(cb);
        interceptorTool_.clear();
    }
    void setToolInterceptor(std::string tool,
                            std::function<std::string(const std::string&, const std::string&)> cb) {
        toolInterceptor_ = std::move(cb);
        interceptorTool_ = std::move(tool);
    }
    // The single exec_shell call currently waiting for the user, or nullopt.
    // The approval dialog must read this and nothing else: the session copy
    // happens to hold the same batch, but it is not the source of truth and
    // reading it couples the UI to whatever the agent thread last wrote.
    std::optional<ToolCall> pendingApproval() const;
    // The same call, formatted the way a host must read it (command text + one-line
    // reason). One formatter, so a dialog and a callback cannot disagree.
    std::optional<ApprovalRequest> pendingApprovalRequest() const;
    void cancel();
    AgentStatus getStatus() const;
    AgentPhase getPhase() const { return phase_.load(); }
    const Session& getSession() const { return session; }
    void clearSession();
    void newTurn();
    void requestCompact() { compactRequested_.store(true); }
    // Design 02, section 3.6 (compact before assembling): the derived blocks -- the
    // capability map, the overview, the TODO, the wish -- are added to the REQUEST, not
    // to the session, so measuring "the history plus its blocks" mixes two things and
    // compacts the wrong one. This measures the history alone and compacts it first;
    // the blocks are then built once, from the compacted state, and the send gate stays
    // the backstop. Returns true when it compacted.
    bool compactHistoryIfNeeded();
    // The threshold that call and the send gate share: past 95% of the input budget the
    // history itself is too big, so no amount of derived-block trimming can help.
    static bool historyOverSendCeiling(size_t historyTokens, size_t availableInput);
    // Write the TODO and the running wish into the session state row. Called after a
    // tool round (update_todo / wish_decide live there) and on every wish transition:
    // the state row is the truth, so a restart re-reads it (design 02, section 3.4).
    void persistStateRow();

    Session::PressureLevel getContextPressure() const;
    size_t getEstimatedContextTokens() const;
    size_t getContextWindowSize() const { return contextBudget.windowTokens; }

    bool handleQuickCommand(const std::string& input);

    // Three states, not a bool: "there was nothing worth compressing" and "the
    // compactor call failed" need opposite reactions. Only Done may drop the
    // original messages (see doCompaction); a failure keeps the history intact
    // and is reported, because losing the transcript to a network error is worse
    // than a turn that stops.
    enum class CompactionResult { Done, Skipped, Failed };
    CompactionResult compactSession(bool force = false);

    void setModel(const std::string& model);
    void setRequestParams(int maxTokens, double temperature);
    // config.toml "approval_mode" (F2): how much the agent asks. Deny is outside
    // the dial -- formatting/partitioning never runs, whatever the mode.
    // This is a deliberate mirror of AppConfig::approvalMode, not a second source of
    // truth: the agent thread reads it on every tool call, so it has to be atomic,
    // and AppConfig (a plain struct owned by the TUI) cannot be. TuiApp pushes it in
    // applyConfigToAgent(), the same way maxTokens and model are pushed.
    void setApprovalMode(ApprovalMode m) { approvalMode_.store(m, std::memory_order_release); }
    ApprovalMode approvalMode() const { return approvalMode_.load(std::memory_order_acquire); }
    // "ALWAYS" is only offered outside Strict mode.
    bool canAlways() const { return approvalMode() != ApprovalMode::Strict; }
    // Commands allowed forever, loaded from config.toml at startup.
    void setPersistentGrants(const std::vector<std::string>& grants) {
        std::lock_guard<std::mutex> lk(approvalMutex_);
        grants_ = grants;
    }
    std::vector<std::string> grants() const {
        std::lock_guard<std::mutex> lk(approvalMutex_);
        return grants_;
    }
    void clearGrants() {
        std::lock_guard<std::mutex> lk(approvalMutex_);
        grants_.clear();
    }
    // Called on the agent thread when the user clicked ALWAYS, so the TUI can write
    // the grant into config.toml. Persistence lives in the TUI: core has no config.
    std::function<void(const std::string&)> onGrantPersist;
    // Debug seam for the headless `run --dump-request` (design 08): when set, the
    // serialized request body of every model call is handed over before it is sent.
    // Null in every normal run; the caller decides how many to print.
    std::function<void(const std::string&)> onRequestBody;

    // Did the last completed turn fail without producing an answer? True for the
    // two paths that otherwise leave only a persisted "[HTTP retry failed]" row or
    // an error phase. The headless front-end needs it for its exit code; the TUI
    // ignores it, because the failure is already a bubble. Cleared by newTurn().
    bool turnFailed() const { return turnFailed_; }
    const std::string& turnError() const { return turnError_; }
    // Would this command text reach the approval dialog right now? The turn loop
    // and the tests both go through this, so the rule has exactly one home.
    bool policyNeedsApproval(const std::string& command) const;

    // A bounded digest of this conversation for a squad's shared context.
    // Squads used to receive the WHOLE transcript: in a long session that is hundreds
    // of thousands of tokens, and every sub-agent carried all of it. This reuses the
    // compactor's shape (same prompt, same "overview + todo + transcript slice" input),
    // is read-only -- it never applies the compaction -- and falls back to the local
    // digest (user request + TODO + overview + last turns) whenever the model call
    // fails, so a squad never fails because summarising did.
    std::string summarizeConversationForSharing();
    // Reasoning effort (official enum: none/low/high/max). Anything unusable
    // falls back to the official default "high".
    void setReasoningEffort(const std::string& effort) {
        const std::string v = normalizeReasoningEffort(effort);
        configReasoningEffort = v.empty() ? kReasoningEffortOfficialDefault() : v;
    }
    void setSystemPrompt(const std::string& sp) {
        systemPrompt_ = sp;
        reloadAllowedTools();
    }
    // Replace the first system message in session with a new prompt.
    // Keeps all other messages intact -- used for role switching without clearing context.
    void replaceSystemPrompt(const std::string& newPrompt);

    // P3, the capability map. Built by the TUI (it owns squad and MCP metadata),
    // stored here as opaque text: the Agent never parses it, rewrites it or
    // regenerates it, it only inserts it before the per-turn block. One turn
    // means one string, so the two buildChatRequest() calls of a turn (normal +
    // HTTP retry) send identical bytes.
    void setCapabilitiesBlock(std::string block) { capabilitiesBlock_ = std::move(block); }

    // [MEMORY]: the cross-session memory block (projv_files/memory.md), rebuilt
    // once per turn by the runtime that owns the file. Opaque text like the map
    // above: the Agent never parses or regenerates it. Empty means "nothing stored
    // yet" and inserts nothing, so a fresh install sends exactly the bytes it sent
    // before this block existed.
    void setMemoryBlock(std::string block) { memoryBlock_ = std::move(block); }

    // --- the conversation title (DeepSeek extension) ---------------------
    // Whether the NEXT request may ask for a title. The runtime decides: true only
    // while the session database has no title yet. buildChatRequest() adds the
    // second half of the rule (this must be the conversation's first request, i.e.
    // no assistant message exists), so a title is asked for at most once per
    // session even across restarts.
    void setTitleWanted(bool wanted) { titleWanted_ = wanted; }
    // The title the stream delivered, taken out in one go (empty = none arrived).
    // Persisted by the runtime, which owns the database handle.
    std::string takeTitle() {
        std::string t;
        t.swap(pendingTitle_);
        return t;
    }

    // Refresh the persisted [ENVIRONMENT] block in place (it is P1, so a config
    // save that changes a toolchain path would otherwise stay stale until F3).
    // Returns false when no environment message exists yet.
    bool replaceEnvironmentBlock(const std::string& text);

    // --- Tool visibility (two orthogonal channels) ----------------------
    //   allowedTools_  -- parsed from the "tools available:" line of the role
    //                     prompt. Empty means "no restriction": the old escape
    //                     hatch, kept byte-for-byte.
    //   autoToolNames_ -- tools that become visible by being registered. MCP
    //                     tool names only exist at runtime (mcp__fs__read_file),
    //                     so a user cannot pre-write them into a prompt.
    // They must stay separate: pushing MCP names into allowedTools_ would make
    // it non-empty and silently disable every builtin for a user who deleted the
    // tools line on purpose. Query-time only -- never cached, because there are
    // three setSystemPrompt/replaceSystemPrompt call sites.
    bool isToolAllowed(const std::string& name) const;
    void addAutoTools(const std::vector<std::string>& names);
    void removeAutoTools(const std::vector<std::string>& names);
    size_t autoToolCount() const { return autoToolNames_.size(); }
    // Read-only view of the role allowlist, for the capability map (P3). It must
    // be the same list getFilteredToolDefinitions() applies, or the map would
    // describe a different tool set than the request carries.
    const std::vector<std::string>& getAllowedTools() const { return allowedTools_; }
    void setWorkspacePath(const std::string& ws) { workspacePath_ = ws; }
    // The host's write veto (PlatformHooks::canWrite). Stored here and installed
    // on the turn thread for the length of every turn (runTurnLoop /
    // runRoleTurn), cleared on every exit path -- the same lifetime the batch
    // write scope has. Empty = the roots alone decide.
    void setHostCanWrite(HostWriteHook hook) { hostWriteHook_ = std::move(hook); }
    void setContextWindow(size_t window) {
        configContextWindow = window;
        contextBudget = Session::computeContextBudget(effectiveContextWindow(), configMaxTokens);
    }

    std::function<void(int prompt, int completion)> onTokenUsage;
    // Called (from the agent thread) whenever streamed reasoning/content
    // updates the status snapshot. The TUI uses it to post a redraw event.
    std::function<void()> onStreamingTick;
    // The stream itself, one delta at a time. Separate from onStreamingTick
    // because that one is a repaint request with no payload: the headless event
    // stream needs the text, and an in-process front-end must not pay for it.
    std::function<void(const std::string& text, bool thinking)> onDelta;
    // One event before the tool runs and one after, both on the agent thread.
    // The runtime projects them onto the headless stream; nothing in-process
    // listens, so they are unset in the TUI and the studio.
    std::function<void(const ToolCall& call)> onToolCallStart;
    std::function<void(const ToolCall& call, const ToolResult& result)> onToolResultDone;
    // A host-facing one-line notice about the turn (the SDK turns it into a Notice
    // event): e.g. the reply stopped at max_tokens and ended mid-sentence.
    std::function<void(const std::string& text)> onNotice;
    // Called (from the agent thread) on every loop phase change, so the TUI can
    // mirror the state into the hosting terminal (OSC 7501). `msg` is a short,
    // single-line, human-readable summary; empty means "use the phase default".
    // core/ must not depend on tui/, so this is a plain callback.
    void setPhaseCallback(std::function<void(AgentPhase, const std::string&)> cb) {
        phaseCallback_ = std::move(cb);
    }
    Session::ContextBudget contextBudget;

    TodoData copyTodoData() const {
        std::lock_guard<std::mutex> lock(todoMutex);
        return todoData;
    }

    std::vector<Message> getNewMessagesSince(int64_t sinceId) const;

    // --- /wish mode ------------------------------------------------------
    // A wish keeps the turn loop going until the TODO list is empty. The state is
    // deliberately small: the objective, the TODO and the overview are already
    // injected every turn, so a wish only needs a switch and three counters.
    void startWish(const std::string& objective);
    void cancelWish();
    Wish wishSnapshot() const;
    // Called by the TUI once per completed pass: rolls progressedThisPass into
    // idleRounds and counts the pass. Returns the snapshot after the roll.
    Wish endWishPass();
    bool hasUnfinishedTodo() const;
    // Remaining TODO lines, for the "wish stopped" report.
    std::string unfinishedTodoText() const;
    std::vector<std::string> wishDecisions() const;
    // Why the loop must stop, given the current wish state ("" = keep going).
    std::string wishStopReason(const Wish& w) const;

    // The tools this request carries: registry minus the role allowlist minus the
    // /wish tools while no wish is active. Public so tests can assert the wish
    // filter -- it is the only thing standing between the model and a tool that
    // would write decisions nobody asked for.
    std::vector<ToolDefinition> getFilteredToolDefinitions() const;

  private:
    // The [WISH] system message, inserted after P3 while a wish is active.
    static std::string wishSystemMessage(const Wish& w);
    // Verdict for one command text, existence check included.
    delete_guard::Verdict evaluateCommandPolicy(const std::string& command) const;
    // Does this verdict still need the user's click?
    bool policyNeedsApproval(const delete_guard::Verdict& v, const std::string& command) const;

    void reloadAllowedTools() { allowedTools_ = parseAvailableTools(systemPrompt_); }
    StreamCallbacks makeCallbacks(bool publish = true);
    ChatRequest buildChatRequest() const;
    // --- the one turn loop (design 01, section 4.2) ----------------------
    // The nine steps live in agent_loop.cpp; run() and runRoleTurn() are the two
    // consumers, and the only thing that differs between them is the TurnPolicy.
    TurnResult runTurnLoop(const TurnParams& params, const TurnPolicy& policy);
    // Step 2: the request this consumer sends (a role's has its own tool table,
    // tool_choice and thinking flag; the main agent's has the whole prefix).
    ChatRequest buildTurnRequest(const TurnParams& params, const TurnPolicy& policy) const;
    // Step 4: one exchange, either through a test responder or the real stream.
    // Fails only when the exchange failed; the caller owns step 5 (recovery).
    bool exchangeOnce(const ChatRequest& req, const TurnParams& params, const TurnPolicy& policy);
    CompactionResult doCompaction(bool force = false);
    void checkContextWarning();
    ToolResult executeTool(const ToolCall& call);
    ToolResult executeToolInner(const ToolCall& call);

    // The one send-time gate (see design 08.7 section 2): called with the request that
    // is about to go out, on every path -- the loop, the retry, the overflow
    // recovery. It owns two thresholds, both relative to availableInput:
    //   90% -> inject the checkpoint protocol once and keep going;
    //   95% -> compact; and 95% IS the send ceiling, so a request that stays over
    //          it is not sent at all. Returns false when the turn must not send.
    // The estimate is the request's own payload, so "what we check" and "what we
    // send" cannot drift apart again.
    //
    // `rebuild` is the caller's own request builder (a role's request is not the main
    // agent's), and `checkpoints` is the plugin switch: a worker gets no "write down
    // the state" instruction. Both default to the main agent's behaviour.
    bool ensureRequestFits(ChatRequest& req, const std::function<ChatRequest()>& rebuild = {},
                           bool checkpoints = true);
    size_t estimateRequestTokens(const ChatRequest& req) const;
    // Compaction for a request the API has already rejected: the summary is a
    // bonus here, shrinking is the point, so the prune runs either way.
    void emergencyShrink();
    // The 90% protocol, injected once per crossing: write the state down and keep
    // working. The model writes the file; this only says what belongs in it.
    void injectCheckpoint();

    // Shell-command policy. Red lines are refused outright; destructive
    // commands are asked one exact command at a time (see delete_guard.h).
    bool awaitApproval(const ToolCall& call);
    bool hasGrant(const std::string& command) const;
    static std::string commandOf(const ToolCall& call);
    // Session identity for the snapshot index (database file name, or a
    // per-process fallback before the database exists).
    std::string sessionId() const;
    void repairSession();
    void updateSnapshot();
    // Single writer for phase_: keeps the loop and the OSC 7501 report in sync.
    void setPhase(AgentPhase p, const std::string& msg = std::string());
    std::string approvalSummary() const;
    size_t effectiveContextWindow() const {
        if (configContextWindow > 0) return configContextWindow;
        return contextWindowForModel(model_);
    }

    DeepSeekClient& client;
    ToolRegistry& toolRegistry;
    persist::Sink* sink_ = nullptr;
    snapshot::Store snapshotStore_ = snapshot::kNoStore;
    Session session;

    std::atomic<AgentPhase> phase_{AgentPhase::Idle};
    // --- status publication (design 01, section 4.2.2) ---------------------
    //
    // The status path has no lock. The working thread owns `statusDraft_`, makes an
    // immutable copy of it and stores that copy in `status_`; a reader loads the
    // pointer and gets a frozen snapshot it can hold while the writer keeps going.
    // A shared_ptr, not a plain struct: the strings grow while a frame is drawn, so
    // the reader must read a copy -- reading the live buffer would be a data race.
    // The copy happens on the writer side; that is allocation, not locking.
    //
    // Readers: getStatus()/loadStatus() from any thread, once per frame.
    // Writers: the turn thread (every publish point) plus two turn-boundary calls
    // from the control thread -- newTurn() and clearSession(), which store a fresh
    // Idle snapshot WITHOUT touching `statusDraft_`. "Last store wins" is the
    // contract there, and it is only safe because both run when no turn is in
    // flight; test_agent_status.cpp pins that.
    std::shared_ptr<const AgentStatus> loadStatus() const {
        std::shared_ptr<const AgentStatus> p;
        {
            std::lock_guard<std::mutex> lk(statusMutex_);
            p = status_;
        }
        return p ? p : std::make_shared<const AgentStatus>();
    }
    // Publish `statusDraft_`. Throttled to one publish per frame unless `force`
    // (phase changes, turn end: the publishes a reader must not miss).
    void publishStatus(bool force = false);
    // The control thread's own publish: a fresh Idle snapshot, `statusDraft_`
    // untouched. Turn boundaries only.
    void publishIdleStatus();
    AgentStatus statusDraft_; // working thread only
    // Published by the turn thread, read by whoever paints. A pointer plus a mutex
    // rather than std::atomic<std::shared_ptr>: that form needs a specialization
    // libstdc++ 11 does not have, and the lock guards one pointer copy either way.
    mutable std::mutex statusMutex_;
    std::shared_ptr<const AgentStatus> status_{std::make_shared<const AgentStatus>()};
    std::atomic<int64_t> lastPublishMs_{-1000000};
    std::function<void(AgentPhase, const std::string&)> phaseCallback_;
    // The host's tool hook (see setToolInterceptor). Empty on the main agent.
    // interceptorTool_ is the one tool name it answers ("" = every call).
    std::function<std::string(const std::string&, const std::string&)> toolInterceptor_;
    std::string interceptorTool_;

    // --- role mode state (design 12, stage 2b), see runRoleTurn ------------
    std::string roleId_;
    std::string roleName_;
    // The declaration this agent was assembled from (agent_archetypes.h). Until one
    // is applied, policyFor() uses the entry point's own row.
    TurnPolicy turnPolicy_{ApprovalPath::Dialog, true, true, false};
    bool turnPolicyDeclared_ = false;
    std::vector<ToolDefinition> roleToolDefs_;
    std::vector<std::string> roleWhitelist_;
    int roleMaxIters_ = 3;
    int mainMaxIters_ = 0;        // main-turn tool budget; 0 = no budget
    bool contextNotices_ = true;  // the 90% checkpoint and the "Context is at" warning
    int roleSubmitReserve_ = 0;
    std::string roleFinishFlag_;
    int roleMaxParallel_ = 16;
    bool roleThinking_ = true;
    // True for the duration of runRoleTurn(): executeToolInner refuses anything
    // outside roleWhitelist_ while it is set. It is a flag, not "the whitelist is
    // non-empty", because a role legitimately has no tools and must then refuse
    // every call rather than allow every call.
    bool roleMode_ = false;
    std::mutex roleTurnMutex_; // one turn per role, no matter who calls
    std::atomic<bool> roleBusy_{false};
    int roleLastIters_ = 0;
    bool roleLastMarker_ = false;
    bool roleLastFinishFlag_ = false;
    mutable std::mutex roleNarrMutex_;
    std::string roleNarration_;
    std::string roleLastError_;
    std::string roleReasoning_;
    std::function<ToolCall(const std::string&, const std::vector<Message>&)> roleResponder_;
    std::function<std::vector<ToolCall>(const std::string&, const std::vector<Message>&)>
        roleMultiResponder_;
    std::function<std::string(const std::string&, const std::vector<Message>&)> roleTextResponder_;
    std::function<ScriptedReply(const std::vector<Message>&)> turnResponder_;

    std::string currentContent_;
    std::string currentReasoning_;
    std::vector<ToolCall> currentToolCalls_;
    bool streamFinished_ = false;
    bool streamError_ = false;
    std::string streamErrorMsg_;
    std::string lastFinishReason_;
    bool turnFailed_ = false;
    std::string turnError_;
    int reasoningLengthRetries_ = 0;
    int streamPromptTokens_ = 0;
    int streamCompletionTokens_ = 0;

    std::vector<ToolCall> pendingToolCalls_;
    int toolIndex_ = 0;
    std::vector<ToolResult> toolResults_;
    // No round-level tool-call counter on purpose: it never stopped a turn, it only
    // injected noise every 30 calls. Runaway loops are caught by the consecutive
    // failure check (two errors in a row) and by doCompaction().
    // Approval state. One call at a time: the grant it produces is bound to the
    // exact command text, so the dialog and the wait can never cover a batch.
    std::optional<ToolCall> pendingApproval_;
    std::vector<std::string> grants_; // exact exec_shell command texts allowed for the session
    bool approvalDone_ = false;
    bool approvalGranted_ = false;
    int approvalAction_ = 0;
    mutable std::mutex approvalMutex_;
    std::condition_variable approvalCv_;

    mutable size_t cachedContextTokens_ = 0;
    mutable bool contextTokensDirty_ = true;
    // One-shot guards. A warning repeated on every turn above the line is noise
    // the model learns to skip, and a checkpoint written twice a turn is the same
    // file rewritten for nothing. Both reset when the pressure goes away.
    bool contextWarningSent_ = false;
    bool checkpointSent_ = false;

    std::atomic<bool> cancelRequested_{false};
    std::atomic<bool> compactRequested_{false};
    std::atomic<ApprovalMode> approvalMode_{ApprovalMode::Balanced};
    TodoData todoData;
    mutable std::mutex todoMutex;

    // /wish state. Guarded by wishMutex_: the agent thread sets progressedThisPass
    // and the blocked flag from inside tools, the TUI reads and rolls passes from
    // the turn loop, and /wish cancel comes from the input thread.
    Wish wish_;
    mutable std::mutex wishMutex_;

    std::string turnNudge_;
    std::string turnSkillBlock_; // this turn only; cleared when the turn ends
    // The host's write veto, installed on the turn thread for one turn (see
    // setHostWriteHook). Empty on every desktop session.
    HostWriteHook hostWriteHook_;
    std::string model_ = "deepseek-flash";
    std::string workspacePath_;
    std::string systemPrompt_;
    std::string capabilitiesBlock_;
    std::string memoryBlock_;
    // Conversation title (first request only). pendingTitle_ is written from the
    // stream callback thread, which is the turn thread, and read after run().
    bool titleWanted_ = false;
    std::string pendingTitle_;
    std::vector<std::string> allowedTools_;
    // Tool names that are visible because they were registered at runtime (MCP).
    // Written only at a turn boundary, on the agent thread, by McpManager.
    std::set<std::string> autoToolNames_;
    size_t configContextWindow = 0;
    int configMaxTokens = 65536;
    double configTemperature = 0.0;
    std::string configReasoningEffort = "max";
};
