// The platform hooks (design 07): the host's per-turn write veto and packaged
// read-only resources, plus the memoryPrompt field (design 08 M0) that rides
// along with them.
//
// What is pinned here is the boundary, not the plumbing:
//   * the veto is asked only for writes that already passed the roots, and a
//     refusal is the usual __WORKSPACE_VIOLATION__ text;
//   * the veto is PER THREAD -- installed for one turn, gone on every exit path,
//     so a second harness on another thread never sees this one's rules;
//   * memoryPrompt replaces the block header and nothing else: same schema, same
//     caps, and the default text byte-for-byte when it is empty.
#include "doctest.h"

#include "core/context/asset_reader.h"
#include "core/context/memory.h"
#include "core/tool/tool_paths.h"

#include <stdexcept>
#include <thread>

namespace {

ToolPaths oneRoot() {
    return ToolPaths("/tmp/ws-hook");
}

} // namespace

TEST_CASE("host write hook: absent means the roots alone decide") {
    clearHostWriteHook();
    ToolPaths p = oneRoot();
    std::string out;
    CHECK(hostWriteAllowed("/tmp/ws-hook/a.txt"));
    CHECK(p.resolve("/tmp/ws-hook/a.txt", true, out).empty());
}

TEST_CASE("host write hook: a veto refuses the write but never the read") {
    ToolPaths p = oneRoot();
    std::string out;
    setHostWriteHook(
        [&](const std::string& path) { return path.find("ok.txt") != std::string::npos; });

    CHECK(hostWriteAllowed("/tmp/ws-hook/ok.txt"));
    CHECK(p.resolve("/tmp/ws-hook/ok.txt", true, out).empty());

    const std::string refused = p.resolve("/tmp/ws-hook/no.txt", true, out);
    CHECK(refused.rfind(kWorkspaceViolationPrefix, 0) == 0);
    CHECK(refused.find("refused by the host") != std::string::npos);

    // The veto is a WRITE rule: the same path is still readable.
    CHECK(p.resolve("/tmp/ws-hook/no.txt", false, out).empty());
    clearHostWriteHook();
}

TEST_CASE("host write hook: clearing restores the roots' answer") {
    ToolPaths p = oneRoot();
    std::string out;
    setHostWriteHook([](const std::string&) { return false; });
    CHECK_FALSE(p.resolve("/tmp/ws-hook/a.txt", true, out).empty());
    clearHostWriteHook();
    CHECK(p.resolve("/tmp/ws-hook/a.txt", true, out).empty());
}

TEST_CASE("host write hook: a hook that throws is a refusal, not a crash") {
    setHostWriteHook([](const std::string&) -> bool { throw std::runtime_error("boom"); });
    CHECK_FALSE(hostWriteAllowed("/tmp/ws-hook/a.txt"));
    clearHostWriteHook();
    CHECK(hostWriteAllowed("/tmp/ws-hook/a.txt"));
}

TEST_CASE("host write hook: per thread, the hook stays on the thread that set it") {
    clearHostWriteHook();
    bool sawVetoOnThread = false;
    std::thread worker([&] {
        setHostWriteHook([](const std::string&) { return false; });
        sawVetoOnThread = !hostWriteAllowed("/tmp/ws-hook/a.txt");
        clearHostWriteHook();
    });
    worker.join();
    CHECK(sawVetoOnThread);
    // The main thread never saw the worker's rule.
    CHECK(hostWriteAllowed("/tmp/ws-hook/a.txt"));
}

TEST_CASE("memory block: empty prompt keeps the built-in header byte for byte") {
    const std::string file = "# Memory\n\n## Profile\n- likes tea\n\n## Doing\n\n## Achievement\n";
    const std::string withDefault = memory::buildBlockFromText(file);
    const std::string withEmpty = memory::buildBlockFromText(file, "");
    CHECK(withDefault == withEmpty);
    CHECK(withDefault.rfind("[MEMORY] Long-term memory of this user", 0) == 0);
}

TEST_CASE("memory block: a custom prompt replaces the header and keeps the sections") {
    const std::string file = "# Memory\n\n## Profile\n- likes tea\n\n## Doing\n\n## Achievement\n";
    const std::string block = memory::buildBlockFromText(file, "[MEMORY] HOST TEXT");
    CHECK(block.rfind("[MEMORY] HOST TEXT\n", 0) == 0);
    CHECK(block.find("Long-term memory of this user") == std::string::npos);
    CHECK(block.find("## Profile\n- likes tea\n") != std::string::npos);
    // The size caps still apply to a custom prompt: 12 profile items stay 10.
    std::string many = "# Memory\n\n## Profile\n";
    for (int i = 0; i < 12; ++i)
        many += "- item " + std::to_string(i) + "\n";
    const std::string trimmed = memory::buildBlockFromText(many, "[MEMORY] HOST TEXT");
    CHECK(trimmed.find("item 0") == std::string::npos);
    CHECK(trimmed.find("item 11") != std::string::npos);
    CHECK(trimmed.find("trimmed to the size cap: 2") != std::string::npos);
}

TEST_CASE("memory block: empty memory keeps the built-in header absent, a host prompt is shown") {
    // Built-in header (no host prompt): an empty memory file is no block, unchanged.
    CHECK(memory::buildBlockFromText("", "").empty());
    CHECK(memory::buildBlockFromText("# Memory\n\n## Profile\n", "").empty());
    // A HOST prompt is the instruction on what to record: it is shown even while
    // the memory has no items yet -- with no empty sections following it.
    CHECK(memory::buildBlockFromText("", "[MEMORY] HOST TEXT") == "[MEMORY] HOST TEXT\n");
    CHECK(memory::buildBlockFromText("# Memory\n\n## Profile\n", "[MEMORY] HOST TEXT") ==
          "[MEMORY] HOST TEXT\n");
}

TEST_CASE("asset reader: no reader installed means nothing is served") {
    asset_reader::set({});
    CHECK_FALSE(asset_reader::active());
    CHECK(asset_reader::read("prompts/assistant.md").empty());
    CHECK(asset_reader::list("prompts/").empty());
}

TEST_CASE("asset reader: read returns the host's bytes and a trailing slash lists") {
    asset_reader::set([](const std::string& path) -> std::string {
        if (path == "prompts/") return "assistant.md\ncompactor.md\n";
        if (path == "prompts/assistant.md") return "ROLE";
        return "";
    });
    CHECK(asset_reader::active());
    CHECK(asset_reader::read("prompts/assistant.md") == "ROLE");
    CHECK(asset_reader::read("prompts/missing.md").empty());
    const auto names = asset_reader::list("prompts");
    REQUIRE(names.size() == 2);
    CHECK(names[0] == "assistant.md");
    CHECK(names[1] == "compactor.md");
    // A throwing reader is "no resource", not a crash.
    asset_reader::set([](const std::string&) -> std::string { throw std::runtime_error("boom"); });
    CHECK(asset_reader::read("prompts/assistant.md").empty());
    asset_reader::set({});
}
