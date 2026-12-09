// proJV studio -- the main screen (see studio_ui.h).
//
// Every string on this screen comes from view_model::Screen. That is the whole
// point of the exercise: this file owns LAYOUT, not wording. If a label, a colour
// reference or a derived summary is wrong here, it is wrong in the TUI too,
// because both read the same derivation.
//
// What changed in the rebuild: the bands are computed by design/layout before
// anything is drawn (see Frame), every control comes from studio/ui (one radius,
// one padding, one hover state), and every string is fitted to its box. There is
// no `static float height` left in this file, and no width counted in characters.
#include "studio/studio_ui.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "imgui.h"

#include "view/diff_rows.h"
#include "common/debug_log.h"
#include "view/speaker_slots.h"
#include "studio/design/actions.h"
#include "studio/design/chrome.h"
#include "studio/design/fit.h"
#include "studio/design/layout.h"
#include "studio/design/tokens.h"
#include "studio/studio_app.h"
#include "studio/studio_input.h"
#include "studio/studio_leftbar.h"
#include "studio/studio_markdown.h"
#include "studio/studio_text.h"
#include "studio/studio_theme.h"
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

// One text surface for the whole chat: it owns the selection and the layout cache.
TextSurface g_surface;
// The frame of the last drawFrame call: the composer, the slash menu and the
// modals align to the grid the shell computed, not to their own idea of it.
Frame g_frame;

// The TUI's spinner is FTXUI charset 8 (U+2596..), which neither Consolas nor
// Microsoft YaHei carries -- it rendered as a "?" box. A GUI has to use glyphs the
// loaded fonts actually have, so the rotation is the classic ASCII one.
// A drawn arc, not a terminal glyph. "|/-\\" is what a TUI has to work with; in a
// window it reads as a stray character sitting next to a label, and at Caption
// size it is three pixels of ink. One turn per 72 frames, and the phase comes from
// the frame count (not the wall clock), so a screenshot run stays reproducible.
void drawSpinner(const Metrics& m, const layout::Rect& box, ImU32 colour) {
    if (box.w < 6.0f || box.h < 6.0f) return;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float r = std::max(2.0f, std::min(box.w, box.h) * 0.26f);
    const ImVec2 c{box.x + box.w * 0.5f, box.y + box.h * 0.5f};
    const float turn = 6.2831853f * static_cast<float>(ImGui::GetFrameCount() % 72) / 72.0f;
    dl->PathClear();
    dl->PathArcTo(c, r, turn, turn + 4.4f, 18); // ~70% of a circle, the gap is the motion
    dl->PathStroke(colour, ImDrawFlags_None, std::max(1.0f, m.hairline * 2.0f));
}

ImU32 fld(const std::string& name) {
    return studio_theme::fieldNamed(name);
}

// A chat row's card colour, straight from the theme's bubble fields: the same
// values the TUI paints its blocks with.
ImU32 bubbleBg(const view_model::ChatRow& row) {
    const ThemeColors& T = ThemeManager::instance().current();
    if (row.kind == "user") return studio_theme::fromHex(T.bubbleUserBg);
    if (row.kind == "assistant" || row.kind == "speaker" || row.kind == "thinking")
        return studio_theme::fromHex(T.bubbleAssistantBg);
    if (row.kind == "system") return studio_theme::fromHex(T.bubbleSystemBg);
    if (row.kind == "tool" || row.kind == "result") return studio_theme::fromHex(T.toolBg);
    return studio_theme::fromHex(T.bubbleDefaultBg);
}

// The view model carries the TUI's terminal labels ("-- You --") so a snapshot is
// byte-identical on both sides. In a window those box-drawing characters read as a
// terminal artefact left on screen, so the studio strips the dashes and renders the
// same words as a small caption in the row's accent colour. Data unchanged,
// presentation de-terminalised.
std::string displayLabel(const std::string& label) {
    static const std::string dash = "\xe2\x94\x80\xe2\x94\x80"; // U+2500 twice
    std::string s = label;
    if (s.rfind(dash + " ", 0) == 0) s = s.substr(dash.size() + 1);
    const std::string tail = " " + dash;
    if (s.size() >= tail.size() && s.compare(s.size() - tail.size(), tail.size(), tail) == 0)
        s = s.substr(0, s.size() - tail.size());
    return s;
}

// Speaker/role accent for a row label. The view model carries the TUI's colour
// reference, which for most rows is the plain text colour -- a terminal has no room
// for a second accent. In a window, "who is talking" is exactly what an accent is
// for, so the studio picks a theme field per row kind. Presentation only.
ImU32 labelAccent(const view_model::ChatRow& row) {
    if (row.kind == "user") return studio_theme::field(&ThemeColors::phaseStreaming);
    if (row.kind == "assistant") return studio_theme::field(&ThemeColors::phaseExecutingTools);
    if (row.kind == "system") return studio_theme::field(&ThemeColors::todoTitle);
    if (row.kind == "tool" || row.kind == "result")
        return studio_theme::field(&ThemeColors::toolTitleColor);
    return fld(row.labelColor);
}

} // namespace
} // namespace studio

namespace studio {
namespace {

// ---- diff ----------------------------------------------------------------

void drawDiffUnified(const std::string& diff, float width) {
    const ThemeColors& T = ThemeManager::instance().current();
    const ImU32 add = studio_theme::fromHex(T.todoDone);
    const ImU32 del = studio_theme::fromHex(T.statusError);
    const ImU32 hunk = studio_theme::field(&ThemeColors::textDisabled);
    const ImU32 plain = studio_theme::field(&ThemeColors::text);
    const auto lines = diff_rows::splitLines(diff);
    const int keep = std::min<int>(40, static_cast<int>(lines.size()));
    for (int i = 0; i < keep; ++i) {
        const std::string& line = lines[static_cast<size_t>(i)];
        ImU32 col = plain;
        if (line.rfind("--- ", 0) == 0 || line.rfind("+++ ", 0) == 0) {
            col = hunk;
        } else if (!line.empty()) {
            if (line[0] == '@')
                col = hunk;
            else if (line[0] == '+')
                col = add;
            else if (line[0] == '-')
                col = del;
        }
        ImGui::PushStyleColor(ImGuiCol_Text, col);
        ImGui::TextUnformatted(line.c_str());
        ImGui::PopStyleColor();
    }
    if (static_cast<int>(lines.size()) > keep) {
        studio_md::drawHint("... (" + std::to_string(lines.size() - keep) +
                            " more lines, full diff in session db)");
    }
}

// Column helpers for the side-by-side diff: the TUI's cell arithmetic, applied to
// the monospace face the chat is drawn in.
std::string fitCols(const std::string& s, int cols) {
    std::string out;
    int used = 0;
    size_t i = 0;
    while (i < s.size()) {
        const size_t len = fit::codePointLen(s, i);
        const int w = fit::isWide(fit::decode(s, i)) ? 2 : 1;
        if (used + w > cols) break;
        out.append(s, i, len);
        used += w;
        i += len;
    }
    while (used < cols) {
        out += ' ';
        ++used;
    }
    return out;
}

void drawDiffSplit(const std::string& diff, int widthChars, float charW) {
    int total = 0;
    const auto rows = diff_rows::alignRows(diff, diff_rows::kContextLines, 40, &total);
    int maxNumber = 0;
    for (const auto& r : rows)
        maxNumber = std::max(maxNumber, std::max(r.oldNo, r.newNo));
    const int gutter = std::max(3, diff_rows::digitCount(maxNumber));
    const int pane = (widthChars - 2 * gutter - 5) / 2;
    if (pane < 12) {
        drawDiffUnified(diff, static_cast<float>(widthChars) * charW);
        return;
    }
    const ThemeColors& T = ThemeManager::instance().current();
    const ImU32 add = studio_theme::fromHex(T.todoDone);
    const ImU32 del = studio_theme::fromHex(T.statusError);
    const ImU32 gut = studio_theme::field(&ThemeColors::textDisabled);
    const ImU32 plain = studio_theme::field(&ThemeColors::text);

    const auto gutterCell = [gutter](int number) {
        std::string s = number > 0 ? std::to_string(number) : std::string();
        while (static_cast<int>(s.size()) < gutter)
            s.insert(s.begin(), ' ');
        return s;
    };
    const auto col = [](const std::string& s, ImU32 c) {
        ImGui::PushStyleColor(ImGuiCol_Text, c);
        ImGui::TextUnformatted(s.c_str());
        ImGui::PopStyleColor();
        ImGui::SameLine(0.0f, 0.0f);
    };

    for (const auto& r : rows) {
        if (r.isHeader) {
            col(fitCols(r.headerText, widthChars), gut);
            ImGui::NewLine();
            continue;
        }
        // The marker stays inside the pane so a colour-blind theme still shows
        // which side changed.
        const std::string left = (r.oldIsChange ? "-" : " ") + r.oldText;
        const std::string right = (r.newIsChange ? "+" : " ") + r.newText;
        col(gutterCell(r.oldNo), gut);
        col(" ", plain);
        col(fitCols(left, pane), r.oldIsChange ? del : plain);
        col(" \xe2\x94\x82 ", gut);
        col(gutterCell(r.newNo), gut);
        col(" ", plain);
        col(fitCols(right, pane), r.newIsChange ? add : plain);
        ImGui::NewLine();
    }
    if (total > static_cast<int>(rows.size())) {
        studio_md::drawHint("... (" +
                            std::to_string(total - static_cast<int>(rows.size())) +
                            " more rows, full diff in session db)");
    }
}

void drawDiff(const std::string& diff, float width) {
    const float cw = std::max(1.0f, ImGui::CalcTextSize("M").x);
    const int widthChars = static_cast<int>(width / cw);
    if (widthChars >= diff_rows::kSplitMinWidth)
        drawDiffSplit(diff, widthChars, cw);
    else
        drawDiffUnified(diff, width);
}

} // namespace
} // namespace studio

