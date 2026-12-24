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
#include <unordered_map>
#include <vector>

#include "imgui.h"

#include "view/diff_rows.h"
#include "common/debug_log.h"
#include "view/speaker_slots.h"
#include "studio/design/actions.h"
#include "studio/design/chrome.h"
#include "studio/design/fit.h"
#include "studio/design/layout.h"
#include "studio/design/open_path.h"
#include "studio/design/tokens.h"
#include "studio/studio_app.h"
#include "studio/studio_input.h"
#include "studio/studio_leftbar.h"
#include "studio/studio_markdown.h"
#include "studio/studio_image.h"
#include "studio/studio_paths.h"
#include "studio/studio_text.h"
#include "studio/studio_theme.h"
#include "studio/squad_ui.h"
#include "studio/wish_glow.h"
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
    // One implementation, in ui/: the composer's strip draws the same arc next to the
    // state word, and two copies would drift the moment either is touched.
    ui::spinner(m, box, colour);
}

ImU32 fld(const std::string& name) {
    return studio_theme::fieldNamed(name);
}

// A chat row's card colour, straight from the theme's bubble fields: the same
// values the TUI paints its blocks with.
ImU32 bubbleBg(const view_model::ChatRow& row) {
    const ThemeColors& T = ThemeManager::instance().displayed();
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
    const ThemeColors& T = ThemeManager::instance().displayed();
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
    const ThemeColors& T = ThemeManager::instance().displayed();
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
        studio_md::drawHint("... (" + std::to_string(total - static_cast<int>(rows.size())) +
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
// design 06, part 2.2: the engine keeps "[Image] <name>" lines at the end of a user
// bubble's text (the TUI prints them); the Studio shows thumbnails instead, so those
// lines are dropped from what the Studio displays -- only the trailing ones whose
// names match the bubble's own image paths.
std::string stripTrailingImageLines(std::string text, const std::vector<std::string>& paths) {
    std::vector<std::string> names;
    for (const auto& p : paths) {
        const size_t sep = p.find_last_of("/\\");
        names.push_back(sep == std::string::npos ? p : p.substr(sep + 1));
    }
    while (!text.empty()) {
        while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) text.pop_back();
        bool cut = false;
        for (const std::string& n : names) {
            const std::string line = "[Image] " + n;
            if (text.size() >= line.size() &&
                text.compare(text.size() - line.size(), line.size(), line) == 0) {
                text.erase(text.size() - line.size());
                cut = true;
                break;
            }
        }
        if (!cut) break;
    }
    return text;
}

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
    std::string bodyText = row.text;
    if (!row.imagePaths.empty()) bodyText = stripTrailingImageLines(bodyText, row.imagePaths);
    if (!bodyText.empty()) {
        if (row.kind == "diff") {
            drawDiff(bodyText, textW);
        } else {
            // A markdown body must NOT get a plain-colour override: the override
            // applies to every run, which flattens headings, code, links and
            // tables into one colour. Only genuinely plain text passes a colour.
            g_surface.drawBlock(blockId + 2, bodyText, row.markdown, textW,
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

// ---- the wish cards (design 05, P3-2) --------------------------------------
//
// The engine emits three wish notices; studio_app turns a matching system row into
// kind "wishcard" (status = start | complete | needs | stopped | cancelled). The card
// is a surface with a colour bar on the left, a drawn state glyph, the title, one
// sentence, and the optional Decisions / Still open lists (folded, counted).

ImU32 wishAccent(const std::string& status) {
    if (status == "complete") return studio_theme::field(&ThemeColors::todoDone);
    if (status == "needs") return studio_theme::field(&ThemeColors::statusAwaiting);
    if (status == "stopped") return studio_theme::field(&ThemeColors::textDisabled);
    if (status == "cancelled") return studio_theme::field(&ThemeColors::statusError);
    return studio_theme::field(&ThemeColors::phaseStreaming);
}

std::string wishTitle(const std::string& status) {
    if (status == "complete") return "Wish complete";
    if (status == "needs") return "Wish needs you";
    if (status == "stopped") return "Wish stopped";
    if (status == "cancelled") return "Wish cancelled";
    return "Wish";
}

// The state glyph, painted from primitives (check / half disc / bar / cross / spark).
void drawWishGlyph(const Rect& box, const std::string& status, ImU32 col) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float cx = box.x + box.w * 0.5f;
    const float cy = box.y + box.h * 0.5f;
    const float r = std::min(box.w, box.h) * 0.30f;
    const float th = std::max(1.4f, r * 0.32f);
    if (status == "complete") {
        dl->AddLine(ImVec2(cx - r, cy), ImVec2(cx - r * 0.25f, cy + r * 0.7f), col, th);
        dl->AddLine(ImVec2(cx - r * 0.25f, cy + r * 0.7f), ImVec2(cx + r, cy - r * 0.6f), col, th);
    } else if (status == "needs") {
        dl->PathArcTo(ImVec2(cx, cy), r, 3.14159f * 0.5f, 3.14159f * 1.5f, 12);
        dl->PathStroke(col, 0, th);
        dl->AddLine(ImVec2(cx, cy - r), ImVec2(cx, cy + r), col, th);
    } else if (status == "cancelled") {
        dl->AddLine(ImVec2(cx - r, cy - r), ImVec2(cx + r, cy + r), col, th);
        dl->AddLine(ImVec2(cx - r, cy + r), ImVec2(cx + r, cy - r), col, th);
    } else if (status == "stopped") {
        dl->AddLine(ImVec2(cx - r, cy - r), ImVec2(cx - r, cy + r), col, th * 1.6f);
        dl->AddLine(ImVec2(cx - r * 0.2f, cy - r * 0.7f), ImVec2(cx + r, cy - r * 0.7f), col, th);
        dl->AddLine(ImVec2(cx - r * 0.2f, cy + r * 0.7f), ImVec2(cx + r, cy + r * 0.7f), col, th);
    } else { // start: a spark
        dl->AddLine(ImVec2(cx, cy - r), ImVec2(cx, cy + r), col, th);
        dl->AddLine(ImVec2(cx - r, cy), ImVec2(cx + r, cy), col, th);
        dl->AddLine(ImVec2(cx - r * 0.55f, cy - r * 0.55f), ImVec2(cx + r * 0.55f, cy + r * 0.55f),
                    col, th * 0.55f);
        dl->AddLine(ImVec2(cx - r * 0.55f, cy + r * 0.55f), ImVec2(cx + r * 0.55f, cy - r * 0.55f),
                    col, th * 0.55f);
    }
}

void drawWishCard(App& app, const Metrics& m, const view_model::ChatRow& row) {
    const Palette p = ui::palette();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float padX = tokens::spacePx(m, Space::Sm);
    const float step = tokens::spacePx(m, Space::Xs);
    const float availW = std::max(40.0f, ImGui::GetContentRegionAvail().x);
    const ImVec2 o = ImGui::GetCursorScreenPos();
    const float lh = tokens::linePx(m, Type::Small);
    const ImU32 accent = wishAccent(row.status);
    const float glyphSide = lh + step;

    ui::pushType(m, Type::Body, false);

    // 1. header: the state glyph, then the title in the state colour.
    drawWishGlyph(Rect{o.x, o.y, glyphSide, glyphSide}, row.status, accent);
    const Rect titleBox{o.x + glyphSide + step, o.y, std::max(1.0f, availW - glyphSide - step),
                        glyphSide};
    ui::textAt(m, titleBox, wishTitle(row.status), accent, Type::Small, false, 0.0f, 0.5f);
    if (!row.extra.empty() &&
        ImGui::IsMouseHoveringRect(ImVec2(titleBox.x, titleBox.y),
                                   ImVec2(titleBox.right(), titleBox.bottom())))
        ImGui::SetTooltip("%s", row.extra.c_str()); // the raw reason, on hover
    ImGui::Dummy(ImVec2(availW, glyphSide));

    // 2. the one main sentence (the objective on a start card).
    if (!row.text.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, p.text);
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextUnformatted(row.text.c_str());
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
    }
    // 3. the dim second line (a start card's hint, a "needs you" instruction).
    if (!row.summary.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, p.textDim);
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextUnformatted(row.summary.c_str());
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
    }

    // 4. the optional lists: folded headers with a count (Decisions / Still open).
    for (const auto& child : row.children) {
        int count = 1;
        for (char ch : child.text)
            if (ch == '\n') ++count;
        const float rowH = lh + 2.0f * step;
        ImGui::Dummy(ImVec2(availW, step));
        ImGui::PushID(child.key.c_str());
        const bool hit = ImGui::InvisibleButton("##wl", ImVec2(availW, rowH));
        const bool hovered = ImGui::IsItemHovered();
        ImGui::PopID();
        const ImVec2 hp = ImGui::GetCursorScreenPos();
        // The header sits `rowH + step` above the cursor now (the Dummy before it).
        const Rect hbox{hp.x, hp.y - rowH - step, availW, rowH};
        { // disclosure triangle: right when folded, down when open (drawn, not a glyph)
            const float cx = hbox.x + lh * 0.5f;
            const float cy = hbox.y + rowH * 0.5f;
            const float r = lh * 0.16f;
            const ImU32 tri = hovered ? p.text : p.textDim;
            if (!child.collapsed)
                dl->AddTriangleFilled(ImVec2(cx - r, cy - r * 0.6f), ImVec2(cx + r, cy - r * 0.6f),
                                      ImVec2(cx, cy + r * 0.7f), tri);
            else
                dl->AddTriangleFilled(ImVec2(cx - r * 0.6f, cy - r), ImVec2(cx - r * 0.6f, cy + r),
                                      ImVec2(cx + r * 0.7f, cy), tri);
        }
        const std::string head =
            child.label + " (" + std::to_string(count) + ")";
        ui::textAt(m, Rect{hbox.x + lh + step, hbox.y, std::max(1.0f, availW - lh - step), rowH},
                   head, hovered ? p.text : p.textDim, Type::Small, false, 0.0f, 0.5f);
        if (hit) app.toggleRowCollapsed(child.key);
        if (!child.collapsed) {
            ImGui::Indent(lh + step);
            ImGui::PushStyleColor(ImGuiCol_Text, p.textDim);
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextUnformatted(child.text.c_str());
            ImGui::PopTextWrapPos();
            ImGui::PopStyleColor();
            ImGui::Unindent(lh + step);
        }
    }

    ui::popType();

    // The colour bar down the left edge of the card.
    const ImVec2 end = ImGui::GetCursorScreenPos();
    {
        // the bar sits ON the card's left edge, between the two corner arcs: aligned with
        // the edge instead of floating 2 px inside it
        const float cr = tokens::radiusPx(m, Radius::Md);
        const float bw = std::max(2.0f, m.hairline * 2.0f);
        dl->AddRectFilled(ImVec2(o.x - padX, o.y + cr), ImVec2(o.x - padX + bw, end.y - cr), accent,
                          bw * 0.5f);
    }
}

// ---- the squad run card (design 05, P2-7) ----------------------------------
//
// One card per squad run: the title, the state chip, the live progress line while
// the run is going, the deliverable (folded) and the process fold. The roles' own
// bubbles, the [squad] system lines and the floating role strip no longer appear.
void drawSquadCard(App& app, const Metrics& m, const view_model::ChatRow& row, int blockId) {
    const Palette p = ui::palette();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float padX = tokens::spacePx(m, Space::Sm);
    const float step = tokens::spacePx(m, Space::Xs);
    const float lh = tokens::linePx(m, Type::Small);
    const float availW = std::max(40.0f, ImGui::GetContentRegionAvail().x);
    const ImVec2 o = ImGui::GetCursorScreenPos();

    ImU32 chipCol = studio_theme::field(&ThemeColors::statusRunning);
    std::string chipWord = "running";
    if (row.status == "done") {
        chipCol = studio_theme::field(&ThemeColors::todoDone);
        chipWord = "done";
    } else if (row.status == "stopped") {
        chipCol = studio_theme::field(&ThemeColors::textDisabled);
        chipWord = "stopped";
    } else if (row.status == "cancelled") {
        chipCol = studio_theme::field(&ThemeColors::statusError);
        chipWord = "cancelled";
    }

    ui::pushType(m, Type::Body, false);

    // 1. header: the squad mark, "Squad - <name>", the state chip at the right. The
    // whole header is the hit target and opens the Squad window.
    ImGui::PushID("##sqcard_head");
    const float headH = lh + step;
    const bool hit = ImGui::InvisibleButton("##sqcard", ImVec2(availW, headH));
    const bool hov = ImGui::IsItemHovered();
    ImGui::PopID();
    const ImVec2 hp = ImGui::GetItemRectMin();
    ui::icon(m, Rect{hp.x, hp.y, headH, headH}, actions::Icon::Squad, chipCol);
    const float chipW = ui::measure(m, chipWord, Type::Small, false);
    ui::textAt(m, Rect{hp.x + availW - chipW, hp.y, chipW, headH}, chipWord, chipCol, Type::Small,
               false, 1.0f, 0.5f);
    const std::string title =
        row.speaker.empty() ? std::string("Squad run") : ("Squad - " + row.speaker);
    const Rect titleBox{hp.x + headH + step, hp.y,
                        std::max(1.0f, availW - headH - step - chipW - step), headH};
    ui::textAt(m, titleBox, ui::fitLine(m, title, titleBox.w, Type::Small, false),
               hov ? p.text : p.textDim, Type::Small, false, 0.0f, 0.5f);
    if (hit) app.squadUi().open = true;

    // 2. the live progress line (squadStatus() while the run is going).
    if (!row.text.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, p.textDim);
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextUnformatted(row.text.c_str());
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
    }

    // 3. the deliverable fold and the process fold.
    for (const auto& child : row.children) {
        if (child.kind != "squaddeliver" && child.kind != "squadfold") continue;
        ImGui::Dummy(ImVec2(availW, step));
        const float rowH = lh + 2.0f * step;
        ImGui::PushID(child.key.c_str());
        const bool fhit = ImGui::InvisibleButton("##fold", ImVec2(availW, rowH));
        const bool fhov = ImGui::IsItemHovered();
        ImGui::PopID();
        const ImVec2 after = ImGui::GetCursorScreenPos();
        const Rect hbox{after.x, after.y - rowH - step, availW, rowH};
        { // disclosure triangle
            const float cx = hbox.x + lh * 0.5f;
            const float cy = hbox.y + rowH * 0.5f;
            const float r = lh * 0.16f;
            const ImU32 tri = fhov ? p.text : p.textDim;
            if (!child.collapsed)
                dl->AddTriangleFilled(ImVec2(cx - r, cy - r * 0.6f), ImVec2(cx + r, cy - r * 0.6f),
                                      ImVec2(cx, cy + r * 0.7f), tri);
            else
                dl->AddTriangleFilled(ImVec2(cx - r * 0.6f, cy - r), ImVec2(cx - r * 0.6f, cy + r),
                                      ImVec2(cx + r * 0.7f, cy), tri);
        }
        std::string head = child.label;
        if (!child.summary.empty()) head += "  " + child.summary;
        const Rect headBox{hbox.x + lh + step, hbox.y, std::max(1.0f, availW - lh - step), rowH};
        ui::textAt(m, headBox, ui::fitLine(m, head, headBox.w, Type::Small, false),
                   fhov ? p.text : p.textDim, Type::Small, false, 0.0f, 0.5f);
        if (fhit) app.toggleRowCollapsed(child.key);
        if (child.collapsed) continue;
        if (child.kind == "squaddeliver") {
            if (child.markdown) {
                g_surface.drawBlock(blockId + 1, child.text, true, std::max(40.0f, availW - 2.0f * step),
                                    0);
            } else {
                ImGui::PushStyleColor(ImGuiCol_Text, p.text);
                ImGui::PushTextWrapPos(0.0f);
                ImGui::TextUnformatted(child.text.c_str());
                ImGui::PopTextWrapPos();
                ImGui::PopStyleColor();
            }
        } else {
            for (const auto& ln : child.children) {
                const bool sys = ln.label == "system";
                const bool doc = ln.label == "document";
                const std::string who = sys ? std::string("system") : (doc ? std::string("document") : ln.label);
                ImU32 col = (sys || doc) ? p.textDim : p.text;
                if (ln.vote)
                    col = ln.text.rfind("DISSENT", 0) == 0
                              ? studio_theme::field(&ThemeColors::phaseError)
                              : studio_theme::field(&ThemeColors::todoDone);
                ImGui::PushStyleColor(ImGuiCol_Text, col);
                ImGui::PushTextWrapPos(0.0f);
                const std::string body = "[" + who + "] " + ln.text;
                ImGui::TextUnformatted(body.c_str());
                ImGui::PopTextWrapPos();
                ImGui::PopStyleColor();
            }
        }
    }

    ui::popType();

    // The colour bar down the left edge of the card (the state colour).
    const ImVec2 end = ImGui::GetCursorScreenPos();
    {
        const float cr = tokens::radiusPx(m, Radius::Md);
        const float bw = std::max(2.0f, m.hairline * 2.0f);
        dl->AddRectFilled(ImVec2(o.x - padX, o.y + cr), ImVec2(o.x - padX + bw, end.y - cr), chipCol,
                          bw * 0.5f);
    }
}

