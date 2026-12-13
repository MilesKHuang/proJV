// demo: the context a host hands over -- text, not files.
//
// The role prompt and the fixed blocks are the host's words. The engine owns their
// POSITION (role first, then the blocks, then every per-turn block): that order is what
// keeps the request prefix stable, which is what keeps the cache hit.
//
//   build/examples/Release/context
#include <projv/sdk.h>

#include <cstdio>

int main() {
    projv::HarnessConfig cfg = projv::demoConfig(".");
    cfg.role = "You are terse. Answer in one line, no preamble.";
    cfg.blocks.push_back({"[PROJECT]", "repo: proJV; layout: src/ tests/ docs/"});
    projv::Harness h(cfg);
    std::printf("   %s\n", h.ask("what is this project?").c_str());
}