namespace studio {
namespace {

// ---- chat ----------------------------------------------------------------

// The body of one row, drawn inside the current window at the current cursor.
// `blockId` keys the cached text layout (see studio_text.h); it is stable per row
// and per part, so a settled row and the streaming block never share a cache slot.
void drawRowBody(const Metrics& m, const view_model::ChatRow& row, int blockId, bool streaming) {
    (void)streaming;
    // A right margin inside the card, not just the child's padding. Two steps: the
    // wrap is computed from measured token widths, and a CJK glyph or a rounding in
    // the measurer can put a line a few pixels past the box it was fitted to. With a
    // margin that size the last word breaks to the next line instead of being cut,
    // and a paragraph reads as set rather than crammed against its border.
    const float textW =
        std::max(40.0f, ImGui::GetContentRegionAvail().x - 2.0f * tokens::spacePx(m, Space::Lg));
    if (!row.reasoningSummary.empty()) ui::hint(m, row.reasoningSummary);
    if (!row.reasoningHead.empty() && !row.reasoningBody.empty())
        ui::text(m, row.reasoningHead, fld(row.labelColor), Type::Small);
    if (row.earlierOmitted) ui::hint(m, "... (earlier thinking omitted)");
    if (!row.reasoningBody.empty())
        g_surface.drawBlock(blockId + 1, row.reasoningBody, false, textW, fld(row.textColor));
    if (!row.text.empty()) {
        if (row.kind == "diff") {
            drawDiff(row.text, textW);
        } else {
            // A markdown body must NOT get a plain-colour override: the override
            // applies to every run, which flattens headings, code, links and
            // tables into one colour. Only genuinely plain text passes a colour.
            g_surface.drawBlock(blockId + 2, row.text, row.markdown, textW,
                                row.markdown ? 0 : fld(row.textColor));
        }
    }
    // An expanded tool row shows the results UNCAPPED (`extraFull`); `extra` is
    // the five-line cap the TUI draws, kept so the two front-ends stay comparable.
    const std::string& results = row.extraFull.empty() ? row.extra : row.extraFull;
    if (!results.empty())
        g_surface.drawBlock(blockId + 3, results, false, textW, fld(row.extraColor));
    // The diff belongs to the call that produced it, so it is drawn inside the
    // same card, under its results -- not as a card of its own.
    if (!row.diffText.empty()) {
        ImGui::Dummy(ImVec2(1.0f, tokens::spacePx(m, Space::Xs)));
        drawDiff(row.diffText, textW);
    }
}

// Truncate `s` to `room` pixels, measured with the font that is about to draw it.
// ui::fitLine() takes a tier instead, and in the chat the tier in use is Mono: a
// measure/fit pair at a different tier truncates the wrong amount ("read_fi..."
// for a string that had room for thirty characters).
std::string clipToWidth(const std::string& s, float room) {
    if (room <= 0.0f) return std::string();
    if (ImGui::CalcTextSize(s.c_str()).x <= room) return s;
    const float dots = ImGui::CalcTextSize("...").x;
    size_t lo = 0, hi = s.size();
    while (lo < hi) {
        const size_t mid = (lo + hi + 1) / 2;
        size_t cut = mid < s.size() ? mid : s.size();
        while (cut > 0 && (static_cast<unsigned char>(s[cut]) & 0xC0) == 0x80)
            --cut;
        if (ImGui::CalcTextSize(s.substr(0, cut).c_str()).x + dots <= room)
            lo = mid;
        else
            hi = mid - 1;
    }
    size_t cut = lo;
    while (cut > 0 && cut < s.size() && (static_cast<unsigned char>(s[cut]) & 0xC0) == 0x80)
        --cut;
    return s.substr(0, cut) + "...";
}

// Outcome colour: the same three words a status line would use.
ImU32 statusColour(const std::string& status) {
    if (status == "failed") return studio_theme::field(&ThemeColors::statusError);
    if (status == "pending") return studio_theme::field(&ThemeColors::textDisabled);
    return studio_theme::field(&ThemeColors::todoDone);
}

// A folded tool block: the disclosure triangle, the first call of the message, the
// outcome and the size of the change -- one line where the block used to be a card
// with five lines of result text in it. Calls 2..N of the same message stay
// visible under it: the call list is the audit trail, the results are the noise.
void drawFoldedTool(const Metrics& m, const view_model::ChatRow& row) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float lh = ImGui::GetTextLineHeight();
    const float rowW = ImGui::GetContentRegionAvail().x;
    const float arrow = lh * 0.34f;
    const float cx = p.x + lh * 0.38f;
    const float cy = p.y + lh * 0.5f;
    dl->AddTriangleFilled(ImVec2(cx - arrow * 0.55f, cy - arrow), ImVec2(cx + arrow, cy),
                          ImVec2(cx - arrow * 0.55f, cy + arrow),
                          studio_theme::field(&ThemeColors::toolTitleColor));
    // Right edge, in order: the outcome, the call's own clock, then the size of
    // what is folded away (a diff's line counts when the call changed a file, the
    // result's length otherwise). Each part keeps its own colour and the whole
    // group is laid out from the right, so the left text can be fitted to the room
    // that is actually left -- "ok 12.4s 43 lines" must not sit on the call name.
    // The diff size only. The result's line count was a second number competing
    // with the call name for the same pixels, and it says nothing a reader cannot
    // see by opening the row.
    const std::string& size = row.diffSummary;
    // Two blocks on the right: the outcome in its own colour, then the clock and
    // the size as one dim run. Each is measured by the same call that draws it, so
    // the group cannot claim more room than it uses (it used to, and the call name
    // was cut to eight characters to make room for nothing).
    std::string tail = row.durationText;
    if (!size.empty()) tail += (tail.empty() ? "" : "  ") + size;
    const float pad = lh * 0.5f;
    const float statusW = row.status.empty() ? 0.0f : ImGui::CalcTextSize(row.status.c_str()).x;
    const float tailW = tail.empty() ? 0.0f : ImGui::CalcTextSize(tail.c_str()).x;
    const float right = statusW + tailW + ((statusW > 0.0f && tailW > 0.0f) ? pad : 0.0f);
    // A full step of air between the call name and the right-hand figures: the
    // clipped name already ends in "...", and an ellipsis that touches "ok" reads
    // as one long word.
    const float leftRoom = std::max(lh * 2.0f, rowW - lh * 1.1f - right - lh * 1.1f);
    ImGui::Dummy(ImVec2(lh * 1.1f, lh));
    ImGui::SameLine(0.0f, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_Text, studio_theme::field(&ThemeColors::toolTitleColor));
    ImGui::TextUnformatted(clipToWidth(row.summary, leftRoom).c_str());
    ImGui::PopStyleColor();

    float x = std::max(lh * 1.1f, rowW - right);
    if (statusW > 0.0f) {
        ImGui::SameLine(x);
        ImGui::PushStyleColor(ImGuiCol_Text, statusColour(row.status));
        ImGui::TextUnformatted(row.status.c_str());
        ImGui::PopStyleColor();
        x += statusW + pad;
    }
    if (tailW > 0.0f) {
        ImGui::SameLine(x);
        ImGui::PushStyleColor(ImGuiCol_Text, studio_theme::field(&ThemeColors::toolResultText));
        ImGui::TextUnformatted(tail.c_str());
        ImGui::PopStyleColor();
    }

