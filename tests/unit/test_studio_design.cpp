// proJV tests -- the studio's design system (design tokens, layout, text fitting).
//
// These three modules are deliberately ImGui-free, so the geometry the whole GUI
// is built from can be pinned without a GPU, a window or a frame. Every resizing
// bug the old window had ("the bands are a frame behind", "the dock is 36
// characters wide") was a geometry bug; this file is what stops those coming back.
#include "doctest.h"

#include "studio/design/actions.h"
#include "studio/design/agents.h"
#include "studio/design/chrome.h"
#include "studio/design/fit.h"
#include "studio/design/file_tree.h"
#include "studio/design/focus.h"
#include "studio/design/gauges.h"
#include "studio/design/layout.h"
#include "studio/design/path_text.h"
#include "studio/design/tokens.h"
#include "studio/design/toolbar.h"
#include "studio/design/work_clock.h"
#include "platform/system/isystem_stats.h"
#include "view/speaker_slots.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <optional>
#include <set>
#include <string>

using studio::fit::Measure;
using studio::fit::UnitMeasure;
using studio::layout::Node;
using studio::layout::Rect;
using studio::tokens::Metrics;

namespace {

// A fake font: 8 px per ASCII byte at size 16, 16 px per CJK code point. The real
// measurer is ImGui's; these numbers are chosen so every expectation below is an
// exact integer.
float fakeMeasure(const std::string& s, float size = 16.0f) {
    const int cols = studio::fit::displayColumns(s);
    return static_cast<float>(cols) * 8.0f * (size / 16.0f);
}

Measure measurer() {
    return [](const std::string& s) { return fakeMeasure(s); };
}

UnitMeasure unitMeasurer() {
    return [](const std::string& s) { return fakeMeasure(s, 1.0f); };
}

bool near(float a, float b) {
    const float d = a - b;
    return (d < 0.01f && d > -0.01f);
}

} // namespace

// ---- tokens --------------------------------------------------------------

TEST_CASE("tokens: the type ladder is ordered and Body is the reading size") {
    const Metrics m = studio::tokens::build(1.0f);
    const float display = studio::tokens::typePx(m, studio::tokens::Type::Display);
    const float title = studio::tokens::typePx(m, studio::tokens::Type::Title);
    const float heading = studio::tokens::typePx(m, studio::tokens::Type::Heading);
    const float body = studio::tokens::typePx(m, studio::tokens::Type::Body);
    const float small = studio::tokens::typePx(m, studio::tokens::Type::Small);
    const float caption = studio::tokens::typePx(m, studio::tokens::Type::Caption);

    CHECK(display > title);
    CHECK(title > heading);
    CHECK(heading > body);
    CHECK(body > small);
    CHECK(small > caption);
    // Body is the tier a chat message is read at: 16 px at 100%. It was 14.5 in
    // the first pass, which on a 4K panel at 100% was too small to read comfortably.
    CHECK(near(body, 16.0f));
    // The line height leaves room for descenders and for a 4 px leading.
    CHECK(studio::tokens::linePx(m, studio::tokens::Type::Body) > body);
}

TEST_CASE("tokens: every size follows the scale, and no hairline drops below 1 px") {
    for (float scale : {0.75f, 1.0f, 1.25f, 1.5f, 2.0f}) {
        const Metrics m = studio::tokens::build(scale);
        CHECK(near(m.factor, scale));
        CHECK(m.hairline >= 1.0f);
        CHECK(m.controlH > m.line[static_cast<int>(studio::tokens::Type::Body)]);
        // The page margin and the gutter are a 4 px rhythm, never a fraction of one.
        CHECK(m.space[static_cast<int>(studio::tokens::Space::Xs)] >= 0.0f);
        for (int i = 1; i < studio::tokens::kSpaceCount; ++i) {
            CHECK(m.space[i] > m.space[i - 1]);
        }
    }
}

TEST_CASE("tokens: a nonsense scale is clamped instead of producing a zero-size window") {
    const Metrics zero = studio::tokens::build(0.0f);
    CHECK(zero.factor >= 0.5f);
    CHECK(zero.controlH > 0.0f);

    const Metrics huge = studio::tokens::build(12.0f);
    CHECK(huge.factor <= 4.0f);

    const Metrics zoomed = studio::tokens::build(1.0f, 1.5f);
    CHECK(near(zoomed.factor, 1.5f));
    CHECK(zoomed.type[static_cast<int>(studio::tokens::Type::Body)] >
          studio::tokens::typePx(studio::tokens::build(1.0f), studio::tokens::Type::Body));
}

// ---- layout --------------------------------------------------------------

TEST_CASE("layout: a row with a growing child fills its parent") {
    Node root = Node::row(0.0f);
    root.add(Node::none().width(100.0f));
    root.add(Node::none().wGrow(1.0f));
    root.add(Node::none().width(50.0f));
    studio::layout::solve(root, Rect{0.0f, 0.0f, 400.0f, 100.0f});

    CHECK(near(root.children[0].rect.w, 100.0f));
    CHECK(near(root.children[1].rect.w, 250.0f));
    CHECK(near(root.children[2].rect.w, 50.0f));
    CHECK(near(root.children[2].rect.right(), 400.0f));
}

TEST_CASE("layout: padding and gaps are subtracted before the grow share is split") {
    Node root = Node::row(10.0f);
    root.padding(20.0f);
    root.add(Node::none().width(60.0f));
    root.add(Node::none().wGrow(1.0f));
    studio::layout::solve(root, Rect{0.0f, 0.0f, 300.0f, 100.0f});

    // 300 - 2*20 padding - 10 gap - 60 fixed = 190 for the growing child.
    CHECK(near(root.children[0].rect.x, 20.0f));
    CHECK(near(root.children[1].rect.x, 90.0f));
    CHECK(near(root.children[1].rect.w, 190.0f));
}

