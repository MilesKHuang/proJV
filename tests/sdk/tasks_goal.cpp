// goal: a background task that finishes while idle reports itself (design 02, 3.7).
//
// This is the gap 01 left open: the front-ends called wakeForFinishedTasks() from their
// frame loop, so a library host with no frame loop never got the report. The SDK's pump
// is now the caller, and the check is the absence of a second user message: the report
// turn must start on its own.
//
// No key needed: the fake model asks for the background command on round 1 and has
// nothing to add on round 2 -- the report turn is the engine's, not the model's.
#include "support.h"

#include <chrono>
#include <thread>

int main(int argc, char** argv) {
    ex::Checks c;
    const std::filesystem::path ws = ex::tmpDir("projv_tasks_goal");

    projv::HarnessConfig cfg = ex::config(ws, argc, argv, [](const auto& msgs) {
        projv::TestReply r;
        if (ex::rounds(msgs) == 0) {
            r.text = "starting it in the background";
            r.calls.push_back({"exec_shell", std::string("{\"command\":") +
                                                 ex::json("cmd /c echo bg-goal") +
                                                 ",\"background\":true}"});
        } else {
            r.text = "noted";
        }
        return r;
    });
    projv::Harness h(cfg);
    c.check(h.ok(), "harness initialized");

    int notices = 0;
    int taskEvents = 0;
    h.onTask = [&](const projv::TaskState&) { ++taskEvents; };
    h.onNotice = [&](const std::string&) { ++notices; };

    h.ask("start a background command");
    c.check(h.tasks().size() == 1, "the background task is tracked");

    // Nothing else is sent from here: the pump polls for a finished task on its own
    // (one look every 200 ms), so the report turn arrives without a new message.
    for (int i = 0; i < 100 && h.turns() < 2; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    h.waitIdle();
    c.check(h.tasks().size() == 1, "still one task, not a new one");
    c.check(notices >= 1 || taskEvents >= 1,
            "the finished task was reported without a new message");
    c.check(h.turns() >= 2, "the report was a turn of its own");
    return c.exitCode("tasks_goal");
}