    // The rest of the call list, one indented line each.
    const float indent = lh * 1.1f;
    size_t nl = row.text.find('\n');
    while (nl != std::string::npos) {
        const size_t end = row.text.find('\n', nl + 1);
        const std::string line =
            row.text.substr(nl + 1, (end == std::string::npos ? row.text.size() : end) - (nl + 1));
        if (!line.empty()) {
            ImGui::Dummy(ImVec2(1.0f, tokens::spacePx(m, Space::Xs)));
            ImGui::Indent(indent);
            ImGui::PushStyleColor(ImGuiCol_Text, studio_theme::field(&ThemeColors::toolResultText));
            ImGui::TextUnformatted(clipToWidth(line, rowW - indent).c_str());
            ImGui::PopStyleColor();
            ImGui::Unindent(indent);
        }
        nl = end;
    }
}

// Returns true when the row consumed the click this frame: the text-selection
// surface listens to the same press and must stay out of it.
bool drawChatRow(const Frame& f, const view_model::ChatRow& row, float width, int index, App& app,
                 int& blockSeq) {
    const Metrics& m = f.metrics;
    const float padX = tokens::spacePx(m, Space::Md);
    // Tighter than the block padding: the transcript is a list of cards, and a card
    // that pads like a dialog makes ten tool rows read as ten dialogs.
    const float padY = tokens::spacePx(m, Space::Xs);
    // A row that carries a label is a message: it gets a card. A bare text row is
    // a continuation of the one above it and stays on the surface.
    const bool carded = !row.label.empty() || row.kind == "tool" || row.kind == "result" ||
                        row.kind == "diff" || row.kind == "system" || row.kind == "squadrun" ||
                        row.kind == "compaction";
    // A frame-local counter, not the row index: a container's children need ids
    // that cannot collide with the next row's, and index*10 ran out of room the
    // moment a block could hold children of its own.
    const int blockId = blockSeq++ * 10;
    bool clicked = false;
    ImGui::PushID(index);
    if (carded) {
        ImGui::PushStyleColor(ImGuiCol_ChildBg, bubbleBg(row));
        ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, tokens::radiusPx(m, Radius::Md));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(padX, padY));
        const ImGuiChildFlags flags =
            ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding;
        // NoScrollWithMouse (and NOT NoScrollbar, which would cancel it) hands the
        // wheel back to the chat area. Without it every bubble was its own little
        // window that swallowed the wheel: the transcript only scrolled when the
        // pointer happened to sit in a gap between cards. That is the "scrolling does
        // not work" report.
        if (ImGui::BeginChild("##bubble", ImVec2(width, 0.0f), flags,
                              ImGuiWindowFlags_NoScrollWithMouse)) {
            if (row.kind == "squadrun" || row.kind == "compaction") {
                // A squad run's role block. The header stays in BOTH states: it is
                // the fold's own hit target, and a header that disappears when the
                // block opens leaves no way back.
                drawFoldedTool(m, row);
                if (!row.collapsed) {
                    const float indent = ImGui::GetTextLineHeight() * 1.1f;
                    for (const auto& child : row.children) {
                        ImGui::Dummy(ImVec2(1.0f, tokens::spacePx(m, Space::Xs)));
                        ImGui::Indent(indent);
                        if (!child.label.empty())
                            ui::text(m, displayLabel(child.label), labelAccent(child),
                                     Type::Caption);
                        drawRowBody(m, child, blockSeq++ * 10, false);
                        ImGui::Unindent(indent);
                    }
                }
            } else if (row.collapsed) {
                drawFoldedTool(m, row);
            } else {
                if (!row.label.empty()) {
                    ui::text(m, displayLabel(row.label), labelAccent(row), Type::Caption);
                    // Outcome, clock and change size ride on the label line: a
                    // settled tool block says whether it worked without being opened.
                    std::string right = row.status;
                    for (const std::string* part : {&row.durationText, &row.diffSummary}) {
                        if (part->empty()) continue;
                        right += (right.empty() ? "" : "  ") + *part;
                    }
                    if (!right.empty()) {
                        ImGui::SameLine();
                        ui::text(m, right,
                                 row.status.empty() ? fld(row.extraColor)
                                                    : statusColour(row.status),
                                 Type::Caption);
                    }
                    ImGui::Dummy(ImVec2(1.0f, tokens::spacePx(m, Space::Xs)));
                }
                drawRowBody(m, row, blockId, false);
            }
        }
        ImGui::EndChild();
        // The hit box is taken AFTER EndChild, which makes the child the last
        // item: its rect is known here, on the same frame the mouse position is.
        // An InvisibleButton inside the card would be an item in the flow -- with
        // AutoResizeY it would change the height the child just computed, and it
        // would have to be kept out of the wheel again.
        if (row.collapsible) {
            const ImVec2 p0 = ImGui::GetItemRectMin();
            const ImVec2 p1 = ImGui::GetItemRectMax();
            const bool hovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) &&
                                 ImGui::IsMouseHoveringRect(p0, p1, false);
            if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            if (hovered && !row.key.empty() && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                app.toggleRowCollapsed(row.key);
                clicked = true;
            }
        }
        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor();
    } else {
        drawRowBody(m, row, blockId, false);
    }
    ImGui::PopID();
    // Half a step between cards: enough that two blocks never touch, little
    // enough that the transcript stops reading as a stack of separate windows.
    ImGui::Dummy(ImVec2(1.0f, tokens::spacePx(m, Space::Xs) * 0.5f));
    return clicked;
}

void drawStreaming(const Frame& f, const view_model::StreamingView& st, float width,
                   int& blockSeq) {
    if (!st.visible) return;
    const Metrics& m = f.metrics;
    const Palette p = ui::palette();
    ImGui::PushStyleColor(ImGuiCol_ChildBg, studio_theme::field(&ThemeColors::bubbleAssistantBg));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, tokens::radiusPx(m, Radius::Md));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,
                        ImVec2(tokens::spacePx(m, Space::Md), tokens::spacePx(m, Space::Sm)));
    const ImGuiChildFlags flags =
        ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding;
    if (ImGui::BeginChild("##streaming", ImVec2(width, 0.0f), flags,
                          ImGuiWindowFlags_NoScrollWithMouse)) {
        const float textW = std::max(40.0f, ImGui::GetContentRegionAvail().x -
                                                2.0f * tokens::spacePx(m, Space::Lg));
        if (st.hasReasoning) {
            if (!st.reasoningHead.empty())
                ui::text(m, st.reasoningHead, studio_theme::field(&ThemeColors::reasoningTextColor),
                         Type::Small);
            if (st.earlierOmitted) ui::hint(m, "... (earlier thinking omitted)");
            g_surface.drawBlock(blockSeq++ * 10, st.reasoningBody, false, textW,
                                studio_theme::field(&ThemeColors::reasoningBodyText));
        }
        if (st.hasContent) {
            if (!st.contentHead.empty())
                ui::text(m, st.contentHead, studio_theme::field(&ThemeColors::phaseExecutingTools),
                         Type::Caption);
            // Same renderer as a settled row: the streaming and persisted paths used
            // to be two different renderers, so a table that showed while streaming
            // disappeared when the message settled. The id comes from the shared
            // sequence, so a streaming block sits AFTER every settled row in selection
            // order: the old fixed -11/-12 numbered them before the whole transcript,
            // and a drag across both copied the live block first.
            g_surface.drawBlock(blockSeq++ * 10, st.content, true, textW,
                                studio_theme::field(&ThemeColors::text));
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();
    ImGui::Dummy(ImVec2(1.0f, tokens::spacePx(m, Space::Xs)));
}

void drawChat(App& app, const Frame& f) {
    const Metrics& m = f.metrics;
    const Palette p = ui::palette();
    const view_model::Screen& s = app.screen();

    ui::card(f.chat, m, false);
    // The cards float over the transcript; the RAIL does not: the scrollbar lives on
    // the scroll region's right edge, and a button parked on top of it is a button
    // that costs a drag. The region stops short of the rail instead, which moves the
    // reading column by half the rail's width -- the price of keeping the bar usable.
    layout::Rect inner = f.chat.inset(tokens::spacePx(m, Space::Sm));
    if (!f.chatRail.empty() && f.chatRail.x > inner.x)
        inner.w = std::max(1.0f, f.chatRail.x - tokens::spacePx(m, Space::Sm) - inner.x);
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    const auto over = [&mouse](const layout::Rect& r) {
        return !r.empty() && mouse.x >= r.x && mouse.x <= r.right() && mouse.y >= r.y &&
               mouse.y <= r.bottom();
    };
    const bool overOverlay = over(f.chatRail) || over(f.agentStrip);
    const bool open = ui::beginScroll("##chat", inner, m, p.surface);
    const int req = app.takeScrollRequest();
    // How far the reader is from the end of the transcript AS THEY LAST SAW IT.
    // Measured before this frame's rows are laid out, while ImGui still reports the
    // previous frame's content height -- which is exactly the right reference: after
    // the rows are added, a newly arrived bubble has already pushed the distance
    // past any sane threshold, and the pulse would be refused one frame too late.
    const float distBefore = open ? ui::scrollFromBottom() : 0.0f;

    if (open) {
        if (req != 0) ui::scrollBy(-static_cast<float>(req) * tokens::linePx(m, Type::Body));
        const float avail = ImGui::GetContentRegionAvail().x;
        const float colW = std::min(avail, m.readingMax);
        // A centred reading column: full-bleed text across a 4K window is
        // unreadable, and that is what made the old window look like a stretched
        // terminal.
        const float inset = std::max(0.0f, (avail - colW) * 0.5f);
        if (inset > 0.0f) ImGui::Indent(inset);
        // Monospace inside the reading column: code, tables and box drawing must
        // align, and a terminal chat log is the one place a mono face is right.
        ui::pushType(m, Type::Mono, true);
        // The highlight is painted on the foreground list, so it must be told where
        // the chat is: without the rectangle a drag past the last bubble paints over
        // the composer and the dock.
        g_surface.setClip(inner.x, inner.y, inner.x + inner.w, inner.y + inner.h);
        // Start this frame's line list. drawBlock fills it; handleInput selects over
        // it, highlights it and copies from it -- one source for all three.
        g_surface.beginDraw();
        bool rowClick = false;
        int blockSeq = 0;
        for (int i = 0; i < static_cast<int>(s.chat.size()); ++i)
            rowClick |= drawChatRow(f, s.chat[static_cast<size_t>(i)], colW, i, app, blockSeq);
        drawStreaming(f, s.streaming, colW, blockSeq);
        ui::popType();
        if (s.chat.empty() && !s.streaming.visible) {
            // Centred in the visible area rather than glued to the top: an empty
            // window with one line of grey text at its top edge reads as a
            // rendering failure, not as an invitation.
            const float half = std::max(0.0f, ImGui::GetWindowHeight() * 0.38f);
            ImGui::Dummy(ImVec2(1.0f, half));
            ImGui::PushStyleColor(ImGuiCol_Text, p.textDim);
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + colW);
            ui::pushType(m, Type::Body, false);
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() +
                                 std::max(0.0f, (colW - 320.0f * m.factor) * 0.5f));
            ImGui::TextUnformatted(
                "(no messages yet -- type below, Enter sends, / opens the command list)");
            ui::popType();
            ImGui::PopTextWrapPos();
            ImGui::PopStyleColor();
        }
        // Mouse selection and Ctrl+C over everything drawn above. `acceptClick` is
        // false on the frame a tool block was opened or closed: the selection
        // hit-tests raw mouse clicks (studio_text.cpp), so without this one press
        // would both toggle the row and start selecting a line inside it. While a
        // modal is up the surface takes no input either: the dialog owns the keys and
        // the pointer, and the foreground highlight would otherwise be drawn on top of
        // it.
        g_surface.handleInput(s.modal == "none" && !overOverlay, !rowClick);
        if (inset > 0.0f) ImGui::Unindent(inset);
    }
    // Sticky bottom, but only for a reader who is already near it. The old rule
    // was a binary "was at the bottom last frame": one wheel notch stopped the
    // chase for good, and an arriving message re-armed it and tore the view down
    // from wherever it was. Now:
    //   - an explicit jump (send, new chat, a notice) pins once, whatever the
    //     distance -- the user just did something and wants to see it;
    //   - otherwise the view follows only while it is within a third of a screen
    //     of the bottom, which is far enough that a streaming frame cannot lose
    //     the chase and near enough that scrolling away really is "leave me be".
    // ONE decision per arriving bubble, never one per frame.
    //
    // The pulse comes from the app: a bubble was appended, a message was sent, a
    // notice arrived, or the streaming answer grew. It is honoured only when the
    // reader is not moving and is close to the last message -- otherwise the view
    // stays exactly where it was. A frame without a pulse never calls SetScrollY,
    // so the wheel always wins and nothing is "locked to the bottom".
    // Following is the READER's decision, and only a wheel turn or a scrollbar drag
    // changes it: wheeling away stops it, wheeling back to the end resumes it. No
    // amount of arriving content turns it on -- that is the rule three earlier
    // versions got wrong, each time by asking "is the reader far away?" on a frame
    // where ImGui reported a content height one frame stale, so a view that was
    // merely catching up looked far away and gave up for good.
    if (open) {
        if (ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
            app.setFollowBottom(false); // a drag is a deliberate position
        } else if (ImGui::GetIO().MouseWheel != 0.0f) {
            const float near = 3.0f * tokens::linePx(m, Type::Body);
            app.setFollowBottom(distBefore <= near);
        }
        // While it is on, track the end every frame: a single jump at the moment
        // content arrives is clamped to the old bottom (measured: 1.3 screens short
        // after a minute of streaming), and repeating it costs one call.
        if (app.followEnabled()) ui::scrollToBottom();
    }
    ui::endScroll(false);
}