TEST_CASE("layout: two growing children split the free space by weight") {
    Node root = Node::row(0.0f);
    root.add(Node::none().wGrow(1.0f));
    root.add(Node::none().wGrow(3.0f));
    studio::layout::solve(root, Rect{0.0f, 0.0f, 400.0f, 50.0f});

    CHECK(near(root.children[0].rect.w, 100.0f));
    CHECK(near(root.children[1].rect.w, 300.0f));
}

TEST_CASE("layout: a column stack is placed top to bottom and never overlaps") {
    Node root = Node::col(8.0f);
    root.add(Node::none().height(40.0f));
    root.add(Node::none().hGrow(1.0f));
    root.add(Node::none().height(30.0f));
    studio::layout::solve(root, Rect{0.0f, 0.0f, 500.0f, 200.0f});

    CHECK(near(root.children[0].rect.y, 0.0f));
    CHECK(near(root.children[1].rect.y, 48.0f));
    CHECK(near(root.children[2].rect.y, 48.0f + root.children[1].rect.h + 8.0f));
    CHECK(near(root.children[2].rect.bottom(), 200.0f));
    CHECK(root.children[0].rect.bottom() <= root.children[1].rect.y);
}

TEST_CASE("layout: a percent child takes its share of the parent's inner size") {
    Node root = Node::row(0.0f);
    root.padding(10.0f);
    root.add(Node::none().wPercent(0.25f));
    root.add(Node::none().wPercent(0.75f));
    studio::layout::solve(root, Rect{0.0f, 0.0f, 420.0f, 100.0f});

    CHECK(near(root.children[0].rect.w, 100.0f));
    CHECK(near(root.children[1].rect.w, 300.0f));
}

TEST_CASE("layout: min and max clamp a child instead of letting it overflow") {
    Node root = Node::row(0.0f);
    root.add(Node::none().wGrow(1.0f).maxsize(120.0f, 0.0f));
    root.add(Node::none().wGrow(1.0f));
    studio::layout::solve(root, Rect{0.0f, 0.0f, 400.0f, 60.0f});

    CHECK(near(root.children[0].rect.w, 120.0f));
    CHECK(root.children[1].rect.w >= 279.0f);
}

TEST_CASE("layout: cross-axis stretch fills, start keeps the content size") {
    Node stretched = Node::col(0.0f);
    stretched.add(Node::none().height(20.0f));
    studio::layout::solve(stretched, Rect{0.0f, 0.0f, 300.0f, 100.0f});
    CHECK(near(stretched.children[0].rect.w, 300.0f));

    Node started = Node::col(0.0f);
    started.crossAlign(studio::layout::Align::Start);
    started.add(Node::none().width(80.0f).height(20.0f));
    studio::layout::solve(started, Rect{0.0f, 0.0f, 300.0f, 100.0f});
    CHECK(near(started.children[0].rect.w, 80.0f));
    CHECK(near(started.children[0].rect.x, 0.0f));
}

TEST_CASE("layout: justify places the run and space-between pushes it apart") {
    Node endAligned = Node::row(0.0f);
    endAligned.mainAlign(studio::layout::Justify::End);
    endAligned.add(Node::none().width(50.0f));
    studio::layout::solve(endAligned, Rect{0.0f, 0.0f, 200.0f, 40.0f});
    CHECK(near(endAligned.children[0].rect.x, 150.0f));

    Node spread = Node::row(0.0f);
    spread.mainAlign(studio::layout::Justify::SpaceBetween);
    spread.add(Node::none().width(50.0f));
    spread.add(Node::none().width(50.0f));
    spread.add(Node::none().width(50.0f));
    studio::layout::solve(spread, Rect{0.0f, 0.0f, 250.0f, 40.0f});
    CHECK(near(spread.children[0].rect.x, 0.0f));
    CHECK(near(spread.children[1].rect.x, 100.0f));
    CHECK(near(spread.children[2].rect.x, 200.0f));
}

TEST_CASE("layout: a child never reaches outside its parent") {
    Node inner = Node::row(0.0f);
    inner.add(Node::none().width(100.0f));
    inner.add(Node::none().wGrow(1.0f));
    Node root = Node::col(0.0f);
    root.add(inner.height(30.0f));
    studio::layout::solve(root, Rect{10.0f, 20.0f, 200.0f, 100.0f});

    const Rect& row = root.children[0].rect;
    CHECK(row.x >= 10.0f);
    CHECK(row.right() <= 210.01f);
    CHECK(row.y >= 20.0f);
    CHECK(row.bottom() <= 120.01f);
}

// ---- text fitting --------------------------------------------------------

TEST_CASE("fit: display columns count a CJK glyph as two") {
    CHECK(studio::fit::displayColumns("abc") == 3);
    CHECK(studio::fit::displayColumns("\xe4\xbd\xa0\xe5\xa5\xbd") == 4); // "ni hao"
    CHECK(studio::fit::displayColumns("a\xe4\xbd\xa0") == 3);
    CHECK(studio::fit::displayColumns("") == 0);
}

TEST_CASE("fit: code points are measured whole, never split") {
    const std::string s = "a\xe4\xbd\xa0";
    CHECK(studio::fit::codePointLen(s, 0) == 1);
    CHECK(studio::fit::codePointLen(s, 1) == 3);
    CHECK(studio::fit::decode(s, 1) == 0x4F60u);
}

