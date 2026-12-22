// proJV studio -- the left column: the Daily card, two tabs, and what the tab shows.
//
//   Daily          always on top of the column, in both tabs: the assistant that is
//                  always there, its name on the left and its state on the right.
//   Sessions tab   the panes THIS window owns, each one a CARD: "#<id+1> <leaf> :
//                  <title>" and the state on the first line, then CPU / MEM / GPU as
//                  three thin progress bars. A slot with no runtime instance says
//                  "Sleeping zzZ" and shows "-" for all three.
//   Files tab      the workspace tree, with `>`/`@` on every row (send the path, or
//                  send `@path`); a double-click on a file opens it with the desktop's
//                  default program, on a directory it re-roots the tree.
//
// The two pages share one content card -- they are tabs of it, not two panels with a
// splitter between them -- and the fold chevron lives on the tab strip: folding the
// column leaves a narrow rail with the expand chevron, so a folded column can be
// brought back (the chevron used to sit in the Files title row and folded away with it).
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
#include "studio/design/open_path.h"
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

// The fold chevron: a filled triangle, pointing down while the column is open and
// right while it is folded. A shape, not a letter standing in for one. The Files
// title carried this marker before the tab strip did.
void drawChevron(const Metrics& m, const Rect& box, bool open, ImU32 color) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float cx = box.x + box.w * 0.5f;
    const float cy = box.y + box.h * 0.5f;
    const float r = tokens::typePx(m, Type::Small) * 0.30f;
    if (open)
        dl->AddTriangleFilled(ImVec2(cx - r, cy - r * 0.6f), ImVec2(cx + r, cy - r * 0.6f),
                              ImVec2(cx, cy + r * 0.7f), color);
    else
        dl->AddTriangleFilled(ImVec2(cx - r * 0.6f, cy - r), ImVec2(cx - r * 0.6f, cy + r),
                              ImVec2(cx + r * 0.7f, cy), color);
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
    if (app.paneSleeping(index)) return "Sleeping zzZ"; // no instance: no phase to read
    const bool busy = app.paneBusy(index);
    // The active pane's own status line is current and says more ("Running:
    // read_file (2/5)"); a background pane gets the live phase word.
    if (busy && index == app.activePane() && !app.showingDaily() && !s.statusText.empty())
        return s.statusText;
    std::string live = app.paneActivity(index);
    return live.empty() ? std::string("Idle") : live;
}

// One session as ONE card: a title line (name + state) and three progress bars
// inside a single surface with one border. The title and the gauges used to be two
// loose strips that happened to sit next to each other; the container is what makes
// the row read as one object.
void drawSessionRow(App& app, const Metrics& m, const Rect& row, int index) {
    const Palette p = ui::palette();
    const bool activeRow = index == app.activePane() && !app.showingDaily();
    const bool busy = app.paneBusy(index);
    const bool sleeping = app.paneSleeping(index);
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
    // What the shortened name cannot say: the whole "workspace : title" on hover.
    if (ImGui::IsMouseHoveringRect(ImVec2(nameBox.x, nameBox.y),
                                   ImVec2(nameBox.right(), nameBox.bottom()))) {
        const std::string tip =
            sleeping ? app.paneTooltip(index) + " (asleep: click to wake)" : app.paneTooltip(index);
        ImGui::SetTooltip("%s", tip.c_str());
    }

    // The figures, one progress bar per metric, stacked inside the same container. A
    // session with no child process costs nothing measurable: the sampler reports
    // valid zeros there, and an unmeasurable GPU prints "-" with the reason. A slot
    // that is asleep (or starting) shows "-" everywhere: it has no instance, so there
    // is nothing to measure, and a stale sample from before it slept would be a lie.
    const GroupSample sample = app.paneSample(index);
    const bool ready = app.paneReady(index);
    const std::string notReadyWhy = sleeping ? std::string("this session is asleep")
                                             : std::string("this session is still starting");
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
              ready ? "this session's processes, percent of the whole machine" : notReadyWhy);
    y += metricH + gap * 0.5f;
    metricBar(m, Rect{row.x + padX, y, barW, metricH}, "MEM", memValue,
              ready
                  ? gauges::fraction(static_cast<double>(sample.rssBytes), 1024.0 * 1024.0 * 1024.0)
                  : 0.0,
              ready ? p.info : dim,
              ready ? "resident memory of this session's processes" : notReadyWhy);
    y += metricH + gap * 0.5f;
    metricBar(m, Rect{row.x + padX, y, barW, metricH}, "GPU",
              ready ? gauges::percentLabel(gpuPct) : std::string("-"),
              ready ? gauges::fraction(gpuPct.value_or(0.0), 100.0) : 0.0, ready ? p.success : dim,
              ready ? (sample.gpu.valid ? "GPU engine utilization of this session"
                                        : ("GPU unknown: " + sample.gpu.reason))
                    : notReadyWhy);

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