// ---- dock ----------------------------------------------------------------

void drawDock(App& app, const Frame& f) {
    const Metrics& m = f.metrics;
    const Palette p = ui::palette();
    const view_model::Screen& s = app.screen();
    ui::card(f.dock, m, false);
    const layout::Rect inner =
        f.dock.inset(tokens::spacePx(m, Space::Md), tokens::spacePx(m, Space::Md),
                     tokens::spacePx(m, Space::Md), tokens::spacePx(m, Space::Md));
    const bool open = ui::beginScroll("##dock", inner, m, p.surface);
    if (open) {
        ui::text(m, s.todoTitle, studio_theme::field(&ThemeColors::todoTitle), Type::Heading);
        ImGui::Dummy(ImVec2(1.0f, tokens::spacePx(m, Space::Xs)));
        if (s.todoEmpty) {
            ui::hint(m, "(No active tasks)");
        } else {
            // The one change the design asks of this list (section 4.2): the state
            // becomes an ICON in front of the text, not a word after it. No cards,
            // no borders -- the rows were readable, only the status was noise.
            const float iconSide = tokens::linePx(m, Type::Small);
            const float bullet = iconSide + tokens::spacePx(m, Space::Sm);
            for (const auto& row : s.todo) {
                const std::string ThemeColors::*color = &ThemeColors::todoPending;
                actions::Icon mark = actions::Icon::Ring;
                const bool inProgress = row.kind == "inprogress";
                if (row.kind == "done") {
                    color = &ThemeColors::todoDone;
                    mark = actions::Icon::Check;
                } else if (inProgress) {
                    color = &ThemeColors::todoInProgress;
                } else if (row.kind == "open") {
                    color = &ThemeColors::todoOpen;
                }
                const ImU32 col = studio_theme::field(color);
                const ImVec2 at = ImGui::GetCursorScreenPos();
                ui::icon(m, layout::Rect{at.x, at.y, iconSide, iconSide}, mark, col);
                if (inProgress) {
                    // A ring with a dot in it, not a three-quarter arc: the arc read as
                    // the letter C next to the checkmark (measured in a screenshot).
                    const layout::Rect dot{at.x + iconSide * 0.30f, at.y + iconSide * 0.30f,
                                           iconSide * 0.40f, iconSide * 0.40f};
                    ui::icon(m, dot, actions::Icon::Lamp, col);
                }
                // The text keeps its hanging indent: a wrapped task line stays
                // aligned under its first character.
                ImGui::Indent(bullet);
                studio_md::drawPlain(row.text, ImGui::GetContentRegionAvail().x, col);
                ImGui::Unindent(bullet);
            }
        }
        // Background tasks, in the SAME visual language as a role card (section
        // 4.3): a lamp, the name, and the line it last said. They used to be a
        // single dim line the reader's eye went straight past.
        ui::divider(m);
        if (s.tasksEmpty) {
            ui::hint(m, "(no background tasks)");
        } else {
            const float lamp = tokens::linePx(m, Type::Small);
            for (const auto& t : s.tasks) {
                const ImVec2 at = ImGui::GetCursorScreenPos();
                const float pad = tokens::spacePx(m, Space::Sm);
                ui::icon(m, layout::Rect{at.x, at.y, lamp, lamp}, actions::Icon::Lamp, p.accent);
                const float nameW = std::min(ui::measure(m, t.tag, Type::Small, false) + pad,
                                             std::max(0.0f, inner.w - lamp - pad));
                ui::textAt(m, layout::Rect{at.x + lamp + pad, at.y, nameW, lamp}, t.tag, p.text,
                           Type::Small, false, 0.0f, 0.0f);
                const float restX = at.x + lamp + pad + nameW;
                const float restW = std::max(0.0f, inner.right() - restX);
                ui::textAt(m, layout::Rect{restX, at.y, restW, lamp},
                           ui::fitLine(m, t.detail, restW, Type::Caption, false), p.textDim,
                           Type::Caption, false, 0.0f, 0.0f);
                ImGui::Dummy(ImVec2(1.0f, lamp + tokens::spacePx(m, Space::Xs) * 0.5f));
            }
        }
    }
    ui::endScroll(false);
}

} // namespace
} // namespace studio

