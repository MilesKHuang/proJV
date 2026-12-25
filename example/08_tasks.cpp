// demo: a background task reports itself, with no further message from you.
//
// The engine needs a turn to land its report in. The SDK's pump is the one that knows
// "nothing else is going on", so it starts that turn -- a host never has to poll a
// frame loop to find out that a build finished.
//
//   build/examples/Release/tasks            # no key: a scripted model starts the task
//   build/examples/Release/tasks sk-...     # same program, real API
#include <projv/sdk.h>

#include <chrono>
#include <cstdio>
#include <thread>

int main(int argc, char** argv) {
    projv::HarnessConfig cfg = projv::demoConfig(".", argc > 1 ? argv[1] : "");
    if (argc <= 1) {
        cfg.testResponder = [](const std::vector<projv::TestMessage>& msgs) {
            size_t round = 0;
            for (const auto& m : msgs)
                if (m.role == "assistant") ++round;
            projv::TestReply r;
            if (round == 0) {
                r.text = "starting it";
                r.calls.push_back(
                    {"exec_shell", R"({"command":"cmd /c echo demo","background":true})"});
            } else {
                r.text = "noted";
            }
            return r;
        };
    }
    projv::Harness h(cfg);
    h.onTask = [](const projv::TaskState& t) {
        std::printf("   [bg#%d] %s exit=%d %.40s\n", t.id, t.state.c_str(), t.exitCode,
                    t.command.c_str());
    };
    h.ask("run a shell command in the background, then tell me when it is done");
    // Nothing else is sent: the report turn starts on its own, within ~200 ms.
    for (int i = 0; i < 50 && h.turns() < 2; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    for (const projv::TaskState& t : h.tasks())
        std::printf("   task dump: bg#%d %s\n", t.id, t.state.c_str());
}