TEST_CASE("fit: ellipsize returns the text unchanged when it fits") {
    CHECK(studio::fit::ellipsize("Save", 100.0f, measurer()) == "Save");
    CHECK(studio::fit::ellipsize("", 100.0f, measurer()) == "");
}

TEST_CASE("fit: ellipsize cuts on a code point boundary and keeps the marker") {
    // 32 px for "abcd", and 24 px for the marker itself: room for one character.
    const std::string out = studio::fit::ellipsize("abcdefgh", 32.0f, measurer());
    CHECK(out == "a...");
    CHECK(out.substr(out.size() - 3) == "...");
    // A CJK string must not be cut in the middle of a 3-byte sequence.
    const std::string cjk = studio::fit::ellipsize(
        "\xe4\xbd\xa0\xe5\xa5\xbd\xe4\xb8\x96\xe7\x95\x8c", 40.0f, measurer());
    CHECK(studio::fit::displayColumns(cjk) <= 5);
    CHECK(cjk.size() >= 3);
}

TEST_CASE("fit: a box narrower than the marker still shows the marker") {
    CHECK(studio::fit::ellipsize("abcdef", 4.0f, measurer()) == "...");
    CHECK(studio::fit::ellipsize("abcdef", 0.0f, measurer()) == "");
}

TEST_CASE("fit: bestTier picks the largest tier that fits") {
    const float sizes[3] = {32.0f, 16.0f, 8.0f};
    // "abcd" is 4 columns = 0.5 unit per px of font size * 4 = 2 px per 1 px size.
    const UnitMeasure unit = unitMeasurer();
    CHECK(studio::fit::bestTier("abcd", 200.0f, sizes, 3, unit) == 0);
    CHECK(studio::fit::bestTier("abcd", 40.0f, sizes, 3, unit) == 1);
    CHECK(studio::fit::bestTier("abcd", 10.0f, sizes, 3, unit) == 2);
    // Nothing fits: the smallest tier is still the answer, never an out-of-range one.
    CHECK(studio::fit::bestTier("abcd", 1.0f, sizes, 3, unit) == 2);
}

// ---- the multi-line composer --------------------------------------------

TEST_CASE("fit: wrappedRowCount counts the rows a multiline field needs") {
    // The fake face is 8 px per column at 16 px, so a 64 px box holds 8 columns.
    CHECK(studio::fit::wrappedRowCount("", 64.0f, measurer()) == 1);
    CHECK(studio::fit::wrappedRowCount("abcd", 64.0f, measurer()) == 1);
    // Exactly at the edge is still one row, never a phantom second one.
    CHECK(studio::fit::wrappedRowCount("abcdefgh", 64.0f, measurer()) == 1);
    CHECK(studio::fit::wrappedRowCount("abcdefghi", 64.0f, measurer()) == 2);
    CHECK(studio::fit::wrappedRowCount("abcdefghijklmnopq", 64.0f, measurer()) == 3);
    // Every explicit newline starts a row, including a trailing one (the caret is
    // on that row: a composer that hides it swallows the next character).
    CHECK(studio::fit::wrappedRowCount("a\nb", 64.0f, measurer()) == 2);
    CHECK(studio::fit::wrappedRowCount("a\n", 64.0f, measurer()) == 2);
    CHECK(studio::fit::wrappedRowCount("\n\n", 64.0f, measurer()) == 3);
    // A row that wraps AND a newline: 9 columns = 2 rows, then one more line.
    CHECK(studio::fit::wrappedRowCount("abcdefghi\nz", 64.0f, measurer()) == 3);
    // An unmeasured box (0 px wide on the first frame) is one row per line, and a
    // character wider than the box still needs a whole row.
    CHECK(studio::fit::wrappedRowCount("abc\ndef", 0.0f, measurer()) == 2);
    CHECK(studio::fit::wrappedRowCount("ab", 8.0f, measurer()) == 2);
    // CJK counts as two columns here too: 4 wide glyphs = 64 px = one row.
    CHECK(studio::fit::wrappedRowCount("\xe4\xbd\xa0\xe5\xa5\xbd\xe4\xb8\x96\xe7\x95\x8c", 64.0f,
                                       measurer()) == 1);
}

// ---- the header's button table ------------------------------------------

TEST_CASE("actions: every documented key has exactly one header button") {
    // The reference manual's key table (docs/*/user-guide/08-reference.md) and the
    // buttons must be the same set: a key the product answers to but the header
    // cannot show is the report this table was written for.
    std::set<std::string> documented = {"F1", "F2", "F3", "F4",  "F5", "F6",
                                        "F7", "F8", "F9", "F10", "Tab"};
    std::set<std::string> shown;
    for (const auto& item : studio::actions::header()) {
        shown.insert(item.shortcut);
        CHECK(item.label != nullptr);
        CHECK(std::string(item.label).size() > 0);
    }
    CHECK(shown.size() == studio::actions::header().size()); // no key documented twice
    CHECK(shown == documented);
}