// ---- the tab strip -------------------------------------------------------

// Two tabs and the fold chevron, in one row between the Daily card and the content
// card. The selected tab is the bright word with an accent underline; the colours come
// from the palette like everything else in this window.
void drawTabStrip(App& app, const Frame& f, const Rect& box) {
    const Metrics& m = f.metrics;
    const Palette p = ui::palette();
    if (box.empty()) return;
    const float padX = tokens::spacePx(m, Space::Sm);
    const float underline = std::max(2.0f, m.hairline * 2.0f);
    float x = box.x;
    const struct {
        LeftTab tab;
        const char* label;
        int id;
    } tabs[] = {{LeftTab::Sessions, "Sessions", 9201}, {LeftTab::Files, "Files", 9202}};
    for (const auto& t : tabs) {
        const float w = ui::measure(m, t.label, Type::Small, false) + 2.0f * padX;
        const Rect cell{x, box.y, w, box.h};
        const bool on = app.leftTab() == t.tab;
        ImGui::SetCursorScreenPos(ImVec2(cell.x, cell.y));
        ImGui::PushID(t.id);
        const bool clicked = ImGui::InvisibleButton("##tab", ImVec2(cell.w, cell.h));
        const bool hovered = ImGui::IsItemHovered();
        ImGui::PopID();
        ui::textAt(m, cell, t.label, on ? p.text : p.textDim, Type::Small, false, 0.5f, 0.5f);
        if (on) {
            ui::fill(Rect{cell.x + padX * 0.5f, cell.bottom() - underline,
                          std::max(1.0f, cell.w - padX), underline},
                     p.accent);
        } else if (hovered) {
            ui::fill(Rect{cell.x + padX * 0.5f, cell.bottom() - underline,
                          std::max(1.0f, cell.w - padX), underline},
                     p.divider);
        }
        if (clicked && !on) app.setLeftTab(t.tab);
        x += w + tokens::spacePx(m, Space::Xs);
    }
    // The fold chevron, at the right end of the strip: the one control that closes the
    // column (the folded rail below brings it back).
    const float side = std::min(m.controlH, box.h);
    const Rect chevBox{box.right() - side, box.y + (box.h - side) * 0.5f, side, side};
    ImGui::SetCursorScreenPos(ImVec2(chevBox.x, chevBox.y));
    ImGui::PushID(9203);
    const bool clicked = ImGui::InvisibleButton("##left_fold", ImVec2(chevBox.w, chevBox.h));
    const bool hovered = ImGui::IsItemHovered();
    ImGui::PopID();
    if (hovered) ui::fillRound(chevBox, p.hover, tokens::radiusPx(m, Radius::Xs));
    drawChevron(m, chevBox, true, hovered ? p.text : p.textDim);
    if (hovered) ImGui::SetTooltip("fold the column (the chevron on the rail brings it back)");
    if (clicked) app.setLeftOpen(false);
}

// ---- Sessions page -------------------------------------------------------

