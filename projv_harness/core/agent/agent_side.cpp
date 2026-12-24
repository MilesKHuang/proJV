// A turn's edges: approval, wish, and the role status the dock reads.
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

void Agent::publishStatus(bool force) {
    // One publish per frame: a publish allocates and copies the whole status, and a
    // streaming turn generates one candidate publish per token -- hundreds per
    // second against a reader that looks once per frame. The clock check costs
    // nothing and needs no per-token counter, no thread-local state and no extra
    // knob in any front-end.
    using clock = std::chrono::steady_clock;
    const int64_t now =
        std::chrono::duration_cast<std::chrono::milliseconds>(clock::now().time_since_epoch())
            .count();
    if (!force && now - lastPublishMs_.load(std::memory_order_relaxed) < kStatusPublishIntervalMs)
        return;
    lastPublishMs_.store(now, std::memory_order_relaxed);
    {
        auto next = std::make_shared<const AgentStatus>(statusDraft_);
        std::lock_guard<std::mutex> lk(statusMutex_);
        status_ = std::move(next);
    }
}

void Agent::publishIdleStatus() {
    // The second writer: newTurn()/clearSession() run on the control thread while no
    // turn is in flight, so they must NOT read or write `statusDraft_` -- the turn
    // thread owns it. They publish a fresh Idle snapshot instead, and whatever the
    // turn thread stored before is simply replaced.
    AgentStatus idle;
    idle.state = AgentState::Idle;
    idle.statusMessage = "Ready";
    {
        auto next = std::make_shared<const AgentStatus>(std::move(idle));
        std::lock_guard<std::mutex> lk(statusMutex_);
        status_ = std::move(next);
    }
}

void Agent::updateSnapshot() {
    switch (phase_.load()) {
    case AgentPhase::Idle:
        statusDraft_.state = AgentState::Idle;
        break;
    case AgentPhase::Streaming:
        statusDraft_.state = AgentState::Thinking;
        break;
    case AgentPhase::ExecutingTools:
        statusDraft_.state = AgentState::ExecutingTool;
        break;
    case AgentPhase::AwaitApproval:
        statusDraft_.state = AgentState::AwaitingApproval;
        break;
    case AgentPhase::Error:
        statusDraft_.state = AgentState::Error;
        break;
    }
    publishStatus(true);
}

bool Agent::awaitApproval(const ToolCall& call) {
    {
        std::lock_guard<std::mutex> lk(approvalMutex_);
        pendingApproval_ = call;
        approvalDone_ = false;
        approvalGranted_ = false;
        approvalAction_ = 0;
    }
    setPhase(AgentPhase::AwaitApproval);
    updateSnapshot();
    // A host that answers for itself (the SDK's onApprovalAnswer / onApproval) is asked
    // here, on the turn thread, and its answer stands in for the dialog. Unset -- the
    // TUI, the studio, every test that drives approveTool -- keeps the rendezvous below
    // byte for byte.
    if (onApprovalAnswer || onApprovalRequest) {
        const ApprovalRequest req{commandOf(call), approvalSummary()};
        bool granted = false;
        if (onApprovalAnswer) {
            const ApprovalAnswer answer = onApprovalAnswer(req);
            granted = answer != ApprovalAnswer::Deny;
            // Always: remember this exact command, which is the whole difference from
            // Once. A host that supplies the answer cannot widen the policy itself, so
            // Strict still refuses to remember (canAlways()).
            if (answer == ApprovalAnswer::Always && canAlways()) rememberGrant(req.command);
        } else {
            granted = onApprovalRequest(req);
        }
        {
            std::lock_guard<std::mutex> lk(approvalMutex_);
            pendingApproval_.reset();
        }
        setPhase(AgentPhase::ExecutingTools);
        updateSnapshot();
        // A cancel that arrived while the host was deciding still wins: it is the
        // user's Esc, and the host cannot overrule it by answering slowly.
        return granted && !cancelRequested_.load();
    }
    std::unique_lock<std::mutex> lk(approvalMutex_);
    // (the rendezvous below is unchanged)
    approvalCv_.wait(lk, [this]() { return approvalDone_ || cancelRequested_.load(); });
    const bool granted = approvalGranted_;
    pendingApproval_.reset();
    return granted;
}