TEST_CASE("actions: every row names its own line icon, and no row belongs to two places") {
    // Design 03, section 3: an icon-first window whose icons are single-stroke
    // drawings. Two invariants: nothing is drawn as a letter (a None icon would fall
    // back to a word), and the four places (rail / corner / composer / panel) hold
    // every row exactly once -- the old header drew Role twice, as a chip and as a
    // button, and the reader could not tell which one was authoritative.
    using studio::actions::Group;
    using studio::actions::Icon;
    using studio::actions::Id;
    std::set<int> seen;
    for (const auto& item : studio::actions::header()) {
        CHECK(item.icon != Icon::None);
        CHECK(item.label != nullptr);
        CHECK(item.shortcut != nullptr);
        CHECK(seen.insert(static_cast<int>(item.id)).second); // one row per id
    }
    const auto content = studio::actions::inGroup(Group::Content);
    const auto system = studio::actions::inGroup(Group::System);
    const auto input = studio::actions::inGroup(Group::Input);
    const auto layer = studio::actions::inGroup(Group::Layer);
    CHECK(content.size() == 4); // New / Sessions / Reasoning / Dock
    CHECK(system.size() == 4);  // Theme / MCP / Config / Help
    CHECK(input.size() == 2);   // Role / Model
    CHECK(layer.size() == 1);   // ThemeEditor: the palette panel's second layer
    const size_t grouped = content.size() + system.size() + input.size() + layer.size();
    CHECK(grouped == studio::actions::header().size());
    // The rail is the conversation's four, in the order the keys document them.
    CHECK(content[0]->id == Id::NewChat);
    CHECK(content[1]->id == Id::Sessions);
    CHECK(content[2]->id == Id::Reasoning);
    CHECK(content[3]->id == Id::Dock);
    CHECK(system[0]->id == Id::Theme);
    CHECK(system[3]->id == Id::Help);
}

TEST_CASE("actions: only the two switches are on-and-off, and each reports itself") {
    using studio::actions::Id;
    studio::actions::State st;
    st.dock = false;
    st.reasoning = true;
    CHECK(studio::actions::isOn(Id::Dock, st) == false);
    CHECK(studio::actions::isOn(Id::Reasoning, st) == true);
    // Everything else is an action, not a state: an icon that lit up when clicked
    // would claim a switch that does not exist.
    CHECK_FALSE(studio::actions::isOn(Id::NewChat, st));
    CHECK_FALSE(studio::actions::isOn(Id::Theme, st));
    CHECK_FALSE(studio::actions::isOn(Id::Mcp, st));
    CHECK_FALSE(studio::actions::isOn(Id::Role, st));
    st.dock = true;
    st.reasoning = false;
    CHECK(studio::actions::isOn(Id::Dock, st) == true);
    CHECK(studio::actions::isOn(Id::Reasoning, st) == false);
}

TEST_CASE("actions: the MCP tooltip counts servers, tools and what is down") {
    studio::actions::State st;
    st.mcpServers = 3;
    st.mcpTools = 17;
    st.mcpDown = 1;
    const std::string tip = studio::actions::tooltip(studio::actions::Id::Mcp, st);
    CHECK(tip.rfind("F5", 0) == 0);
    CHECK(tip.find("3 server(s)") != std::string::npos);
    CHECK(tip.find("17 tool(s)") != std::string::npos);
    CHECK(tip.find("1 not connected") != std::string::npos);
    st.mcpDown = 0;
    CHECK(studio::actions::tooltip(studio::actions::Id::Mcp, st).find("not connected") ==
          std::string::npos);
}

// ---- the composer's two rects -------------------------------------------

TEST_CASE("chrome: the composer's control strip and text field never overlap") {
    // Design 03, 5.4 -- the one hard rule of the input area. Asserted as arithmetic
    // over a range of window sizes, because "it looked fine in a screenshot" is
    // exactly how a chip ends up eating the click that was meant for the caret.
    using studio::chrome::composerSplit;
    for (float h : {24.0f, 40.0f, 96.0f, 240.0f, 900.0f}) {
        for (float pad : {0.0f, 2.0f, 6.0f, 10.0f}) {
            for (float barH : {0.0f, 22.0f, 32.0f}) {
                const studio::layout::Rect box{10.0f, 20.0f, 640.0f, h};
                const auto split = composerSplit(box, barH, pad);
                // Inside the band, and the bar is strictly above the field.
                CHECK(split.bar.y >= box.y - 0.01f);
                CHECK(split.bar.bottom() <= split.text.y + 0.01f);
                CHECK(split.text.bottom() <= box.bottom() + 0.01f);
                CHECK(split.text.h >= 1.0f);
                CHECK(split.bar.x >= box.x - 0.01f);
                CHECK(split.text.right() <= box.right() + 0.01f);
                // A band too short for both still leaves a typeable field.
                // A typeable field, always: that is the floor this function keeps.
                CHECK(split.text.h >= 1.0f);
            }
        }
    }
    // The usual case, exactly: a 32 px strip, 6 px padding, and the field takes the
    // rest of the band.
    const studio::layout::Rect box{0.0f, 0.0f, 600.0f, 100.0f};
    const auto split = composerSplit(box, 32.0f, 6.0f);
    CHECK(near(split.bar.h, 32.0f));
    CHECK(near(split.bar.y, 6.0f));
    CHECK(near(split.text.y, 6.0f + 32.0f + 3.0f));
    CHECK(near(split.text.h, 100.0f - 6.0f - 32.0f - 3.0f - 6.0f));
    CHECK(near(split.text.w, 588.0f));
}

// ---- the composer's keyboard (design 03, 5.4) ---------------------------

