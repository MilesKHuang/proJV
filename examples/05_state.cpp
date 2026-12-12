// demo: a status line -- one snapshot, pushed when it changes.
//
// A host paints this; it does not assemble it from five getters. The same value is
// available synchronously through state() for a caller that would rather poll.
//
//   build/examples/Release/state
#include <projv/sdk.h>

#include <cstdio>

int main() {
    projv::Harness h(projv::demoConfig());
    h.onState = [](const projv::HarnessState& s) {
        std::printf("   %-9s %-20s %d+%d tok  todo %d/%d  wish=%d\n", s.phase.c_str(),
                    s.activity.c_str(), s.promptTokens, s.completionTokens, s.todoOpen,
                    s.todoTotal, s.wishActive ? 1 : 0);
    };
    h.ask("what is this project?");
    std::printf("   after the turn: phase=%s busy=%d turns=%d\n", h.state().phase.c_str(),
                h.state().busy ? 1 : 0, h.turns());
}
