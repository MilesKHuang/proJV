// proJV studio -- the line icons (see ui.h).
//
// One stroke drawing per action, from ImDrawList primitives. No icon font, no
// glyph stand-ins: "New" is a page with a plus, not the letter N; "Dock" is a panel
// with its edge marked, not a square. Everything is expressed in a unit square
// (0..1, y down) and mapped into the caller's box, so the picture is the same at
// every DPI and the stroke is the only thing that changes thickness.
#include <algorithm>
#include <cmath>

#include "imgui.h"

#include "studio/ui/ui.h"

namespace studio {
namespace ui {

namespace {

// The unit-square painter: every drawing below is a list of these calls.
struct Pen {
    ImDrawList* dl = nullptr;
    float x = 0.0f;
    float y = 0.0f;
    float side = 1.0f;
    float t = 1.0f;

    ImVec2 at(float ux, float uy) const { return ImVec2(x + ux * side, y + uy * side); }
    void line(float ax, float ay, float bx, float by, ImU32 c) const {
        dl->AddLine(at(ax, ay), at(bx, by), c, t);
    }
    void poly(const float* xy, int n, ImU32 c, bool closed = false) const {
        for (int i = 0; i + 3 < 2 * n; i += 2) line(xy[i], xy[i + 1], xy[i + 2], xy[i + 3], c);
        if (closed && n > 2) {
            const int k = 2 * (n - 1);
            line(xy[k], xy[k + 1], xy[0], xy[1], c);
        }
    }
    void poly3(float ax, float ay, float bx, float by, float cx, float cy, ImU32 c) const {
        line(ax, ay, bx, by, c);
        line(bx, by, cx, cy, c);
    }
    void rect(float ax, float ay, float bx, float by, ImU32 c) const {
        dl->AddRect(at(ax, ay), at(bx, by), c, 0.0f, 0, t);
    }
    void roundRect(float ax, float ay, float bx, float by, float r, ImU32 c) const {
        dl->AddRect(at(ax, ay), at(bx, by), c, r * side, 0, t);
    }
    void circle(float cx, float cy, float r, ImU32 c) const {
        dl->AddCircle(at(cx, cy), r * side, c, 0, t);
    }
    void arc(float cx, float cy, float r, float a0, float a1, ImU32 c) const {
        dl->PathArcTo(at(cx, cy), r * side, a0, a1, 28);
        dl->PathStroke(c, 0, t);
    }
    void curve(float ax, float ay, float bx, float by, float cx, float cy, float dx, float dy,
               ImU32 c) const {
        dl->AddBezierCubic(at(ax, ay), at(bx, by), at(cx, cy), at(dx, dy), c, t);
    }
    void dot(float cx, float cy, float r, ImU32 c) const {
        dl->AddCircleFilled(at(cx, cy), r * side, c, 12);
    }
};

} // namespace

void icon(const Metrics& m, const Rect& box, actions::Icon id, ImU32 color) {
    if (id == actions::Icon::None) return;
    if (box.w < 2.0f || box.h < 2.0f) return;
    Pen g;
    g.dl = ImGui::GetWindowDrawList();
    g.side = std::min(box.w, box.h);
    g.x = box.x + (box.w - g.side) * 0.5f;
    g.y = box.y + (box.h - g.side) * 0.5f;
    g.t = std::max(1.0f, m.hairline * 1.15f);
    const ImU32 c = color;
    const float kPi = 3.14159265f;

    switch (id) {
    case actions::Icon::New: {
        // A page with a plus in its lower-right corner.
        g.rect(0.14f, 0.10f, 0.66f, 0.88f, c);
        g.line(0.46f, 0.60f, 0.46f, 0.88f, c);
        g.line(0.32f, 0.74f, 0.60f, 0.74f, c);
        break;
    }
    case actions::Icon::Sessions: {
        // A list: three rows, each a bullet and a line (a saved conversation is a
        // row in a list, which is what the dialog behind it is).
        for (float y : {0.24f, 0.50f, 0.76f}) {
            g.dot(0.16f, y, 0.055f, c);
            g.line(0.34f, y, 0.86f, y, c);
        }
        break;
    }
    case actions::Icon::Reasoning: {
        // A pulse: the shape of a thought chain, distinct from the list above.
        const float xy[] = {0.08f, 0.56f, 0.28f, 0.56f, 0.40f, 0.22f,
                            0.56f, 0.82f, 0.68f, 0.56f, 0.92f, 0.56f};
        g.poly(xy, 6, c);
        break;
    }
    case actions::Icon::Dock: {
        // A panel with its right edge marked: the dock is the column beside the
        // transcript, and the line says which side it is on.
        g.roundRect(0.10f, 0.16f, 0.90f, 0.84f, 0.10f, c);
        g.line(0.62f, 0.16f, 0.62f, 0.84f, c);
        break;
    }
    case actions::Icon::Role: {
        // A person: head and shoulders.
        g.circle(0.50f, 0.30f, 0.16f, c);
        g.curve(0.18f, 0.86f, 0.20f, 0.52f, 0.80f, 0.52f, 0.82f, 0.86f, c);
        break;
    }
    case actions::Icon::Model: {
        // A chip: body and pins. "Which model answers" is a piece of hardware in
        // every diagram this product has ever shown, so it is one here too.
        g.roundRect(0.24f, 0.24f, 0.76f, 0.76f, 0.08f, c);
        for (float x : {0.36f, 0.50f, 0.64f}) {
            g.line(x, 0.10f, x, 0.24f, c);
            g.line(x, 0.76f, x, 0.90f, c);
        }
        break;
    }
    case actions::Icon::Insert: {
        // A plus in a ring: "put something in front of what you type".
        g.circle(0.50f, 0.50f, 0.38f, c);
        g.line(0.50f, 0.30f, 0.50f, 0.70f, c);
        g.line(0.30f, 0.50f, 0.70f, 0.50f, c);
        break;
    }
    case actions::Icon::Wand: {
        // The wand for /wish: a stick and two sparkles at its tip.
        g.line(0.16f, 0.84f, 0.62f, 0.38f, c);
        g.line(0.72f, 0.10f, 0.72f, 0.26f, c);
        g.line(0.64f, 0.18f, 0.80f, 0.18f, c);
        g.line(0.86f, 0.36f, 0.94f, 0.36f, c);
        break;
    }
    case actions::Icon::Palette: {
        // Four swatches, the first one filled: a theme is a set of colours.
        const float xy[4][2] = {{0.12f, 0.12f}, {0.54f, 0.12f}, {0.12f, 0.54f}, {0.54f, 0.54f}};
        for (int i = 0; i < 4; ++i)
            g.rect(xy[i][0], xy[i][1], xy[i][0] + 0.34f, xy[i][1] + 0.34f, c);
        g.dl->AddRectFilled(g.at(0.15f, 0.15f), g.at(0.43f, 0.43f), c);
        break;
    }
    case actions::Icon::Mcp: {
        // A plug: body, two prongs, a lead.
        g.rect(0.28f, 0.18f, 0.72f, 0.50f, c);
        g.line(0.40f, 0.06f, 0.40f, 0.18f, c);
        g.line(0.60f, 0.06f, 0.60f, 0.18f, c);
        g.line(0.50f, 0.50f, 0.50f, 0.68f, c);
        g.arc(0.50f, 0.78f, 0.14f, 0.0f, kPi, c);
        break;
    }
    case actions::Icon::Config: {
        // Sliders, not a gear: three tracks with a knob each. At 18 px a gear's teeth
        // turn into a sun (measured in a screenshot), while a slider row stays
        // unmistakable at any size and is the same word in every icon set.
        const float rows[3] = {0.24f, 0.50f, 0.76f};
        const float knobs[3] = {0.34f, 0.66f, 0.44f};
        for (int i = 0; i < 3; ++i) {
            g.line(0.12f, rows[i], 0.88f, rows[i], c);
            g.dot(knobs[i], rows[i], 0.10f, c);
        }
        break;
    }
    case actions::Icon::Help: {
        // A ring with a question arc and its dot: drawn, not typed, because a text
        // "?" at Caption size is a smudge.
        g.circle(0.50f, 0.50f, 0.38f, c);
        g.arc(0.50f, 0.40f, 0.17f, -1.15f * kPi, 0.15f * kPi, c);
        g.line(0.50f, 0.52f, 0.50f, 0.60f, c);
        g.dot(0.50f, 0.72f, 0.05f, c);
        break;
    }
    case actions::Icon::Crown: {
        // The supervisor badge: three peaks on a band.
        const float xy[] = {0.10f, 0.72f, 0.10f, 0.28f, 0.30f, 0.48f, 0.50f, 0.20f,
                            0.70f, 0.48f, 0.90f, 0.28f, 0.90f, 0.72f};
        g.poly(xy, 7, c);
        g.line(0.10f, 0.84f, 0.90f, 0.84f, c);
        break;
    }
    case actions::Icon::Check: {
        g.poly3(0.16f, 0.54f, 0.38f, 0.76f, 0.84f, 0.24f, c);
        break;
    }
    case actions::Icon::Ring: {
        g.circle(0.50f, 0.50f, 0.34f, c);
        break;
    }
    case actions::Icon::Spin: {
        // Three quarters of a ring: "in progress" without a frame counter, which is
        // exactly what a static list can say.
        g.arc(0.50f, 0.50f, 0.34f, 0.35f * kPi, 1.85f * kPi, c);
        break;
    }
    case actions::Icon::Lamp: {
        g.dot(0.50f, 0.50f, 0.26f, c);
        break;
    }
    case actions::Icon::None:
        break;
    }
}

bool iconButton(const Metrics& m, const Rect& box, actions::Icon id, bool on, const char* tooltip,
                bool lit) {
    const Palette p = palette();
    ImGui::SetCursorScreenPos(ImVec2(box.x, box.y));
    pushWidgetId(std::string("icon_") + std::to_string(static_cast<int>(id)), box);
    const bool clicked = ImGui::InvisibleButton("##b", ImVec2(box.w, box.h));
    const bool hovered = ImGui::IsItemHovered();
    // A delayed tooltip: one that appears the moment the pointer crosses an icon
    // flashes a panel over the transcript on the way to somewhere else. ImGui's
    // DelayNormal is ~0.5 s and never fires mid-click.
    const bool showTip = tooltip && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal);
    popWidgetId();
    if (hovered) fillRound(box, p.hover, tokens::radiusPx(m, Radius::Sm));
    const ImU32 col = (on || lit) ? p.accent : (hovered ? p.text : p.textDim);
    icon(m, box, id, col);
    if (showTip) ImGui::SetTooltip("%s", tooltip);
    return clicked;
}

void iconCornerDot(const Metrics& m, const Rect& box, ImU32 color) {
    const float r = std::max(1.5f, m.hairline * 2.0f);
    ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(box.x + box.w - r * 1.2f, box.y + r * 1.2f),
                                               r, color, 10);
}

} // namespace ui
} // namespace studio