TEST_CASE("focus: after every operation the field can still be typed in") {
    // The design calls this its easiest thing to get wrong, and its acceptance item
    // is one sentence: "open any selector, drop a pill, and you can still type in the
    // field". The decision is arithmetic (design/focus.h), so the whole sequence is
    // pinned here -- what ImGui does with SetKeyboardFocusHere afterwards is ImGui's
    // own contract.
    using studio::design::askKeyboard;
    using studio::design::fieldActive;
    using studio::design::Focus;
    using studio::design::FocusEvents;

    // A fresh window asks once, and stops as soon as the field owns the keyboard. A
    // field that re-asks every frame cannot be clicked away from, and Escape would
    // never leave it.
    Focus fresh;
    const FocusEvents idle; // nothing happens this frame
    CHECK(askKeyboard(fresh, idle));
    fieldActive(fresh, true);
    CHECK_FALSE(askKeyboard(fresh, idle));

    // A click on a strip control (a capsule, insert, the wand, a chip) hands the
    // keyboard back: the click was a choice, not a place to stay.
    Focus clicked;
    askKeyboard(clicked, idle);
    fieldActive(clicked, true);
    FocusEvents click;
    click.controlClicked = true;
    CHECK(askKeyboard(clicked, click));

    // Text pushed in from the file panel or a "/" fill: the reload dropped the active
    // id, so somebody has to take the keyboard back -- even though the field believed
    // it had it.
    Focus pushed;
    askKeyboard(pushed, idle);
    fieldActive(pushed, true);
    FocusEvents path;
    path.textPushed = true;
    CHECK(askKeyboard(pushed, path));

    // The selector opens: the keyboard is its own, so the field does not steal it,
    // this frame nor the next. When it closes -- Escape, a click outside, a chosen
    // row -- the field asks again on that very frame, and then goes quiet.
    Focus selector;
    askKeyboard(selector, idle);
    fieldActive(selector, true);
    FocusEvents open;
    open.selectorOpen = true;
    open.popupOpen = true;
    CHECK_FALSE(askKeyboard(selector, open));
    CHECK_FALSE(askKeyboard(selector, open));
    CHECK(askKeyboard(selector, idle)); // closed
    fieldActive(selector, true);
    CHECK_FALSE(askKeyboard(selector, idle));

    // A dialog is the same contract on a larger scale: no focus while it is up, and
    // the frame it closes is the frame the field asks again.
    Focus modal;
    FocusEvents dialog;
    dialog.modalOpen = true;
    CHECK_FALSE(askKeyboard(modal, dialog));
    CHECK_FALSE(askKeyboard(modal, dialog));
    CHECK(askKeyboard(modal, idle));
    // Even a control click while the dialog is up does not pull the keyboard out of
    // it: the ask is held for the release frame.
    Focus behindDialog;
    FocusEvents both;
    both.modalOpen = true;
    both.controlClicked = true;
    CHECK_FALSE(askKeyboard(behindDialog, both));

    // A click that no item claimed is the caret being placed where it landed. The
    // caller sets the flag only when nothing was active, so the field's own box never
    // counts -- otherwise every click on the chat would yank the caret back.
    Focus placed;
    askKeyboard(placed, idle);
    fieldActive(placed, true);
    FocusEvents elsewhere;
    elsewhere.clickUnclaimed = true;
    CHECK(askKeyboard(placed, elsewhere));

    // Enter sends the line: the next thing the user does is type, so the keyboard is
    // handed back rather than left in whatever state "validated" put the item in.
    Focus sent;
    askKeyboard(sent, idle);
    fieldActive(sent, true);
    studio::design::lineConsumed(sent);
    CHECK(askKeyboard(sent, idle));
}

TEST_CASE("actions: a toggle and the role chip say what state they are in") {
    using studio::actions::Id;
    studio::actions::State st;
    st.dock = true;
    st.reasoning = false;
    st.role = "monica";
    st.promptFiles = 3;
    CHECK(studio::actions::label(Id::Dock, st) == "Dock on");
    CHECK(studio::actions::label(Id::Reasoning, st) == "Reasoning off");
    // The composer's capsule shows the role's own name and an icon that says
    // "role": "Role: monica" was the header BUTTON's wording, and the button is
    // gone. One label per entry, still decided here.
    CHECK(studio::actions::label(Id::Role, st) == "monica");
    // No prompt file installed: the chip still has to be clickable and named.
    studio::actions::State empty;
    empty.role.clear();
    empty.promptFiles = 0;
    CHECK(studio::actions::label(Id::Role, empty) == "Role");
    st.dock = false;
    st.reasoning = true;
    CHECK(studio::actions::label(Id::Dock, st) == "Dock off");
    CHECK(studio::actions::label(Id::Reasoning, st) == "Reasoning on");
    // Static labels come from the table, so the header cannot invent a second word.
    CHECK(studio::actions::label(Id::Sessions, st) == "Sessions");
    // A tooltip leads with the shortcut the button stands for.
    CHECK(studio::actions::tooltip(Id::Dock, st).rfind("F9", 0) == 0);
    CHECK(studio::actions::tooltip(Id::Role, st).rfind("Tab", 0) == 0);
}

// ---- a published role status, as one card --------------------------------

