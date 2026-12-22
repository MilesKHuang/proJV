// proJV studio -- the left column: sessions, the file tree.
//
// One switchboard, two panels stacked in one column (the shape of the reference
// window this was designed from):
//
//   Sessions   the panes THIS window owns, each one CARD: title + state on the first
//              line, then CPU / MEM / GPU as three thin progress bars.
//   Files      the workspace tree, with `>`/`@` on every row: send the path, or send
//              `@path` (the context form proJV already understands).
//
// This file draws and wires; it owns no state. Two rules learned the hard way:
//   - every row is reserved with a Dummy() before it is drawn at absolute rects, or
//     ImGui reports "SetCursorScreenPos() to extend window boundaries" and paints the
//     panel in pure red;
//   - a context menu is opened by the row and DRAWN ONCE after the loop: the same
//     popup name queried once per row is an ImGui id conflict.
#include "studio/studio_leftbar.h"

#include <algorithm>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "imgui.h"

#include "studio/design/gauges.h"
#include "studio/design/chrome.h"
#include "studio/design/path_text.h"
#include "studio/design/tokens.h"
#include "studio/design/toolbar.h"
#include "platform/system/isystem_stats.h"
#include "studio/studio_app.h"
#include "studio/studio_theme.h"
#include "studio/studio_ui.h"
#include "view/theme_manager.h"
#include "studio/ui/ui.h"

