// The role consumer of the one turn loop (design 12 stage 2b / design 01 section 4.2).
//
// A role is this same Agent class with a private conversation, a local tool table
// and a submit tool. It runs the SAME loop as the main agent -- the nine steps in
// agent_loop.cpp -- and differs only in its TurnPolicy values:
//
//   * approval   = Auto   (no dialog: the whitelist is the whole permission model)
//   * publish    = off    (`currentContent_` still accumulates; it is the report)
//   * plugins    = off    (no snapshot, no wish/todo, no stuck-loop, no turnEnd)
//   * report     = on     (submit tool, narration, iteration cap, [no report] marker)
//
// What a role gains from sharing the loop: the send gate and 400/413 recovery. Those
// were never switched off for roles -- they did not exist in the old for-loop, so a
// worker that ran 90 rounds could send an over-long request and die as [error].
#include "core/agent/agent.h"
#include "core/tool/tool_paths.h"

#include "client/request.h"
#include "common/debug_log.h"
#include "json.hpp"

#include <mutex>

void Agent::setRoleSystemPrompt(const std::string& prompt) {
    if (!prompt.empty()) session.addMessage(Message::System(prompt));
}

void Agent::setRoleTools(std::vector<ToolDefinition> defs, std::vector<std::string> whitelist,
                         int maxIters) {
    roleToolDefs_ = std::move(defs);
    roleWhitelist_ = std::move(whitelist);
    roleMaxIters_ = maxIters < 1 ? 1 : maxIters;
}
std::string Agent::roleNarration() const {
    std::lock_guard<std::mutex> lk(roleNarrMutex_);
    return roleNarration_;
}

AgentStatus Agent::roleStatus() const {
    // One type, filled sparsely: the dock needs to know who this is, whether it is
    // busy and what it is doing. The text is the narration the loop last published,
    // not the published snapshot, because a role's status switches publishing off.
    AgentStatus s = *loadStatus();
    s.id = roleId_;
    s.displayName = roleName_;
    s.msgCount = static_cast<int>(session.messageCount());
    const std::string narration = roleNarration();
    s.statusMessage = narration;
    if (roleBusy())
        s.activity = AgentActivity::Working;
    else if (narration.rfind("[error]", 0) == 0)
        s.activity = AgentActivity::Error;
    else
        s.activity = AgentActivity::Idle;
    s.state = s.activity == AgentActivity::Working ? AgentState::Thinking : AgentState::Idle;
    return s;
}

TurnResult Agent::runRoleTurn(const std::string& message, const TurnParams& params) {
    // One turn per role: two callers on one Agent would interleave two conversations.
    std::lock_guard<std::mutex> turnLock(roleTurnMutex_);
    roleBusy_.store(true, std::memory_order_relaxed);
    struct BusyGuard {
        std::atomic<bool>* f;
        ~BusyGuard() { f->store(false, std::memory_order_relaxed); }
    } guard{&roleBusy_};
    // The whitelist is enforced inside the one execution funnel for the duration of
    // this turn (executeToolInner), and every exit path restores it.
    struct ModeGuard {
        bool* flag;
        ~ModeGuard() { *flag = false; }
    } modeGuard{&roleMode_};
    roleMode_ = true;

    // The batch write scope (design 12, 4.3): the dispatcher declares the files,
    // ToolPaths enforces them for the whole turn, and every exit path clears it.
    struct ScopeGuard {
        bool active;
        ~ScopeGuard() {
            if (active) clearWriteScope();
        }
    } scopeGuard{!params.writeFiles.empty()};
    if (!params.writeFiles.empty()) setWriteScope(params.writeFiles);

    // A turn that may not write says so at the boundary (design "Agent factory", sec 5.5):
    // every write tool asks ToolPaths first, so the refusal does not depend on the
    // caller's whitelist being right -- and a tool the whitelist forgot is covered too.
    struct ReadOnlyGuard {
        ~ReadOnlyGuard() { setReadOnlyTurn(false); }
    } readOnlyGuard;
    setReadOnlyTurn(!params.mayWrite);

    // The host's write veto, on this thread for this turn (PlatformHooks::canWrite).
    struct HostWriteHookGuard {
        ~HostWriteHookGuard() { clearHostWriteHook(); }
    } hostWriteHookGuard;
    if (hostWriteHook_) ::setHostWriteHook(hostWriteHook_);

    session.addMessage(Message::User(message));

    // The declaration decides how it behaves (approval, publishing, plugins); the
    // entry point decides that it IS a report turn.
    return runTurnLoop(params, policyFor(true));
}