TEST_CASE("agents: a role status becomes one card, and the crown travels with it") {
    // Design 03, 4.1: the role card is pure display, and the ONE piece of hierarchy
    // the window draws is the supervisor badge. The fact comes from the backend
    // (SquadRunner::drivers_ -> AgentStatus::supervisor). This pins that it reaches
    // the row: for one build it did not, and the crown could only ever appear on the
    // demo rows while a real driver squad ran without one.
    AgentStatus st;
    st.displayName = "Stark";
    st.activity = AgentActivity::Working;
    st.statusMessage = "round 1\nscouting the field: 9 sources";
    st.supervisor = true;
    const view_model::AgentRow lead = studio::design::agentRow(st);
    CHECK(lead.name == "Stark");
    CHECK(lead.tag == "[Stark]");
    CHECK(lead.activity == "working");
    CHECK_FALSE(lead.idle);
    CHECK(lead.isSupervisor);
    // The caption is the narration TAIL, not the whole status block.
    CHECK(lead.detail == "scouting the field: 9 sources");
    // The accent colour is the name hashed into the theme's speaker slots: the same
    // field the role's bubbles are painted from.
    CHECK(lead.slot == static_cast<int>(speaker_slots::paletteSlot("Stark")));

    // A worker of the same squad: same shape, no badge. A script-driven squad has no
    // drivers at all, so every one of its cards looks like this.
    st.displayName = "Penny";
    st.supervisor = false;
    st.activity = AgentActivity::Idle;
    st.statusMessage.clear();
    const view_model::AgentRow worker = studio::design::agentRow(st);
    CHECK_FALSE(worker.isSupervisor);
    CHECK(worker.idle);
    CHECK(worker.activity == "idle");
    CHECK(worker.detail.empty()); // an idle role has nothing to caption

    // An error is its own state, and a working role that has not spoken yet says so:
    // an empty second line on a busy card reads as one that failed to load.
    st.activity = AgentActivity::Error;
    CHECK(studio::design::agentRow(st).activity == "error");
    st.activity = AgentActivity::Working;
    CHECK(studio::design::agentRow(st).detail == "working...");
}

// ---- the file tree's model ----------------------------------------------

namespace {

studio::ftree::Entry ent(const std::string& name, bool isDir) {
    studio::ftree::Entry e;
    e.name = name;
    e.path = "C:/x/" + name;
    e.isDir = isDir;
    return e;
}

std::vector<std::string> namesOf(std::vector<studio::ftree::Entry> entries) {
    studio::ftree::sortEntries(entries);
    std::vector<std::string> out;
    for (const auto& e : entries)
        out.push_back(e.name);
    return out;
}

// A scratch directory that cleans itself up, so the test exercises the real
// directory reader without inheriting state from a previous run.
struct Scratch {
    std::filesystem::path dir;
    Scratch() {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        dir = std::filesystem::temp_directory_path() /
              ("projv_ftree_" + std::to_string(static_cast<long long>(stamp)));
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
    }
    ~Scratch() {
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
    }
};

} // namespace

TEST_CASE("ftree: Explorer order is folders first, then numbers by value") {
    // The defect this rule exists to remove: plain dictionary order puts b10
    // before b2, and strands folders between files.
    const std::vector<std::string> got =
        namesOf({ent("b10.txt", false), ent("b2.txt", false), ent("README.md", false),
                 ent("sub", true), ent("Alpha", false)});
    // Which of "b2.txt" and "README.md" comes first is the PLATFORM's rule: Explorer
    // ignores case, a Linux file manager does not, and the tree follows the one it
    // runs beside. Asserting the Windows order everywhere is what made this test go
    // red on the Linux CI the first time it ever ran there.
    const std::vector<std::string> want =
        studio::ftree::kCaseInsensitiveOrder
            ? std::vector<std::string>{"sub", "Alpha", "b2.txt", "b10.txt", "README.md"}
            : std::vector<std::string>{"sub", "Alpha", "README.md", "b2.txt", "b10.txt"};
    CHECK(got == want);
}

TEST_CASE("ftree: a number run compares as a number, not as text") {
    // "v2" < "v10" though '1' < '2' as text, and text sorts before a number run at
    // the same position ("a" < "a1").
    const std::vector<std::string> got =
        namesOf({ent("v10", false), ent("v2", false), ent("a1", false), ent("a", false)});
    CHECK(got == std::vector<std::string>{"a", "a1", "v2", "v10"});
}

TEST_CASE("ftree: listDirectory reads a real directory in the same order") {
    Scratch scratch;
    REQUIRE(!scratch.dir.empty());
    std::error_code ec;
    std::filesystem::create_directories(scratch.dir / "zeta", ec);
    for (const char* name : {"b10.txt", "b2.txt", "a.md"}) {
        std::ofstream(scratch.dir / name) << "x";
    }
    std::string err;
    const auto entries = studio::ftree::listDirectory(scratch.dir.string(), &err);
    CHECK(err.empty());
    REQUIRE(entries.size() == 4);
    CHECK(entries[0].name == "zeta");
    CHECK(entries[0].isDir);
    CHECK(entries[1].name == "a.md");
    CHECK(entries[2].name == "b2.txt");
    CHECK(entries[3].name == "b10.txt");
    // A path that is not a directory is an error string, never a crash and never
    // an exception.
    std::string missing;
    const auto none = studio::ftree::listDirectory((scratch.dir / "nope").string(), &missing);
    CHECK(none.empty());
    CHECK(!missing.empty());
}

TEST_CASE("ftree: expanding a folder adds rows at depth 1, collapsing removes them") {
    Scratch scratch;
    std::error_code ec;
    std::filesystem::create_directories(scratch.dir / "sub", ec);
    std::ofstream(scratch.dir / "sub" / "inner.txt") << "x";
    std::ofstream(scratch.dir / "top.txt") << "x";

    studio::ftree::Tree tree;
    std::string err;
    REQUIRE(tree.setRoot(scratch.dir.string(), &err));
    CHECK(err.empty());
    CHECK(tree.rows().size() == 2); // sub/ + top.txt, in that order
    CHECK(tree.rows()[0].isDir);

    tree.expand((scratch.dir / "sub").string());
    const auto rows = tree.rows();
    REQUIRE(rows.size() == 3);
    CHECK(rows[0].name == "sub");
    CHECK(rows[0].expanded);
    CHECK(rows[1].name == "inner.txt");
    CHECK(rows[1].depth == 1);
    CHECK(rows[2].depth == 0);

    tree.collapse((scratch.dir / "sub").string());
    CHECK(tree.rows().size() == 2);
    // Toggling twice is the same as not touching it.
    tree.toggle((scratch.dir / "sub").string());
    CHECK(tree.rows().size() == 3);
    tree.toggle((scratch.dir / "sub").string());
    CHECK(tree.rows().size() == 2);
}