namespace studio {
namespace {

using layout::Rect;
using tokens::Metrics;
using tokens::Radius;
using tokens::Space;
using tokens::Type;
using ui::Palette;

ImU32 fld(const std::string ThemeColors::*field) {
    return studio_theme::field(field);
}

struct Panel {
    Rect head;
    Rect body;
};

Panel splitPanel(const Metrics& m, const Rect& box) {
    Panel out;
    if (box.empty()) return out;
    // ONE margin for all four edges, and one gap between the title and the body. The
    // panel used to use the small step for its own edge and no gap at all under the
    // title, so the title row and the toolbar row touched while the panel's outer margin
    // was half the size -- "up, down, left, right" all disagreed. Outer margin = Md,
    // inner gaps = Sm: that ordering is what makes a column read as one grid.
    const float pad = tokens::spacePx(m, Space::Md);
    const float inner = tokens::spacePx(m, Space::Sm);
    out.head = Rect{box.x + pad, box.y + pad, std::max(1.0f, box.w - 2.0f * pad), m.rowH};
    const float bodyY = out.head.bottom() + inner;
    out.body = Rect{box.x + pad, bodyY, std::max(1.0f, box.w - 2.0f * pad),
                    std::max(0.0f, box.bottom() - bodyY - pad)};
    return out;
}

void drawPanelTitle(const Metrics& m, const Rect& head, const std::string& title,
                    const std::string& right, const Palette& p) {
    if (head.empty()) return;
    ui::textAt(m, head, title, p.textDim, Type::Small, false, 0.0f, 0.5f);
    if (right.empty()) return;
    const float w = std::min(head.w, ui::measure(m, right, Type::Small, false));
    ui::textAt(m, Rect{head.right() - w, head.y, w, head.h},
               ui::fitLine(m, right, w, Type::Small, false), p.textDim, Type::Small, false, 0.0f,
               0.5f);
}

// One metric on ONE line: the label at the left, the track between, the value at the
// right. It used to be a caption line with a track under it -- six text rows for
// three numbers, which made the session card taller than the conversation it
// belonged to. The track has no outline: at four pixels an outline IS the bar.
void metricBar(const Metrics& m, const Rect& row, const std::string& label,
               const std::string& value, double fraction, ImU32 color, const std::string& tooltip) {
    if (row.empty()) return;
    const Palette p = ui::palette();
    const Type tier = Type::Caption;
    const float h = std::max(4.0f, m.hairline * 3.0f);
    const float pad = tokens::spacePx(m, Space::Xs);
    const float labelW = ui::measure(m, "GPU ", tier, false);
    const float valueW =
        std::min(row.w * 0.4f, ui::measure(m, value, tier, false) + tokens::spacePx(m, Space::Sm));
    ui::textAt(m, Rect{row.x, row.y, labelW, row.h}, label, p.textDim, tier, false, 0.0f, 0.5f);
    const Rect track{row.x + labelW + pad, row.y + (row.h - h) * 0.5f,
                     std::max(1.0f, row.w - labelW - valueW - 2.0f * pad), h};
    const float radius = h * 0.5f;
    ui::fillRound(track, p.inputBg, radius);
    const double f = fraction < 0.0 ? 0.0 : (fraction > 1.0 ? 1.0 : fraction);
    if (f > 0.0) {
        Rect fillBox = track;
        fillBox.w = std::max(radius * 2.0f, track.w * static_cast<float>(f));
        ui::fillRound(fillBox, studio_theme::mix(p.inputBg, color, 0.65f), radius);
    }
    ui::textAt(m, Rect{row.right() - valueW, row.y, valueW, row.h},
               ui::fitLine(m, value, valueW, tier, false), p.text, tier, false, 1.0f, 0.5f);
    if (!tooltip.empty() &&
        ImGui::IsMouseHoveringRect(ImVec2(track.x, track.y),
                                   ImVec2(track.right(), track.bottom())) &&
        ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows))
        ImGui::SetTooltip("%s", tooltip.c_str());
}

// The card's state word. It asks the pane, not the pane's last Screen: only the
// active pane's Screen is rebuilt each frame, so every other card kept a phase from
// the last time it was looked at ("the background session finished long ago, and the
// card still says it is running").
std::string paneStateText(App& app, const view_model::Screen& s, int index) {
    const bool busy = app.paneBusy(index);
    // The active pane's own status line is current and says more ("Running:
    // read_file (2/5)"); a background pane gets the live phase word.
    if (busy && index == app.activePane() && !s.statusText.empty()) return s.statusText;
    std::string live = app.paneActivity(index);
    return live.empty() ? std::string("Idle") : live;
}

// One session as ONE card: a title line (name + state) and three progress bars
// inside a single surface with one border. The title and the gauges used to be two
// loose strips that happened to sit next to each other; the container is what makes
// the row read as one object.
void drawSessionRow(App& app, const Metrics& m, const Rect& row, int index) {
    const Palette p = ui::palette();
    const bool activeRow = index == app.activePane();
    const bool busy = app.paneBusy(index);
    const std::string state = paneStateText(app, app.screenOf(index), index);
    const float gap = tokens::spacePx(m, Space::Xs);
    const float padX = tokens::spacePx(m, Space::Sm);
    const float radius = tokens::radiusPx(m, Radius::Md);
    const float lineH = m.rowH;

    // The whole card is one click target: click, right click and middle click all
    // belong to the pane. The bars submit no items, so they cannot steal the click.
    ImGui::SetCursorScreenPos(ImVec2(row.x, row.y));
    ImGui::PushID(index + 9000);
    const bool clicked = ImGui::InvisibleButton("##pane_card", ImVec2(row.w, row.h));
    const bool hovered = ImGui::IsItemHovered();
    const bool rightClicked = ImGui::IsItemClicked(ImGuiMouseButton_Right);
    const bool middleClicked = ImGui::IsMouseClicked(ImGuiMouseButton_Middle);
    ImGui::PopID();

    if (activeRow)
        ui::fillRound(row, p.selected, radius);
    else if (hovered)
        ui::fillRound(row, p.hover, radius);
    ui::stroke(row, activeRow ? p.accent : p.border,
               activeRow ? std::max(1.0f, m.hairline * 1.5f) : m.hairline, radius);

    const Rect top{row.x + padX, row.y + gap, std::max(1.0f, row.w - 2.0f * padX), lineH};
    const float stateW = std::min(top.w * 0.45f, ui::measure(m, state, Type::Small, false));
    const Rect nameBox{top.x, top.y, std::max(20.0f, top.w - stateW), lineH};
    ui::textAt(m, nameBox, ui::fitLine(m, app.paneTitle(index), nameBox.w, Type::Small, false),
               activeRow ? p.text : p.textDim, Type::Small, false, 0.0f, 0.5f);
    ui::textAt(m, Rect{top.right() - stateW, top.y, stateW, lineH},
               ui::fitLine(m, state, stateW, Type::Small, false),
               busy ? fld(&ThemeColors::statusRunning) : p.textDim, Type::Small, false, 1.0f, 0.5f);

    // The figures, one progress bar per metric, stacked inside the same container. A
    // session with no child process costs nothing measurable: the sampler reports
    // valid zeros there, and an unmeasurable GPU prints "-" with the reason. A pane
    // that is not ready yet shows "-" everywhere -- "0% / 0 KB / 0%" on a card that is
    // still starting reads as "measured, idle", which is a different claim.
    const GroupSample sample = app.paneSample(index);
    const bool ready = app.paneReady(index);
    const float capH = tokens::linePx(m, Type::Caption);
    const float barH = std::max(4.0f, m.hairline * 4.0f);
    const float barW = std::max(1.0f, row.w - 2.0f * padX);
    const double cpuPct = sample.cpuValid ? sample.cpuPercent : 0.0;
    const std::string memValue =
        ready && sample.memValid ? gauges::humanBytes(sample.rssBytes) : std::string("-");
    std::optional<double> gpuPct;
    if (ready && sample.gpu.valid) gpuPct = sample.gpu.utilPercent;
    const ImU32 dim = p.textDim;
    float y = top.bottom() + gap;
    const float metricH = std::max(capH, barH);
    metricBar(m, Rect{row.x + padX, y, barW, metricH}, "CPU",
              ready ? gauges::percentLabel(sample.cpuValid ? cpuPct : 0.0) : std::string("-"),
              ready ? gauges::fraction(cpuPct, 100.0) : 0.0, ready ? p.accent : dim,
              ready ? "this session's processes, percent of the whole machine"
                    : "this session is still starting");
    y += metricH + gap * 0.5f;
    metricBar(m, Rect{row.x + padX, y, barW, metricH}, "MEM", memValue,
              ready
                  ? gauges::fraction(static_cast<double>(sample.rssBytes), 1024.0 * 1024.0 * 1024.0)
                  : 0.0,
              ready ? p.info : dim, "resident memory of this session's processes");
    y += metricH + gap * 0.5f;
    metricBar(m, Rect{row.x + padX, y, barW, metricH}, "GPU",
              ready ? gauges::percentLabel(gpuPct) : std::string("-"),
              ready ? gauges::fraction(gpuPct.value_or(0.0), 100.0) : 0.0, ready ? p.success : dim,
              ready ? (sample.gpu.valid ? "GPU engine utilization of this session"
                                        : ("GPU unknown: " + sample.gpu.reason))
                    : "this session is still starting");

    if (clicked) app.activatePane(index);
    if (rightClicked) {
        app.setContextPane(index);
        ImGui::OpenPopup("##pane_menu");
    }
    // Middle click closes (the reference window's habit). A busy pane refuses and says
    // why in the receipt, instead of orphaning its worker.
    if (hovered && middleClicked) app.closePane(index);
}

void drawDailyCard(App& app, const Metrics& m, const Rect& row) {
    const Palette p = ui::palette();
    const bool active = app.showingDaily();
    const float gap = tokens::spacePx(m, Space::Xs);
    const float padX = tokens::spacePx(m, Space::Sm);
    const float radius = tokens::radiusPx(m, Radius::Md);

    ImGui::SetCursorScreenPos(ImVec2(row.x, row.y));
    ImGui::PushID(9100);
    const bool clicked = ImGui::InvisibleButton("##daily_card", ImVec2(row.w, row.h));
    const bool hovered = ImGui::IsItemHovered();
    ImGui::PopID();

    if (active)
        ui::fillRound(row, p.selected, radius);
    else if (hovered)
        ui::fillRound(row, p.hover, radius);
    ui::stroke(row, active ? p.accent : p.border,
               active ? std::max(1.0f, m.hairline * 1.5f) : m.hairline, radius);

    // One line, like a session card's title row: the name on the left, its state on
    // the right. No gauges: the daily pane's work is one process tree, not five
    // children, and its point is the schedule, not the CPU.
    const std::string state = app.dailyStateText();
    const Rect top{row.x + padX, row.y + gap, std::max(1.0f, row.w - 2.0f * padX), m.rowH};
    const float stateW = std::min(top.w * 0.45f, ui::measure(m, state, Type::Small, false));
    const Rect nameBox{top.x, top.y, std::max(20.0f, top.w - stateW), m.rowH};
    const std::string title = app.dailyReady() ? app.dailyTitle() : "Daily  (off)";
    ui::textAt(m, nameBox, ui::fitLine(m, title, nameBox.w, Type::Small, false),
               active ? p.text : p.textDim, Type::Small, false, 0.0f, 0.5f);
    ui::textAt(m, Rect{top.right() - stateW, top.y, stateW, m.rowH},
               ui::fitLine(m, state, stateW, Type::Small, false),
               app.dailyBusy() ? fld(&ThemeColors::statusRunning) : p.textDim, Type::Small, false,
               1.0f, 0.5f);
    if (clicked) app.showDaily();
}

void drawSessionsPanel(App& app, const Frame& f, const Rect& boxIn) {
    const Metrics& m = f.metrics;
    const Palette p = ui::palette();
    if (boxIn.empty()) return;
    // The Daily card sits ABOVE the Sessions panel: the assistant that is always
    // there comes first in the column, and the sessions the user starts are the list
    // below it. Sessions start at zero -- this card is what the window opens on.
    const float cardH = m.rowH + 2.0f * tokens::spacePx(m, Space::Xs);
    drawDailyCard(app, m, Rect{boxIn.x, boxIn.y, boxIn.w, cardH});
    const float gapBelow = tokens::spacePx(m, Space::Sm);
    const Rect box{boxIn.x, boxIn.y + cardH + gapBelow, boxIn.w,
                   std::max(1.0f, boxIn.h - cardH - gapBelow)};
    ui::fillRound(box, p.surface, tokens::radiusPx(m, Radius::Md));
    const Panel panel = splitPanel(m, box);
    drawPanelTitle(m, panel.head, "Sessions  (" + std::to_string(app.paneCount()) + "/5)", "", p);
    const float bw = ui::buttonWidth(m, "+ New", ui::Btn::Ghost);
    const Rect newBox{panel.head.right() - bw, panel.head.y, bw, panel.head.h};
    if (ui::buttonAt(m, newBox, "+ New", ui::Btn::Ghost,
                     "start a session in the folder the tree is showing"))
        app.startPaneHere(app.tree().root());

    if (app.paneCount() <= 0) return;
    const float rowH = f.sessionsRowH > 0.0f ? f.sessionsRowH : 2.0f * m.rowH;
    if (!ui::beginScroll("##sessions", panel.body, m, p.surface)) {
        ui::endScroll(false);
        return;
    }
    const float gap = tokens::spacePx(m, Space::Sm);
    for (int i = 0; i < app.paneCount(); ++i) {
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const float w = std::max(1.0f, ImGui::GetContentRegionAvail().x);
        // Reserve the card before drawing into it: the card is drawn at absolute
        // rects, and moving the cursor past the content without an item is the ImGui
        // error that paints the panel red.
        ImGui::Dummy(ImVec2(w, rowH));
        drawSessionRow(app, m, Rect{origin.x, origin.y, w, rowH}, i);
        ImGui::SetCursorScreenPos(ImVec2(origin.x, origin.y + rowH + gap));
        ImGui::Dummy(ImVec2(w, 0.0f)); // the gap between two cards
    }
    // One menu for the card that was right-clicked (see the file header). The
    // padding is pushed BEFORE BeginPopup: a popup reads WindowPadding when its
    // window starts, so a push inside the block does nothing and the labels run
    // into the border.
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,
                        ImVec2(tokens::spacePx(m, Space::Md), tokens::spacePx(m, Space::Sm)));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,
                        ImVec2(tokens::spacePx(m, Space::Sm), tokens::spacePx(m, Space::Xs)));
    if (ImGui::BeginPopup("##pane_menu")) {
        const int target = app.contextPane();
        if (target >= 0 && target < app.paneCount()) {
            ImGui::TextUnformatted(app.paneTitle(target).c_str());
            ImGui::Separator();
            if (ImGui::MenuItem("Make this the active pane", nullptr, target == app.activePane()))
                app.activatePane(target);
            if (ImGui::MenuItem("Close this pane")) app.closePane(target);
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar(2);
    ui::endScroll(false);
}

// ---- Files ---------------------------------------------------------------

void drawFilesPanel(App& app, const Frame& f, const Rect& box) {
    const Metrics& m = f.metrics;
    const Palette p = ui::palette();
    if (box.empty()) return;
    ui::fillRound(box, p.surface, tokens::radiusPx(m, Radius::Md));
    const Panel panel = splitPanel(m, box);

    // The title carries the collapse chevron: a click folds the whole column to its
    // strip, for the frames where the transcript should have the width. The chevron is a
    // TRIANGLE, not a "v"/">" -- a letter standing in for a shape is the one thing design
    // 03 rules out, and it also made the title's ink start 3 px right of every other row.
    const float chev = std::min(m.iconSize, panel.head.h);
    const Rect chevBox{panel.head.right() - chev, panel.head.y, chev, chev};
    const Rect titleBox{panel.head.x, panel.head.y,
                        std::max(1.0f, panel.head.w - chev - tokens::spacePx(m, Space::Sm)),
                        panel.head.h};
    if (ui::listRowAt(m, titleBox, "Files", false, false, Type::Small))
        app.setLeftOpen(!app.leftOpen());
    {
        // The marker itself: down when the column is open, right when it is folded.
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float cx = chevBox.x + chevBox.w * 0.5f;
        const float cy = chevBox.y + chevBox.h * 0.5f;
        const float r = tokens::typePx(m, Type::Small) * 0.28f;
        const ImU32 col = p.textDim;
        if (app.leftOpen())
            dl->AddTriangleFilled(ImVec2(cx - r, cy - r * 0.6f), ImVec2(cx + r, cy - r * 0.6f),
                                  ImVec2(cx, cy + r * 0.7f), col);
        else
            dl->AddTriangleFilled(ImVec2(cx - r * 0.6f, cy - r), ImVec2(cx - r * 0.6f, cy + r),
                                  ImVec2(cx + r * 0.7f, cy), col);
    }
    if (!app.leftOpen()) return;
    drawPanelTitle(m,
                   Rect{panel.head.x + titleBox.w, panel.head.y,
                        std::max(1.0f, panel.head.w - titleBox.w), panel.head.h},
                   "", app.tree().rootError(), p);

    // Toolbar: parent directory | path (Enter re-roots) | + a session here | refresh.
    // The four rects come from `design::splitToolbarRow` -- fixed squares, one growing
    // field, one centre line, one margin at both ends. It was arithmetic written here for
    // three rounds, and each round got one of those four rules wrong; the function has a
    // unit test, so the fourth round cannot.
    const float cell = m.controlH;
    // The icon squares are SMALLER than the row: a 41 px square around a 21 px glyph left
    // 10 px of dead space on each side, so the space between two icons measured twice the
    // space between an icon and the field -- the two trailing glyphs read as detached
    // ("left right, scattered"). The row keeps its full height; only the squares shrink.
    // ONE control height for the row, from the token set: the field frame and the three
    // icon squares are the same box, so they share a centre line at any window size or
    // DPI -- no per-size number here.
    const float cellSide = m.controlH;
    const float gap = tokens::spacePx(m, Space::Sm);
    // The parent this takes is a BAND one cell tall, not the whole panel body: the
    // splitter centres its cells on the parent's middle, so handing it the body put the
    // row in the vertical centre of a 1000 px panel -- the empty space above the toolbar
    // was the rest of the "band" it thought it had been given.
    // The band stops where the ROWS stop, not where the card does: the tree scrolls, so
    // its rows give up the scrollbar's width, and a toolbar that ignored that ended 14 px
    // further right than every row under it -- the "left right do not line up" report.
    const float scrollW = ImGui::GetStyle().ScrollbarSize;
    const Rect rowBand{panel.body.x, panel.body.y, std::max(1.0f, panel.body.w - scrollW), cell};
    const studio::design::ToolbarRow row =
        studio::design::splitToolbarRow(rowBand, 4, cellSide, gap);
    if (row.cells.size() != 4) return;
    const Rect up = row.cells[0];
    const Rect fieldBox = row.cells[1];
    const Rect plus = row.cells[2];
    const Rect refresh = row.cells[3];

    // Line icons, not "..", "+" and "R": those were the last letters in the window,
    // and next to the rail they read as a different product (design 03, section 3).
    if (ui::iconButton(m, up, actions::Icon::Up)) {
        app.setTreeRoot(std::filesystem::path(app.tree().root()).parent_path().string());
    } else if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("parent directory");
    }
    static std::string rootEdit;
    if (rootEdit != app.tree().root()) rootEdit = app.tree().root();
    ImGui::SetCursorScreenPos(ImVec2(fieldBox.x, fieldBox.y));
    if (ui::field(m, "##root", &rootEdit, "workspace path", false, fieldBox.w))
        app.setTreeRoot(rootEdit);
    if (ui::iconButton(m, plus, actions::Icon::Plus)) {
        app.startPaneHere(app.tree().root());
    } else if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("start a session in this folder");
    }
    if (ui::iconButton(m, refresh, actions::Icon::Refresh)) {
        app.tree().refresh();
        app.setReceipt("tree refreshed");
    } else if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("re-read the open folders");
    }

    const Rect body{panel.body.x, fieldBox.bottom() + gap, std::max(1.0f, panel.body.w - scrollW),
                    std::max(0.0f, panel.body.bottom() - fieldBox.bottom() - gap)};
    if (body.empty()) return;
    if (app.tree().root().empty()) {
        ui::textAt(m, body, "no workspace", p.textDim, Type::Small, false, 0.0f, 0.0f);
        return;
    }
    if (!ui::beginScroll("##files", body, m, p.surface)) {
        ui::endScroll(false);
        return;
    }
    const std::vector<ftree::Row> rows = app.tree().rows();
    const float iconBox = 22.0f * m.factor;
    const float iconsW = 2.0f * iconBox;
    const ToolPaths& roots = app.toolPaths();
    for (int i = 0; i < static_cast<int>(rows.size()); ++i) {
        const ftree::Row& row = rows[static_cast<size_t>(i)];
        const float w = std::max(1.0f, ImGui::GetContentRegionAvail().x);
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        ImGui::Dummy(ImVec2(w, m.rowH)); // reserve the row (see the sessions loop)
        const Rect rowBox{origin.x, origin.y, w, m.rowH};
        const bool selected = i == app.treeSelected();
        const bool showIcons = w >= 150.0f * m.factor;
        const Rect labelBox{rowBox.x, rowBox.y, showIcons ? std::max(20.0f, w - iconsW) : w,
                            m.rowH};
        const bool clicked =
            ui::listRowAt(m, labelBox, "##" + row.path, selected, false, Type::Small);
        const bool doubleClicked = ui::listRowDoubleClicked();
        if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
            app.setContextPath(row.path, row.isDir);
            ImGui::OpenPopup("##file_menu");
        }

        std::string violation;
        const bool notAllowed =
            !roots.empty() && !roots.resolve(row.path, false, violation).empty();
        const float indent = tokens::spacePx(m, Space::Sm) * static_cast<float>(row.depth + 1);
        // The expand marker is drawn, not typed: "v" and ">" at Small were the only
        // letters left in a column of icons.
        if (row.isDir) {
            const Rect mark{labelBox.x + indent - tokens::spacePx(m, Space::Md), labelBox.y,
                            tokens::spacePx(m, Space::Md), labelBox.h};
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImVec2 c(mark.x + mark.w * 0.5f, mark.y + mark.h * 0.5f);
            const float r = tokens::typePx(m, Type::Caption) * 0.30f;
            const float th = std::max(1.0f, m.hairline);
            if (row.expanded) {
                dl->AddLine(ImVec2(c.x - r, c.y - r * 0.5f), ImVec2(c.x, c.y + r * 0.5f), p.textDim,
                            th);
                dl->AddLine(ImVec2(c.x, c.y + r * 0.5f), ImVec2(c.x + r, c.y - r * 0.5f), p.textDim,
                            th);
            } else {
                dl->AddLine(ImVec2(c.x - r * 0.5f, c.y - r), ImVec2(c.x + r * 0.5f, c.y), p.textDim,
                            th);
                dl->AddLine(ImVec2(c.x + r * 0.5f, c.y), ImVec2(c.x - r * 0.5f, c.y + r), p.textDim,
                            th);
            }
        }
        const Rect nameBox{labelBox.x + indent, labelBox.y,
                           std::max(1.0f, labelBox.w - indent - tokens::spacePx(m, Space::Xs)),
                           labelBox.h};
        ui::textAt(m, nameBox, ui::fitLine(m, row.name, nameBox.w, Type::Small, false),
                   notAllowed ? p.textDim : (row.isDir ? p.text : p.textDim), Type::Small, false,
                   0.0f, 0.5f);
        const bool hovering = ImGui::IsMouseHoveringRect(ImVec2(rowBox.x, rowBox.y),
                                                         ImVec2(rowBox.right(), rowBox.bottom()));
        if (hovering && notAllowed)
            ImGui::SetTooltip("outside the agent's allowed roots: the path can be sent, the agent "
                              "cannot open it");

        // The two send actions: the plain path, and the "@" context form. Line icons,
        // like every other control in the window -- the row used to be the last place
        // where a character stood in for an action.
        if (showIcons) {
            for (int k = 0; k < 2; ++k) {
                const Rect icon{rowBox.right() - static_cast<float>(2 - k) * iconBox, rowBox.y,
                                iconBox, m.rowH};
                ImGui::SetCursorScreenPos(ImVec2(icon.x, icon.y));
                ImGui::PushID(i * 2 + k);
                const bool hit = ImGui::InvisibleButton("##send", ImVec2(icon.w, icon.h));
                const bool hovered = ImGui::IsItemHovered();
                ImGui::PopID();
                if (hovered) ui::fillRound(icon, p.hover, tokens::radiusPx(m, Radius::Xs));
                ui::icon(m, icon, k == 0 ? actions::Icon::Send : actions::Icon::At,
                         hovered ? p.text : p.textDim);
                if (hit) app.injectPromptText(path_text::payload(row.path, k == 1));
            }
        }

        if (clicked) {
            app.setTreeSelected(i);
            if (row.isDir) app.tree().toggle(row.path);
        }
        if (doubleClicked && row.isDir) app.setTreeRoot(row.path);
        if (doubleClicked && !row.isDir) app.injectPromptText(path_text::payload(row.path, false));

        ImGui::SetCursorScreenPos(ImVec2(origin.x, origin.y + m.rowH));
    }
    // The loop's trailing SetCursorScreenPos makes the rows contiguous, but it
    // leaves ImGui's "cursor moved" flag set with no item after the last row.
    // Because m.rowH is fractional at 2x DPI and ImGui truncates item positions,
    // that cursor lands a sub-pixel past the content max and trips the "extend
    // window boundaries" assert. Submit a zero-size item to clear the flag
    // without changing the row layout.
    ImGui::Dummy(ImVec2(0.0f, 0.0f));
    // One menu for the row that was right-clicked (see the file header). Same
    // padding rule as the pane menu: push before the popup, pop after it ends.
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,
                        ImVec2(tokens::spacePx(m, Space::Md), tokens::spacePx(m, Space::Sm)));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,
                        ImVec2(tokens::spacePx(m, Space::Sm), tokens::spacePx(m, Space::Xs)));
    if (ImGui::BeginPopup("##file_menu")) {
        const std::string cpath = app.contextPath();
        const bool cisDir = app.contextIsDir();
        if (!cpath.empty()) {
            std::string cname = std::filesystem::path(cpath).filename().string();
            if (cname.empty()) cname = cpath;
            ImGui::TextUnformatted(cname.c_str());
            ImGui::Separator();
            if (ImGui::MenuItem("Send the path"))
                app.injectPromptText(path_text::payload(cpath, false));
            if (ImGui::MenuItem("Send @path"))
                app.injectPromptText(path_text::payload(cpath, true));
            if (ImGui::MenuItem("Copy the absolute path")) ImGui::SetClipboardText(cpath.c_str());
            if (cisDir) {
                ImGui::Separator();
                if (ImGui::MenuItem("Start a session here")) app.startPaneHere(cpath);
                if (ImGui::MenuItem("Make this the tree root")) app.setTreeRoot(cpath);
            }
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar(2);
    ui::endScroll(false);
}

} // namespace

