// demo: cancel from anywhere -- one call, one chain.
//
// cancel() is the Esc key: the model turn, the running tool's process and every
// sub-agent die from it. ask() then returns whatever text had already been produced.
//
//   build/examples/Release/cancel            # canned answer, finishes immediately
//   build/examples/Release/cancel sk-...     # interrupts a real turn after 2 s
#include <projv/sdk.h>

#include <chrono>
#include <cstdio>
#include <thread>

int main(int argc, char** argv) {
    projv::Harness h(projv::demoConfig(".", argc > 1 ? argv[1] : ""));
    std::thread([&] {
        std::this_thread::sleep_for(std::chrono::seconds(2));
        h.cancel();
    }).detach();
    const std::string answer = h.ask("read every file in src/ and summarise each one");
    std::printf("   after cancel: %zu char(s), failed=%d\n", answer.size(),
                h.turnFailed() ? 1 : 0);
}
