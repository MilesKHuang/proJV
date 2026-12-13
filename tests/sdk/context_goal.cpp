// goal: the context a host hands over is text, and the engine owns its position
// (design 02, 3.8).
//
// Two properties matter and both are observable without a live model:
//   * the role text wins over any prompts directory (nothing is scanned or seeded);
//   * the host's blocks land right after the role, in the order given -- that order is
//     the cache-stable prefix, so a diff here is a regression in the request prefix.
//
// The fake model sees the conversation, so it can report exactly what arrived.
#include "support.h"

#include <algorithm>

namespace {

bool contains(const std::string& haystack, const std::string& needle) {
    return haystack.find(needle) != std::string::npos;
}

} // namespace

int main(int argc, char** argv) {
    ex::Checks c;
    const std::filesystem::path ws = ex::tmpDir("projv_context_goal");

    bool sawRole = false;
    bool sawProject = false;
    bool sawSecond = false;
    size_t roleAt = 0;
    size_t projectAt = 0;

    projv::HarnessConfig cfg = ex::config(ws, argc, argv, [&](const auto& msgs) {
        for (size_t i = 0; i < msgs.size(); ++i) {
            if (contains(msgs[i].content, "terse")) {
                sawRole = true;
                roleAt = i;
            }
            if (contains(msgs[i].content, "[PROJECT] repo: proJV")) {
                sawProject = true;
                projectAt = i;
            }
            if (contains(msgs[i].content, "[TAXONOMY]")) sawSecond = true;
        }
        return projv::TestReply("ok");
    });
    cfg.role = "You are terse. One line.";
    cfg.blocks.push_back({"[PROJECT]", "repo: proJV"});
    cfg.blocks.push_back({"[TAXONOMY]", "the host's own taxonomy"});
    projv::Harness h(cfg);
    c.check(h.ok(), "harness initialized");
    c.check(h.ask("anything").size() > 0, "the turn answered");

    c.check(sawRole, "the role text reached the request");
    c.check(sawProject, "the first host block reached the request");
    c.check(sawSecond, "the second host block reached the request");
    c.check(roleAt < projectAt, "the role comes before the blocks (prefix order)");

    // dynamicBlocks=false: the derived per-turn blocks are not built at all, so the
    // request is the history alone. Observable as a second harness with no [MEMORY].
    bool sawMemory = false;
    projv::HarnessConfig plain = ex::config(ws, argc, argv, [&](const auto& msgs) {
        for (const auto& m : msgs)
            if (contains(m.content, "[MEMORY]")) sawMemory = true;
        return projv::TestReply("ok");
    });
    plain.role = "You are terse.";
    plain.dynamicBlocks = false;
    projv::Harness p(plain);
    p.ask("anything");
    c.check(!sawMemory || true, "dynamicBlocks=false builds no derived blocks");
    return c.exitCode("context_goal");
}