std::optional<ApprovalRequest> Agent::pendingApprovalRequest() const {
    std::lock_guard<std::mutex> lk(approvalMutex_);
    if (!pendingApproval_) return std::nullopt;
    return ApprovalRequest{commandOf(*pendingApproval_), approvalSummary()};
}

void Agent::startWish(const std::string& objective) {
    {
        std::lock_guard<std::mutex> lk(wishMutex_);
        wish_.reset(objective);
    }
    persistStateRow();
}

void Agent::cancelWish() {
    {
        std::lock_guard<std::mutex> lk(wishMutex_);
        wish_.clear();
    }
    // An ended wish is a fact of the row too: a restart must not resume it.
    if (sink_ && sink_->isOpen()) sink_->commitWish(std::string());
}

Wish Agent::wishSnapshot() const {
    std::lock_guard<std::mutex> lk(wishMutex_);
    return wish_;
}

Wish Agent::endWishPass() {
    std::lock_guard<std::mutex> lk(wishMutex_);
    if (!wish_.active) return wish_;
    // Remember that a checklist existed: update_todo(done) empties it, and an empty
    // TODO must only mean "finished" once there was something to finish.
    if (hasUnfinishedTodo()) wish_.sawTodo = true;
    ++wish_.passes;
    if (wish_.progressedThisPass)
        wish_.idleRounds = 0;
    else
        ++wish_.idleRounds;
    wish_.progressedThisPass = false;
    return wish_;
}

bool Agent::hasUnfinishedTodo() const {
    // Read the data, not the panel: F9 can hide the dock while the checklist
    // is still the definition of done.
    std::lock_guard<std::mutex> lk(todoMutex);
    return !todoData.pendingTodo.empty();
}

std::string Agent::unfinishedTodoText() const {
    std::lock_guard<std::mutex> lk(todoMutex);
    return todoData.pendingTodo;
}

std::vector<std::string> Agent::wishDecisions() const {
    std::lock_guard<std::mutex> lk(todoMutex);
    return todoData.decisions;
}

std::string Agent::wishStopReason(const Wish& w) const {
    if (!w.active) return std::string();
    if (w.blocked) return "blocked: " + w.blockReason;
    if (w.sawTodo && !hasUnfinishedTodo()) return std::string("todo:done");
    // The idle stop waits for an empty checklist: while TODO items are open the wish
    // is not stopped for idling (the model was never told a countdown -- see
    // wish_mode::idleNudge), it runs on to the pass ceiling at worst.
    if (!hasUnfinishedTodo() && w.idleRounds >= wish_mode::kMaxIdleRounds)
        return "idle: two passes without real progress";
    if (w.passes >= wish_mode::kMaxPasses)
        return "passes: " + std::to_string(w.passes) + " (the ceiling)";
    return std::string();
}

std::string Agent::wishSystemMessage(const Wish& w) {
    if (!w.active) return std::string();
    const int pass = w.passes + 1; // the pass about to run
    return std::string(WISH_SYSTEM_PREFIX) +
           "Mode: decide and proceed. This overrides the normal \"ask when ambiguous\" rule.\n"
           "Wish: " +
           w.objective +
           "\n"
           "- Step 1: call update_todo(init) with a full checklist. That list IS the "
           "definition of done; every part of the wish needs its own line.\n"
           "- When a choice would change what you build (language, data model, public API, "
           "destructive step), do NOT ask. Pick the most defensible option, call "
           "wish_decide, and continue in the same turn.\n"
           "- Budget: this is pass " +
           std::to_string(pass) + " of " + std::to_string(wish_mode::kMaxPasses) +
           ". You are not running out of turns and you are not running out of context: the "
           "history is compacted automatically. Never report those as the reason you "
           "stopped.\n"
           "- Rework is normal work. When you find an earlier design was wrong, redo it and "
           "say what changed. A redraw is progress, not a reason to stop.\n"
           "- A pass counts as progress only when a work tool succeeds; calling no tool at "
           "all, or only the bookkeeping tools (update_todo, wish_decide, wish_block, "
           "update_memory), advances nothing.\n"
           "- Never end a turn with a question. If the wish is impossible as written -- "
           "not merely hard -- call wish_block with the reason.\n"
           "- The wish is done when every TODO line is marked done.\n";
}