TEST_CASE("ftree: a root that is not a directory is refused with a reason") {
    studio::ftree::Tree tree;
    std::string err;
    CHECK_FALSE(tree.setRoot("", &err));
    CHECK_FALSE(err.empty());
    err.clear();
    CHECK_FALSE(tree.setRoot("C:/definitely/not/here/at/all", &err));
    CHECK(!err.empty());
    CHECK(tree.rows().empty());
}

// ---- the injection text --------------------------------------------------

TEST_CASE("path_text: only what would be ambiguous gets quotes") {
    CHECK(studio::path_text::payload("D:\\ws\\projV\\src\\main.py", false) ==
          "D:\\ws\\projV\\src\\main.py");
    CHECK(studio::path_text::payload("D:\\ws\\my project\\a b.md", false) ==
          "\"D:\\ws\\my project\\a b.md\"");
    // The `@` prefix goes OUTSIDE the quotes; inside them it would be part of the
    // file name the agent tries to open.
    CHECK(studio::path_text::payload("D:\\ws\\my project\\a b.md", true) ==
          "@\"D:\\ws\\my project\\a b.md\"");
    // A trailing backslash doubles: an unescaped one would eat the closing quote.
    CHECK(studio::path_text::quotePath("D:\\") == "\"D:\\\\\"");
    CHECK(studio::path_text::needsQuotes("D:\\") == true);
    CHECK(studio::path_text::needsQuotes("C:\\plain") == false);
    // Shell punctuation counts as unsafe too.
    CHECK(studio::path_text::needsQuotes("C:\\a&b") == true);
    CHECK(studio::path_text::needsQuotes("C:\\a)b") == true);
    CHECK(studio::path_text::payload("", false).empty());
    CHECK(studio::path_text::payload("", true).empty());
}

// ---- gauges --------------------------------------------------------------

TEST_CASE("gauges: sizes use binary units and stop at three of them") {
    CHECK(studio::gauges::humanBytes(0) == "0 KB");
    CHECK(studio::gauges::humanBytes(48ull * 1024ull) == "48 KB");
    CHECK(studio::gauges::humanBytes(212ull * 1024ull * 1024ull) == "212 MB");
    CHECK(studio::gauges::humanBytes(3ull * 1024ull * 1024ull * 1024ull) == "3.0 GB");
}

TEST_CASE("gauges: an unmeasurable value is a dash, never a zero") {
    CHECK(studio::gauges::percentLabel(std::nullopt) == "-");
    CHECK(studio::gauges::memoryLabel(std::nullopt) == "-");
    CHECK(studio::gauges::percentLabel(37.4) == "37%");
    CHECK(studio::gauges::percentLabel(140.0) == "100%");
    CHECK(studio::gauges::percentLabel(-5.0) == "0%");
    // Memory keeps one decimal: 0.6% of a 32 GB machine must not read as "1%".
    CHECK(studio::gauges::memoryLabel(0.62) == "0.6%");
}

// ---- the turn clock ------------------------------------------------------

TEST_CASE("work_clock: elapsed time from injected timestamps") {
    studio::work_clock::Clock c;
    CHECK(studio::work_clock::elapsedSeconds(c, 5000) == doctest::Approx(0.0));

    studio::work_clock::begin(c, 1000, 100);
    CHECK(c.running);
    // A second begin (a re-entrant tick) must not restart the turn.
    studio::work_clock::begin(c, 4000, 900);
    CHECK(studio::work_clock::elapsedSeconds(c, 3000) == doctest::Approx(2.0));
    // Clock skew (a smaller `now`) can never produce a negative duration.
    CHECK(studio::work_clock::elapsedSeconds(c, 0) == doctest::Approx(0.0));

    studio::work_clock::end(c, 3000);
    CHECK_FALSE(c.running);
    // The stopped clock keeps the turn's length: a finished turn has a duration, and
    // the status bar reads it while the next turn has not started.
    CHECK(c.finalElapsedMs == 2000);
    CHECK(studio::work_clock::elapsedSeconds(c, 9000) == doctest::Approx(0.0));

    // A second stop must keep the duration it already has, not recompute it from a
    // start time that no longer describes anything.
    studio::work_clock::end(c, 99000);
    CHECK(c.finalElapsedMs == 2000);

    // A new turn clears the frozen duration, and clock skew clamps at zero.
    studio::work_clock::begin(c, 10000, 0);
    CHECK(c.finalElapsedMs == 0);
    studio::work_clock::end(c, 9000);
    CHECK(c.finalElapsedMs == 0);
}

