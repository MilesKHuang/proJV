// proJV studio -- the prompt composer (see studio_input.h).
//
// TWO rects, never one. chrome::composerSplit divides the band into a control strip
// (role capsule, model capsule, insert, wish, the chips) and the text field under
// it; the two never overlap, and no control is ever painted inside the text rect.
// Design 03, 5.4 calls this out as the easiest thing to get wrong: a chip drawn over
// a field looks fine in a screenshot and then eats the click that was meant to put
// the caret between two words. The split is pure arithmetic and a unit test asserts
// it for a range of window sizes.
//
// The field itself is ONE surface, drawn by ImGui: no card behind it, no second
// stroke, and the navigation cursor is transparent (ImGui paints a ring around
// whatever has focus, and the item is inset by its own padding, so the two outlines
// could never line up).
//
// Keys: Enter sends (or fills the "/" menu), Shift/Ctrl+Enter starts a new line,
// Esc clears the line / cancels / quits -- the TUI's meanings plus the one key it
// never had.
//
// Focus policy: the text field owns the keyboard, and every control of the strip
// hands it BACK on the frame it is clicked. A capsule that leaves the composer
// unusable is the bug this design names, so the rule lives in one place here.
#include "studio/studio_input.h"

#include <algorithm>
#include <cstdio>
#include <string>

#include "imgui.h"
// ClearActiveID lives in imgui_internal.h. It is the only public-ish way to say
// "drop the item that owns the keyboard" -- the alternative is poking
// ImGuiInputTextState, which is a bigger dependency on the same file.
#include "imgui_internal.h"

#include "studio/design/chrome.h"
#include "studio/design/focus.h"
#include "studio/design/tokens.h"
#include "studio/studio_app.h"
#include "studio/studio_image.h"
#include "studio/studio_theme.h"
#include "studio/studio_ui.h"
#include "view/speaker_slots.h"
#include "view/theme_manager.h"
#include "studio/ui/ui.h"

namespace studio {

using tokens::Radius;
using tokens::Space;
using tokens::Type;

namespace {

char g_buf[8192];

// A capsule: an icon, a label, the same look for both per-input choices (role,
// model), so the strip reads as one row of controls rather than two widgets that
// happen to be next to each other.
//
// `tint` overrides the icon's colour. It exists for the role capsule: a role has an
// identity colour of its own (its name hashed into the theme's speaker slots, the
// same field its bubbles are painted from), and that colour IS the capsule's
// meaning -- there is no on/off state to show for "who am I". Pass 0 (the default)
// for a capsule whose colour is its state, like the two toggles' siblings.
bool capsule(const tokens::Metrics& m, const layout::Rect& box, actions::Icon id,
             const std::string& label, bool on, const char* tooltip, ImU32 tint = 0) {
    const ui::Palette p = ui::palette();
    ImGui::SetCursorScreenPos(ImVec2(box.x, box.y));
    ui::pushWidgetId("capsule_" + label, box);
    const bool clicked = ImGui::InvisibleButton("##b", ImVec2(box.w, box.h));
    const bool hovered = ImGui::IsItemHovered();
    const bool showTip = tooltip && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal);
    ui::popWidgetId();
    const float radius = std::min(box.h * 0.5f, tokens::radiusPx(m, Radius::Md));
    ui::fillRound(box, hovered ? p.hover : p.inputBg, radius);
    ui::stroke(box, p.border, m.hairline, radius);
    const float pad = tokens::spacePx(m, Space::Xs);
    const ImU32 ink = tint != 0 ? tint : (on ? p.accent : p.textDim);
    ui::icon(m, layout::Rect{box.x + pad, box.y, box.h, box.h}, id, ink);
    const float room = std::max(0.0f, box.w - box.h - pad);
    ui::textAt(m, layout::Rect{box.x + box.h, box.y, room, box.h},
               ui::fitLine(m, label, room, Type::Small, false), p.text, Type::Small, false, 0.0f,
               0.5f);
    if (showTip) ImGui::SetTooltip("%s", tooltip);
    return clicked;
}

} // namespace

