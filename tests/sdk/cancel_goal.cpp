// goal: cancel reaches everything, and ask() still returns (design 02, 3.9).
//
// One call has to do three things at once: stop the model turn, kill the child process a
// tool is waiting on, and let the caller get back what was already produced. The proof
// here is a shell command that would sleep past the cancel, plus a response that never
// comes: after cancel() the call returns, the turn is marked failed, and the harness is
// idle again.
//
// No key needed: the fake model asks for a slow command on round 1 and the cancel lands
// while it runs.
#include "support.h"

#include <chrono>
#include <thread>

int main(int argc, char** argv) {
    ex::Checks c;
    const std::filesystem::path ws = ex::tmpDir("projv_cancel_goal");

    projv::HarnessConfig cfg = ex::config(ws, argc, argv, [](const auto& msgs) {
        projv::TestReply r;
        if (ex::rounds(msgs) == 0) {
            r.text = "sleeping";
            r.calls.push_back({"exec_shell", std::string("{\"command\":") +
                                                 ex::json("cmd /c ping -n 30 127.0.0.1 >nul") +
                                                 "}"});
        } else {
            r.text = "afterwards";
        }
        return r;
    });
    projv::Harness h(cfg);
    c.check(h.ok(), "harness initialized");

    int cancels = 0;
    h.onEvent = [&](const projv::Event& e) {
        if (e.kind == projv::EventKind::ToolCall) {
            // The command is running now: cancel from another thread, exactly like Esc.
            std::thread([&] {
                std::this_thread::sleep_for(std::chrono::milliseconds(300));
                ++cancels;
                h.cancel();
            }).detach();
        }
    };

    const auto started = std::chrono::steady_clock::now();
    h.ask("run a 30 second command");
    const auto took = std::chrono::duration_cast<std::chrono::seconds>(
                          std::chrono::steady_clock::now() - started)
                          .count();

    c.check(cancels == 1, "cancel() was called once");
    c.check(took < 20, "the turn returned instead of waiting out the command");
    c.check(!h.isBusy(), "the harness is idle after a cancel");
    c.check(h.state().phase == "idle", "and its state says idle");

    // A cancelled harness is still usable: the next turn runs normally.
    const std::string after = h.ask("are you there?");
    c.check(!after.empty(), "a turn after a cancel still answers");
    return c.exitCode("cancel_goal");
}
