// The turn chain's five drivers (design "SDK", 7.0).
//
// Each function is ONE block that used to sit inline in runTurnLoop, moved without a
// change of logic. The move is the point: "does this turn continue?" now has a name,
// a place, and one priority list (turn_driver::kChain), so a sixth reason is one
// function plus one row instead of an edit in the middle of a loop nobody could read.
//
// The decision vocabulary is in turn_driver.h:
//   Stop     -- not mine, ask the next driver;
//   Continue -- the turn's input changed, so run another turn;
//   Break    -- leave the loop (the queue has work, or the user cancelled).
#include "core/runtime/engine.h"

#include "core/agent/agent.h"
#include "common/debug_log.h"

#include <mutex>
#include <utility>

const std::vector<Engine::DriverStep>& Engine::driverChain() {
    // Rows in turn_driver::kChain order. The order is a property of the enum, not of
    // this list: tests/unit/test_turn_driver.cpp pins both, so a reorder here is a
    // failing test rather than a silent change of what a turn does.
    static const std::vector<DriverStep> kSteps = {
        {turn_driver::Order::Image, &Engine::driveImage},
        {turn_driver::Order::Squad, &Engine::driveSquad},
        {turn_driver::Order::Task, &Engine::driveTask},
        {turn_driver::Order::Queue, &Engine::driveQueue},
        {turn_driver::Order::Wish, &Engine::driveWish},
    };
    return kSteps;
}

// Image first: turn_requests pushes it to the front of the queue.
Engine::DriverDecision Engine::driveImage() {
    if (!agent_) return DriverDecision::Stop;
    std::optional<PendingImages> images;
    {
        std::lock_guard<std::mutex> lk(squadMutex_);
        if (pendingImages_) {
            images = std::move(pendingImages_);
            pendingImages_.reset();
            turnRequest_.drop(turn_requests::Kind::Image);
        }
    }
    if (!images) return DriverDecision::Stop;
    // Synthetic user message: images are only legal in a user message, so the
    // framework speaks on the model's behalf. No turn nudge -- after this round the
    // model should keep working like after any user message.
    Message msg = Message::User("View the attached image(s) and continue the task.");
    msg.images = std::move(images->images);
    msg.synthetic = true;
    agent_->addPersistedMessage(msg);
    return tools_.isCancelled() ? DriverDecision::Break : DriverDecision::Continue;
}

Engine::DriverDecision Engine::driveSquad() {
    if (!agent_) return DriverDecision::Stop;
    PendingSquad sk;
    {
        std::lock_guard<std::mutex> lk(squadMutex_);
        if (pendingSquad_) {
            sk = std::move(*pendingSquad_);
            pendingSquad_.reset();
            turnRequest_.drop(turn_requests::Kind::Squad);
        }
    }
    if (sk.name.empty()) return DriverDecision::Stop;

    const bool squadOk = runSquadBlocking(sk.name, sk.topic, std::string());
    // ESC during the squad run: do not resume the conversation.
    if (tools_.isCancelled()) return DriverDecision::Break;

    // One-shot System message for the follow-up turn. A squad's output is raw
    // material, not a verdict: pipelines like avenger -> steve -> musk need the main
    // agent to review the produced document and say what is weak before moving on, so
    // the wrap-up is NOT capped to a few lines.
    agent_->setTurnNudge(
        squadOk
            ? "[squad done] '" + sk.name +
                  "' finished -- its narration and final document are the messages above.\n"
                  "- Never call run_squad again for this same squad to 'check' its result; read "
                  "the produced files instead.\n"
                  "- Review what came out against what the user asked: what it decided, what is "
                  "weak or unproven, whether the document is complete.\n"
                  "- Then report normally -- as thorough as the task deserves: result, where it "
                  "is on disk, the real gaps, and the next step. A pipeline stage that has not "
                  "run yet should be named here.\n"
            : "[squad stopped] '" + sk.name +
                  "' did not finish -- cancelled or failed.\n"
                  "- Do not retry unless the user asks.\n"
                  "- Say what happened, what was already produced, and the next step.\n");
    return DriverDecision::Continue;
}

// Background tasks that finished since the last check. This outranks the wish: the
// model asked to be told, and the output is only useful while the instruction that
// started it is still in context. The ids pile up in one slot (registry hook ->
// taskReport_), so three tasks that ended together are one message and one extra
// round, not three of each.
Engine::DriverDecision Engine::driveTask() {
    if (!agent_) return DriverDecision::Stop;
    const std::vector<int> done = takeTaskReport();
    if (done.empty()) return DriverDecision::Stop;
    reportFinishedTasks(done);
    return DriverDecision::Continue; // let the model react to the result
}

// A queued user message outranks the wish. Leaving it until the wish finishes would
// hide it for hours, so leave the loop here: the caller drains the queue and starts a
// normal turn, and the wish state survives for it.
//
// Two queues can hold that message: the engine's own (a direct Engine host submitting
// while busy) and the SDK harness's (SessionRuntime::submit -- the TUI and the studio).
// The harness queue lives outside the engine, so it announces itself through
// noteHostPendingInput(); without that a "/wish cancel" typed during a wish sat in the
// harness queue until the wish ended, which read as "cancel does not work".
Engine::DriverDecision Engine::driveQueue() {
    if (pendingInput_.exchange(false, std::memory_order_acq_rel)) return DriverDecision::Break;
    return pendingCount() > 0 ? DriverDecision::Break : DriverDecision::Stop;
}

// Keep working while a wish's checklist is open. Nothing is injected -- the [WISH],
// [TODO] and [USER REQUEST ON-GOING] blocks are rebuilt from state by
// buildChatRequest() on every pass.
Engine::DriverDecision Engine::driveWish() {
    if (!agent_) return DriverDecision::Stop;
    const Wish w = agent_->endWishPass();
    if (!w.active) return DriverDecision::Stop;
    const std::string stop = agent_->wishStopReason(w);
    if (stop.empty()) {
        // One line after the first pass with no tool call: state, not a verdict, and
        // the ending rule only when nothing is open (see wish_mode::idleNudge).
        if (w.idleRounds == 1)
            agent_->setTurnNudge(wish_mode::idleNudge(agent_->hasUnfinishedTodo(),
                                                      agent_->unfinishedTodoText()));
        return DriverDecision::Continue;
    }
    std::string msg = "**Wish stopped** (" + stop + ")\n";
    const auto decisions = agent_->wishDecisions();
    if (!decisions.empty()) {
        msg += "\nDecisions taken for you:\n";
        for (const auto& d : decisions)
            msg += "- " + d + "\n";
    }
    const std::string todo = agent_->unfinishedTodoText();
    if (!todo.empty()) msg += "\nStill open:\n" + todo;
    notice(msg);
    agent_->cancelWish();
    return DriverDecision::Stop;
}
