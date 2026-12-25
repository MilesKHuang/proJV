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
//
// `k` and (cx, cy) are what make the set LOOK like a set: each drawing is authored in
// whatever coordinates read clearest, then the ink's bounding box is scaled to 0.88 of
// the square and its centre moved to the square's centre. Without that step a ring
// fills its square and a crown floats in the middle of one, and the row reads as icons
// of three different weights.
struct Pen {
    ImDrawList* dl = nullptr;
    float x = 0.0f;
    float y = 0.0f;
    float side = 1.0f;
    float t = 1.0f;
    float k = 1.0f;
    float cx = 0.5f;
    float cy = 0.5f;

    ImVec2 at(float ux, float uy) const {
        return ImVec2(x + (0.5f + (ux - cx) * k) * side, y + (0.5f + (uy - cy) * k) * side);
    }
    void line(float ax, float ay, float bx, float by, ImU32 c) const {
        dl->AddLine(at(ax, ay), at(bx, by), c, t);
    }
    void poly(const float* xy, int n, ImU32 c, bool closed = false) const {
        for (int i = 0; i + 3 < 2 * n; i += 2)
            line(xy[i], xy[i + 1], xy[i + 2], xy[i + 3], c);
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
        dl->AddRect(at(ax, ay), at(bx, by), c, r * k * side, 0, t);
    }
    void circle(float ux, float uy, float r, ImU32 c) const {
        dl->AddCircle(at(ux, uy), r * k * side, c, 0, t);
    }
    void arc(float ux, float uy, float r, float a0, float a1, ImU32 c) const {
        dl->PathArcTo(at(ux, uy), r * k * side, a0, a1, 32);
        dl->PathStroke(c, 0, t);
    }
    void curve(float ax, float ay, float bx, float by, float cx, float cy, float dx, float dy,
               ImU32 c) const {
        dl->AddBezierCubic(at(ax, ay), at(bx, by), at(cx, cy), at(dx, dy), c, t);
    }
    void dot(float ux, float uy, float r, ImU32 c) const {
        dl->AddCircleFilled(at(ux, uy), r * k * side, c, 14);
    }
};

// The ink box of each drawing, in its own authored coordinates, plus an optical
// nudge. Centring by the bounding box is right for a ring and wrong for a page with a
// plus in its corner: the box is balanced, the ink is not, and the eye follows the
// ink. `nudge` moves the drawing right (positive) by that fraction of its longest
// side; it is a correction a screenshot asked for, and it is per icon because a
// different drawing has a different weight distribution.
struct Ink {
    float x0, y0, x1, y1;
    float nudge = 0.0f;
};

Ink inkOf(actions::Icon id) {
    switch (id) {
    case actions::Icon::New:
        return {0.22f, 0.08f, 0.78f, 0.92f};
    case actions::Icon::Sessions:
        return {0.10f, 0.18f, 0.86f, 0.82f};
    case actions::Icon::Reasoning:
        return {0.08f, 0.22f, 0.92f, 0.82f};
    case actions::Icon::Dock:
        return {0.10f, 0.16f, 0.90f, 0.84f};
    case actions::Icon::Role:
        return {0.18f, 0.14f, 0.82f, 0.86f};
    case actions::Icon::Model:
        return {0.24f, 0.10f, 0.76f, 0.90f};
    case actions::Icon::Insert:
        return {0.12f, 0.12f, 0.88f, 0.88f};
    case actions::Icon::Wand:
        return {0.16f, 0.10f, 0.94f, 0.84f, -0.02f};
    case actions::Icon::Palette:
        return {0.12f, 0.12f, 0.88f, 0.88f};
    case actions::Icon::Mcp:
        return {0.28f, 0.06f, 0.72f, 0.92f};
    case actions::Icon::Config:
        return {0.12f, 0.14f, 0.88f, 0.86f};
    case actions::Icon::Help:
        return {0.12f, 0.12f, 0.88f, 0.88f};
    case actions::Icon::Crown:
        return {0.10f, 0.20f, 0.90f, 0.84f};
    case actions::Icon::Check:
        return {0.16f, 0.24f, 0.84f, 0.76f};
    case actions::Icon::Ring:
    case actions::Icon::Spin:
        return {0.16f, 0.16f, 0.84f, 0.84f};
    case actions::Icon::Lamp:
        return {0.24f, 0.24f, 0.76f, 0.76f};
    case actions::Icon::Up:
        return {0.14f, 0.14f, 0.86f, 0.86f};
    case actions::Icon::Plus:
        return {0.12f, 0.12f, 0.88f, 0.88f};
    case actions::Icon::Refresh:
        return {0.12f, 0.12f, 0.88f, 0.88f};
    case actions::Icon::Squad:
        return {0.10f, 0.22f, 0.90f, 0.78f};
    case actions::Icon::Skill:
        return {0.26f, 0.06f, 0.74f, 0.94f};
    case actions::Icon::Send:
        return {0.10f, 0.22f, 0.90f, 0.78f};
    case actions::Icon::At:
        return {0.12f, 0.18f, 0.88f, 0.82f};
    case actions::Icon::Image:
        return {0.08f, 0.16f, 0.92f, 0.84f};
    case actions::Icon::File:
        return {0.18f, 0.06f, 0.82f, 0.94f};
    case actions::Icon::Mic:
        return {0.22f, 0.06f, 0.78f, 0.94f};
    case actions::Icon::Stop:
        return {0.24f, 0.24f, 0.76f, 0.76f};
    case actions::Icon::None:
        break;
    }
    return {0.0f, 0.0f, 1.0f, 1.0f};
}

} // namespace

