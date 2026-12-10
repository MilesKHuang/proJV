// ThemeColors model tests -- verify the 74-field list is complete and JSON round-trips.
#include "doctest.h"

#include "view/theme_colors.h"
#include "view/theme_manager.h"

#include <string>

TEST_CASE("theme_colors: field list is complete (74 fields)") {
    // The legacy ThemeColors had 74 color fields. If this changes, the migration
    // dropped or added a field -- investigate rather than silently updating.
    CHECK(themeColorFields().size() == 74);
}

TEST_CASE("theme_colors: JSON round-trip preserves all fields") {
    auto obs = ThemeColors::obsidian();
    std::string json = obs.toJson();
    auto parsed = ThemeColors::fromJson(json);

    CHECK(parsed.name == obs.name);
    CHECK(parsed.author == obs.author);
    for (const auto& f : themeColorFields()) {
        INFO(f.name);
        CHECK(parsed.*f.member == obs.*f.member);
    }
}

TEST_CASE("theme_colors: light theme name") {
    CHECK(ThemeColors::light().name == "Light");
}

TEST_CASE("theme_colors: fromJson falls back for missing fields") {
    ThemeColors tc = ThemeColors::fromJson(R"({"name":"X","colors":{}})");
    CHECK(tc.name == "X");
    // Missing fields keep the Obsidian default.
    CHECK(tc.windowBg == ThemeColors::obsidian().windowBg);
}

// ---- the theme fade ------------------------------------------------------

TEST_CASE("theme: an animated switch blends what is DISPLAYED over the frames given") {
    // The studio asks for this on every theme pick (a whole-window repaint in one frame
    // reads as a flicker). The contract has two halves: what is DRAWN lags by `frames`,
    // and what the theme IS changes at once -- the colour editor reads the second.
    ThemeManager& tm = ThemeManager::instance();
    REQUIRE(tm.switchTo("Obsidian"));
    const std::string from = tm.current().windowBg;
    const std::string to = tm.colorsOf("Light").windowBg;
    REQUIRE(from != to);

    REQUIRE(tm.animateTo("Light", 4));
    // Frame 0 after the call: still showing where the window already was; the theme
    // itself is already the chosen one.
    CHECK(tm.displayed().windowBg == from);
    CHECK(tm.current().windowBg == to);
    tm.tickFade();
    tm.tickFade();
    const std::string mid = tm.displayed().windowBg;
    CHECK(mid != from);
    CHECK(mid != to);
    tm.tickFade();
    tm.tickFade();
    CHECK(tm.displayed().windowBg == to);

    // The instant path is what the TUI uses: one call, no ticks, no stale colours.
    REQUIRE(tm.switchTo("Obsidian"));
    CHECK(tm.displayed().windowBg == from);
}

TEST_CASE("theme: an edit applies at once and ends any fade in progress") {
    // The bug this pins: the editor fills its hex box from current(). When current()
    // briefly meant "what is drawn", picking a theme then pressing Apply/Save wrote a
    // MID-BLEND colour into the theme -- the panel changed colour under the click and
    // the saved theme was no longer the one on the card.
    ThemeManager& tm = ThemeManager::instance();
    REQUIRE(tm.switchTo("Obsidian"));
    const std::string obsidian = tm.current().windowBg;
    REQUIRE(tm.animateTo("Light", 4));
    tm.tickFade();
    tm.tickFade();
    CHECK(tm.displayed().windowBg != obsidian); // a fade really is running

    ThemeColors edited = tm.current();
    edited.windowBg = "#123456";
    tm.applyCustom(edited);
    CHECK(tm.current().windowBg == "#123456");
    CHECK(tm.displayed().windowBg == "#123456"); // no leftover blend
    // Leave the singleton on a stock theme for the other cases in this file.
    REQUIRE(tm.switchTo("Obsidian"));
}
