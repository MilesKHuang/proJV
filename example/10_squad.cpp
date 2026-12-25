// squad -- run an installed multi-agent workflow. listSquads() gives you the identities,
// activate() takes one of those and a topic, and the role narration arrives as events.
//
// With no key only a canned answer comes back, so run this one with a key:
//   squad sk-...      (or copy a squad folder and give it your own topic)
#include <projv/sdk.h>

#include <cstdio>

int main(int argc, char** argv) {
    projv::HarnessConfig cfg = projv::demoConfig(".", argc > 1 ? argv[1] : "");
    // Where the squads are. This repo keeps five in projv_files/squads, so the demo
    // finds them when you run it from the repo root.
    cfg.dirs.squads_dir = "projv_files/squads";

    projv::Harness h(cfg);

    const std::vector<projv::SquadInfo> squads = h.listSquads();
    if (squads.empty())
        return std::puts("no squads found: put one in projv_files/squads/<name>/config.json"), 0;
    for (const auto& s : squads)
        std::printf("installed: %-8s %s\n", s.name.c_str(), s.description.c_str());

    h.onEvent = [](const projv::Event& e) {
        if (e.kind == projv::EventKind::SquadEvent)
            std::printf("\n[%s] %s\n", e.role.c_str(), e.text.c_str());
    };
    h.activate(projv::Func::Squad, squads.front(), "summarise this project in three lines");
    h.waitIdle();
}