namespace studio {
namespace {

// ---- header --------------------------------------------------------------

// One role card, placed: a lamp, the name, a crown for a supervisor, and one line
// of narration under them. Pure display -- the card is not a control and never
// takes a click, which is exactly why it can float above the transcript instead of
// permanently occupying a band (design 03, section 4.1).
void drawRoleCard(const Metrics& m, const layout::Rect& box, const view_model::AgentRow& a) {
    const Palette p = ui::palette();
    const float pad = tokens::spacePx(m, Space::Sm);
    const float lamp = tokens::linePx(m, Type::Caption);
    const float lineH = tokens::linePx(m, Type::Caption);
    // A card, the way a web panel does it: its own surface, a hairline, a real inset.
    // The flat strip was one row of text with a lamp in front, and it read as a log
    // line rather than as a thing that has a state.
    const float radius = tokens::radiusPx(m, Radius::Md);
    ui::fillRound(box, p.surface, radius);
    ui::stroke(box, p.border, m.hairline, radius);
    const layout::Rect in = box.inset(pad, pad, pad, pad);
    (void)lineH;
    const ImU32 slotCol =
        studio_theme::fromHex(ThemeManager::instance().current().*
                              speaker_slots::paletteField(static_cast<size_t>(a.slot)));
    // The lamp is the state: accent while working (in the role's own colour, so two
    // working roles are still two different lamps), muted when idle, danger on an
    // error. Colour carries one meaning -- busy / idle / failed -- and nothing else.
    const ImU32 lampCol = a.activity == "error" ? p.danger : (a.idle ? p.textDim : slotCol);
    const float nameH = tokens::linePx(m, Type::Small);
    const float gap = tokens::spacePx(m, Space::Xs);
    // No narration: the name centres in the card. A card whose second line is simply
    // missing reads as one that failed to load.
    const float nameY = a.detail.empty() ? in.y + std::max(0.0f, (in.h - nameH) * 0.5f) : in.y;
    if (a.activity == "working") {
        drawSpinner(m, layout::Rect{in.x, nameY, lamp, nameH}, lampCol);
    } else {
        ui::icon(m, layout::Rect{in.x, nameY, lamp, nameH}, actions::Icon::Lamp, lampCol);
    }
    float x = in.x + lamp + gap;
    const float nameW = std::min(ui::measure(m, a.name, Type::Small, false) + gap,
                                 std::max(0.0f, in.right() - x));
    ui::textAt(m, layout::Rect{x, nameY, nameW, nameH}, a.name, p.text, Type::Small, false, 0.0f,
               0.0f);
    x += nameW;
    if (a.isSupervisor) {
        // The supervisor badge: the ONE piece of hierarchy this window draws. A crown
        // beside the name, in the accent colour -- no nesting, no second border.
        ui::icon(m, layout::Rect{x, nameY, lamp, nameH}, actions::Icon::Crown, p.accent);
    }
    if (!a.detail.empty() && in.h > nameH) {
        const layout::Rect caption{in.x + lamp + gap, in.y + nameH, std::max(0.0f, in.w - lamp - gap),
                                   std::max(1.0f, in.h - nameH)};
        ui::textAt(m, caption, ui::fitLine(m, a.detail, caption.w, Type::Caption, false), p.textDim,
                   Type::Caption, false, 0.0f, 0.0f);
    }
}

// The role cards' band, above the transcript. Drawn last among the body bands so a
// card's caption is never clipped by the chat card's own scroll region.
void drawAgentStrip(App& app, const Frame& f) {
    const view_model::Screen& s = app.screen();
    if (s.agentsEmpty || f.agentStrip.empty()) return;
    const Metrics& m = f.metrics;
    const Palette p = ui::palette();
    const float gap = tokens::spacePx(m, Space::Xl);
    // A shelf, not a band: it covers the first lines of the transcript while a squad
    // runs, so it carries its own surface and border instead of floating text on text.
    // The padding is real -- the first pass put the cards' text on the shelf's own
    // edge, which is what "no margin, and scattered" meant.
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const float pad = tokens::spacePx(m, Space::Sm);
    const float badgeCol = ui::measure(m, "+99", Type::Caption, false) + pad;
    const layout::Rect shelf{origin.x - pad, origin.y - pad, f.agentStrip.w + 2.0f * pad,
                             f.agentStrip.h + 2.0f * pad};
    ui::fillRound(shelf, p.surfaceAlt, tokens::radiusPx(m, Radius::Lg));
    ui::stroke(shelf, p.border, m.hairline, tokens::radiusPx(m, Radius::Lg));
    for (size_t r = 0; r < f.agentRows.size(); ++r) {
        const std::vector<int>& idxs = f.agentRows[r];
        if (idxs.empty()) continue;
        const float cardsW = f.agentStrip.w - (f.agentMore > 0 ? badgeCol : 0.0f);
        const float unitW = (cardsW - gap * static_cast<float>(idxs.size() - 1)) /
                            static_cast<float>(std::max<size_t>(1, idxs.size()));
        float x = origin.x;
        const float y = origin.y + static_cast<float>(r) * f.agentRowH;
        for (size_t k = 0; k < idxs.size(); ++k) {
            const int idx = idxs[k];
            if (idx < 0 || idx >= static_cast<int>(s.agents.size())) continue;
            drawRoleCard(m, layout::Rect{x, y, unitW, f.agentRowH},
                         s.agents[static_cast<size_t>(idx)]);
            x += unitW + gap;
        }
    }
    if (f.agentMore > 0) {
        const std::string more = "+" + std::to_string(f.agentMore);
        // In the column reserved for it, on the LAST row's line: at the top it sat in
        // the first row's second column and read as part of that role's row.
        const float lastY = shelf.bottom() - pad - f.agentRowH;
        const layout::Rect badge{shelf.right() - pad - badgeCol + gap * 0.5f, lastY,
                                 badgeCol - gap * 0.5f, f.agentRowH};
        ui::fillRound(badge, p.surface, tokens::radiusPx(m, Radius::Sm));
        ui::stroke(badge, p.border, m.hairline, tokens::radiusPx(m, Radius::Sm));
        ui::textAt(m, badge, more, p.textDim, Type::Caption, false, 0.5f, 0.5f);
    }
}

// ---- header --------------------------------------------------------------

GKey keyFor(actions::Id id) {
    switch (id) {
    case actions::Id::Role:
        return GKey::Tab;
    case actions::Id::NewChat:
        return GKey::F3;
    case actions::Id::Sessions:
        return GKey::F4;
    case actions::Id::Model:
        return GKey::F10;
    case actions::Id::Reasoning:
        return GKey::F8;
    case actions::Id::Dock:
        return GKey::F9;
    case actions::Id::Theme:
        return GKey::F6;
    case actions::Id::ThemeEditor:
        return GKey::F7;
    case actions::Id::Mcp:
        return GKey::F5;
    case actions::Id::Config:
        return GKey::F2;
    case actions::Id::Help:
        return GKey::F1;
    }
    return GKey::None;
}

// The product line: name + version, ONE spelling for the header's reserve and the
// header's draw (a drift between the two is a header that overlaps its buttons).
std::string wordmark(const view_model::Screen& s) {
    return s.version.empty() ? std::string("proJV studio") : "proJV studio " + s.version;
}

} // namespace

actions::State actionState(const App& app) {
    const view_model::Screen& s = app.screen();
    actions::State st;
    st.dock = s.dock;
    st.reasoning = app.source().reasoningExpanded;
    st.role = s.roleName;
    st.model = s.model;
    st.promptFiles = s.promptFiles;
    // The MCP corner dot and its tooltip come from the same snapshot the dialog
    // draws: a server that is off or untrusted counts as down.
    st.mcpServers = static_cast<int>(s.mcp.rows.size());
    for (const auto& r : s.mcp.rows) {
        st.mcpTools += r.tools;
        if (!r.enabled || !r.trusted) ++st.mcpDown;
    }
    return st;
}

namespace {

actions::State headerState(const App& app) { return actionState(app); }

// The four system icons, right-aligned: Theme (the visual system, former Theme +
// Colors) / MCP / Config / Help. Low frequency, global, always in the same place
// (design 03, section 3.2).
void drawSystemIcons(App& app, const Metrics& m, const layout::Rect& row, float h) {
    const Palette p = ui::palette();
    const actions::State st = headerState(app);
    const std::vector<const actions::Item*> items = actions::inGroup(actions::Group::System);
    const float gap = tokens::spacePx(m, Space::Xs);
    // The circle is the target: one side for all four, right-aligned with the same
    // gutter the rest of the window uses (not flush against the edge).
    const float side = std::min(h, m.controlH + 2.0f * tokens::spacePx(m, Space::Xs));
    float x = row.right() - tokens::spacePx(m, Space::Xs);
    for (auto it = items.rbegin(); it != items.rend(); ++it) {
        const actions::Item& item = **it;
        const layout::Rect box{x - side, row.y + (h - side) * 0.5f, side, side};
        const std::string tip = actions::tooltip(item.id, st);
        x -= side + gap;
        if (ui::fabButton(m, box, item.icon, false, tip.c_str())) app.handleKey(keyFor(item.id));
        if (item.id == actions::Id::Mcp && st.mcpDown > 0) ui::iconCornerDot(m, box, p.danger);
    }
}

void drawHeader(App& app, const Frame& f) {
    const Metrics& m = f.metrics;
    const Palette p = ui::palette();
    const view_model::Screen& s = app.screen();
    ui::fill(f.header, p.surfaceAlt);
    // A hairline under the header is what separates the chrome from the content;
    // a colour change alone was not enough at 150% DPI.
    ui::fill(layout::Rect{f.header.x, f.header.bottom() - m.hairline, f.header.w, m.hairline},
             p.border);

    const float pad = tokens::spacePx(m, Space::Lg);
    const layout::Rect row =
        f.header.inset(pad, tokens::spacePx(m, Space::Sm), pad, tokens::spacePx(m, Space::Sm));
    const float titleH = tokens::linePx(m, Type::Title);
    const float row0H = std::max(titleH, m.controlH);

    // Brand only. The eleven word buttons that used to live here are gone: four of
    // them are the rail beside the transcript, two are capsules on the composer,
    // and four are the icons at the right end of this very row.
    const std::string titleText = wordmark(s);
    const Type titleTier = Type::Small;
    const float titlePadX = tokens::spacePx(m, Space::Sm);
    const float markH = tokens::linePx(m, titleTier) + 2.0f * tokens::spacePx(m, Space::Xs);
    const float systemW = static_cast<float>(actions::inGroup(actions::Group::System).size()) *
                          std::max(row0H, m.iconSize + 2.0f * tokens::spacePx(m, Space::Xs));
    const float spinnerW = s.busy ? m.iconSize + tokens::spacePx(m, Space::Sm) : 0.0f;
    const float titleW = std::min(ui::measure(m, titleText, titleTier, false) + 2.0f * titlePadX,
                                  std::max(1.0f, row.w - systemW - spinnerW - pad));
    const layout::Rect titleBox{row.x, row.y + (row0H - markH) * 0.5f, titleW, markH};
    ui::badge(m, titleBox,
              ui::fitLine(m, titleText, titleBox.w - 2.0f * titlePadX, titleTier, false), p.textDim,
              p.surface);
    if (s.busy) {
        drawSpinner(m,
                    layout::Rect{titleBox.right() + tokens::spacePx(m, Space::Sm),
                                 row.y + (row0H - markH) * 0.5f, m.iconSize, markH},
                    p.accent);
    }
    drawSystemIcons(app, m, row, row0H);
}

// ---- the rail beside the transcript --------------------------------------

// New / Sessions / Reasoning / Dock, static and always in the same place: the
// actions that act on the conversation sit in the reader's line of sight, and they
// do not appear and disappear with the pointer (design 03, section 3.1).
void drawChatRail(App& app, const Frame& f) {
    if (f.chatRail.empty()) return;
    const Metrics& m = f.metrics;
    const Palette p = ui::palette();
    const actions::State st = headerState(app);
    // Drawn inside a borderless child window placed over the transcript, so the
    // circles are on TOP of the text and still receive clicks (a later child window
    // paints after the scroll region; commands painted by the parent do not).
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const std::vector<const actions::Item*> items = actions::inGroup(actions::Group::Content);
    // Four circles of one side, centred in the rail and spaced by a real step: the
    // rail is a column of targets, not a strip of cells. `f.railSide` is the frame's
    // own number -- recomputing it here is how the stack outgrew its rect.
    const float gap = tokens::spacePx(m, Space::Sm);
    const float side = f.railSide > 0.0f ? f.railSide : f.chatRail.w;
    const float x = origin.x + (f.chatRail.w - side) * 0.5f;
    const float n = static_cast<float>(items.size());
    const float stack = n * side + std::max(0.0f, n - 1.0f) * gap;
    float y = origin.y + std::max(0.0f, (f.chatRail.h - stack) * 0.5f);
    for (const actions::Item* item : items) {
        const layout::Rect box{x, y, side, side};
        const std::string tip = actions::tooltip(item->id, st);
        const bool on = actions::isOn(item->id, st);
        if (ui::fabButton(m, box, item->icon, on, tip.c_str())) app.handleKey(keyFor(item->id));
        y += side + gap;
    }
    (void)p;
}

// ---- footer --------------------------------------------------------------

void drawStatusLine(App& app, const Frame& f) {
    const Metrics& m = f.metrics;
    const Palette p = ui::palette();
    const view_model::Screen& s = app.screen();
    layout::Rect box = f.statusLine;
    if (box.w < 16.0f) return;
    // The column beside the prompt holds two lines: the state on top, the turn's
    // own figures (or the squad pill) under it. Both are right-aligned to the
    // prompt's right edge, so a long "Running: read_file (2/5)" grows leftwards
    // into free space instead of pushing the box around.
    // One line (the state) unless there is something for the second one to say, in
    // which case "Idle" sits at the top of a two-line stack instead of floating in
    // the middle of a box twice its height.
    const std::string work = app.workSummary();
    const bool hasSecond = !s.squadStatus.empty() || !work.empty();
    const float lineH = hasSecond ? std::max(1.0f, box.h * 0.5f) : box.h;
    const layout::Rect top{box.x, box.y, box.w, lineH};
    const layout::Rect bottom{box.x, box.y + lineH, box.w, box.h - lineH};

    const float spinnerW = s.statusSpinner ? tokens::spacePx(m, Space::Md) : 0.0f;
    // A full step between the arc and the word: at an Xs gap the ring touched the
    // first glyph.
    const float gapX = s.statusSpinner ? tokens::spacePx(m, Space::Sm) : 0.0f;
    float x = top.x;
    if (s.statusSpinner) {
        drawSpinner(m, layout::Rect{x, top.y, spinnerW, top.h}, p.accent);
        x += spinnerW + gapX;
    }
    // Body, with Small only as the fallback for a line too long to fit: the footer
    // is read at a glance, and 13.5 px of grey was reported as too small twice.
    const Type tiers[2] = {Type::Body, Type::Small};
    // Left-aligned inside its column: right-aligning pushed "Idle" to the far edge
    // of the window, a hand's width away from the box it describes.
    // From `x`, i.e. after the spinner: starting at the column's own left edge drew
    // "Idle" underneath the arc.
    ui::fittedText(m, layout::Rect{x, top.y, std::max(1.0f, top.right() - x), top.h}, s.statusText,
                   fld(s.statusColor), tiers, 2, false, 0.0f);

    if (!s.squadStatus.empty()) {
        const std::string pill = "[squad] " + s.squadStatus;
        const float w = std::min(bottom.w, ui::measure(m, pill, Type::Caption, false) +
                                               2.0f * tokens::spacePx(m, Space::Sm));
        const float h = std::min(bottom.h, tokens::linePx(m, Type::Caption) +
                                               2.0f * tokens::spacePx(m, Space::Xs));
        const layout::Rect pillBox{bottom.right() - w, bottom.y + (bottom.h - h) * 0.5f, w, h};
        ui::badge(
            m, pillBox,
            ui::fitLine(m, pill, pillBox.w - tokens::spacePx(m, Space::Md), Type::Caption, false),
            ui::contrastOn(p.warning), p.warning);
        return;
    }
    // How long this has been running and how fast it is producing. Studio clock
    // (the view model reads none), so it is drawn here, not derived into the
    // snapshot.
    if (!work.empty() && hasSecond) {
        const float w = std::min(bottom.w, ui::measure(m, work, Type::Small, false));
        ui::textAt(m, layout::Rect{bottom.x, bottom.y, w, bottom.h},
                   ui::fitLine(m, work, w, Type::Small, false), p.textDim, Type::Small, false, 0.0f,
                   0.5f);
    }
}

void drawQueued(App& app, const Frame& f) {
    if (app.screen().queued <= 0) return;
    const Metrics& m = f.metrics;
    const view_model::Screen& s = app.screen();
    const std::string text =
        "Queued: " + std::to_string(s.queued) + " message(s) - sends after current turn";
    ui::textAt(m, f.queued, text, studio_theme::field(&ThemeColors::todoTitle), Type::Body, false,
               0.0f);
}

void drawStatusBar(App& app, const Frame& f) {
    const Metrics& m = f.metrics;
    const Palette p = ui::palette();
    const view_model::Screen& s = app.screen();
    // The darkest surface in the window: the bar's own colours are mid-tone status
    // colours, and on the lighter alt surface the figures were unreadable.
    ui::fill(f.statusBar, p.inputBg);
    // The service bar is reference data (tokens, context, cost), not a footnote.
    // It sits in the pane column now, which is half the window: at Body only three
    // of its five segments fitted and the workspace -- the one the user checks --
    // was the one that fell off the end. Small fits them all.
    const Type tier = Type::Small;
    const float gap = tokens::spacePx(m, Space::Sm);
    float x = f.statusBar.x + tokens::spacePx(m, Space::Md);
    const float limit = f.statusBar.right() - tokens::spacePx(m, Space::Md);
    for (size_t i = 0; i < s.statusBar.size(); ++i) {
        const view_model::Segment& seg = s.statusBar[i];
        const float w = ui::measure(m, seg.text, tier, false);
        if (x + w > limit) break;
        if (i > 0) {
            const float sepW = ui::measure(m, "  |  ", tier, false);
            if (x + sepW + w > limit) break;
            ui::textAt(m, layout::Rect{x, f.statusBar.y, sepW, f.statusBar.h}, "  |  ", p.divider,
                       tier, false, 0.0f);
            x += sepW;
        }
        ui::textAt(m, layout::Rect{x, f.statusBar.y, w, f.statusBar.h}, seg.text, fld(seg.color),
                   tier, false, 0.0f);
        x += w + gap * 0.5f;
    }
    // The receipt: what the last click did, at the right end of the same bar. It
    // expires on its own, so a stale claim never sits there looking current.
    const std::string& receipt = app.receipt();
    if (!receipt.empty()) {
        const float avail = std::max(1.0f, limit - x - tokens::spacePx(m, Space::Sm));
        const float w = std::min(avail, ui::measure(m, receipt, tier, false));
        ui::textAt(m, layout::Rect{limit - w, f.statusBar.y, w, f.statusBar.h},
                   ui::fitLine(m, receipt, w, tier, false),
                   studio_theme::field(&ThemeColors::statusRunning), tier, false, 0.0f, 0.5f);
    }
}

void drawSlash(App& app, const Frame& f) {
    const view_model::Screen& s = app.screen();
    if (!s.slashOpen) return;
    const Metrics& m = f.metrics;
    const Palette p = ui::palette();
    const layout::Rect box = f.slash;
    ImGui::SetNextWindowPos(ImVec2(box.x, box.y));
    ImGui::SetNextWindowSize(ImVec2(box.w, box.h));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, p.overlay);
    ImGui::PushStyleColor(ImGuiCol_Border, p.border);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,
                        ImVec2(tokens::spacePx(m, Space::Md), tokens::spacePx(m, Space::Sm)));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, m.hairline);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, tokens::radiusPx(m, Radius::Md));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,
                        ImVec2(0.0f, std::max(1.0f, tokens::spacePx(m, Space::Xs) * 0.5f)));
    // NoFocusOnAppearing / NoNavFocus: without them ImGui focuses a window the
    // moment it appears, and FocusWindow() drops the active item of every OTHER
    // window -- which is the composer. Typing "/" opened this list and took the
    // keyboard away, leaving nothing but Up/Down (handled by the app, not ImGui).
    const ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar |
        ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoFocusOnAppearing |
        ImGuiWindowFlags_NoNavFocus;
    if (ImGui::Begin("##slash", nullptr, flags)) {
        const int count = static_cast<int>(s.slashRows.size());
        const int shown = std::min(10, count);
        for (int i = s.slashFirst; i < count && i < s.slashFirst + shown; ++i) {
            const view_model::SlashRow& row = s.slashRows[static_cast<size_t>(i)];
            std::string text = row.name;
            if (!row.args.empty()) text += " " + row.args;
            text += "  ";
            text += row.desc;
            const std::string line =
                ui::fitLine(m, text, ImGui::GetContentRegionAvail().x, Type::Body, false);
            if (ui::listRow(m, line, i == s.slashSelected)) app.slashSelect(i);
        }
        ui::hint(m, "Enter = fill, Esc = close, Up/Down = move");
    }
    ImGui::End();
    ImGui::PopStyleVar(4);
    ImGui::PopStyleColor(2);
}

} // namespace
} // namespace studio

