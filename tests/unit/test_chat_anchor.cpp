// The waterfall's invariant, pinned: loading older messages must not move what you see.
//
// This is the arithmetic the studio's chat area uses instead of ImGui's child scroll. It is
// a pure function test, so it runs in milliseconds and needs no window: if the anchor moves
// here, it will move on screen.
#include "doctest/doctest.h"

#include "view/chat_anchor.h"

#include <cstddef>
#include <vector>

using chat_anchor::Anchor;
using chat_anchor::Row;

namespace {

// A list of rows, each `h` tall, laid out from the first one ever loaded.
std::vector<Row> stack_of(int count, float h, int already = 0) {
    std::vector<Row> rows;
    float y = 0.0f;
    for (int i = 0; i < count; ++i) {
        rows.push_back(Row{y, h});
        y += h;
    }
    (void)already;
    return rows;
}

// What the reader would see at this offset: which row starts the viewport and where.
float screenYOf(const std::vector<Row>& rows, const Anchor& a) {
    return rows[static_cast<size_t>(a.index)].y - rows[static_cast<size_t>(a.index)].y;
}

} // namespace

TEST_CASE("chat anchor: the row under the viewport top is found, and clamped") {
    const auto rows = stack_of(10, 20.0f); // y = 0, 20, 40, ...
    CHECK(chat_anchor::anchorAt(rows, 0.0f).index == 0);
    CHECK(chat_anchor::anchorAt(rows, 5.0f).index == 0);
    CHECK(chat_anchor::anchorAt(rows, 25.0f).index == 1);
    CHECK(chat_anchor::anchorAt(rows, 25.0f).within == doctest::Approx(5.0f));
    CHECK(chat_anchor::anchorAt(rows, 1e6f).index == 9); // clamped, never past the end
    CHECK(chat_anchor::anchorAt({}, 10.0f).index == -1);
}

TEST_CASE("chat anchor: prepending a page keeps the reader's row exactly where it was") {
    const auto before = stack_of(50, 30.0f);
    const float scroll = 400.0f;
    const Anchor anchor = chat_anchor::anchorAt(before, scroll);
    REQUIRE(anchor.index >= 0);

    // The page arrives ABOVE: 40 rows of height 25 before everything that was there.
    constexpr int kPage = 40;
    constexpr float kPageRow = 25.0f;
    std::vector<Row> after;
    float y = 0.0f;
    for (int i = 0; i < kPage; ++i) {
        after.push_back(Row{y, kPageRow});
        y += kPageRow;
    }
    for (const Row& r : before) {
        after.push_back(Row{y, r.h});
        y += r.h;
    }

    const float newScroll = chat_anchor::scrollFor(after, anchor, kPage);

    // The invariant: the anchor's screen position is unchanged.
    const float screenBefore = before[static_cast<size_t>(anchor.index)].y - scroll + anchor.within;
    const float screenAfter =
        after[static_cast<size_t>(anchor.index + kPage)].y - newScroll + anchor.within;
    CHECK(screenAfter == doctest::Approx(screenBefore).epsilon(0.001));

    // And the offset grew by exactly the prepended page's height -- no double counting.
    CHECK(newScroll - scroll == doctest::Approx(kPage * kPageRow));
}

TEST_CASE("chat anchor: an empty list before and after does not produce a negative offset") {
    const Anchor anchor = chat_anchor::anchorAt({}, 0.0f);
    CHECK(chat_anchor::scrollFor({}, anchor, 0) == 0.0f);
}
