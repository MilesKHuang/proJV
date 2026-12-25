// goal: one state snapshot, and it says what a status line needs (design 02, 3.6).
//
// A host paints this value. The checks are what a painter can rely on: the phase moves
// during a turn and ends at idle, the token counters only grow, the snapshot a caller
// polls (state()) agrees with the one that was pushed, and a wish shows up in it.
#include "support.h"

int main(int argc, char** argv) {
    ex::Checks c;
    const std::filesystem::path ws = ex::tmpDir("projv_state_goal");

    projv::HarnessConfig cfg =
        ex::config(ws, argc, argv, [](const auto&) { return projv::TestReply("a short answer"); });
    projv::Harness h(cfg);
    c.check(h.ok(), "harness initialized");

    int pushes = 0;
    bool sawIdle = false;
    int lastC = -1;
    bool monotonic = true;
    h.onState = [&](const projv::HarnessState& s) {
        ++pushes;
        if (s.phase == "idle") sawIdle = true;
        if (lastC >= 0 && s.completionTokens < lastC) monotonic = false;
        lastC = s.completionTokens;
    };

    h.ask("hello");
    c.check(pushes > 0, "the state was pushed at least once");
    c.check(sawIdle, "a finished turn reports idle");
    c.check(monotonic, "token counters never go backwards");
    c.check(h.state().phase == "idle", "state() agrees: idle after the turn");
    c.check(h.state().busy == false, "state() agrees: not busy");
    c.check(h.state().activity.find('\n') == std::string::npos, "activity is one line");

    // A checklist is part of the snapshot, not a second query. The model writes one with
    // two items still open out of three, and the counters must say so -- they read the
    // TODO data, not whatever the UI happens to show.
    projv::HarnessConfig withTodo = ex::config(ws, argc, argv, [](const auto& msgs) {
        projv::TestReply r;
        if (ex::rounds(msgs) == 0) {
            r.text = "planning";
            r.calls.push_back(
                {"update_todo", std::string("{\"action\":\"init\",\"tasks\":") +
                                    ex::json("Tasks:\n- [x] done\n- [ ] open\n- [*] running") +
                                    "}"});
        } else {
            r.text = "noted";
        }
        return r;
    });
    projv::Harness t(withTodo);
    t.ask("make a plan");
    const projv::HarnessState s = t.state();
    c.check(s.todoTotal == 3, "the snapshot counts three checklist items");
    c.check(s.todoOpen == 2, "and two of them are still open");
    c.check(!s.wishActive, "no wish is active in a plain session");
    return c.exitCode("state_goal");
}
