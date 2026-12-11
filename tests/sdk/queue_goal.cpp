// goal: one queue, one turn at a time -- the SDK owns it, a host never pumps a frame.
//
// The engine refuses two concurrent turns (one atomic). Before this, the waiting lived
// in the front-end's per-frame loop; the point of the SDK's queue is that a plain main()
// has no frame loop and still gets three lines run in order.
#include "support.h"

int main(int argc, char** argv) {
    ex::Checks c;
    const std::filesystem::path ws = ex::tmpDir("projv_queue_goal");

    projv::HarnessConfig cfg = ex::config(ws, argc, argv, [](const auto& msgs) {
        return projv::TestReply("answer " + std::to_string(ex::rounds(msgs) + 1));
    });
    projv::Harness h(cfg);
    c.check(h.ok(), "harness initialized");

    h.submitAsync("one");
    h.submitAsync("two");
    h.submitAsync("three");
    // Immediately after the three calls at least one turn is still queued or running.
    c.check(h.isBusy() || h.pendingCount() > 0 || h.turns() < 3, "the three lines went in");

    h.waitIdle();
    c.check(h.turns() == 3, "three lines in, exactly three turns out");
    c.check(h.pendingCount() == 0, "the queue drained");
    c.check(!h.isBusy(), "and nothing is running any more");

    // ask() is the blocking form of the same queue: it runs on the caller's thread only
    // while nothing else is going on.
    const std::string answer = h.ask("four");
    c.check(!answer.empty(), "ask() still answers after a queued batch");
    c.check(h.turns() == 4, "ask() counted as a turn");
    return c.exitCode("queue_goal");
}