// design 06, part 2: under a user / assistant text bubble -- the bubble's images as
// thumbnails (click opens the preview modal) and the file paths its text mentions as
// one row of reference capsules (click opens the file with the default program).
// Both consume their click (true) so the text-selection surface stays out of it.
bool drawBubbleExtras(const Metrics& m, const view_model::ChatRow& row, float textW, App& app) {
    if (row.kind != "user" && row.kind != "assistant" && row.kind != "speaker" &&
        row.kind != "text")
        return false;
    bool clicked = false;
    const ui::Palette p = ui::palette();
    const float gap = tokens::spacePx(m, Space::Xs);
    // ---- image thumbnails (design 06, 2.2) ---------------------------------
    if (!row.imagePaths.empty()) {
        ImGui::Dummy(ImVec2(1.0f, gap));
        const float side = tokens::linePx(m, Type::Body) * 5.0f;
        const ImVec2 start = ImGui::GetCursorScreenPos();
        const float maxX = start.x + std::max(side, textW);
        float x = start.x, y = start.y;
        for (size_t k = 0; k < row.imagePaths.size(); ++k) {
            const std::string& path = row.imagePaths[k];
            if (x + side > maxX && x > start.x) {
                x = start.x;
                y += side + gap;
            }
            const layout::Rect box{x, y, side, side};
            if (!images::drawFit(path, box, IM_COL32_WHITE)) {
                ui::fillRound(box, p.surface, tokens::radiusPx(m, Radius::Sm));
                ui::icon(m, layout::Rect{x + side * 0.25f, y + side * 0.25f, side * 0.5f, side * 0.5f},
                         actions::Icon::Image, p.textDim);
            }
            ui::stroke(box, p.border, m.hairline, tokens::radiusPx(m, Radius::Sm));
            ImGui::SetCursorScreenPos(ImVec2(box.x, box.y));
            ui::pushWidgetId("imgthumb_" + row.key + "_" + std::to_string(k), box);
            if (ImGui::InvisibleButton("##t", ImVec2(box.w, box.h))) {
                app.openPreview(path);
                clicked = true;
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("click to preview\n%s", path.c_str());
            ui::popWidgetId();
            x += side + gap;
        }
        ImGui::SetCursorScreenPos(ImVec2(start.x, y + side + gap));
    }
    // ---- file-reference capsules (design 06, 2.1) --------------------------
    // The cached vector is read in place (no copy per frame).
    std::vector<std::string> computed;
    const std::vector<std::string>* refsPtr = nullptr;
    const std::string ws = app.screen().workspace;
    if (!row.key.empty()) {
        // Cached by row key + workspace (+ the text it was computed from): stat()
        // must not run for every candidate of every visible bubble every frame.
        struct Cached {
            std::string text;
            std::string workspace;
            std::vector<std::string> refs;
        };
        static std::unordered_map<std::string, Cached> cache;
        Cached& c = cache[row.key];
        if (c.text != row.text || c.workspace != ws) {
            c.text = row.text;
            c.workspace = ws;
            c.refs = findFileRefs(row.text, ws);
        }
        refsPtr = &c.refs;
    } else {
        computed = findFileRefs(row.text, ws);
        refsPtr = &computed;
    }
    const std::vector<std::string>& refs = *refsPtr;
    if (refs.empty()) return clicked;
    const float ch = tokens::linePx(m, Type::Small) + 2.0f * gap;
    const float iconW = tokens::linePx(m, Type::Small);
    ImGui::Dummy(ImVec2(1.0f, gap));
    const ImVec2 start = ImGui::GetCursorScreenPos();
    const float maxX = start.x + std::max(60.0f, ImGui::GetContentRegionAvail().x);
    float x = start.x;
    size_t k = 0;
    for (; k < refs.size(); ++k) {
        const std::string& path = refs[k];
        const size_t sep = path.find_last_of("/\\");
        const std::string name = sep == std::string::npos ? path : path.substr(sep + 1);
        const float lw =
            std::min(ui::measure(m, name, Type::Small, false), 180.0f * m.factor);
        const float cw = gap + iconW + gap * 0.5f + lw + gap;
        if (x + cw > maxX && k > 0) break;
        const layout::Rect box{x, start.y, cw, ch};
        const float radius = tokens::radiusPx(m, Radius::Md);
        ui::fillRound(box, p.surface, radius);
        ui::stroke(box, p.border, m.hairline, radius);
        ui::icon(m, layout::Rect{box.x + gap, box.y, iconW, ch}, actions::Icon::File, p.textDim);
        ui::textAt(m, layout::Rect{box.x + gap + iconW + gap * 0.5f, box.y, lw, ch},
                   ui::fitLine(m, name, lw, Type::Small, false), p.text, Type::Small, false, 0.0f,
                   0.5f);
        ImGui::SetCursorScreenPos(ImVec2(box.x, box.y));
        ui::pushWidgetId("fileref_" + row.key + "_" + std::to_string(k), box);
        if (ImGui::InvisibleButton("##ref", ImVec2(box.w, box.h))) {
            std::string why;
            if (!openLocalPath(path, &why))
                app.setReceipt("cannot open " + name + ": " + (why.empty() ? "refused" : why));
            clicked = true;
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
            ImGui::SetTooltip("%s", path.c_str());
        ui::popWidgetId();
        x += cw + gap;
    }
    if (k < refs.size()) {
        const std::string more = "+" + std::to_string(refs.size() - k);
        const float mw = ui::measure(m, more, Type::Small, false) + 2.0f * gap;
        const layout::Rect mb{x, start.y, mw, ch};
        const float radius = tokens::radiusPx(m, Radius::Md);
        ui::fillRound(mb, p.surface, radius);
        ui::stroke(mb, p.border, m.hairline, radius);
        ui::textAt(m, mb, more, p.textDim, Type::Small, false, 0.5f, 0.5f);
        ImGui::SetCursorScreenPos(ImVec2(mb.x, mb.y));
        ui::pushWidgetId("filerefmore_" + row.key, mb);
        ImGui::InvisibleButton("##more", ImVec2(mb.w, mb.h));
        if (ImGui::IsItemHovered()) {
            std::string all;
            for (const auto& r : refs) all += (all.empty() ? "" : "\n") + r;
            ImGui::SetTooltip("%s", all.c_str());
        }
        ui::popWidgetId();
    }
    ImGui::SetCursorScreenPos(ImVec2(start.x, start.y + ch + gap));
    return clicked;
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
                        row.kind == "compaction" || row.kind == "wishcard" ||
                        row.kind == "squadcard";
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
            if (row.kind == "wishcard") {
                drawWishCard(app, m, row);
            } else if (row.kind == "squadcard") {
                drawSquadCard(app, m, row, blockId);
            } else if (row.kind == "squadrun" || row.kind == "compaction") {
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
            if (!row.collapsed && (row.kind == "user" || row.kind == "assistant" ||
                                   row.kind == "speaker" || row.kind == "text") &&
                ImGui::IsRectVisible(ImVec2(1.0f, 1.0f))) {
                // Only rows on screen build extras: with a 4000-row transcript every
                // off-screen row would otherwise parse its paths and probe the disk
                // every frame -- the first frame after a load froze for a long time.
                const float exW = std::max(
                    40.0f, ImGui::GetContentRegionAvail().x - 2.0f * tokens::spacePx(m, Space::Lg));
                clicked |= drawBubbleExtras(m, row, exW, app);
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
    bool clipBandTop = false;

    if (open) {
        // The wish glow (design 05, P3-2): painted on the scroll child's own draw list.
        // Before beginScroll() it sat UNDER the child's opaque background fill and read
        // as hidden behind it; here it is above that fill and below every bubble (each
        // keeps its own surface). Screen coordinates, so it does not scroll with rows.
        if (app.wishGlow() > 0.001f) wish_glow::draw(app, f.chat);
        if (req != 0) ui::scrollBy(-static_cast<float>(req) * tokens::linePx(m, Type::Body));
        // The team band is an OVERLAY, not part of the layout, not part of the layout: nothing is reserved, so a band
        // whose height changes (a squad starting, a role joining, a run ending) cannot move the
        // transcript -- and, unlike a reservation whose height is measured with a screen
        // coordinate, it cannot feed the scroll offset back into itself either. The transcript
        // is clipped to the band's bottom, so rows scroll UNDER the cards; at the very top the
        // first line sits under them until the reader scrolls, which is the price of the model.
        if (!f.agentStrip.empty()) {
            const float clipTop = f.agentStrip.bottom() + tokens::spacePx(m, Space::Sm);
            ImGui::PushClipRect(ImVec2(inner.x, clipTop), ImVec2(inner.x + inner.w, inner.y + inner.h),
                                true);
            clipBandTop = true;
        }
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
        g_surface.handleInput(s.modal == "none" && !app.voiceLocked() && !overOverlay, !rowClick);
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
    if (clipBandTop) ImGui::PopClipRect();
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
                } else {
                    // "open" and "pending" are the same thing to a reader -- not started.
                    // Two shades drew two different kinds of row, and one of them read as
                    // a heavier mark at the same size.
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
                studio_md::drawPlain(row.label.empty() ? row.text : row.label,
                                     ImGui::GetContentRegionAvail().x, col);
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
                // A background task is always running (only Running ones travel), so
                // its lamp turns exactly the way a working role's does: same spinner,
                // same colour, same place. That is the whole of "one visual language"
                // (design 03, 4.3) -- a still dot next to a spinning card was two
                // families of object in one dock.
                drawSpinner(m, layout::Rect{at.x, at.y, lamp, lamp}, p.accent);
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
        studio_theme::fromHex(ThemeManager::instance().displayed().*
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
    const float nameW =
        std::min(ui::measure(m, a.name, Type::Small, false) + gap, std::max(0.0f, in.right() - x));
    ui::textAt(m, layout::Rect{x, nameY, nameW, nameH}, a.name, p.text, Type::Small, false, 0.0f,
               0.0f);
    x += nameW;
    if (a.isSupervisor) {
        // The supervisor badge: the ONE piece of hierarchy this window draws. A crown
        // beside the name, in the accent colour -- no nesting, no second border.
        ui::icon(m, layout::Rect{x, nameY, lamp, nameH}, actions::Icon::Crown, p.accent);
    }
    if (!a.detail.empty() && in.h > nameH) {
        const layout::Rect caption{in.x + lamp + gap, in.y + nameH,
                                   std::max(0.0f, in.w - lamp - gap), std::max(1.0f, in.h - nameH)};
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
    const float gap = m.gridGap;
    // The panel's padding IS the grid's gap: a container whose padding is smaller than
    // the space between its children is the "no margin" report. One padding, one gap,
    // one cell width for every row.
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const layout::Rect shelf{origin.x - gap, origin.y - gap, f.agentStrip.w + 2.0f * gap,
                             f.agentStrip.h + 2.0f * gap};
    ui::fillRound(shelf, p.surfaceAlt, tokens::radiusPx(m, Radius::Lg));
    ui::stroke(shelf, p.border, m.hairline, tokens::radiusPx(m, Radius::Lg));

    const size_t shown = s.agents.size() - static_cast<size_t>(std::max(0, f.agentMore));
    const size_t cells = shown + (f.agentMore > 0 ? 1 : 0);
    const int per = std::max(1, f.agentPerRow);
    for (size_t i = 0; i < cells; ++i) {
        const int col = static_cast<int>(i) % per;
        const int row = static_cast<int>(i) / per;
        const layout::Rect cell{origin.x + static_cast<float>(col) * (f.agentCellW + gap),
                                origin.y + static_cast<float>(row) * (m.cardH + gap), f.agentCellW,
                                m.cardH};
        if (i < shown) {
            drawRoleCard(m, cell, s.agents[i]);
        } else {
            // "+K" is a CELL of the same grid: same width, same height, same gap. An
            // extra column invented at draw time is how the two rows got different
            // column widths.
            const std::string more = "+" + std::to_string(f.agentMore);
            ui::fillRound(cell, p.surface, tokens::radiusPx(m, Radius::Md));
            ui::stroke(cell, p.border, m.hairline, tokens::radiusPx(m, Radius::Md));
            ui::textAt(m, cell, more, p.textDim, Type::Small, false, 0.5f, 0.5f);
        }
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

actions::State headerState(const App& app) {
    return actionState(app);
}

// The four system icons, right-aligned: Theme (the visual system, former Theme +
// Colors) / MCP / Config / Help. Low frequency, global, always in the same place
// (design 03, section 3.2).
void drawSystemIcons(App& app, const Metrics& m, const layout::Rect& row, float h) {
    const Palette p = ui::palette();
    const actions::State st = headerState(app);
    const std::vector<const actions::Item*> items = actions::inGroup(actions::Group::System);
    // One icon-button size for the whole window, and the window's own gap: the header's
    // circles used to be sized from the header row and came out smaller than the rail's.
    const float gap = m.gridGap;
    const float side = m.iconButton;
    float x = row.right() - m.gridGap;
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
    const float row0H = std::max(titleH, m.iconButton);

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
    const float n = static_cast<float>(items.size()) + 1.0f; // + the Squad button below
    const float stack = n * side + std::max(0.0f, n - 1.0f) * gap;
    float y = origin.y + std::max(0.0f, (f.chatRail.h - stack) * 0.5f);
    for (const actions::Item* item : items) {
        const layout::Rect box{x, y, side, side};
        const std::string tip = actions::tooltip(item->id, st);
        const bool on = actions::isOn(item->id, st);
        if (ui::fabButton(m, box, item->icon, on, tip.c_str())) app.handleKey(keyFor(item->id));
        y += side + gap;
    }
    // The fifth button: the Squad window (design 05, P2-1). Not in the actions table
    // -- the key map stays as it is. It belongs to the active pane: lit while that
    // pane's squad runs (with a breathing dot), also lit while the window is open.
    {
        const SquadRunView run = app.squadRun();
        const layout::Rect box{x, y, side, side};
        const std::string tip = run.running ? ("Squad - " + run.name + " running")
                                            : std::string("Squad - view / edit a definition");
        if (ui::fabButton(m, box, actions::Icon::Squad, run.running || app.squadUi().open,
                          tip.c_str()))
            app.toggleSquadWindow();
        if (run.running) {
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const float breath = static_cast<float>(app.screen().spinnerFrame % 4) / 3.0f;
            const ImU32 dot = (static_cast<ImU32>(studio_theme::field(&ThemeColors::statusRunning)) &
                               ~IM_COL32_A_MASK) |
                              (static_cast<ImU32>(90.0f + 165.0f * breath) << IM_COL32_A_SHIFT);
            dl->AddCircleFilled(ImVec2(box.right() - side * 0.22f, box.y + side * 0.22f),
                                std::max(2.0f, side * 0.085f), dot);
        }
    }
    (void)p;
}

// ---- footer --------------------------------------------------------------

// The turn's own figures -- how long this has been running, how fast it is producing.
// They used to sit under the state in a column beside the prompt, which cost the prompt
// ~180 px at all times. They belong with the other figures, on the service bar, right
// aligned so they never push the segments around.
void drawStatusFigures(App& app, const Frame& f) {
    const Metrics& m = f.metrics;
    const Palette p = ui::palette();
    const std::string work = app.workSummary();
    if (work.empty() || f.statusFigures.empty()) return;
    const std::string receipt = app.receipt();
    const view_model::Screen& s = app.screen();
    const float gap = tokens::spacePx(m, Space::Sm);
    const float edge = tokens::spacePx(m, Space::Md);
    // Where the bar's own segments end: the figures may not run into them, so the walk
    // below repeats the bar's arithmetic instead of trusting "there will be room".
    float used = f.statusFigures.x + edge;
    for (size_t i = 0; i < s.statusBar.size(); ++i) {
        const float w = ui::measure(m, s.statusBar[i].text, Type::Small, false);
        used += (i > 0 ? ui::measure(m, "  |  ", Type::Small, false) : 0.0f) + w + gap * 0.5f;
    }
    float right = f.statusFigures.right() - edge;
    if (!receipt.empty()) {
        // The receipt keeps the far end; the figures sit to its left.
        const float rw =
            std::min(ui::measure(m, receipt, Type::Small, false), f.statusFigures.w * 0.5f);
        right -= rw + edge;
    }
    const float room = std::max(0.0f, right - used - gap);
    // A figure squeezed below a few characters says nothing; the bar's segments win.
    if (room < 40.0f * m.factor) return;
    const float w = std::min(ui::measure(m, work, Type::Small, false), room);
    ui::textAt(m, layout::Rect{right - w, f.statusFigures.y, w, f.statusFigures.h},
               ui::fitLine(m, work, w, Type::Small, false), p.textDim, Type::Small, false, 1.0f,
               0.5f);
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
    const float row0H = std::max(titleH, m.iconButton);
    // One row: the wordmark, the busy spinner, and the four system icons at the
    // right end. Nothing wraps any more -- the eleven word buttons are gone, so a
    // narrow window cannot hide a function behind a wrap.
    const float headerH = 2.0f * gap + row0H;

    // The role cards FLOAT over the transcript (design 03, 4.1): they are pure
    // display, so they take no layout space and a squad starting does not shove the
    // conversation down. They are packed below, once the chat card's width is known.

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
    // A folded column keeps a narrow rail with the expand chevron; it takes width from
    // the chat like the open column does, so everything measured against the left
    // column has to know about it.
    const float railW = m.iconButton + 2.0f * gap;
    const float leftUsed = leftW > 0.0f ? leftW : railW;
    // The footer spans the transcript AND the dock. Since the dock ends where the
    // transcript ends, the strip under it was dead space: the prompt and its two
    // status areas take it, and the prompt gets that much more room.
    const float footerW = std::max(200.0f, contentW - (leftUsed + m.gutter));
    // The prompt keeps a column on its right for the status line, so measure it
    // against the width it will actually get -- wrapping is computed from the
    // field's own inner width, not from the whole footer's.
    // The status column is as wide as what it has to say. A fixed 30-42% of the
    // column gave ~185 px to a box whose usual content is the word "Idle", and the
    // prompt paid for it. Clamped so a long "Running: read_file (2/5)" cannot eat
    // the prompt, and so the box does not twitch on every character.
    // The prompt is the full footer width: its width must not depend on how long the
    // state word happens to be, or the field changes size when a tool runs. The state
    // moves into the control strip's right end instead (same row as the capsules), and
    // the turn's figures go to the service bar.
    const float promptW = footerW;
    // The strip reserves this much on its right for the state: one spinner, one word,
    // and the same padding the capsules use. Measured, then clamped so a long
    // "Running: read_file (2/5)" cannot eat the strip.
    const float statusWant = (s.statusSpinner ? m.controlH : 0.0f) +
                             ui::measure(m, s.statusText, Type::Body, false) +
                             2.0f * tokens::spacePx(m, Space::Sm);
    f.composerStatusW = std::max(0.0f, std::min(statusWant, footerW * 0.40f));
    f.composerRows = composerRowCount(app.inputText(), m, promptW);
    const float promptRowH = tokens::typePx(m, Type::Mono);
    // The control strip is a row of its own ABOVE the field (design 03, 5.4): the
    // capsules and the pills never share a rect with the text, so a click aimed at
    // the caret can never land on a chip.
    const float composePad = tokens::spacePx(m, Space::Sm);
    const float textH = static_cast<float>(f.composerRows) * promptRowH + 2.0f * composePad;
    // The attachment capsules row only exists while there are attachments: no
    // attachments, no extra height, the composer is exactly what it was.
    const float attachRowH =
        app.attachments().empty()
            ? 0.0f
            : tokens::linePx(m, Type::Small) + 3.0f * tokens::spacePx(m, Space::Xs);
    const float composerH =
        m.controlH + composePad * 0.5f + attachRowH + textH + 2.0f * composePad;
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
    // above, because the footer needed it. Folded, it is the rail (leftUsed).
    body.add(layout::Node::none().width(leftUsed));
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
    // left column (or its folded rail) and the right-hand column, which holds
    // [transcript | dock] over the footer, and all of them were placed against the
    // height it got.
    const layout::Node& bodyNode = root.children[1];
    size_t child = 0;
    f.leftOpen = leftW > 0.0f;
    {
        const layout::Node& leftNode = bodyNode.children[child++];
        if (f.leftOpen)
            f.left = leftNode.rect;
        else
            f.leftRail = leftNode.rect;
    }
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
    // --- the left column's own stack: Daily card / tab strip / content ----------
    // The Daily card and the tab strip are fixed rows; the content card below them is
    // one surface that fills the rest of the column, whichever tab is showing. There
    // is no Sessions/Files splitter any more -- the two pages share the card.
    if (f.leftOpen && !f.left.empty()) {
        const float gap = tokens::spacePx(m, Space::Sm);
        f.sessionsBarH = std::max(4.0f, m.hairline * 3.0f);
        // Title line + three ONE-LINE metrics: the old figure counted a caption
        // line AND a track per metric, which is why one card filled a third of the column.
        const float metricH = std::max(tokens::linePx(m, Type::Caption), f.sessionsBarH);
        f.sessionsRowH = m.rowH + 3.0f * (metricH + gap * 0.5f) + gap;
        const float dailyH = m.rowH + 2.0f * tokens::spacePx(m, Space::Xs);
        const float tabsH = m.rowH;
        layout::Node col = layout::Node::col(0.0f);
        col.add(layout::Node::none().height(dailyH));
        col.add(layout::Node::none().height(gap)); // Daily card <-> tab strip
        col.add(layout::Node::none().height(tabsH));
        col.add(layout::Node::none().hGrow(1.0f)); // the content card, edge to edge
        layout::solve(col, f.left);
        f.leftDaily = col.children[0].rect;
        f.leftTabs = col.children[2].rect;
        f.leftContent = col.children[3].rect;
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
    // No status column any more: the state lives in the strip (drawn by the composer)
    // and the figures on the service bar.
    f.statusLine = layout::Rect{};
    f.statusFigures = layout::Rect{f.footer.x, y + composerH + gap, f.footer.w, statusBarH};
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
    // The rail and the cards are LAYERS over the transcript, pinned to its top corners.
    // Both are laid out from the design language's numbers, never from "whatever is
    // left": one button size, one grid gap, a column that is allocated.
    if (!f.chat.empty()) {
        // --- the rail: four buttons, one size, one gap, inside the column's padding
        const float side = m.iconButton;
        f.railSide = side;
        const float railW = side + 2.0f * m.gridGap;
        // Four actions from the table plus the Squad button drawn beside them.
        const float stack = 5.0f * side + 4.0f * m.gridGap + 2.0f * m.gridGap;
        f.chatRail =
            layout::Rect{f.chat.right() - m.gridGap - railW, f.chat.y + m.gridGap, railW, stack};

        // --- the cards: a grid, one cell width for every row of every column, the same
        // gap horizontally and vertically, and the panel's padding equal to that gap.
        // "+K" is a CELL of the grid, so the rows cannot end up with different columns.
        const float cardsW = std::max(120.0f, f.chat.w - 2.0f * m.gridGap - railW - m.gridGap);
        const float gap = m.gridGap;
        const int per = std::max(1, static_cast<int>((cardsW + gap) / (m.cardW + gap)));
        size_t shown = s.agents.size();
        for (;;) {
            const size_t need = shown + (shown < s.agents.size() ? 1 : 0);
            if (need <= static_cast<size_t>(per * 2) || shown <= 1) break;
            --shown;
        }
        f.agentMore = static_cast<int>(s.agents.size() - shown);
        const size_t cells = shown + (f.agentMore > 0 ? 1 : 0);
        const int rows = cells == 0 ? 0
                                    : static_cast<int>((cells + static_cast<size_t>(per) - 1) /
                                                       static_cast<size_t>(per));
        f.agentPerRow = per;
        f.agentCellW = (cardsW - gap * static_cast<float>(per - 1)) / static_cast<float>(per);
        if (cells > 0) {
            const float h = static_cast<float>(rows) * m.cardH +
                            static_cast<float>(rows > 0 ? rows - 1 : 0) * gap;
            f.agentStrip = layout::Rect{f.chat.x + m.gridGap, f.chat.y + m.gridGap, cardsW, h};
        }
    }
    {
        const float padS = tokens::spacePx(m, Space::Sm);
        const chrome::Split parts = chrome::composerSplit(f.composer, m.controlH, padS);
        f.composerBar = parts.bar;
        f.composerText = parts.text;
        if (attachRowH > 0.0f) {
            f.composerAttach = layout::Rect{parts.text.x, parts.text.y, parts.text.w, attachRowH};
            f.composerText.y += attachRowH;
            f.composerText.h = std::max(1.0f, f.composerText.h - attachRowH);
        }
    }
    return f;
}

} // namespace

// A gutter the mouse can grab: InvisibleButton + IsItemActive + MouseDelta, double
// click to get the default back. The arithmetic lives in design/chrome.cpp, so the
// limits a drag stops at are exactly the limits computeFrame respects. (The
// left column has one handle now -- the Sessions/Files split it used to share the
// file with is gone: they are tabs of one card.)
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

// design 06, part 3: the voice lock. A full-viewport blocker (the modal blocker's
// shape, so it eats every click and survives multi-viewport); the wheel still
// scrolls the chat ("can scroll, cannot click"). Only the stop / cancel buttons on
// the panel do anything.
void drawVoiceOverlay(App& app) {
    const Metrics m = ui::metricsFor(app.dpiScale());
    const Palette p = ui::palette();
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->WorkPos);
    ImGui::SetNextWindowSize(vp->WorkSize);
    ImGui::SetNextWindowViewport(vp->ID);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    const ImU32 mask = (p.window & ~IM_COL32_A_MASK) | (static_cast<ImU32>(0.55f * 255.0f) << IM_COL32_A_SHIFT);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, mask);
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                                   ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar |
                                   ImGuiWindowFlags_NoScrollWithMouse |
                                   ImGuiWindowFlags_NoSavedSettings;
    if (ImGui::Begin("##voicelock", nullptr, flags)) {
        const ImVec2 wpos = ImGui::GetWindowPos();
        const ImVec2 wsz = ImGui::GetWindowSize();
        ImGui::SetCursorScreenPos(wpos);
        ImGui::PushID("voicemask");
        // The mask is submitted first, so it has to let the buttons submitted after
        // it take the hover: without AllowOverlap ImGui gives the click to the mask
        // and Stop / cancel never fire (the recording could not be stopped).
        ImGui::SetNextItemAllowOverlap();
        ImGui::InvisibleButton("##mask", ImVec2(wsz.x, wsz.y));
        ImGui::PopID();
        // The wheel still scrolls the chat; accumulate the fractional notches.
        static float wheelAcc = 0.0f;
        wheelAcc += ImGui::GetIO().MouseWheel;
        const int steps = static_cast<int>(wheelAcc);
        if (steps != 0) {
            wheelAcc -= static_cast<float>(steps);
            app.scrollChat(steps);
        }
        const bool rec = app.voiceState() == App::VoiceState::Recording;
        const float pad = tokens::spacePx(m, Space::Lg);
        const float w = 360.0f * m.factor;
        const float h = 140.0f * m.factor;
        const layout::Rect box{wpos.x + (wsz.x - w) * 0.5f, wpos.y + (wsz.y - h) * 0.5f, w, h};
        const float radius = tokens::radiusPx(m, Radius::Lg);
        ui::fillRound(box, p.overlay, radius);
        ui::stroke(box, p.border, m.hairline, radius);
        const float rowH = m.controlH;
        const layout::Rect iconBox{box.x + pad, box.y + pad, rowH, rowH};
        if (rec)
            ui::icon(m, iconBox, actions::Icon::Mic, p.accent);
        else
            ui::spinner(m, iconBox, p.accent);
        std::string head = rec ? "recording" : "transcribing ...";
        if (rec) {
            const int secs = static_cast<int>(app.voiceSeconds());
            char buf[16];
            std::snprintf(buf, sizeof(buf), "%d:%02d", secs / 60, secs % 60);
            head = std::string(buf) + "   " + head;
        }
        ui::textAt(m,
                   layout::Rect{iconBox.right() + tokens::spacePx(m, Space::Sm), box.y + pad,
                                box.w - 3.0f * pad - rowH, rowH},
                   head, p.text, Type::Heading, false, 0.0f, 0.5f);
        // the two actions: Stop (recording only, right side) and the cancel cross
        const float by = box.bottom() - pad - rowH;
        const layout::Rect closeBox{box.x + pad, by, rowH, rowH};
        if (ui::iconButton(m, closeBox, "x")) app.voiceCancel();
        if (rec) {
            const float bw = ui::buttonWidth(m, "Stop", ui::Btn::Primary);
            const layout::Rect stopBox{box.right() - pad - bw, by, bw, rowH};
            if (ui::buttonAt(m, stopBox, "Stop", ui::Btn::Primary,
                             "stop recording and transcribe it"))
                app.voiceToggle();
        }
        const std::string hint = rec ? "clicks are locked; the wheel still scrolls the chat"
                                     : "clicks are locked; the wheel still scrolls the chat";
        ui::textAt(m,
                   layout::Rect{closeBox.right() + tokens::spacePx(m, Space::Sm), by,
                                box.w - 3.0f * pad - rowH, rowH},
                   ui::fitLine(m, hint, box.w - 3.0f * pad - rowH, Type::Small, false), p.textDim,
                   Type::Small, false, 0.0f, 0.5f);
    }
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
}

void drawFrame(App& app) {
    // Re-applied every frame: a runtime theme switch recolours the text but would
    // leave every frame, button, header and scrollbar on the startup palette
    // (the "theme colours are broken" report). It is a few dozen writes.
    // One display frame of any running theme blend, before the style is pushed: the
    // ImGui colours and every studio_theme::field() call then read the same frame's
    // values, so nothing is a frame behind during a switch.
    ThemeManager::instance().tickFade();
    studio_theme::applyStyle();
    const Metrics m = ui::metricsFor(app.dpiScale());
    studio_theme::applyMetrics(m);
    ui::setZoom(ui::zoom()); // re-assert FontScaleMain; metrics already cover it

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    // The shell is the main window's own content, never a platform window: with
    // multi-viewport on, ImGui compares the window rect with the main viewport's
    // and a 1-px rounding difference made ##projv its own OS window (an extra
    // full-screen "ImGui Platform" window behind the real one). Pin it.
    ImGui::SetNextWindowViewport(vp->ID);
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
        // Folded, this draws the narrow rail with the expand chevron; open, the whole
        // column. Either way the folded column can always be brought back.
        drawLeftBar(app, g_frame);
        drawChat(app, g_frame);
        if (g_frame.dockOpen) drawDock(app, g_frame);
        // Last, so the handles sit on top of the panels they separate: they live in
        // the gutters, but only the draw order decides who sees a click there.
        drawChromeHandles(app, g_frame);
        // After the prompt, not before: the prompt paints its own filled box and a
        // frame, and anything drawn earlier in the same row is covered by it.
        drawQueued(app, g_frame);
        drawPrompt(app, g_frame);
        // The bar paints its own background and its own segments, so the figures that
        // share its right end come AFTER it -- drawn first, they were covered by the
        // fill and simply disappeared (reported within the hour).
        drawStatusBar(app, g_frame);
        drawStatusFigures(app, g_frame);
        drawOverlayLayers(app, g_frame);
        if (app.squadUi().open) drawSquadWindow(app, g_frame);
        drawSlash(app, g_frame);
    }
    ImGui::End();
    ImGui::PopStyleVar();
    drawModals(app);
    if (app.voiceLocked()) drawVoiceOverlay(app);
}

void drawChatMarkdown(int blockId, const std::string& text, float width) {
    // the surface clips to whatever drawChat set last: give it this window's own clip
    // rect (drawChatMarkdown is called from the Squad window, another viewport)
    const ImVec2 mn = ImGui::GetWindowDrawList()->GetClipRectMin();
    const ImVec2 mx = ImGui::GetWindowDrawList()->GetClipRectMax();
    g_surface.setClip(mn.x, mn.y, mx.x, mx.y);
    g_surface.drawBlock(blockId, text, true, width, 0);
}

} // namespace studio