namespace studio {
namespace {

// ---- frame ---------------------------------------------------------------

// Agent units packed into rows of equal cells. The cell is the widest unit, so an
// idle agent cannot shift its neighbours (the TUI's size(WIDTH, EQUAL) rule) and
// a long narration is ellipsized instead of wrapping the strip.
std::vector<std::vector<int>> packAgents(const Metrics& m,
                                         const std::vector<view_model::AgentRow>& agents,
                                         float avail, float* rowH) {
    std::vector<std::vector<int>> rows;
    const float gap = tokens::spacePx(m, Space::Xl);
    float unit = 180.0f * m.factor;
    for (const auto& a : agents) {
        const float want = ui::measure(m, a.tag, Type::Caption) + m.iconSize +
                           tokens::spacePx(m, Space::Xs) * 3.0f + 150.0f * m.factor;
        unit = std::max(unit, std::min(want, avail));
    }
    // Two per row at least: at 200% DPI a card's natural width is ~360 px, and the old
    // floor let the shelf show one card per row -- two rows of one card, then "+10".
    unit = std::min(unit, std::max(140.0f * m.factor, avail * 0.45f));
    const int per = std::max(1, static_cast<int>((avail + gap) / (unit + gap)));
    for (int i = 0; i < static_cast<int>(agents.size()); i += per) {
        std::vector<int> row;
        for (int k = i; k < static_cast<int>(agents.size()) && k < i + per; ++k)
            row.push_back(k);
        rows.push_back(row);
    }
    // Two text lines plus the card's own padding top and bottom: the cards are drawn
    // as cards now, so the row height has to leave room for their border and inset.
    if (rowH)
        *rowH = 2.0f * tokens::linePx(m, Type::Caption) +
                2.0f * tokens::spacePx(m, Space::Sm);
    return rows;
}

// Visual rows the prompt needs for `text`, clamped to what the window may give up
// to a composer before the conversation disappears. The field is monospaced, so
// one row is one type tier and the count is a division, not a guess.
constexpr int kComposerMaxRows = 7;

int composerRowCount(const std::string& text, const Metrics& m, float composerW) {
    // Two rows by default: one line of typing plus the line you are about to
    // write is the difference between a search box and a prompt.
    if (text.empty()) return 2;
    const float innerW =
        std::max(1.0f, composerW - 2.0f * tokens::spacePx(m, Space::Md) - m.scrollbar);
    const fit::Measure measure = [&m](const std::string& s) {
        return ui::measure(m, s, Type::Mono, true);
    };
    const int rows = fit::wrappedRowCount(text, innerW, measure);
    return std::min(kComposerMaxRows, std::max(2, rows));
}

Frame computeFrame(App& app, const Metrics& m) {
    Frame f;
    f.metrics = m;
    const view_model::Screen& s = app.screen();
    const float page = m.pagePad;
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    f.window = layout::Rect{vp->WorkPos.x, vp->WorkPos.y, vp->WorkSize.x, vp->WorkSize.y};
    f.dockOpen = s.dock;

    const float contentW = std::max(1.0f, f.window.w - 2.0f * page);
    f.contentWidth = contentW;
    const float gap = tokens::spacePx(m, Space::Sm);

    // --- measured content -------------------------------------------------
    const float titleH = tokens::linePx(m, Type::Title);
    const float row0H = std::max(titleH, m.controlH);
    // One row: the wordmark, the busy spinner, and the four system icons at the
    // right end. Nothing wraps any more -- the eleven word buttons are gone, so a
    // narrow window cannot hide a function behind a wrap.
    const float headerH = 2.0f * gap + row0H;

    // The role cards FLOAT over the transcript (design 03, 4.1): they are pure
    // display, so they take no layout space and a squad starting does not shove the
    // conversation down. They are packed below, once the chat card's width is known.
    float agentRowH = 0.0f;

    // The status line moved into the composer's row (its own column on the right),
    // so the footer stack is now just: queued hint, prompt, service bar.
    const float statusLineH = tokens::linePx(m, Type::Body) + tokens::spacePx(m, Space::Xs);
    const float queuedH = s.queued > 0 ? statusLineH : 0.0f;
    // The prompt is one control, not a card with a field inside, and it is
    // multi-line: its height is the number of rows the text needs (wrap plus the
    // newlines typed with Shift+Enter), measured before anything is drawn so the
    // chat column gives up exactly that height on this frame.
    const float dockActual = chrome::dockWidth(
        f.dockOpen, app.dockWidthPx() > 0.0f ? app.dockWidthPx() : m.dockW, contentW, m.factor);
    // The transcript column's width has to be known BEFORE the footer is measured,
    // because the prompt and the status line share that width. The left column used
    // to be subtracted later by the row solver, so this number was the whole
    // remaining window: the prompt then overhung its own column and the status
    // column came out negative and drew nothing.
    const float leftW = chrome::leftWidth(app.leftOpen(), contentW, app.leftWidthFrac(), m.factor);
    // The footer spans the transcript AND the dock. Since the dock ends where the
    // transcript ends, the strip under it was dead space: the prompt and its two
    // status areas take it, and the prompt gets that much more room.
    const float footerW = std::max(200.0f, contentW - (leftW > 0.0f ? leftW + m.gutter : 0.0f));
    // The prompt keeps a column on its right for the status line, so measure it
    // against the width it will actually get -- wrapping is computed from the
    // field's own inner width, not from the whole footer's.
    // The status column is as wide as what it has to say. A fixed 30-42% of the
    // column gave ~185 px to a box whose usual content is the word "Idle", and the
    // prompt paid for it. Clamped so a long "Running: read_file (2/5)" cannot eat
    // the prompt, and so the box does not twitch on every character.
    const float statusWant =
        ui::measure(m, s.statusText, Type::Body, false) + 3.0f * tokens::spacePx(m, Space::Md);
    const float statusColW = std::max(
        96.0f * m.factor, std::min(statusWant, std::min(220.0f * m.factor, footerW * 0.42f)));
    const float promptW = std::max(120.0f, footerW - statusColW - gap);
    f.composerRows = composerRowCount(app.inputText(), m, promptW);
    const float promptRowH = tokens::typePx(m, Type::Mono);
    // The control strip is a row of its own ABOVE the field (design 03, 5.4): the
    // capsules and the pills never share a rect with the text, so a click aimed at
    // the caret can never land on a chip.
    const float composePad = tokens::spacePx(m, Space::Sm);
    const float textH = static_cast<float>(f.composerRows) * promptRowH + 2.0f * composePad;
    const float composerH = m.controlH + composePad * 0.5f + textH + 2.0f * composePad;
    // The footer is read at arm's length: the status line and the service bar both
    // sit on the Body tier. They were Small (13.5 px), which reads as a caption.
    const float statusBarH = tokens::linePx(m, Type::Body) + 2.0f * tokens::spacePx(m, Space::Xs);
    // One rhythm for the whole footer: queued hint, prompt, service bar, separated
    // by the same step, so the three surfaces read as one stack.
    const float footerH = queuedH + composerH + gap + statusBarH;

    // --- the vertical stack: header, body (grows), footer ------------------
    layout::Node root = layout::Node::col(m.gutter);
    root.padding(layout::Edges::all(page));
    root.add(layout::Node::none().height(headerH));
    layout::Node body = layout::Node::row(m.gutter).hGrow(1.0f);
    // The left column is a sibling of the chat, not an overlay: the transcript
    // shrinks by exactly its width, and the reading measure re-centres in what is
    // left. `leftOpen` is the panel's own chevron, not a key. Its width was measured
    // above, because the footer needed it.
    if (leftW > 0.0f) body.add(layout::Node::none().width(leftW));
    // Two bands on the right of the left column: the transcript beside the dock, and
    // one footer UNDER BOTH. The footer is the session's furniture, and the strip
    // under the dock was dead space the moment the dock stopped at the transcript's
    // bottom -- so the prompt and its status areas take the whole width.
    layout::Node rest = layout::Node::col(gap).wGrow(1.0f);
    layout::Node top = layout::Node::row(m.gutter).hGrow(1.0f);
    top.add(layout::Node::none().wGrow(1.0f));                       // transcript
    if (f.dockOpen) top.add(layout::Node::none().width(dockActual)); // dock, same height
    rest.add(top);
    rest.add(layout::Node::none().height(footerH));
    body.add(rest);
    root.add(body);
    layout::solve(root, f.window);

    f.header = root.children[0].rect;
    // The solver's own children, not a copy of their rects: the body node holds the
    // left column and the right-hand column, which holds [transcript | dock] over
    // the footer, and all of them were placed against the height it got.
    const layout::Node& bodyNode = root.children[1];
    size_t child = 0;
    f.leftOpen = leftW > 0.0f;
    if (f.leftOpen) f.left = bodyNode.children[child++].rect;
    const layout::Node& restNode = bodyNode.children[child++];
    const layout::Node& topNode = restNode.children[0];
    f.chat = topNode.children[0].rect;
    if (f.dockOpen && topNode.children.size() > 1) f.dock = topNode.children[1].rect;
    f.footer = restNode.children[1].rect;
    // The gutters ARE the grab areas. A handle laid over a panel would steal its
    // clicks -- the transcript's scroll and its text selection both live there.
    if (f.leftOpen && !f.left.empty())
        f.leftEdge = layout::Rect{f.left.x + f.left.w, f.left.y, m.gutter, f.left.h};
    if (f.dockOpen && !f.dock.empty())
        f.dockEdge = layout::Rect{f.dock.x - m.gutter, f.dock.y, m.gutter, f.dock.h};
    // --- the left column's own stack: sessions / handle / files ----------------
    // The Sessions panel is as tall as its content (a minimal wrapper: one row per
    // pane plus the header) and the file tree gets every pixel that is left, capped
    // so five panes cannot eat the tree.
    if (f.leftOpen && !f.left.empty()) {
        const float gap = tokens::spacePx(m, Space::Sm);
        const float handleH = tokens::spacePx(m, Space::Sm);
        f.sessionsBarH = std::max(4.0f, m.hairline * 3.0f);
        // Title line + three ONE-LINE metrics: the old figure counted a caption
        // line AND a track per metric, which is why one card filled a third of the column.
        const float metricH = std::max(tokens::linePx(m, Type::Caption), f.sessionsBarH);
        f.sessionsRowH = m.rowH + 3.0f * (metricH + gap * 0.5f) + gap;
        const float sessionsWanted =
            m.rowH + static_cast<float>(app.paneCount()) * f.sessionsRowH + 3.0f * gap;
        const float sessionsMax = std::max(6.0f * m.rowH, f.left.h * 0.45f);
        // Content-sized until the user drags the handle; a share takes over from
        // then on (0 = "as tall as its content", so a fresh window looks unchanged).
        const float sessionsH =
            app.sessionsShareFrac() > 0.0f
                ? chrome::sessionsHeight(f.left.h, app.sessionsShareFrac(), m.rowH, m.factor)
                : std::min(sessionsWanted, sessionsMax);
        layout::Node col = layout::Node::col(0.0f);
        col.add(layout::Node::none().height(sessionsH));
        col.add(layout::Node::none().height(handleH));
        col.add(layout::Node::none().hGrow(1.0f));
        layout::solve(col, f.left);
        f.leftSessions = col.children[0].rect;
        f.leftSplit = col.children[1].rect;
        f.leftFiles = col.children[2].rect;
    }
    // The reading column: capped and centred. Published so the composer, the
    // slash menu and the modals share one left edge with the transcript.
    const float chatInner = std::max(120.0f, f.chat.w - 2.0f * gap - m.scrollbar);
    const float colW = std::min(chatInner, m.readingMax);
    f.chatColumn = layout::Rect{f.chat.x + (f.chat.w - colW) * 0.5f, f.chat.y, colW, f.chat.h};

    // --- the footer stack, top to bottom ----------------------------------
    float y = f.footer.y;
    if (queuedH > 0.0f) {
        f.queued = layout::Rect{f.footer.x, y, f.footer.w, queuedH};
        y += queuedH;
    }
    // The prompt keeps the transcript's left edge, and the status line takes the
    // column beside it: the two share one row, so the footer is two bands instead
    // of three, and the prompt gets the taller box the extra row buys.
    f.composer = layout::Rect{f.footer.x, y, promptW, composerH};
    f.statusLine =
        layout::Rect{f.footer.x + promptW + gap, y, f.footer.w - promptW - gap, composerH};
    y += composerH + gap;
    f.statusBar = layout::Rect{f.footer.x, y, f.footer.w, statusBarH};
    // --- the floating "/" menu, anchored above the composer ----------------
    if (s.slashOpen) {
        const int shown = std::min(10, static_cast<int>(s.slashRows.size()));
        const float hintH = tokens::linePx(m, Type::Small) + tokens::spacePx(m, Space::Xs);
        // The item gap is part of the height: counting only the rows left the hint
        // line under them clipped by the window's own bottom edge.
        const float rowGap = std::max(1.0f, tokens::spacePx(m, Space::Xs) * 0.5f);
        const float slashH = static_cast<float>(shown) * (m.rowH + rowGap) + hintH +
                             tokens::spacePx(m, Space::Md) + 2.0f * m.hairline;
        const float slashW = std::min(f.composer.w, 560.0f * m.factor);
        // Anchored to the prompt's left edge, not to the reading column: the prompt
        // is the surface it belongs to, so the two outlines share one line.
        f.slash = layout::Rect{f.composer.x, f.composer.y - gap - slashH, slashW, slashH};
    }
    // The rail and the cards are LAYERS over the transcript, pinned to its top
    // corners: no width is reserved for either, so the reading column is the same
    // whether or not they are there. `drawChat` stops the text selection where they
    // sit (see the hover test there), which is what keeps copy/paste normal.
    if (!f.chat.empty()) {
        const float padS = tokens::spacePx(m, Space::Sm);
        const float gapS = tokens::spacePx(m, Space::Xs);
        // The circle's side follows the room the CARD has: four circles, three gaps and
        // the rail's own inset, divided into the available height. A fixed side with the
        // rect clamped under it was a guaranteed clip in a short window -- "cut" twice.
        const float railPad = gapS;
        const float sideWanted = std::max(m.iconSize + 2.0f * padS, m.controlH * 0.8f);
        const float avail = std::max(4.0f * 16.0f, f.chat.h - 2.0f * padS - 2.0f * railPad);
        const float sideFit = (avail - 3.0f * gapS) * 0.25f;
        const float side = std::max(16.0f, std::min(sideWanted, sideFit));
        f.railSide = side;
        const float railW = side + 2.0f * railPad;
        const float stack = 4.0f * side + 3.0f * gapS + 2.0f * railPad;
        f.chatRail = layout::Rect{f.chat.right() - padS - railW, f.chat.y + padS, railW, stack};
        // The cards keep their distance from the rail and wrap inside what is left.
        // TWO rows is the shelf's ceiling: it floats over the transcript, so every row
        // it takes is a line the reader cannot see. Whatever does not fit becomes the
        // "+K" badge, and the badge gets a column of its own -- sharing it with the last
        // card meant the badge was painted over (or, drawn first, hidden by the card).
        const float cardsFull = std::max(120.0f, f.chat.w - 2.0f * padS - railW - padS);
        const float badgeW = ui::measure(m, "+99", Type::Caption, false) + padS;
        auto packInto = [&](float width) {
            std::vector<view_model::AgentRow> vis = s.agents;
            std::vector<std::vector<int>> rows;
            float rh = 0.0f;
            for (;;) {
                rows = vis.empty() ? std::vector<std::vector<int>>{}
                                   : packAgents(m, vis, width, &rh);
                if (rows.size() <= 2 || vis.size() <= 1) break;
                vis.pop_back();
            }
            agentRowH = rh;
            return rows;
        };
        auto counted = [](const std::vector<std::vector<int>>& rows) {
            int n = 0;
            for (const auto& r : rows) n += static_cast<int>(r.size());
            return n;
        };
        float cardsW = cardsFull;
        if (!s.agents.empty()) {
            f.agentRows = packInto(cardsW);
            f.agentMore = static_cast<int>(s.agents.size()) - counted(f.agentRows);
            if (f.agentMore > 0) {
                cardsW = std::max(80.0f, cardsFull - badgeW);
                f.agentRows = packInto(cardsW);
                f.agentMore = static_cast<int>(s.agents.size()) - counted(f.agentRows);
            }
        }
        f.agentRowH = agentRowH;
        const float stripW = cardsW + (f.agentMore > 0 ? badgeW : 0.0f);
        if (!f.agentRows.empty()) {
            const float h = static_cast<float>(f.agentRows.size()) * agentRowH +
                            static_cast<float>(f.agentRows.size() - 1) * gapS;
            f.agentStrip = layout::Rect{f.chat.x + padS, f.chat.y + padS, stripW, h};
        }
    }
    {
        const float padS = tokens::spacePx(m, Space::Sm);
        const chrome::Split parts = chrome::composerSplit(f.composer, m.controlH, padS);
        f.composerBar = parts.bar;
        f.composerText = parts.text;
    }
    return f;
}

} // namespace

// A gutter the mouse can grab. Same contract as the sessions/files handle in
// studio_leftbar.cpp: InvisibleButton + IsItemActive + MouseDelta, double click to
// get the default back. The arithmetic lives in design/chrome.cpp, so the limits a
// drag stops at are exactly the limits computeFrame respects.
void drawChromeHandles(App& app, const Frame& f) {
    const Metrics& m = f.metrics;
    const Palette p = ui::palette();
    ImGuiIO& io = ImGui::GetIO();

    if (f.leftOpen && !f.leftEdge.empty()) {
        ui::fill(layout::Rect{f.leftEdge.x + f.leftEdge.w * 0.5f, f.leftEdge.y, m.hairline,
                              f.leftEdge.h},
                 p.divider);
        ImGui::SetCursorScreenPos(ImVec2(f.leftEdge.x, f.leftEdge.y));
        ImGui::InvisibleButton("##left_edge", ImVec2(f.leftEdge.w, f.leftEdge.h));
        if (ImGui::IsItemHovered() || ImGui::IsItemActive())
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
        if (ImGui::IsItemActive())
            app.setLeftWidthFrac(chrome::dragLeftWidth(app.leftWidthFrac(), io.MouseDelta.x,
                                                       f.contentWidth, m.factor));
        else if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
            app.setLeftWidthFrac(chrome::kLeftDefaultFrac);
    }

    if (f.dockOpen && !f.dockEdge.empty()) {
        ui::fill(layout::Rect{f.dockEdge.x + f.dockEdge.w * 0.5f, f.dockEdge.y, m.hairline,
                              f.dockEdge.h},
                 p.divider);
        ImGui::SetCursorScreenPos(ImVec2(f.dockEdge.x, f.dockEdge.y));
        ImGui::InvisibleButton("##dock_edge", ImVec2(f.dockEdge.w, f.dockEdge.h));
        if (ImGui::IsItemHovered() || ImGui::IsItemActive())
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
        if (ImGui::IsItemActive())
            app.setDockWidthPx(
                chrome::dragDockWidth(app.dockWidthPx() > 0.0f ? app.dockWidthPx() : f.dock.w,
                                      io.MouseDelta.x, f.contentWidth, m.factor));
        else if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
            app.setDockWidthPx(chrome::kDockDefaultPx);
    }
}

// The two layers that sit ON the transcript. Each gets its own borderless child
// window, placed at the rect the frame computed: a child painted after the scroll
// region is drawn after it (a parent's own commands are not), and it still routes
// clicks to the circles. Mouse handling elsewhere in the chat is untouched, which is
// what keeps selection and copy working under them.
void drawOverlayLayers(App& app, const Frame& f) {
    if (f.chat.empty()) return;
    const Metrics& m = f.metrics;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 0.0f);
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar |
                                   ImGuiWindowFlags_NoScrollWithMouse;
    if (!f.chatRail.empty()) {
        ImGui::SetCursorScreenPos(ImVec2(f.chatRail.x, f.chatRail.y));
        if (ImGui::BeginChild("##railband", ImVec2(f.chatRail.w, f.chatRail.h),
                              ImGuiChildFlags_None, flags)) {
            drawChatRail(app, f);
        }
        ImGui::EndChild();
    }
    if (!f.agentStrip.empty()) {
        ImGui::SetCursorScreenPos(ImVec2(f.agentStrip.x, f.agentStrip.y));
        if (ImGui::BeginChild("##agentshelf", ImVec2(f.agentStrip.w, f.agentStrip.h),
                              ImGuiChildFlags_None, flags)) {
            drawAgentStrip(app, f);
        }
        ImGui::EndChild();
    }
    ImGui::PopStyleVar(2);
    (void)m;
}

