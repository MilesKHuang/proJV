// proJV tests -- the three draggable sizes of the studio chrome (design 08.7 §4).
//
// ImGui-free on purpose: the geometry used to live inside computeFrame, which no
// test can call, and the results were three sizes nobody could move. The read path
// and the drag path now call these same functions, so "what a drag stops at" and
// "what a resize respects" is one rule instead of two.
#include "doctest.h"

#include "studio/design/chrome.h"

using namespace studio::chrome;

namespace {
bool near(float a, float b) {
    const float d = a - b;
    return d < 0.01f && d > -0.01f;
}
} // namespace

TEST_CASE("chrome: the left column keeps its old default and both limits") {
    CHECK(leftWidth(false, 1200.0f, kLeftDefaultFrac, 1.0f) == 0.0f); // collapsed
    // 26% of 1200 is 312, below the 340 floor: the floor wins, as it always did.
    CHECK(near(leftWidth(true, 1200.0f, kLeftDefaultFrac, 1.0f), 340.0f));
    CHECK(near(leftWidth(true, 2000.0f, kLeftDefaultFrac, 1.0f), 520.0f));
    // A dragged 95% is capped at 40% of the content width.
    CHECK(near(leftWidth(true, 2000.0f, 0.95f, 1.0f), 800.0f));
    // A window smaller than the floor: the chat keeps 240 px, the floor yields.
    CHECK(near(leftWidth(true, 400.0f, kLeftDefaultFrac, 1.0f), 160.0f));
}

TEST_CASE("chrome: the dock is pixels, floored and capped, and zero means the tokens") {
    CHECK(dockWidth(false, 300.0f, 1200.0f, 1.0f) == 0.0f);
    CHECK(near(dockWidth(true, 300.0f, 1200.0f, 1.0f), 300.0f));
    CHECK(near(dockWidth(true, 10.0f, 1200.0f, 1.0f), kDockMinPx));
    CHECK(near(dockWidth(true, 5000.0f, 1200.0f, 1.0f), 600.0f)); // 50% cap
}

TEST_CASE("chrome: the sessions panel is clamped between a few rows and 45%") {
    CHECK(sessionsHeight(0.0f, 0.5f, 40.0f, 1.0f) == 0.0f);
    // 50% of 600 = 300, capped at 45%.
    CHECK(near(sessionsHeight(600.0f, 0.5f, 40.0f, 1.0f), 270.0f));
    // 10% = 60 px, below four rows.
    CHECK(near(sessionsHeight(600.0f, 0.1f, 40.0f, 1.0f), 160.0f));
    CHECK(near(sessionsHeight(600.0f, 0.3f, 40.0f, 1.0f), 180.0f));
}

TEST_CASE("chrome: a drag moves a size and stops exactly at the limit") {
    // Right grows the left column, 1:1 in pixels.
    CHECK(near(dragLeftWidth(0.26f, 100.0f, 1200.0f, 1.0f), 0.26f + 100.0f / 1200.0f));
    // Dragging far left stops at the floor (340 / 1200), not at zero.
    CHECK(near(dragLeftWidth(0.26f, -500.0f, 1200.0f, 1.0f), 340.0f / 1200.0f));
    // The dock's handle is on its left edge: dragging left widens it.
    CHECK(near(dragDockWidth(300.0f, -100.0f, 1200.0f, 1.0f), 400.0f));
    CHECK(near(dragDockWidth(300.0f, 500.0f, 1200.0f, 1.0f), kDockMinPx));
    // Down grows the sessions panel, up stops at four rows.
    CHECK(near(dragSessionsShare(0.20f, 60.0f, 600.0f, 40.0f, 1.0f), 0.30f));
    CHECK(near(dragSessionsShare(0.20f, -300.0f, 600.0f, 40.0f, 1.0f),
               kSessionsMinRows * 40.0f / 600.0f));
}

TEST_CASE("chrome: the DPI factor scales the pixel floors, not the fractions") {
    CHECK(near(leftWidth(true, 3000.0f, 0.10f, 2.0f), 680.0f)); // 2 * 340
    CHECK(near(dragLeftWidth(0.26f, -9999.0f, 3000.0f, 2.0f), 680.0f / 3000.0f));
}
