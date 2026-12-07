// P0: projv_files/memory.md -- the one cross-session memory file.
//
// The rule under test is the one that keeps the file useful instead of a second
// copy of the codebase: profile / doing / achievement only, one line per item,
// hard caps, oldest dropped first, and a [MEMORY] block that is byte-stable for
// an unchanged file (a block that changes every turn breaks the KV prefix cache).
#include "doctest.h"

#include "tools/agent/memory_tool.h"

#include <string>

namespace {

// One 3-byte UTF-8 code point, built from bytes so this file stays ASCII.
std::string wideChar() { return std::string("\xE4\xB8\xAD"); }

size_t codePoints(const std::string& s) {
    size_t n = 0;
    for (unsigned char c : s) {
        if ((c & 0xC0) != 0x80) ++n;
    }
    return n;
}

std::string seeded() {
    return "# Memory\n\n## Profile\n\n## Doing\n\n## Achievement\n";
}

bool has(const std::string& hay, const std::string& needle) {
    return hay.find(needle) != std::string::npos;
}

} // namespace

TEST_CASE("memory: an empty file produces no block at all") {
    CHECK(memory::buildBlockFromText("").empty());
    // Seeded skeleton, no items: still nothing to inject. A fresh install must
    // send exactly the bytes it sent before this feature existed.
    CHECK(memory::buildBlockFromText(seeded()).empty());
}

TEST_CASE("memory: append lands in its own section and nowhere else") {
    int pruned = 0;
    std::string err;
    const std::string text = memory::applyUpdate(seeded(), "profile", "append",
                                                 "prefers C++ and a terminal workflow", pruned, err);
    REQUIRE(err.empty());
    CHECK(pruned == 0);
    CHECK(has(text, "## Profile\n- prefers C++ and a terminal workflow\n"));
    // The other two sections stay empty.
    CHECK(has(text, "## Doing\n\n## Achievement"));

    const std::string block = memory::buildBlockFromText(text);
    CHECK(has(block, "[MEMORY]"));
    CHECK(has(block, "Never project architecture or file lists"));
    CHECK(has(block, "- prefers C++ and a terminal workflow"));
    // The block is not the file: the title heading is not repeated inside it.
    CHECK_FALSE(has(block, "# Memory"));
    // Sections with no items are omitted from the block, unlike the file.
    CHECK_FALSE(has(block, "## Doing"));
}

TEST_CASE("memory: replace rewrites one section, keeps the others") {
    int pruned = 0;
    std::string err;
    std::string text = memory::applyUpdate(seeded(), "doing", "append", "2026-12-04 projA: auth done",
                                           pruned, err);
    text = memory::applyUpdate(text, "profile", "append", "Chinese; UTC+8", pruned, err);
    REQUIRE(err.empty());
    // A "- " prefix in the argument is not duplicated into the file.
    text = memory::applyUpdate(text, "doing", "replace", "- shorter line\n- next: refresh token",
                               pruned, err);
    REQUIRE(err.empty());
    CHECK(has(text, "## Doing\n- shorter line\n- next: refresh token\n"));
    CHECK_FALSE(has(text, "auth done"));
    CHECK(has(text, "- Chinese; UTC+8"));
}

TEST_CASE("memory: the oldest item is dropped when a section is full") {
    int pruned = 0;
    std::string err;
    std::string text = seeded();
    for (int i = 0; i <= static_cast<int>(memory::kMaxDoing); ++i) { // one too many
        text = memory::applyUpdate(text, "doing", "append", "item " + std::to_string(i), pruned, err);
        REQUIRE(err.empty());
    }
    CHECK(pruned == 1);
    // Append pushes to the end, so the FIRST item is the one that went.
    CHECK_FALSE(has(text, "- item 0\n"));
    CHECK(has(text, "- item 1\n"));
    CHECK(has(text, "- item 7\n"));
    CHECK(memory::buildBlockFromText(text).find("item 7") != std::string::npos);
}

TEST_CASE("memory: one item is capped at 120 code points, never split mid-character") {
    std::string long_item;
    for (int i = 0; i < 200; ++i) long_item += wideChar();
    CHECK(codePoints(long_item) == 200);

    int pruned = 0;
    std::string err;
    std::string text =
        memory::applyUpdate(seeded(), "achievement", "append", long_item, pruned, err);
    REQUIRE(err.empty());

    const std::string block = memory::buildBlockFromText(text);
    const size_t at = block.find("- ");
    REQUIRE(at != std::string::npos);
    const size_t end = block.find('\n', at);
    const std::string item = block.substr(at + 2, end - at - 2);
    CHECK(codePoints(item) <= memory::kMaxItemChars);
    // Cut on a character boundary: the part before the ellipsis is whole
    // characters (3 bytes each for this character).
    REQUIRE(item.size() > 3);
    CHECK(item.substr(item.size() - 3) == "...");
    CHECK((item.size() - 3) % 3 == 0);
}

TEST_CASE("memory: a newline in one item is flattened, so the file stays one line per item") {
    int pruned = 0;
    std::string err;
    const std::string text = memory::applyUpdate(seeded(), "doing", "append",
                                                 "2026-12-04 projA:\ndid the thing\tnow", pruned,
                                                 err);
    REQUIRE(err.empty());
    CHECK(has(text, "- 2026-12-04 projA: did the thing now"));
    CHECK_FALSE(has(text, "- 2026-12-04 projA: did the thing\n"));
}

TEST_CASE("memory: a bad section or action changes nothing and says why") {
    int pruned = 0;
    std::string err;
    const std::string before = seeded();
    CHECK(memory::applyUpdate(before, "architecture", "append", "x", pruned, err) == before);
    CHECK(has(err, "section must be"));
    err.clear();
    CHECK(memory::applyUpdate(before, "doing", "delete", "x", pruned, err) == before);
    CHECK(has(err, "action must be"));
    err.clear();
    CHECK(memory::applyUpdate(before, "doing", "replace", "\n\n  \n", pruned, err) == before);
    CHECK(has(err, "replace needs"));
}

TEST_CASE("memory: the block is byte-identical for the same file") {
    int pruned = 0;
    std::string err;
    std::string text = memory::applyUpdate(seeded(), "profile", "append", "Chinese; UTC+8", pruned,
                                           err);
    text = memory::applyUpdate(text, "doing", "append", "2026-12-04 projA: auth done", pruned, err);
    const std::string a = memory::buildBlockFromText(text);
    const std::string b = memory::buildBlockFromText(text);
    CHECK(a == b);
    // And the order is the file's, not a map's: Profile before Doing.
    CHECK(a.find("## Profile") < a.find("## Doing"));
}

TEST_CASE("memory: the total-size cap drops the oldest items instead of growing") {
    // 30 long items: the section caps allow 10 + 7 + 10, and the byte cap still
    // has to win over sixty characters of headings.
    std::string big(110, 'x');
    int pruned = 0;
    std::string err;
    std::string text = seeded();
    for (int i = 0; i < 30; ++i) {
        text = memory::applyUpdate(text, "achievement", "append", big + std::to_string(i), pruned,
                                   err);
        REQUIRE(err.empty());
    }
    CHECK(text.size() <= memory::kMaxFileBytes);
    CHECK(pruned > 0);
    // The newest survived, the oldest did not.
    CHECK(has(text, big + "29"));
    CHECK_FALSE(has(text, big + "0\n"));
}