void drawFrame(App& app) {
    // Re-applied every frame: a runtime theme switch recolours the text but would
    // leave every frame, button, header and scrollbar on the startup palette
    // (the "theme colours are broken" report). It is a few dozen writes.
    studio_theme::applyStyle();
    const Metrics m = ui::metricsFor(app.dpiScale());
    studio_theme::applyMetrics(m);
    ui::setZoom(ui::zoom()); // re-assert FontScaleMain; metrics already cover it

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->WorkPos);
    ImGui::SetNextWindowSize(vp->WorkSize);
    // The window itself has no padding: every band is placed by the frame, which
    // already accounts for the page margin. Two sources of margin is how the old
    // window ended up with a 6 px edge on one side and 16 on the other.
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    const ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoBringToFrontOnFocus |
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
        ImGuiWindowFlags_NoSavedSettings;
    if (ImGui::Begin("##projv", nullptr, flags)) {
        g_frame = computeFrame(app, m);
        const Palette p = ui::palette();
        ui::fill(g_frame.window, p.window);
        drawHeader(app, g_frame);
        if (g_frame.leftOpen) drawLeftBar(app, g_frame);
        drawChat(app, g_frame);
        if (g_frame.dockOpen) drawDock(app, g_frame);
        // Last, so the handles sit on top of the panels they separate: they live in
        // the gutters, but only the draw order decides who sees a click there.
        drawChromeHandles(app, g_frame);
        // After the prompt, not before: the prompt paints its own filled box and a
        // frame, and anything drawn earlier in the same row is covered by it.
        drawQueued(app, g_frame);
        drawPrompt(app, g_frame);
        drawStatusLine(app, g_frame);
        drawStatusBar(app, g_frame);
        drawOverlayLayers(app, g_frame);
        drawSlash(app, g_frame);
    }
    ImGui::End();
    ImGui::PopStyleVar();
    drawModals(app);
}

} // namespace studio