void drawPrompt(App& app, const Frame& f) {
    const view_model::Screen& s = app.screen();
    const tokens::Metrics& m = f.metrics;
    const ui::Palette p = ui::palette();
    // The same state the header's icons and the rail draw from (studio_ui.h): two
    // builders would eventually disagree about whether the dock is on.
    const actions::State st = actionState(app);

    // The app is the truth. Anything that edited the line outside this widget (a
    // slash fill, Esc, Enter, the paste cap) shows up here as a difference and is
    // copied in. No flag to get out of sync.
    if (app.inputText() != g_buf) std::snprintf(g_buf, sizeof g_buf, "%s", app.inputText().c_str());
    app.setPromptRows(f.composerRows);

    const layout::Rect box = f.composer;
    const layout::Rect bar = f.composerBar;
    // The mic sits at the right end of the field row (design 06, part 3): the text
    // field gives up exactly that much width so the two never overlap.
    const float micSide = m.controlH;
    const layout::Rect micBox{f.composerText.right() - micSide,
                              f.composerText.y + std::max(0.0f, (f.composerText.h - micSide) * 0.5f),
                              micSide, micSide};
    // The mic button is the whole control (no overlay): while recording it shows a
    // stop square with the elapsed time beside it, while transcribing a spinner.
    const App::VoiceState vsNow = app.voiceState();
    std::string voiceTag;
    if (vsNow == App::VoiceState::Recording) {
        const int secs = static_cast<int>(app.voiceSeconds());
        char tb[16];
        std::snprintf(tb, sizeof tb, "%d:%02d", secs / 60, secs % 60);
        voiceTag = tb;
    } else if (vsNow == App::VoiceState::Transcribing) {
        voiceTag = "transcribing";
    }
    const float voiceTagW = voiceTag.empty()
                                ? 0.0f
                                : ui::measure(m, voiceTag, Type::Small, false) +
                                      tokens::spacePx(m, Space::Xs);
    layout::Rect fieldBox = f.composerText;
    fieldBox.w = std::max(1.0f, fieldBox.w - micSide - tokens::spacePx(m, Space::Xs) - voiceTagW);
    const float radius = tokens::radiusPx(m, Radius::Md);
    const float padX = tokens::spacePx(m, Space::Md);
    const float padY = tokens::spacePx(m, Space::Sm);
    const bool modalOpen = app.modal() != "none";

    // One surface for the whole band: the strip and the field sit on it, and the
    // field's own frame is what marks the typing area.
    ui::card(box, m, false);

    // Focus policy, in one place (design/focus.h): the field asks once, and takes the
    // keyboard back whenever a control, a selector or a dialog handed it over. The
    // rule is design 03, 5.4's acceptance item, and it is unit-tested as arithmetic.
    static design::Focus focus;
    // A click only counts as "placing the caret in the field" when it landed in the
    // studio shell's own window tree. A click in another window -- the Squad window's
    // dropdown popup, say -- must not pull the keyboard back: SetKeyboardFocusHere()
    // sets the nav window to ##projv and ImGui then closes that popup before its
    // Selectable ever sees the mouse release (the squad config could not be switched).
    // The rail and the agent strip are drawn LATER in the frame (drawOverlayLayers), so
    // a click on the Squad button is, at this point of the frame, "no item active". It
    // must not be taken for a click on the chat: the field would grab the keyboard
    // (SetKeyboardFocusHere) and steal the active item from the rail button on the next
    // frame -- the button worked every other click after the Squad window appeared.
    const ImVec2 mp = ImGui::GetIO().MousePos;
    auto overRect = [&mp](const layout::Rect& r) {
        return !r.empty() && mp.x >= r.x && mp.x <= r.right() && mp.y >= r.y && mp.y <= r.bottom();
    };
    // The composer's own controls -- the strip, the attachment row, the mic -- are
    // not an "unclaimed" click: the keyboard request that follows would submit a nav
    // activation of the field and take the press away from the button, which made
    // every one of them need two clicks.
    const bool overOverlay = overRect(f.chatRail) || overRect(f.agentStrip) || overRect(bar) ||
                             overRect(f.composerAttach) || overRect(micBox);
    const bool clickUnclaimed = !modalOpen && ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
                                !ImGui::IsAnyItemActive() &&
                                ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) &&
                                !overOverlay;
    bool barClicked = false;

    // ---- the control strip ------------------------------------------------
    // The state is drawn at the strip's right end (below), so everything the strip
    // lays out stops before it: capsules and chips can never slide underneath.
    const float stripRight = std::max(bar.x, bar.right() - f.composerStatusW);
    float x = bar.x;
    const float h = std::min(bar.h, m.controlH);
    const float y = bar.y + (bar.h - h) * 0.5f;
    const float gap = tokens::spacePx(m, Space::Xs);
    if (bar.h > 0.0f) {
        const std::string roleLabel = actions::label(actions::Id::Role, st);
        const float roleW =
            std::min(std::max(90.0f * m.factor,
                              ui::measure(m, roleLabel, Type::Small, false) + h + 3.0f * gap),
                     bar.w);
        // The capsule wears the role's OWN colour (design 03, 5.1): the role name
        // hashed into the theme's speaker slots, which is the field its bubbles are
        // painted from -- so the capsule and the conversation agree about who is
        // speaking, and a theme switch recolours both for free.
        ImU32 roleTint = 0;
        if (!st.role.empty()) {
            const ThemeColors& tc = ThemeManager::instance().displayed();
            roleTint = studio_theme::fromHex(
                tc.*speaker_slots::paletteField(speaker_slots::paletteSlot(st.role)));
        }
        if (capsule(m, layout::Rect{x, y, roleW, h}, actions::Icon::Role, roleLabel, false,
                    actions::tooltip(actions::Id::Role, st).c_str(), roleTint)) {
            barClicked = true;
            app.switchPromptNext();
        }
        x += roleW + gap;

        if (x < stripRight) {
            const std::string modelLabel = actions::label(actions::Id::Model, st);
            const float modelW =
                std::min(std::max(70.0f * m.factor,
                                  ui::measure(m, modelLabel, Type::Small, false) + h + 3.0f * gap),
                         std::max(0.0f, stripRight - x));
            if (capsule(m, layout::Rect{x, y, modelW, h}, actions::Icon::Model, modelLabel, false,
                        actions::tooltip(actions::Id::Model, st).c_str())) {
                barClicked = true;
                app.openModal("model");
            }
            x += modelW + gap;
        }

        // The insert selector: squads and skills, the two "pick a target, then say
        // something" functions. A plain command (/help, /compress) is NOT here on
        // purpose -- it is typed, and turning it into a chip adds a click and
        // removes nothing.
        const float cell = h;
        if (x + cell <= stripRight) {
            if (ui::fabButton(m, layout::Rect{x, y, cell, cell}, actions::Icon::Insert,
                              app.insertOpen(), "insert a squad or a skill")) {
                barClicked = true;
                app.toggleInsert();
                ImGui::OpenPopup("##insert");
            }
            x += cell + gap;
        }
        // The wand: /wish. Same shape as insert (pick the function, then say what
        // you want), with its own progress panel.
        if (x + cell <= bar.right()) {
            bool hasWish = false;
            for (const auto& pill : app.pills())
                if (pill.kind == "wish") hasWish = true;
            if (ui::fabButton(m, layout::Rect{x, y, cell, cell}, actions::Icon::Wand, hasWish,
                              "/wish: type the objective, Enter starts it")) {
                barClicked = true;
                if (hasWish)
                    app.clearPill();
                else
                    app.setPill("wish", "", "[wish]");
                ImGui::OpenPopup("##wish");
            }
            x += cell + gap;
        }

        // The chips. A chip is a TOKEN, not a button with text poured into it: an icon
        // says which function it names, the label carries the name, and a hairline then
        // a cross mark the end -- so it reads as one removable object and cannot be
        // mistaken for the text beside it.
        const float pillH =
            std::min(h, tokens::linePx(m, Type::Small) + 2.0f * tokens::spacePx(m, Space::Xs));
        const float pillY = y + (h - pillH) * 0.5f;
        const float pillPad = tokens::spacePx(m, Space::Sm);
        for (const view_model::Pill& pill : app.pills()) {
            const actions::Icon kindIcon = pill.kind == "skill"  ? actions::Icon::Skill
                                           : pill.kind == "wish" ? actions::Icon::Wand
                                                                 : actions::Icon::Squad;
            const float iconW = tokens::typePx(m, Type::Small) + pillPad * 0.5f;
            const float crossW = tokens::typePx(m, Type::Small);
            const float want =
                iconW + ui::measure(m, pill.label, Type::Small, false) + crossW + 4.0f * pillPad;
            const float w = std::min(want, std::max(0.0f, stripRight - x));
            if (w < 8.0f) break;
            const layout::Rect chip{x, pillY, w, pillH};
            const float radius = std::min(pillH * 0.5f, tokens::radiusPx(m, Radius::Md));
            ui::fillRound(chip, p.surface, radius);
            ui::stroke(chip, p.accent, m.hairline, radius);
            ui::icon(m, layout::Rect{chip.x + pillPad * 0.5f, chip.y, iconW, chip.h}, kindIcon,
                     p.accent);
            const float labelW = std::max(0.0f, chip.w - iconW - crossW - 4.0f * pillPad);
            ui::textAt(m, layout::Rect{chip.x + iconW + pillPad * 0.5f, chip.y, labelW, chip.h},
                       ui::fitLine(m, pill.label, labelW, Type::Small, false), p.accent,
                       Type::Small, false, 0.0f, 0.5f);
            // The divider and the cross: "this ends here, and it can go away". Without
            // them a chip reads as a word in a box.
            const float sepX = chip.right() - crossW - 2.0f * pillPad;
            ui::fill(layout::Rect{sepX, chip.y + pillH * 0.25f, m.hairline, pillH * 0.5f},
                     p.divider);
            {
                const float r = tokens::typePx(m, Type::Small) * 0.20f;
                const float cx = sepX + pillPad + crossW * 0.5f;
                const float cy = chip.y + chip.h * 0.5f;
                ImDrawList* dl = ImGui::GetWindowDrawList();
                const float th = std::max(1.0f, m.hairline);
                dl->AddLine(ImVec2(cx - r, cy - r), ImVec2(cx + r, cy + r), p.accent, th);
                dl->AddLine(ImVec2(cx - r, cy + r), ImVec2(cx + r, cy - r), p.accent, th);
            }
            ImGui::SetCursorScreenPos(ImVec2(chip.x, chip.y));
            ui::pushWidgetId("pill_" + pill.label, chip);
            const bool hit = ImGui::InvisibleButton("##b", ImVec2(chip.w, chip.h));
            const bool hot = ImGui::IsItemHovered();
            ui::popWidgetId();
            if (hot) ImGui::SetTooltip("click to remove this %s chip", pill.kind.c_str());
            if (hit) {
                barClicked = true;
                app.clearPill();
            }
            x += w + gap;
        }
    }

    // The state, right-aligned in the strip's reserved end: spinner (when the turn is
    // running) then the word, in the state's own colour. It sits on the same row as
    // the capsules, which is what lets the prompt below be the full width.
    if (f.composerStatusW > 0.0f && bar.h > 0.0f) {
        const std::string& word = s.statusText;
        const float textW =
            std::min(ui::measure(m, word, Type::Body, false),
                     std::max(0.0f, f.composerStatusW - (s.statusSpinner ? h : 0.0f)));
        const float rightX = bar.right();
        const layout::Rect wordBox{rightX - textW, y, textW, h};
        float leftX = wordBox.x;
        if (s.statusSpinner) {
            const layout::Rect spin{wordBox.x - h, y, h, h};
            ui::spinner(m, spin, p.accent);
            leftX = spin.x;
        }
        // The state's own colour: the same field the status column used, so "Running"
        // is the running colour and "Error" is the error colour.
        ui::textAt(m, wordBox, ui::fitLine(m, word, textW, Type::Body, false),
                   studio_theme::fieldNamed(s.statusColor), Type::Body, false, 1.0f, 0.5f);
        (void)leftX;
    }

    // ---- the attachment capsules row (design 06, part 2) --------------------
    // Between the control strip and the field: images show a thumbnail, other files
    // the file icon; x removes (the texture stays cached -- a sent bubble may still
    // draw it); clicking an image opens the preview. Command chips stay in the strip.
    if (!f.composerAttach.empty()) {
        const layout::Rect att = f.composerAttach;
        const float ah = att.h;
        const float padA = tokens::spacePx(m, Space::Xs);
        const float gapA = tokens::spacePx(m, Space::Xs);
        const float thumb = std::max(8.0f, ah - 2.0f * padA);
        const float closeW = tokens::linePx(m, Type::Small);
        float ax = att.x;
        int shown = 0;
        const std::vector<view_model::Pill>& items = app.attachments();
        auto tip = [](const view_model::Pill& a) {
            return "full path: " + a.target;
        };
        for (size_t i = 0; i < items.size(); ++i) {
            const view_model::Pill& a = items[i];
            const bool image = a.kind == "image";
            const float labelW =
                std::min(ui::measure(m, a.label, Type::Small, false), 140.0f * m.factor);
            const float artW = image ? thumb : ah * 0.7f;
            const float cw = padA + artW + padA + labelW + padA + closeW + padA;
            if (ax + cw > att.right() && shown > 0) break;
            const layout::Rect box{ax, att.y, cw, ah};
            const float radius = tokens::radiusPx(m, Radius::Md);
            ui::fillRound(box, p.inputBg, radius);
            ui::stroke(box, p.border, m.hairline, radius);
            const layout::Rect art{box.x + padA, box.y + padA, artW, thumb};
            if (image) {
                if (!images::drawFit(a.target, art, IM_COL32_WHITE))
                    ui::icon(m, art, actions::Icon::Image, p.textDim);
            } else {
                ui::icon(m, art, actions::Icon::File, p.textDim);
            }
            const layout::Rect lab{art.right() + padA, box.y, labelW, box.h};
            ui::textAt(m, lab, ui::fitLine(m, a.label, labelW, Type::Small, false), p.text, Type::Small,
                       false, 0.0f, 0.5f);
            // The open-preview hit area covers thumbnail + name; only an image opens.
            const layout::Rect openBox{box.x, box.y, lab.right() - box.x, box.h};
            if (image) {
                ImGui::SetCursorScreenPos(ImVec2(openBox.x, openBox.y));
                ui::pushWidgetId("att_" + a.target, openBox);
                if (ImGui::InvisibleButton("##open", ImVec2(openBox.w, openBox.h)))
                    app.openPreview(a.target);
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
                    ImGui::SetTooltip("click to preview\n%s", a.target.c_str());
                ui::popWidgetId();
            } else {
                ImGui::SetCursorScreenPos(ImVec2(box.x, box.y));
                ui::pushWidgetId("att_" + a.target, box);
                ImGui::InvisibleButton("##hold", ImVec2(openBox.w, openBox.h));
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
                    ImGui::SetTooltip("%s", tip(a).c_str());
                ui::popWidgetId();
            }
            const layout::Rect xb{box.right() - closeW - padA, box.y + (ah - closeW) * 0.5f, closeW,
                                  closeW};
            ImGui::SetCursorScreenPos(ImVec2(xb.x, xb.y));
            ui::pushWidgetId("attx_" + a.target, xb);
            const bool xHit = ImGui::InvisibleButton("##x", ImVec2(xb.w, xb.h));
            const bool xHov = ImGui::IsItemHovered();
            if (xHov) ImGui::SetTooltip("remove");
            ui::popWidgetId();
            if (xHov) ui::fillRound(xb, p.hover, tokens::radiusPx(m, Radius::Sm));
            {
                const float r = closeW * 0.22f;
                const ImVec2 c{xb.x + xb.w * 0.5f, xb.y + xb.h * 0.5f};
                ImDrawList* dl = ImGui::GetWindowDrawList();
                const float th = std::max(1.0f, m.hairline);
                const ImU32 cc = xHov ? p.text : p.textDim;
                dl->AddLine(ImVec2(c.x - r, c.y - r), ImVec2(c.x + r, c.y + r), cc, th);
                dl->AddLine(ImVec2(c.x - r, c.y + r), ImVec2(c.x + r, c.y - r), cc, th);
            }
            if (xHit) {
                app.removeAttachment(static_cast<int>(i));
                break; // the vector shifted: the rest of the row is redrawn next frame
            }
            ax += cw + gapA;
            ++shown;
        }
        const int hidden = static_cast<int>(items.size()) - shown;
        if (hidden > 0) {
            const std::string more = "+" + std::to_string(hidden);
            const float mw = ui::measure(m, more, Type::Small, false) + 2.0f * padA;
            const layout::Rect mb{ax, att.y, mw, ah};
            const float radius = tokens::radiusPx(m, Radius::Md);
            ui::fillRound(mb, p.inputBg, radius);
            ui::stroke(mb, p.border, m.hairline, radius);
            ui::textAt(m, mb, more, p.textDim, Type::Small, false, 0.5f, 0.5f);
            ImGui::SetCursorScreenPos(ImVec2(mb.x, mb.y));
            ui::pushWidgetId("attmore", mb);
            ImGui::InvisibleButton("##more", ImVec2(mb.w, mb.h));
            if (ImGui::IsItemHovered()) {
                std::string all;
                for (const auto& a : items) all += (all.empty() ? "" : "\n") + a.target;
                ImGui::SetTooltip("%s", all.c_str());
            }
            ui::popWidgetId();
        }
    }

    // ---- the microphone button (design 06, part 3) --------------------------
    // Idle: a mic. Recording: a stop square. A click while a modal is up is ignored
    // (the dialog owns the pointer); otherwise the click answers with a receipt when
    // a precondition is missing.
    if (!f.composerText.empty()) {
        const App::VoiceState vs = app.voiceState();
        const bool rec = vs == App::VoiceState::Recording;
        const bool trans = vs == App::VoiceState::Transcribing;
        const char* tip =
            rec ? "recording -- click to stop (Esc cancels)"
                : trans ? "transcribing -- click to cancel"
                        : "voice input: click, speak, click again -- the recording is uploaded to "
                          "DeepSeek and billed by audio length";
        if (!voiceTag.empty()) {
            const float tagW = voiceTagW - tokens::spacePx(m, Space::Xs);
            ui::textAt(m, layout::Rect{micBox.x - voiceTagW, micBox.y, tagW, micBox.h}, voiceTag,
                       p.accent, Type::Small, false, 1.0f, 0.5f);
        }
        if (ui::fabButton(m, micBox, rec ? actions::Icon::Stop : actions::Icon::Mic, rec || trans,
                          tip) &&
            !modalOpen)
            app.voiceToggle();
    }

    // ---- the text field ---------------------------------------------------
    ImGui::SetCursorScreenPos(ImVec2(fieldBox.x, fieldBox.y));
    // The left column can push text into this line (a path, a `@path`). While the
    // field owns the keyboard it keeps its own copy of the text, so the only way to
    // show the new buffer is to drop the active id for one frame and take the
    // keyboard back: the field then reloads from App::inputText() with the caret at
    // the end. ImGui 1.93 has no public "replace the active buffer" call.
    const bool reloaded = app.takePromptReload();
    if (reloaded) ImGui::ClearActiveID();
    // A popup's lifetime belongs to ImGui: Escape, a click outside and a chosen row
    // all close it. Mirror that into the app's flag; the policy then hands the
    // keyboard back on the frame it closes, whichever of those it was -- "the
    // selector closed and now I cannot type" is the exact failure design 03, 5.4
    // tells us to test.
    const bool popupOpen = ImGui::IsPopupOpen("##insert") || ImGui::IsPopupOpen("##wish");
    if (!popupOpen && app.insertOpen()) app.toggleInsert();
    design::FocusEvents ev;
    ev.modalOpen = modalOpen;
    ev.selectorOpen = app.insertOpen();
    ev.popupOpen = popupOpen;
    ev.controlClicked = barClicked;
    ev.textPushed = reloaded;
    ev.clickUnclaimed = clickUnclaimed;
    // SetKeyboardFocusHere is read by the NEXT input item submitted, which is the
    // field right below.
    const bool askKeyboard = design::askKeyboard(focus, ev);

    ImGui::PushStyleColor(ImGuiCol_FrameBg, p.surface);
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, p.surface);
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive, p.surface);
    ImGui::PushStyleColor(ImGuiCol_Text, p.text);
    ImGui::PushStyleColor(ImGuiCol_TextDisabled, p.textDim);
    ImGui::PushStyleColor(ImGuiCol_Border, p.border);
    // Transparent: ImGui's nav/focus highlight is the "second border" that never
    // lined up with the first one. The caret already shows where typing goes.
    ImGui::PushStyleColor(ImGuiCol_NavCursor, IM_COL32(0, 0, 0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, radius);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, m.hairline);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(padX, padY));

    // Enter validates, Shift+Enter and Ctrl+Enter insert a newline: that is
    // ImGuiInputTextFlags_CtrlEnterForNewLine's exact definition in multiline mode,
    // and WordWrap is what makes a long line wrap instead of scrolling sideways.
    const ImGuiInputTextFlags flags =
        ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CtrlEnterForNewLine |
        ImGuiInputTextFlags_WordWrap | ImGuiInputTextFlags_EscapeClearsAll;
    if (askKeyboard) ImGui::SetKeyboardFocusHere();
    ui::pushType(m, Type::Mono, true);
    // The daily view is a real conversation too: its scheduled lines arrive from
    // routine.json, and a line typed here goes into the same session. Disabled only
    // when there is no pane behind it at all (initialize failed).
    if (app.showingDaily() && !app.dailyReady()) ImGui::BeginDisabled();
    const bool entered = ImGui::InputTextMultiline("##prompt", g_buf, sizeof g_buf,
                                                   ImVec2(fieldBox.w, fieldBox.h), flags);
    if (app.showingDaily() && !app.dailyReady()) ImGui::EndDisabled();
    const bool edited = ImGui::IsItemEdited();
    const bool active = ImGui::IsItemActive();
    ui::popType();
    design::fieldActive(focus, active);

    ImGui::PopStyleVar(3);
    ImGui::PopStyleColor(7);

    // A multiline field has no hint mode of its own, so the placeholder is drawn
    // over the empty box. Not while it has the keyboard: there the caret marks the
    // spot, and grey text under a caret reads as typed text.
    if (g_buf[0] == '\0' && !active && !s.input.placeholder.empty()) {
        const float rowH = tokens::typePx(m, Type::Mono);
        ui::textAt(m,
                   layout::Rect{fieldBox.x + padX + m.hairline, fieldBox.y + padY + m.hairline,
                                std::max(1.0f, fieldBox.w - 2.0f * padX), rowH},
                   s.input.placeholder, p.textDim, Type::Mono, true, 0.0f, 0.0f);
    }

    // ---- the two selectors, as popups anchored at the strip ---------------
    // A popup is the right host for "pick one of N": ImGui owns the keyboard while
    // it is open, Escape closes it, and the field takes the keyboard back on the
    // next frame (wantFocus above). Neither popup opens over the text rect: both are
    // anchored upward from the strip.
    if (app.demoInsert() && !ImGui::IsPopupOpen("##insert")) {
        app.toggleInsert();
        ImGui::OpenPopup("##insert");
    }
    ImGui::SetNextWindowPos(ImVec2(bar.x, bar.y), ImGuiCond_Appearing, ImVec2(0.0f, 1.0f));
    // A popup that auto-sizes to its rows collapses when a row cannot measure itself,
    // and a list whose width comes from the window it lives in is exactly that case
    // (measured: the panel came up as a sliver with nothing readable in it). Both
    // dimensions are stated here, and the rows scroll inside the panel.
    // A stated width AND height, both from the row count: a popup that is auto-sized
    // has no height to give the list, so the list's own scroll region measured zero
    // and the panel came up as an empty bar with a title (measured twice). The height
    // is the content's, capped, so the cap is what makes it scroll.
    const float rowH = m.rowH + tokens::linePx(m, Type::Caption);
    const float wantH = 56.0f * m.factor + static_cast<float>(app.insertRows().size()) * rowH;
    ImGui::SetNextWindowSize(ImVec2(440.0f * m.factor, std::min(wantH, 420.0f * m.factor)),
                             ImGuiCond_Always);
    if (ImGui::BeginPopup("##insert")) {
        ui::text(m, "Insert a squad or a skill", p.textDim, Type::Small);
        ImGui::Dummy(ImVec2(1.0f, tokens::spacePx(m, Space::Xs)));
        const std::vector<App::InsertRow>& rows = app.insertRows();
        if (rows.empty()) {
            ui::hint(m, "(no squads or skills installed)");
        } else {
            const ImVec2 at = ImGui::GetCursorScreenPos();
            const float listH = std::max(m.rowH, ImGui::GetContentRegionAvail().y);
            const float textW = ImGui::GetWindowWidth() - 3.0f * tokens::spacePx(m, Space::Sm);
            const layout::Rect listBox{at.x, at.y, ImGui::GetContentRegionAvail().x, listH};
            const bool open = ui::beginScroll("##insertlist", listBox, m, p.overlay);
            if (open) {
                for (size_t i = 0; i < rows.size(); ++i) {
                    const std::string label =
                        (rows[i].kind == "skill" ? "[skill] " : "[squad] ") + rows[i].name;
                    if (ui::listRow(m, label, false)) {
                        app.insertChoose(static_cast<int>(i));
                        ImGui::CloseCurrentPopup();
                    }
                    // The one-line description under the name: a list of names alone is
                    // a list you have to already know.
                    if (!rows[i].desc.empty())
                        ui::text(m,
                                 "   " + ui::fitLine(m, rows[i].desc, textW, Type::Caption, false),
                                 p.textDim, Type::Caption);
                }
            }
            ui::endScroll(false);
        }
        ImGui::EndPopup();
    }
    ImGui::SetNextWindowPos(ImVec2(bar.x, bar.y), ImGuiCond_Appearing, ImVec2(0.0f, 1.0f));
    if (ImGui::BeginPopup("##wish")) {
        ui::text(m, "/wish", p.textDim, Type::Small);
        for (const auto& row : app.wishRows()) {
            const std::string line = row.label + ":  " + row.value;
            ui::text(m, ui::fitLine(m, line, 420.0f * m.factor, Type::Small, false), p.text,
                     Type::Small);
        }
        ImGui::Dummy(ImVec2(1.0f, tokens::spacePx(m, Space::Xs)));
        ui::hint(m, "type the objective in the field, Enter starts the wish");
        ImGui::EndPopup();
    }

    if (edited) app.commitInput(g_buf);
    // A chip is deleted as ONE block: Backspace on an empty line removes it, exactly
    // as if it were a character (design 03, 10.5). Typing first is never hijacked.
    if (edited && g_buf[0] == '\0' && !app.pills().empty() &&
        ImGui::IsKeyPressed(ImGuiKey_Backspace, false)) {
        app.clearPill();
    }
    if (entered) {
        // The "/" menu owns Enter while it is open: it fills the line, never sends.
        if (app.slashOpen())
            app.slashFill();
        else
            app.send();
        // Enter deactivates the field (that is what "validated" means in ImGui); a
        // composer that needs a click before the next line is a composer that gets
        // used once.
        design::lineConsumed(focus);
    }
}

} // namespace studio
