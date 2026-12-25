// proJV tests -- a read-only turn cannot write (design "Agent factory", §5.5).
//
// `mayWrite` used to be a field nothing read: the read-only helper was safe only
// because its whitelist happened to exclude every write tool. Phase 7 puts the rule
// where the writes actually happen -- the file boundary -- so a write is refused even
// if the tool is reachable.
#include "doctest.h"

#include "core/tool/tool_paths.h"

#include <string>

namespace {

struct ReadOnly {
    explicit ReadOnly(bool on) { setReadOnlyTurn(on); }
    ~ReadOnly() { setReadOnlyTurn(false); }
};

} // namespace

TEST_CASE("paths: a write in a read-only turn is refused at the boundary") {
    ToolPaths paths("D:/work/alpha");
    std::string resolved;

    // A normal turn: the write is allowed and resolves.
    const std::string ok = paths.resolve("out.txt", true, resolved);
    CHECK(ok.empty());
    CHECK_FALSE(resolved.empty());

    {
        ReadOnly ro(true);
        std::string second;
        const std::string refused = paths.resolve("out.txt", true, second);
        CHECK_FALSE(refused.empty());
        CHECK(refused.rfind(kWorkspaceViolationPrefix, 0) == 0);
        const bool saysReadOnly = refused.find("read-only") != std::string::npos;
        CHECK(saysReadOnly);
        CHECK(second.empty());

        // Reading is still allowed: a read-only turn has to be able to look things up.
        std::string read;
        const std::string readErr = paths.resolve("out.txt", false, read);
        CHECK(readErr.empty());
        CHECK_FALSE(read.empty());
    }

    // The flag is scoped: the next turn writes again.
    std::string again;
    CHECK(paths.resolve("out.txt", true, again).empty());
}