void drawSessionsPanel(App& app, const Frame& f, const Rect& box) {
    const Metrics& m = f.metrics;
    const Palette p = ui::palette();
    if (box.empty()) return;
    ui::fillRound(box, p.surface, tokens::radiusPx(m, Radius::Md));
    const Panel panel = splitPanel(m, box);
    drawPanelTitle(m, panel.head, "Sessions (" + std::to_string(app.paneCount()) + ")", "", p);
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
    // The card's index IS its slot (0..kMaxPanes-1): an empty slot has no card, and a
    // closed pane's slot stays free for the next one instead of shifting the rest.
    for (int i = 0; i < kMaxPanes; ++i) {
        if (!app.slotFilled(i)) continue;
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
        if (app.slotFilled(target)) {
            ImGui::TextUnformatted(app.paneTitle(target).c_str());
            ImGui::Separator();
            if (ImGui::MenuItem("Make this the active pane",
                                nullptr, target == app.activePane() && !app.showingDaily()))
                app.activatePane(target);
            if (ImGui::MenuItem("Close this pane")) app.closePane(target);
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar(2);
    ui::endScroll(false);
}

// ---- Files page ----------------------------------------------------------

void drawFilesPanel(App& app, const Frame& f, const Rect& box) {
    const Metrics& m = f.metrics;
    const Palette p = ui::palette();
    if (box.empty()) return;
    ui::fillRound(box, p.surface, tokens::radiusPx(m, Radius::Md));
    const Panel panel = splitPanel(m, box);
    // The Files title keeps its right-hand text: the tree's last root error. The fold
    // chevron that used to sit here moved to the tab strip.
    drawPanelTitle(m, panel.head, "Files", app.tree().rootError(), p);

    // Toolbar: parent directory | path (Enter re-roots) | + a session here | refresh.
    // The four rects come from `design::splitToolbarRow` -- fixed squares, one growing
    // field, one centre line, one margin at both ends.
    const float cell = m.controlH;
    const float cellSide = m.controlH;
    const float gap = tokens::spacePx(m, Space::Sm);
    // The parent this takes is a BAND one cell tall, not the whole panel body: the
    // splitter centres its cells on the parent's middle, so handing it the body put the
    // row in the vertical centre of a 1000 px panel.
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
        // A double-click on a FILE hands it to the desktop's default program. Sending
        // the path to the prompt did not go away -- the two icons on the row and the
        // context menu still do that; double-click now means "open it".
        if (doubleClicked && !row.isDir) {
            std::error_code ec;
            std::string why;
            if (!std::filesystem::exists(std::filesystem::path(row.path), ec) || ec)
                why = "no such file";
            else if (!openLocalPath(row.path, &why))
                why = why.empty() ? std::string("the desktop refused") : why;
            if (!why.empty()) app.setReceipt("cannot open " + row.name + ": " + why);
        }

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
            if (!cisDir && ImGui::MenuItem("Open with the default program")) {
                std::string why;
                if (!openLocalPath(cpath, &why))
                    app.setReceipt("cannot open " + cname + ": " +
                                   (why.empty() ? std::string("the desktop refused") : why));
            }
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

// ---- the folded column ---------------------------------------------------

// Folded, the column is a narrow rail with one control: the expand chevron. Without
// it a folded column had no way back at all -- the fold lived in the Files title row,
// which disappears together with the panel it was in.
void drawLeftRail(App& app, const Frame& f, const Rect& box) {
    const Metrics& m = f.metrics;
    const Palette p = ui::palette();
    if (box.empty()) return;
    ui::fillRound(box, p.surface, tokens::radiusPx(m, Radius::Md));
    const float side = std::min(box.w, m.controlH);
    const Rect btn{box.x + (box.w - side) * 0.5f, box.y + tokens::spacePx(m, Space::Sm), side,
                   side};
    ImGui::SetCursorScreenPos(ImVec2(btn.x, btn.y));
    ImGui::PushID(9300);
    const bool clicked = ImGui::InvisibleButton("##left_expand", ImVec2(btn.w, btn.h));
    const bool hovered = ImGui::IsItemHovered();
    ImGui::PopID();
    if (hovered) ui::fillRound(btn, p.hover, tokens::radiusPx(m, Radius::Xs));
    drawChevron(m, btn, false, hovered ? p.text : p.textDim);
    if (hovered) ImGui::SetTooltip("show the sessions and files column");
    if (clicked) app.setLeftOpen(true);
}

} // namespace

void drawLeftBar(App& app, const Frame& f) {
    if (!f.leftOpen) {
        drawLeftRail(app, f, f.leftRail);
        return;
    }
    if (f.left.empty()) return;
    // Daily first (always there), then the tab strip, then the one content card.
    drawDailyCard(app, f.metrics, f.leftDaily);
    drawTabStrip(app, f, f.leftTabs);
    if (app.leftTab() == LeftTab::Sessions)
        drawSessionsPanel(app, f, f.leftContent);
    else
        drawFilesPanel(app, f, f.leftContent);
}

} // namespace studio
