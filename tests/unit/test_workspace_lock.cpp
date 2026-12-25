// proJV tests -- the workspace lock (design "Agent factory", §5.7).
//
// Two agents in the same workspace can build and delete at the same moment; neither
// tool can see the other. The lock is one mutex per workspace, taken only by
// destructive and build/test commands, so the test pins the two properties that make
// it safe to have: same workspace -> same mutex, different workspace -> different
// mutex, and the classification that decides who takes it.
#include "doctest.h"

#include "core/tool/workspace_lock.h"

#include <string>

TEST_CASE("workspace lock: one mutex per workspace, and only for commands that need it") {
    // Identity, not timing: the same workspace must hand out one mutex (otherwise two
    // agents in one folder would never serialise), and two workspaces must not share
    // one (otherwise a pane would block an unrelated pane).
    std::mutex& a1 = workspace_lock::forWorkspace("D:/work/alpha");
    std::mutex& a2 = workspace_lock::forWorkspace("D:/work/alpha");
    std::mutex& b1 = workspace_lock::forWorkspace("D:/work/beta");
    const bool sameForSameWorkspace = &a1 == &a2;
    CHECK(sameForSameWorkspace);
    const bool differentForDifferent = &a1 != &b1;
    CHECK(differentForDifferent);

    // Destructive commands serialise...
    const bool removes = workspace_lock::needsWorkspaceLock("rm -rf build");
    CHECK(removes);
    // ...build and test commands do too: they rewrite the same output tree.
    const bool builds = workspace_lock::needsWorkspaceLock("cmake --build build");
    CHECK(builds);
    const bool tests = workspace_lock::needsWorkspaceLock("ctest -C Release");
    CHECK(tests);
    // ...and looking around does not: a read-only command must never wait.
    const bool greps = workspace_lock::needsWorkspaceLock("grep -rn TODO src");
    CHECK_FALSE(greps);
    const bool lists = workspace_lock::needsWorkspaceLock("ls -la");
    CHECK_FALSE(lists);
    // A command the classifier refuses outright never reaches the lock.
    const bool refused = workspace_lock::needsWorkspaceLock("format C:");
    CHECK_FALSE(refused);
}

TEST_CASE("workspace lock: acquiring twice sequentially is fine, and the guard releases") {
    {
        std::unique_lock<std::mutex> first = workspace_lock::acquire("D:/work/gamma");
        const bool held = first.owns_lock();
        CHECK(held);
    }
    // The guard released it, so the next one in the same thread does not deadlock.
    std::unique_lock<std::mutex> second = workspace_lock::acquire("D:/work/gamma");
    const bool heldAgain = second.owns_lock();
    CHECK(heldAgain);
}
