// stream -- see the turn while it runs instead of waiting for the whole answer.
//
// onEvent fires on the turn thread; print and return, do not block there.
#include <projv/sdk.h>

#include <cstdio>

int main(int argc, char** argv) {
    projv::HarnessConfig cfg = projv::demoConfig(".", argc > 1 ? argv[1] : "");
    cfg.stream = true;

    projv::Harness h(cfg);
    h.onEvent = [](const projv::Event& e) {
        if (e.kind == projv::EventKind::TextDelta) std::fputs(e.text.c_str(), stdout);
        if (e.kind == projv::EventKind::ToolCall)
            std::printf("\n[tool] %s\n", e.name.c_str());
    };
    h.ask("List the files in this directory and say what the project is.");
}
