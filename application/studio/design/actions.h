// proJV studio -- the action table: one row per thing the window can do.
//
// Why this file exists. The TUI has a keycap bar: every key is visible, all the
// time. The studio dropped that bar (two places listing the same keys read as one
// unfinished feature) and put the shortcuts on header buttons instead -- but then
// the button list was hand-written at the draw call, six entries long, and it
// silently DROPPED the rest when the window got narrow. Six buttons for a product
// with eleven keys is the report "the buttons do not correspond to what the TUI
// can do", and it was right.
//
// So the table lives here, once, as data:
//   - every row names its own line icon (an `Icon`, drawn by ui::icon -- never a
//     letter and never a bare geometric symbol standing in for a word);
//   - nothing wraps any more: each group has a fixed place, so the window cannot
//     hide a function by getting narrow (the old header packed eleven buttons into
//     extra rows, which is how the group split replaced it);
//   - every row belongs to a Group, which decides WHERE it is drawn: the four
//     conversational actions are a static rail beside the transcript, the four
//     system actions are the icons in the top-right corner, and the two per-input
//     choices (role, model) are capsules on the composer;
//   - the unit test asserts that the set of shortcuts equals the documented key
//     map, so a key added to the product without a button fails the build's test
//     run rather than the user's expectation.
//
// ImGui-free on purpose: the table, the packing and the split are arithmetic, so
// they are pinned by tests/unit/test_studio_design.cpp without a window or a GPU.
#pragma once

#include <string>
#include <vector>

namespace studio {
namespace actions {

// One entry per key in docs/*/user-guide/08-reference.md. The order is the order
// the header used to draw them, which is the order they are reached for, not the
// order of the key numbers: writing first, then presentation, then configuration.
enum class Id {
    Role,        // Tab -- cycle the prompt file (the "role")
    NewChat,     // F3
    Sessions,    // F4
    Model,       // F10
    Reasoning,   // F8 (toggle)
    Dock,        // F9 (toggle)
    Theme,       // F6  -- opens the visual system panel
    ThemeEditor, // F7  -- the same panel, on its colour-editing layer
    Mcp,         // F5
    Config,      // F2
    Help,        // F1
};

// The line icons. A single stroke drawing each, scaled from Metrics::iconSize and
// stroked at Metrics::hairline, so a 200% monitor gets the same picture twice as
// big rather than a smeared one. `None` is the "no icon" answer, never drawn.
enum class Icon {
    None,
    New,
    Sessions,
    Reasoning,
    Dock,
    Role,
    Model,
    Insert,
    Wand,
    Palette,
    Mcp,
    Config,
    Help,
    Crown,
    Check,
    Ring,
    Spin,
    Lamp,
    // The file panel's three buttons. Not actions of the key table -- they belong to
    // the left column -- but they must look like the same family, and "..", "+" and
    // "R" were the only letters left in the window.
    Up,
    Plus,
    Refresh,
    // The two things a composer chip can name (design 03, 5.3): a squad is several
    // roles working together, a skill is one capability that fires once.
    Squad,
    Skill,
    // The file row's two send actions: the plain path, and the "@" context form.
    Send,
    At,
    // The composer's attachment capsules (design 06, part 2) and the microphone
    // (design 06, part 3). Not entries of the key table either.
    Image,
    File,
    Mic,
    Stop,
};

// Where an action is drawn. One enum, one owner per action, so no action can end
// up in two places (the old header drew Role twice: a chip and a button).
enum class Group {
    Content, // New / Sessions / Reasoning / Dock -- the rail beside the transcript
    System,  // Theme / MCP / Config / Help -- the top-right corner
    Input,   // Role / Model -- the composer's control strip
    Layer,   // ThemeEditor: inside the palette panel, not an entry of its own
};

// One row of the table.
struct Item {
    Id id;
    Group group;
    Icon icon;
    bool toggle;          // draws as a switch: accent when on, muted when off
    const char* label;    // used when the label does not depend on live state
    const char* shortcut; // "F3" -- what the tooltip leads with, and what a test pins
};

// The whole table, in drawing order.
const std::vector<Item>& header();

// The rows of one group, in table order. Group::Layer is empty for the draw: it
// belongs to a panel, and the panel asks for it by id.
std::vector<const Item*> inGroup(Group g);

// The row for one id (never null; an unknown id is a programming error and the
// caller gets the Role row, which every table has).
const Item& row(Id id);

// The live state a label, a tooltip or the filled state of an icon depends on.
struct State {
    bool dock = true;
    bool reasoning = false;
    std::string role; // Screen::roleName ("" when the prompt file has no name)
    std::string model;
    int promptFiles = 0;
    // MCP: servers configured and how many are unhealthy. The corner dot on the
    // icon is `mcpDown > 0`; the tooltip names both numbers.
    int mcpServers = 0;
    int mcpTools = 0;
    int mcpDown = 0;
};

// Is a toggle row on right now? False for a row that is not a toggle at all.
bool isOn(Id id, const State& st);

// The label drawn on the button: constant for most actions, the role's own name
// for the role chip, and the state for the two toggles ("Dock on" / "Dock off").
std::string label(Id id, const State& st);

// The hover text: the shortcut, then what it does in this state. Hover is where a
// GUI documents a key without a permanent second row of keycaps under the window.
std::string tooltip(Id id, const State& st);

} // namespace actions
} // namespace studio