TEST_CASE("work_clock: the rate is output tokens over a sliding window") {
    using namespace studio::work_clock;
    Clock c;
    // Nothing recorded yet: no rate, not a division by zero.
    CHECK(tokensPerSecond(c, 1000) == doctest::Approx(0.0));

    begin(c, 1000, 0);
    // A prompt-sized count passed as the baseline is exactly the bug that made the
    // figure read "30000 tok/s": the rate only ever counts what was EMITTED.
    CHECK(tokensPerSecond(c, 1200) == doctest::Approx(0.0)); // one sample: no span

    // The window at 2400 ms still holds the turn's first sample (1000 ms, 0 tokens),
    // so the figure is 200 tokens over 1.4 s -- an average, not a burst.
    noteTokens(c, 1200, 0);
    noteTokens(c, 1400, 100);
    noteTokens(c, 2200, 200);
    CHECK(tokensPerSecond(c, 2200) == doctest::Approx(200.0 * 1000.0 / 1200.0));

    // A repeat of the same count is not a sample: it must not drag the average down
    // while the model is thinking.
    const double before = tokensPerSecond(c, 2400);
    noteTokens(c, 2400, 200);
    CHECK(tokensPerSecond(c, 2400) == doctest::Approx(before));

    // Under 300 ms of span the figure is noise, so it reads 0.
    Clock fast;
    begin(fast, 0, 0);
    noteTokens(fast, 100, 40);
    CHECK(tokensPerSecond(fast, 100) == doctest::Approx(0.0));

    // Once the window has gone quiet (no emission for two seconds) the rate falls
    // to 0 instead of freezing at its last value.
    CHECK(tokensPerSecond(c, 6000) == doctest::Approx(0.0));

    // A stopped clock records nothing.
    end(c, 6200);
    noteTokens(c, 6200, 999);
    CHECK(tokensPerSecond(c, 6200) == doctest::Approx(0.0));
}

// ---- the machine sampler's unit rule ------------------------------------

TEST_CASE("system stats: CPU percent uses the whole machine, like Task Manager") {
    // One second of CPU burned over one second of wall clock on four cores is a
    // quarter of the machine -- the number a task manager shows.
    CHECK(cpuPercentBetween(1.0, 2.0, 1.0, 4) == doctest::Approx(25.0));
    CHECK(cpuPercentBetween(0.0, 1.0, 1.0, 1) == doctest::Approx(100.0));
    // A shorter window with the same CPU time is a higher percentage.
    CHECK(cpuPercentBetween(0.0, 1.0, 0.5, 4) == doctest::Approx(50.0));
    // A child that exited lowers the tree's cumulative total: the rate must clamp at
    // zero rather than report a negative percentage.
    CHECK(cpuPercentBetween(5.0, 4.0, 1.0, 4) == doctest::Approx(0.0));
    // A zero-length window (two samples in the same millisecond) has no rate.
    CHECK(cpuPercentBetween(0.0, 1.0, 0.0, 4) == doctest::Approx(0.0));
    // Never above 100: a busy process cannot be busier than the machine.
    CHECK(cpuPercentBetween(0.0, 10.0, 1.0, 1) == doctest::Approx(100.0));
    // A nonsense core count is treated as one core, not as a division by zero.
    CHECK(cpuPercentBetween(0.0, 1.0, 1.0, 0) == doctest::Approx(100.0));
}
// ---- the toolbar row: four elements, one geometry -------------------------

TEST_CASE("toolbar: squares fixed, field grows, one centre line, equal margins") {
    // The Files toolbar was wrong three times, each time as arithmetic at the draw call.
    // The rule is four rects, so it lives in a function and is pinned here.
    using studio::design::splitToolbarRow;
    for (float width : {240.0f, 400.0f, 900.0f, 2000.0f}) {
        const studio::layout::Rect parent{10.0f, 20.0f, width, 32.0f};
        const float side = 32.0f;
        const float gap = 8.0f;
        const studio::design::ToolbarRow row = splitToolbarRow(parent, 4, side, gap);
        REQUIRE(row.cells.size() == 4);
        // 2. the three icons are fixed squares
        for (int i : {0, 2, 3}) {
            CHECK(near(row.cells[static_cast<size_t>(i)].w, side));
            CHECK(near(row.cells[static_cast<size_t>(i)].h, side));
        }
        // 1. all four share one centre line
        const float centre = parent.y + parent.h * 0.5f;
        for (const auto& c : row.cells)
            CHECK(near(c.y + c.h * 0.5f, centre));
        // 4. one gap between neighbours, and NO margin of its own: the parent is the
        // row's box, so the first cell starts on its left edge and the last ends on its
        // right one (an outer gap doubled the caller's margin and left the trailing
        // icons floating inside the panel).
        CHECK(near(row.cells[0].x - parent.x, 0.0f));
        CHECK(near(row.cells[1].x - row.cells[0].right(), gap));
        CHECK(near(row.cells[2].x - row.cells[1].right(), gap));
        CHECK(near(row.cells[3].x - row.cells[2].right(), gap));
        CHECK(near(parent.right() - row.cells[3].right(), 0.0f));
        // 2. the field takes exactly what is left (four elements, three gaps)
        const float expected = width - 3.0f * side - 3.0f * gap;
        CHECK(near(row.cells[1].w, expected));
    }
}

TEST_CASE("toolbar: a row too narrow for its field still keeps its squares") {
    // A control never shrinks below its token: the field gives up its width first, to a
    // floor of one pixel, and the squares stay square.
    using studio::design::splitToolbarRow;
    const studio::layout::Rect parent{0.0f, 0.0f, 40.0f, 32.0f};
    const studio::design::ToolbarRow row = splitToolbarRow(parent, 4, 32.0f, 8.0f);
    REQUIRE(row.cells.size() == 4);
    CHECK(near(row.cells[0].w, 32.0f));
    CHECK(near(row.cells[3].w, 32.0f));
    CHECK(row.cells[1].w >= 1.0f);
}