void drawLeftBar(App& app, const Frame& f) {
    if (!f.leftOpen || f.left.empty()) return;
    drawSessionsPanel(app, f, f.leftSessions);
    drawFilesPanel(app, f, f.leftFiles);
    // One handle between the panels. The tree takes every pixel that is left.
    if (!f.leftSplit.empty()) {
        const Metrics& m = f.metrics;
        const Palette p = ui::palette();
        const float y = f.leftSplit.y + f.leftSplit.h * 0.5f;
        ui::fill(Rect{f.leftSplit.x, y - m.hairline * 0.5f, f.leftSplit.w, m.hairline}, p.divider);
        ImGui::SetCursorScreenPos(ImVec2(f.leftSplit.x, f.leftSplit.y));
        ImGui::InvisibleButton("##split", ImVec2(f.leftSplit.w, f.leftSplit.h));
        if (ImGui::IsItemHovered() || ImGui::IsItemActive())
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
        // The click used to be thrown away here: the cursor changed and nothing
        // moved. The share is seeded from the height actually drawn, so the first
        // drag starts exactly where the handle is.
        if (ImGui::IsItemActive()) {
            const float base = app.sessionsShareFrac() > 0.0f
                                   ? app.sessionsShareFrac()
                                   : (f.left.h > 0.0f ? f.leftSessions.h / f.left.h : 0.0f);
            app.setSessionsShareFrac(chrome::dragSessionsShare(base, ImGui::GetIO().MouseDelta.y,
                                                               f.left.h, m.rowH, m.factor));
        } else if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
            app.setSessionsShareFrac(chrome::kSessionsDefaultFrac);
        }
    }
}

} // namespace studio