Rect iconSquare(const Metrics& m, const Rect& box) {
    // One size for the whole set, and never more than three fifths of the parent: the
    // margin is part of the icon's definition, not the caller's problem.
    const float room = std::min(box.w, box.h) * 0.6f;
    const float side = std::max(4.0f, std::min(m.iconSize, room));
    return Rect{box.x + (box.w - side) * 0.5f, box.y + (box.h - side) * 0.5f, side, side};
}

void icon(const Metrics& m, const Rect& box, actions::Icon id, ImU32 color) {
    if (id == actions::Icon::None) return;
    if (box.w < 2.0f || box.h < 2.0f) return;
    const Rect sq = iconSquare(m, box);
    const Ink ink = inkOf(id);
    const float w = std::max(1e-3f, ink.x1 - ink.x0);
    const float h = std::max(1e-3f, ink.y1 - ink.y0);
    Pen g;
    g.dl = ImGui::GetWindowDrawList();
    g.side = sq.w;
    g.x = sq.x;
    g.y = sq.y;
    // 1.6 hairlines: the first pass at 1.15 was legible up close and vanished at the
    // distance an icon row is actually looked at.
    g.t = std::max(1.4f, m.hairline * 1.6f);
    g.k = 0.88f / std::max(w, h);
    g.cx = (ink.x0 + ink.x1) * 0.5f - ink.nudge;
    g.cy = (ink.y0 + ink.y1) * 0.5f;
    const ImU32 c = color;
    const float kPi = 3.14159265f;

    switch (id) {
    case actions::Icon::New: {
        // A page with a plus in its middle: "a new one of these". The corner version
        // read as centred by its bounding box and left-heavy to the eye, which is the
        // report that sent it here -- a centred plus cannot disagree with itself.
        g.roundRect(0.22f, 0.08f, 0.78f, 0.92f, 0.06f, c);
        g.line(0.50f, 0.36f, 0.50f, 0.64f, c);
        g.line(0.36f, 0.50f, 0.64f, 0.50f, c);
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
        const float xy[] = {0.10f, 0.72f, 0.10f, 0.28f, 0.30f, 0.48f, 0.50f,
                            0.20f, 0.70f, 0.48f, 0.90f, 0.28f, 0.90f, 0.72f};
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
    case actions::Icon::Up: {
        // One step up the tree: a bracket with an arrow leaving it upwards.
        g.poly3(0.22f, 0.44f, 0.22f, 0.84f, 0.78f, 0.84f, c);
        g.line(0.50f, 0.72f, 0.50f, 0.16f, c);
        g.poly3(0.34f, 0.32f, 0.50f, 0.16f, 0.66f, 0.32f, c);
        break;
    }
    case actions::Icon::Plus: {
        g.line(0.50f, 0.14f, 0.50f, 0.86f, c);
        g.line(0.14f, 0.50f, 0.86f, 0.50f, c);
        break;
    }
    case actions::Icon::Refresh: {
        // A ring with a gap and an arrowhead: the standard "do it again".
        g.arc(0.50f, 0.50f, 0.34f, 0.35f * kPi, 1.75f * kPi, c);
        g.poly3(0.62f, 0.10f, 0.72f, 0.24f, 0.54f, 0.28f, c);
        break;
    }
    case actions::Icon::Squad: {
        // Three roles and the links between them: a squad is several agents that
        // dispatch to each other, which is exactly what the shape says.
        g.line(0.26f, 0.62f, 0.50f, 0.38f, c);
        g.line(0.50f, 0.38f, 0.74f, 0.62f, c);
        g.dot(0.50f, 0.30f, 0.10f, c);
        g.dot(0.24f, 0.70f, 0.10f, c);
        g.dot(0.76f, 0.70f, 0.10f, c);
        break;
    }
    case actions::Icon::Skill: {
        // A bolt: one capability that fires once, as opposed to a squad that runs.
        const float xy[] = {0.58f, 0.06f, 0.28f, 0.54f, 0.46f, 0.54f,
                            0.42f, 0.94f, 0.74f, 0.46f, 0.54f, 0.46f};
        g.poly(xy, 6, c, true);
        break;
    }
    case actions::Icon::Send: {
        // An arrow into the line: "put this path in the composer".
        g.line(0.10f, 0.50f, 0.78f, 0.50f, c);
        g.poly3(0.56f, 0.28f, 0.80f, 0.50f, 0.56f, 0.72f, c);
        break;
    }
    case actions::Icon::At: {
        // The "@" of the context form: a ring, its dot, and the tail that makes it an
        // at-sign rather than a target.
        g.circle(0.46f, 0.52f, 0.28f, c);
        g.dot(0.46f, 0.52f, 0.09f, c);
        g.curve(0.74f, 0.52f, 0.74f, 0.30f, 0.86f, 0.24f, 0.86f, 0.44f, c);
        break;
    }
    case actions::Icon::Image: {
        // A picture frame: a mountain and a sun inside a rounded square (the
        // composer's image capsule and the preview's placeholder).
        g.roundRect(0.10f, 0.18f, 0.90f, 0.82f, 0.10f, c);
        g.dl->AddTriangleFilled(g.at(0.18f, 0.76f), g.at(0.42f, 0.44f), g.at(0.62f, 0.76f), c);
        g.dl->AddTriangleFilled(g.at(0.54f, 0.76f), g.at(0.68f, 0.54f), g.at(0.82f, 0.76f), c);
        g.dot(0.72f, 0.34f, 0.07f, c);
        break;
    }
    case actions::Icon::File: {
        // A page with a folded corner and two lines (a file attachment capsule).
        g.line(0.24f, 0.08f, 0.62f, 0.08f, c);
        g.line(0.62f, 0.08f, 0.80f, 0.28f, c);
        g.line(0.80f, 0.28f, 0.80f, 0.92f, c);
        g.line(0.80f, 0.92f, 0.24f, 0.92f, c);
        g.line(0.24f, 0.92f, 0.24f, 0.08f, c);
        g.line(0.62f, 0.08f, 0.62f, 0.28f, c);
        g.line(0.62f, 0.28f, 0.80f, 0.28f, c);
        g.line(0.36f, 0.54f, 0.68f, 0.54f, c);
        g.line(0.36f, 0.70f, 0.68f, 0.70f, c);
        break;
    }
    case actions::Icon::Mic: {
        // A microphone: capsule, cradle arc, stem and foot.
        g.roundRect(0.40f, 0.08f, 0.60f, 0.56f, 0.28f, c);
        g.arc(0.50f, 0.52f, 0.24f, 0.0f, kPi, c);
        g.line(0.50f, 0.76f, 0.50f, 0.90f, c);
        g.line(0.36f, 0.90f, 0.64f, 0.90f, c);
        break;
    }
    case actions::Icon::Stop: {
        // A filled square: stop (recording).
        g.dl->AddRectFilled(g.at(0.26f, 0.26f), g.at(0.74f, 0.74f), c, 0.0f);
        break;
    }
    case actions::Icon::None:
        break;
    }
}

bool iconButton(const Metrics& m, const Rect& box, actions::Icon id, const char* tooltip) {
    const Palette p = palette();
    ImGui::SetCursorScreenPos(ImVec2(box.x, box.y));
    pushWidgetId(std::string("ib_") + std::to_string(static_cast<int>(id)), box);
    const bool clicked = ImGui::InvisibleButton("##b", ImVec2(box.w, box.h));
    const bool hovered = ImGui::IsItemHovered();
    const bool showTip = tooltip && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal);
    popWidgetId();
    if (hovered) fillRound(box, p.hover, tokens::radiusPx(m, Radius::Sm));
    icon(m, box, id, hovered ? p.text : p.textDim);
    if (showTip) ImGui::SetTooltip("%s", tooltip);
    return clicked;
}

bool fabButton(const Metrics& m, const Rect& box, actions::Icon id, bool on, const char* tooltip) {
    const Palette p = palette();
    ImGui::SetCursorScreenPos(ImVec2(box.x, box.y));
    pushWidgetId(std::string("fab_") + std::to_string(static_cast<int>(id)), box);
    const bool clicked = ImGui::InvisibleButton("##b", ImVec2(box.w, box.h));
    const bool hovered = ImGui::IsItemHovered();
    const bool showTip = tooltip && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal);
    popWidgetId();

    // A circle, not a rounded square: the shape says "press me" on its own, and it is
    // the same target at any window size. The fill is the input surface, so the button
    // sits ON the card instead of cutting a hole in it; a switch that is on marks the
    // rim as well as the glyph.
    const ImVec2 centre(box.x + box.w * 0.5f, box.y + box.h * 0.5f);
    const float r = std::min(box.w, box.h) * 0.5f - m.hairline;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddCircleFilled(centre, r, hovered ? p.hover : p.inputBg, 32);
    dl->AddCircle(centre, r, on ? p.accent : p.border, 32, m.hairline);
    const ImU32 col = on ? p.accent : (hovered ? p.text : p.textDim);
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
