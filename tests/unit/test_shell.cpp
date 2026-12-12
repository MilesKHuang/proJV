// The shell (design 02): the object every host builds on, pinned at its seams.
//
// What matters here is not "does a turn work" -- the SDK goals cover that -- but that the
// shell is a HOST: it owns one harness, it decides the policy an application decides
// (workspace, sessions directory, the resident flag), and it hands the engine's values out
// without ever handing out the engine.
#include "doctest/doctest.h"

#include "core/runtime/session_runtime.h"

#include <filesystem>
#include <string>
#include <vector>

namespace {

namespace fs = std::filesystem;

// A canned model: one short answer, no tools, so a test never needs a key or the network.
projv::TestReply canned(const std::vector<projv::TestMessage>&) {
    return projv::TestReply("a canned answer");
}

fs::path scratch(const char* tag) {
    std::error_code ec;
    const fs::path p = fs::temp_directory_path(ec) / tag;
    fs::remove_all(p, ec);
    fs::create_directories(p, ec);
    return p;
}

SessionRuntime::Options optionsFor(const fs::path& ws) {
    SessionRuntime::Options o;
    o.workspace = ws.string();
    o.sessionsDir = (ws / "sessions").string();
    o.projvRoot = (ws / "projv_files").string();
    o.testResponder = canned; // a shell test must not need an API key
    return o;
}

} // namespace

TEST_CASE("shell: a pane initializes, answers a turn, and offers the engine's values") {
    const fs::path ws = scratch("projv_shell_test");
    SessionRuntime shell(optionsFor(ws));
    REQUIRE(shell.initialize());
    CHECK(shell.workspace() == ws.string());

    // No turn has run: idle, no messages, no todo, no tasks, no wish.
    CHECK(shell.state().phase == "idle");
    CHECK(shell.messagesSince(0).empty());
    CHECK(shell.todo().pending.empty());
    CHECK(shell.tasks().empty());
    CHECK(!shell.wishActive());
    CHECK(shell.pendingApproval().command.empty());

    // One turn in, through the engine's queue.
    CHECK(shell.submit("hello"));
    shell.waitIdle();
    CHECK(!shell.isBusy());
    CHECK(!shell.messagesSince(0).empty());

    // The engine's values, not the engine: no reach-through exists to test, which is the
    // point -- the shell's header names no Agent, no Engine, no mcp::Manager.
    const HarnessState st = shell.state();
    CHECK(st.phase == "idle");
    CHECK(st.windowTokens > 0);

    // A session was created under the directory the SHELL chose.
    CHECK(shell.listSessions().size() >= 1);
    // /undo is on by default here (the app wants it); HarnessConfig defaults it off,\n    // because a library must not copy a working tree unasked -- the shell makes that call.\n    CHECK(shell.snapshotsAvailable());
}
