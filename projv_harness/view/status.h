// proJV -- the two status readouts, one file (design 11, P4).
//
// They were two files because they were written for two rows of the old TUI. They
// describe the same screen, read the same AgentStatus and pick colours from the
// same ThemeColors fields, so they are one concept with two shapes: a single line
// under the prompt, and a segment list along the bottom.
#pragma once

#include "client/models.h"
#include "core/context/session.h"
#include "view/theme_colors.h"

#include <string>
#include <vector>

namespace status_line {

// One colored line: `color` points at the ThemeColors field that should tint
// the text, so it follows the active theme (same pattern as status_bar).
struct Line {
    std::string text;
    std::string ThemeColors::*color;
};

// Render the one-line agent status text + theme color for the given snapshot.
Line render(const AgentStatus& status);

} // namespace status_line

namespace status_bar {

struct Data {
    std::string model;
    int promptTokens = 0;
    int completionTokens = 0;
    size_t msgCount = 0;
    int toolCount = 0;
    AgentStatus status;
    Session::PressureLevel pressure = Session::PressureLevel::Low;
    size_t estimatedTokens = 0;
    size_t windowTokens = 0;
    std::string workspace;
    std::string roleName; // current system prompt role (without .md)
    double cost = 0.0;    // estimated cost in USD
};

// One colored segment of the status bar. `color` points at a ThemeColors field
// so every segment keeps the exact legacy status-bar color (never invented).
struct Segment {
    std::string text;
    std::string ThemeColors::*color;
};

// Render the status bar as colored segments (1:1 with the legacy status bar).
std::vector<Segment> renderSegments(const Data& d);

// Render the one-line status bar as plain text (kept for tests / debugging).
std::string render(const Data& d);

} // namespace status_bar
