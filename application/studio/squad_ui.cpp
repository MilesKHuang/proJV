#include "studio/squad_ui.h"

#include <algorithm>
#include <filesystem>
#include <string>

namespace studio {
namespace {

namespace fs = std::filesystem;

std::string fileStamp(const fs::path& p) {
    std::error_code ec;
    const auto t = fs::last_write_time(p, ec);
    if (ec) return p.string() + "|-";
    std::error_code ec2;
    const auto sz = fs::file_size(p, ec2);
    return p.string() + "|" + std::to_string(static_cast<long long>(t.time_since_epoch().count())) +
           "|" + (ec2 ? std::string("?") : std::to_string(sz));
}

// The files a squad definition consists of: config.json, the prompt markdown files
// in its folder, and tools/*.json. Sorted by name so the signature is stable.
std::vector<fs::path> definitionFiles(const fs::path& dir) {
    std::vector<fs::path> files;
    files.push_back(dir / "config.json");
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(dir, ec)) {
        if (!e.is_regular_file(ec)) continue;
        const auto ext = e.path().extension().string();
        if (ext == ".md") files.push_back(e.path());
    }
    for (const auto& e : fs::directory_iterator(dir / "tools", ec)) {
        if (!e.is_regular_file(ec)) continue;
        if (e.path().extension() == ".json") files.push_back(e.path());
    }
    std::sort(files.begin(), files.end());
    return files;
}

std::string agentDisplay(const SquadConfig& cfg, const std::string& id) {
    for (const SquadAgent& a : cfg.agents)
        if (a.id == id) return a.displayName.empty() ? a.id : a.displayName;
    return id;
}

} // namespace

std::string squadDefinitionSignature(const std::string& squadDir) {
    if (squadDir.empty()) return std::string();
    std::string sig;
    for (const fs::path& f : definitionFiles(fs::path(squadDir)))
        sig += fileStamp(f) + "\n";
    return sig;
}

std::vector<std::string> squadDispatchers(const SquadConfig& cfg) {
    std::vector<std::string> out;
    if (!cfg.dynamicDispatch) return out; // a scripted squad has no dispatcher
    auto add = [&out](const SquadConfig& c, const std::vector<SquadStep>& steps) {
        for (const SquadStep& st : steps)
            for (const SquadAction& a : st.actions) {
                if (a.agent.empty()) continue;
                if (std::find(out.begin(), out.end(), agentDisplay(c, a.agent)) == out.end())
                    out.push_back(agentDisplay(c, a.agent));
            }
    };
    add(cfg, cfg.roundSteps);
    add(cfg, cfg.onConverge);
    return out;
}

std::string squadDeliverableAgent(const SquadConfig& cfg) {
    if (cfg.onConverge.empty()) return std::string();
    for (auto it = cfg.onConverge.rbegin(); it != cfg.onConverge.rend(); ++it) {
        for (auto ait = it->actions.rbegin(); ait != it->actions.rend(); ++ait) {
            if (ait->emit.empty()) continue;
            return agentDisplay(cfg, ait->agent);
        }
    }
    return std::string();
}

SquadCardLine squadCardLineFrom(const std::string& speaker, const std::string& text, bool vote) {
    SquadCardLine line;
    if (!speaker.empty()) {
        // A live message: bubble_model already moved the prefix into `speaker`.
        line.speaker = speaker;
        line.text = text;
        line.vote = vote;
        return line;
    }
    // A message restored from the database still carries its prefix in the text, and
    // a live one the speaker registry did not know does too. An un-prefixed message is
    // a document (the [squad] lines all carry "**[system]** ").
    if (text.rfind("**[", 0) == 0) {
        const size_t close = text.find("]** ", 4);
        if (close != std::string::npos) {
            std::string name = text.substr(3, close - 3);
            bool v = false;
            if (name.size() > 5 && name.compare(name.size() - 5, 5, " vote") == 0) {
                v = true;
                name = name.substr(0, name.size() - 5);
            }
            line.speaker = name;
            line.vote = v;
            line.isSystem = name == "system";
            line.text = text.substr(close + 4);
            return line;
        }
    }
    line.document = true;
    line.text = text;
    return line;
}

} // namespace studio

// ---- the Squad window (design 05, P2) --------------------------------------
//
// A window of its own (multi-viewport: main_studio.cpp). Everything inside it is
// painted with the studio's own widget kit and palette -- no ImGui title bar, no
// docking, no ImGui-style buttons/combo -- so it reads as the same program as the
// main window.

#include "imgui.h"
#include "imgui_internal.h"

#include "studio/design/layout.h"
#include "studio/design/open_path.h"
#include "studio/design/tokens.h"
#include "studio/studio_app.h"
#include "studio/studio_theme.h"
#include "studio/studio_ui.h"
#include "studio/ui/ui.h"
#include "view/theme_manager.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>

namespace studio {
namespace {

using layout::Rect;
using tokens::Metrics;
using tokens::Radius;
using tokens::Space;
using tokens::Type;

enum class SqIcon {
    Round1,
    RoundN,
    Loop,
    Parallel,
    Msg,
    Vote,
    Doc,
    Capture,
    Dots,
    Converge,
    NoLoop,
    Flag,
    Dispatch,
    MaxRounds,
    Gear,
    Info,
    Unknown
};

// One key of the icon dictionary (design 05, P2-3), painted from primitives at the
// studio's line weight -- never a text glyph.
void drawSqIcon(ImDrawList* dl, const Rect& box, SqIcon id, ImU32 col, float th) {
    const float cx = box.x + box.w * 0.5f;
    const float cy = box.y + box.h * 0.5f;
    const float r = std::min(box.w, box.h) * 0.33f;
    const float t = std::max(th, 1.35f);
    switch (id) {
    case SqIcon::Round1: // (1): the first round only
        dl->AddCircle(ImVec2(cx, cy), r, col, 16, t);
        dl->AddLine(ImVec2(cx + r * 0.05f, cy - r * 0.52f), ImVec2(cx + r * 0.05f, cy + r * 0.52f),
                    col, t);
        dl->AddLine(ImVec2(cx + r * 0.05f, cy - r * 0.52f), ImVec2(cx - r * 0.28f, cy - r * 0.22f),
                    col, t);
        dl->AddLine(ImVec2(cx - r * 0.30f, cy + r * 0.52f), ImVec2(cx + r * 0.36f, cy + r * 0.52f),
                    col, t);
        break;
    case SqIcon::RoundN: // a circled 2: round 2 and later (the dictionary's 2+)
        dl->AddCircle(ImVec2(cx, cy), r, col, 16, t);
        dl->PathArcTo(ImVec2(cx, cy - r * 0.18f), r * 0.34f, 3.25f, 6.1f, 6);
        dl->PathStroke(col, 0, t * 0.95f);
        dl->AddLine(ImVec2(cx + r * 0.30f, cy + r * 0.00f), ImVec2(cx - r * 0.30f, cy + r * 0.46f),
                    col, t * 0.95f);
        dl->AddLine(ImVec2(cx - r * 0.30f, cy + r * 0.46f), ImVec2(cx + r * 0.34f, cy + r * 0.46f),
                    col, t * 0.95f);
        break;
    case SqIcon::Loop: // a circular arrow (clockwise): every round
    {
        const float a0 = 0.75f, a1 = 5.0f;
        dl->PathArcTo(ImVec2(cx, cy), r, a0, a1, 18);
        dl->PathStroke(col, 0, t);
        const ImVec2 e{cx + std::cos(a1) * r, cy + std::sin(a1) * r};
        // the arc's tangent at its end is (-sin, cos); the head's prongs point back
        const float back = std::atan2(std::cos(a1), -std::sin(a1)) + 3.14159265f;
        const float len = r * 0.85f;
        dl->AddLine(e,
                    ImVec2(e.x + std::cos(back + 0.55f) * len, e.y + std::sin(back + 0.55f) * len),
                    col, t);
        dl->AddLine(e,
                    ImVec2(e.x + std::cos(back - 0.55f) * len, e.y + std::sin(back - 0.55f) * len),
                    col, t);
        break;
    }
    case SqIcon::Parallel: // ||
        dl->AddLine(ImVec2(cx - r * 0.36f, cy - r), ImVec2(cx - r * 0.36f, cy + r), col, t * 1.3f);
        dl->AddLine(ImVec2(cx + r * 0.36f, cy - r), ImVec2(cx + r * 0.36f, cy + r), col, t * 1.3f);
        break;
    case SqIcon::Msg: { // an envelope: the body, and the flap from the two top corners
        const ImVec2 a(cx - r, cy - r * 0.66f), b(cx + r, cy + r * 0.66f);
        dl->AddRect(a, b, col, 0.0f, 0, t);
        dl->AddLine(a, ImVec2(cx, cy + r * 0.14f), col, t);
        dl->AddLine(ImVec2(cx + r, cy - r * 0.66f), ImVec2(cx, cy + r * 0.14f), col, t);
        break;
    }
    case SqIcon::Vote: { // a ticked box
        const ImVec2 a(cx - r, cy - r), b(cx + r, cy + r);
        dl->AddRect(a, b, col, 0.0f, 0, t);
        dl->AddLine(ImVec2(cx - r * 0.5f, cy), ImVec2(cx - r * 0.1f, cy + r * 0.45f), col, t);
        dl->AddLine(ImVec2(cx - r * 0.1f, cy + r * 0.45f), ImVec2(cx + r * 0.55f, cy - r * 0.45f),
                    col, t);
        break;
    }
    case SqIcon::Doc: // a page with lines
        dl->AddRect(ImVec2(cx - r * 0.78f, cy - r), ImVec2(cx + r * 0.78f, cy + r), col, 0.0f, 0,
                    t);
        dl->AddLine(ImVec2(cx - r * 0.42f, cy - r * 0.38f), ImVec2(cx + r * 0.42f, cy - r * 0.38f),
                    col, t);
        dl->AddLine(ImVec2(cx - r * 0.42f, cy + r * 0.02f), ImVec2(cx + r * 0.42f, cy + r * 0.02f),
                    col, t);
        dl->AddLine(ImVec2(cx - r * 0.42f, cy + r * 0.42f), ImVec2(cx + r * 0.08f, cy + r * 0.42f),
                    col, t);
        break;
    case SqIcon::Capture: // the arrow of capture X into Y: an arrow into a bar
        dl->AddLine(ImVec2(cx - r, cy), ImVec2(cx + r * 0.32f, cy), col, t);
        dl->AddLine(ImVec2(cx + r * 0.32f, cy), ImVec2(cx + r * 0.00f, cy - r * 0.36f), col, t);
        dl->AddLine(ImVec2(cx + r * 0.32f, cy), ImVec2(cx + r * 0.00f, cy + r * 0.36f), col, t);
        dl->AddLine(ImVec2(cx + r * 0.86f, cy - r), ImVec2(cx + r * 0.86f, cy + r), col, t * 1.3f);
        break;
    case SqIcon::Dots: // ...: vars
        dl->AddCircleFilled(ImVec2(cx - r * 0.78f, cy), t * 0.95f, col);
        dl->AddCircleFilled(ImVec2(cx, cy), t * 0.95f, col);
        dl->AddCircleFilled(ImVec2(cx + r * 0.78f, cy), t * 0.95f, col);
        break;
    case SqIcon::Converge: { // a diamond with a tick: converge
        dl->AddQuad(ImVec2(cx, cy - r), ImVec2(cx + r, cy), ImVec2(cx, cy + r), ImVec2(cx - r, cy),
                    col, t);
        dl->AddLine(ImVec2(cx - r * 0.40f, cy), ImVec2(cx - r * 0.05f, cy + r * 0.38f), col, t);
        dl->AddLine(ImVec2(cx - r * 0.05f, cy + r * 0.38f), ImVec2(cx + r * 0.45f, cy - r * 0.40f),
                    col, t);
        break;
    }
    case SqIcon::NoLoop: { // a circle with a slash: loop_detect
        dl->AddCircle(ImVec2(cx, cy), r, col, 16, t);
        dl->AddLine(ImVec2(cx - r * 0.70f, cy + r * 0.70f), ImVec2(cx + r * 0.70f, cy - r * 0.70f),
                    col, t);
        break;
    }
    case SqIcon::Flag: { // a flag: stop_when
        dl->AddLine(ImVec2(cx - r * 0.60f, cy - r), ImVec2(cx - r * 0.60f, cy + r), col, t);
        dl->AddLine(ImVec2(cx - r * 0.60f, cy - r), ImVec2(cx + r * 0.80f, cy - r * 0.45f), col, t);
        dl->AddLine(ImVec2(cx + r * 0.80f, cy - r * 0.45f), ImVec2(cx - r * 0.60f, cy + r * 0.15f),
                    col, t);
        break;
    }
    case SqIcon::Dispatch: { // a branch: one dot, two arms out with end dots
        dl->AddCircleFilled(ImVec2(cx - r * 0.80f, cy), t * 1.1f, col);
        dl->AddLine(ImVec2(cx - r * 0.80f, cy), ImVec2(cx + r * 0.10f, cy), col, t);
        dl->AddLine(ImVec2(cx + r * 0.10f, cy), ImVec2(cx + r * 0.70f, cy - r * 0.60f), col, t);
        dl->AddLine(ImVec2(cx + r * 0.10f, cy), ImVec2(cx + r * 0.70f, cy + r * 0.60f), col, t);
        dl->AddCircleFilled(ImVec2(cx + r * 0.78f, cy - r * 0.66f), t * 1.1f, col);
        dl->AddCircleFilled(ImVec2(cx + r * 0.78f, cy + r * 0.66f), t * 1.1f, col);
        break;
    }
    case SqIcon::MaxRounds: // a loop arrow with a stop bar: max_rounds
    {
        const float a0 = 0.75f, a1 = 5.0f;
        dl->PathArcTo(ImVec2(cx, cy), r, a0, a1, 18);
        dl->PathStroke(col, 0, t);
        const ImVec2 e{cx + std::cos(a1) * r, cy + std::sin(a1) * r};
        const float back = std::atan2(std::cos(a1), -std::sin(a1)) + 3.14159265f;
        const float len = r * 0.85f;
        dl->AddLine(e,
                    ImVec2(e.x + std::cos(back + 0.55f) * len, e.y + std::sin(back + 0.55f) * len),
                    col, t);
        dl->AddLine(e,
                    ImVec2(e.x + std::cos(back - 0.55f) * len, e.y + std::sin(back - 0.55f) * len),
                    col, t);
        dl->AddLine(ImVec2(cx - r * 0.32f, cy + r * 0.08f), ImVec2(cx + r * 0.32f, cy + r * 0.08f),
                    col, t * 1.4f);
        break;
    }
    case SqIcon::Gear: // settings: a cog -- the ring, stubby teeth, the axle hole
        dl->AddCircle(ImVec2(cx, cy), r * 0.52f, col, 14, t);
        for (int i = 0; i < 8; ++i) {
            const float a = 3.14159265f * 0.25f * static_cast<float>(i);
            dl->AddLine(ImVec2(cx + std::cos(a) * r * 0.52f, cy + std::sin(a) * r * 0.52f),
                        ImVec2(cx + std::cos(a) * r * 0.86f, cy + std::sin(a) * r * 0.86f), col,
                        t * 2.4f);
        }
        dl->AddCircleFilled(ImVec2(cx, cy), r * 0.16f, col);
        break;
    case SqIcon::Info: // a circle with an i: the progress hint
        dl->AddCircle(ImVec2(cx, cy), r, col, 16, t);
        dl->AddLine(ImVec2(cx, cy - r * 0.10f), ImVec2(cx, cy + r * 0.55f), col, t);
        dl->AddCircleFilled(ImVec2(cx, cy - r * 0.48f), t * 0.85f, col);
        break;
    case SqIcon::Unknown:
    default: // a question mark drawn from an arc and a dot
        dl->PathArcTo(ImVec2(cx, cy - r * 0.25f), r * 0.45f, 3.4f, 6.9f, 8);
        dl->PathStroke(col, 0, t);
        dl->AddCircleFilled(ImVec2(cx, cy + r * 0.62f), t * 0.85f, col);
        break;
    }
}

// ---- small studio-styled controls ------------------------------------------

// A hit rect at an absolute position. The caller draws the content; this only
// gives the rect an InvisibleButton so hover / click work like any studio control.
bool hitBox(const char* id, const Rect& box, bool* hovered = nullptr) {
    ImGui::SetCursorScreenPos(ImVec2(box.x, box.y));
    ImGui::PushID(id);
    const bool hit = ImGui::InvisibleButton("##hit", ImVec2(box.w, box.h));
    if (hovered) *hovered = ImGui::IsItemHovered();
    ImGui::PopID();
    return hit;
}

bool hitBoxP(const void* id, int slot, const Rect& box, bool* hovered = nullptr) {
    ImGui::SetCursorScreenPos(ImVec2(box.x, box.y));
    ImGui::PushID(id);
    ImGui::PushID(slot);
    const bool hit = ImGui::InvisibleButton("##hit", ImVec2(box.w, box.h));
    if (hovered) *hovered = ImGui::IsItemHovered();
    ImGui::PopID();
    ImGui::PopID();
    return hit;
}

float lineH(const Metrics& m) {
    return tokens::linePx(m, Type::Small);
}
float rowH(const Metrics& m) {
    return lineH(m) + 2.0f * tokens::spacePx(m, Space::Xs);
}
float chipW(const Metrics& m, const std::string& label) {
    return ui::measure(m, label, Type::Small, false) + 2.0f * tokens::spacePx(m, Space::Sm);
}

// A small clickable chip (an agent, a chip): surface + hairline + pill radius.
bool chipAt(const void* id, int slot, const Metrics& m, const Rect& box, const std::string& label,
            ImU32 fg, bool lit, const std::string& tip) {
    const ui::Palette p = ui::palette();
    bool hov = false;
    const bool hit = hitBoxP(id, slot, box, &hov);
    const float radius = tokens::radiusPx(m, Radius::Pill);
    ui::fillRound(box, lit ? p.selected : (hov ? p.hover : p.surface), radius);
    ui::stroke(box, lit ? p.accent : p.border, m.hairline, radius);
    ui::textAt(m, box, label, fg, Type::Small, false, 0.5f, 0.5f);
    if (hov && !tip.empty()) ImGui::SetTooltip("%s", tip.c_str());
    return hit;
}

// One icon badge at (x, y): the glyph in a square of side `side`, hover text from the
// dictionary. Returns the width it takes (side + gap).
float badgeAt(const void* id, int slot, const Metrics& m, SqIcon icon, const std::string& tip,
              ImU32 col, float x, float y, float side) {
    const Rect box{x, y, side, side};
    bool hov = false;
    hitBoxP(id, slot, box, &hov);
    drawSqIcon(ImGui::GetWindowDrawList(), box, icon, hov ? ui::palette().text : col,
               std::max(1.0f, m.hairline));
    if (hov && !tip.empty()) ImGui::SetTooltip("%s", tip.c_str());
    return side + tokens::spacePx(m, Space::Xs);
}

// An agent chip: a status dot (filled = working, ring = idle, red = error), the name
// and the state WORD when the run is live. "Working / idle" must be readable at a
// glance, not left to a colour shade and a star suffix.
float agentChipW(const Metrics& m, const std::string& name, bool liveInfo) {
    const float padX = tokens::spacePx(m, Space::Sm);
    const float gap = tokens::spacePx(m, Space::Xs);
    float w = 2.0f * padX;
    if (liveInfo) {
        const float d = std::max(2.6f, tokens::linePx(m, Type::Caption) * 0.26f);
        w += 2.0f * d + gap + ui::measure(m, name, Type::Small, false) + gap +
             ui::measure(m, "working", Type::Caption, false);
    } else {
        w += ui::measure(m, name, Type::Small, false);
    }
    return w;
}

bool agentChipAt(const void* id, int slot, const Metrics& m, const Rect& box, const std::string& name,
                 int act, bool liveInfo, const std::string& tip) {
    const ui::Palette p = ui::palette();
    bool hov = false;
    const bool hit = hitBoxP(id, slot, box, &hov);
    const float radius = tokens::radiusPx(m, Radius::Pill);
    ui::fillRound(box, hov ? p.hover : p.surface, radius);
    ui::stroke(box, p.border, m.hairline, radius);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float padX = tokens::spacePx(m, Space::Sm);
    const float gap = tokens::spacePx(m, Space::Xs);
    const float capH = tokens::linePx(m, Type::Caption);
    const float d = std::max(2.6f, capH * 0.26f);
    const float cy = box.y + box.h * 0.5f;
    const ImU32 workCol = studio_theme::field(&ThemeColors::statusRunning);
    const ImU32 errCol = studio_theme::field(&ThemeColors::statusError);
    const ImU32 nameCol = act == 2 ? workCol : (act == 3 ? errCol : p.text);
    const ImU32 stateCol = act == 2 ? workCol : (act == 3 ? errCol : p.textDim);
    float tx = box.x + padX;
    if (liveInfo) {
        const ImVec2 c(tx + d, cy);
        if (act == 2 || act == 3)
            dl->AddCircleFilled(c, d, act == 2 ? workCol : errCol);
        else
            dl->AddCircle(c, d, p.textDim, 10, std::max(1.0f, m.hairline));
        tx += 2.0f * d + gap;
    }
    const float nameW = ui::measure(m, name, Type::Small, false);
    ui::textAt(m, Rect{tx, box.y, nameW, box.h}, name, nameCol, Type::Small, false, 0.0f, 0.5f);
    tx += nameW + gap;
    if (liveInfo) {
        const std::string word = act == 2 ? "working" : (act == 3 ? "error" : "idle");
        ui::textAt(m, Rect{tx, box.y, ui::measure(m, word, Type::Caption, false), box.h}, word,
                   stateCol, Type::Caption, false, 0.0f, 0.5f);
    }
    if (hov && !tip.empty()) ImGui::SetTooltip("%s", tip.c_str());
    return hit;
}
// A fold header (disclosure triangle + label) at (x, y), width w. Click toggles the
// app's row key; returns whether it is open now.
bool foldHeader(App& app, const Metrics& m, const void* id, const std::string& key,
                const std::string& label, float x, float y, float w) {
    const ui::Palette p = ui::palette();
    const float rh = rowH(m);
    const Rect box{x, y, w, rh};
    bool hov = false;
    const bool hit = hitBoxP(id, 1, box, &hov);
    if (hit) app.toggleRowCollapsed(key);
    const bool open = app.isRowExpanded(key);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float cx = x + rh * 0.5f;
    const float cy = y + rh * 0.5f;
    const float r = rh * 0.17f;
    const ImU32 tri = hov ? p.text : p.textDim;
    if (open)
        dl->AddTriangleFilled(ImVec2(cx - r, cy - r * 0.6f), ImVec2(cx + r, cy - r * 0.6f),
                              ImVec2(cx, cy + r * 0.7f), tri);
    else
        dl->AddTriangleFilled(ImVec2(cx - r * 0.6f, cy - r), ImVec2(cx - r * 0.6f, cy + r),
                              ImVec2(cx + r * 0.7f, cy), tri);
    ui::textAt(m, Rect{x + rh + tokens::spacePx(m, Space::Xs), y, std::max(1.0f, w - rh), rh},
               label, hov ? p.text : p.textDim, Type::Small, false, 0.0f, 0.5f);
    return open;
}

SqIcon whenIcon(const std::string& when) {
    if (when == "round==1") return SqIcon::Round1;
    if (when == "round>1") return SqIcon::RoundN;
    if (when.empty()) return SqIcon::Loop;
    return SqIcon::Unknown;
}

SqIcon emitIcon(const std::string& emit) {
    if (emit == "message") return SqIcon::Msg;
    if (emit == "vote") return SqIcon::Vote;
    if (emit == "document") return SqIcon::Doc;
    return SqIcon::Unknown;
}

// Does `status` match a step's progress template? "{{round}}" / "{{max_rounds}}" capture
// numbers ({{round}} is returned), any other {{...}} is a wildcard. This is how the
// window tells which step is running: squadStatus() IS the current step's filled text.
bool matchProgress(const std::string& tpl, const std::string& status, int* roundOut) {
    size_t ti = 0, si = 0;
    int round = -1;
    while (ti < tpl.size()) {
        const size_t open = tpl.find("{{", ti);
        const std::string lit =
            open == std::string::npos ? tpl.substr(ti) : tpl.substr(ti, open - ti);
        if (!lit.empty()) {
            if (status.compare(si, lit.size(), lit) != 0) return false;
            si += lit.size();
            ti += lit.size();
            if (open == std::string::npos) break;
        }
        const size_t close = tpl.find("}}", ti + 2);
        if (close == std::string::npos) return false;
        const std::string name = tpl.substr(ti + 2, close - ti - 2);
        ti = close + 2;
        const size_t nextOpen = tpl.find("{{", ti);
        const std::string next =
            nextOpen == std::string::npos ? tpl.substr(ti) : tpl.substr(ti, nextOpen - ti);
        if (next.empty()) { // the last placeholder: consume the rest of the status
            const std::string rest = status.substr(si);
            if (name == "round" || name == "max_rounds") {
                if (rest.empty()) return false;
                for (char ch : rest)
                    if (ch < '0' || ch > '9') return false;
                if (name == "round") round = std::atoi(rest.c_str());
            }
            si = status.size();
            ti = tpl.size();
            break;
        }
        const size_t at = status.find(next, si);
        if (at == std::string::npos) return false;
        const std::string cap = status.substr(si, at - si);
        if (name == "round" || name == "max_rounds") {
            if (cap.empty()) return false;
            for (char ch : cap)
                if (ch < '0' || ch > '9') return false;
            if (name == "round") round = std::atoi(cap.c_str());
        }
        si = at;
    }
    if (roundOut) *roundOut = round;
    return true;
}

// One action row: [agent] -> tool -> what it emits -> where it lands. Words, not a
// row of glyphs: message / vote / document / save to sheldon read at a glance; the raw
// JSON keys are on hover. Returns the next y.
float drawActionRow(App& app, const Metrics& m, const SquadAction& a, const SquadConfig& cfg,
                    const std::vector<AgentStatus>& sts, bool live, float x, float y, float right) {
    const ui::Palette p = ui::palette();
    const float rh = rowH(m);
    const float small = tokens::spacePx(m, Space::Xs);
    const float gap = tokens::spacePx(m, Space::Sm);
    float cx = x;
    int agentIndex = -1;
    std::string agent = a.agent;
    for (size_t i = 0; i < cfg.agents.size(); ++i) {
        if (cfg.agents[i].id != a.agent) continue;
        agentIndex = static_cast<int>(i);
        agent = cfg.agents[i].displayName.empty() ? cfg.agents[i].id : cfg.agents[i].displayName;
    }
    ImU32 col = p.text;
    if (live)
        for (const auto& s : sts)
            if (s.id == a.agent) {
                if (s.activity == AgentActivity::Working)
                    col = studio_theme::field(&ThemeColors::statusRunning);
                else if (s.activity == AgentActivity::Error)
                    col = studio_theme::field(&ThemeColors::statusError);
            }
    // the agent chip: clicking it opens its context panel
    const float cw = agentChipW(m, agent, false);
    std::string tip;
    if (agentIndex >= 0) {
        const SquadAgent& ag = cfg.agents[static_cast<size_t>(agentIndex)];
        tip = "id: " + ag.id + "\ndisplay_name: " + ag.displayName + "\nprompt: " + ag.promptFile;
    }
    if (chipAt(&a, 0, m, Rect{cx, y, cw, rh}, agent, col, false, tip) && agentIndex >= 0)
        app.squadUi().contextAgent = agentIndex;
    cx += cw + gap;

    // -> tool  (hover carries the raw keys)
    const std::string tool = a.tool.empty() ? std::string("(none)") : a.tool;
    const std::string arrow = "-> " + tool;
    const float tw = ui::measure(m, arrow, Type::Small, false);
    {
        bool hov = false;
        hitBoxP(&a, 1, Rect{cx, y, tw, rh}, &hov);
        if (hov)
            ImGui::SetTooltip("tool: %s\nshape: %s\ncapture: %s\ninto: %s\nemit: %s\nmessage: %s",
                              a.tool.c_str(), a.shape.c_str(), a.capture.c_str(),
                              (a.into.empty() ? a.agent : a.into).c_str(), a.emit.c_str(),
                              a.message.c_str());
    }
    ui::textAt(m, Rect{cx, y, tw, rh}, arrow, p.text, Type::Small, false, 0.0f, 0.5f);
    cx += tw + gap;

    // what it emits / where it lands, as words in small tags
    auto tag = [&](const std::string& word, ImU32 fg) {
        const float w = ui::measure(m, word, Type::Caption, false) + 2.0f * small;
        const float h = tokens::linePx(m, Type::Caption) + 2.0f * small;
        const Rect tb{cx, y + (rh - h) * 0.5f, w, h};
        ui::fillRound(tb, p.surfaceAlt, tokens::radiusPx(m, Radius::Sm));
        ui::textAt(m, tb, word, fg, Type::Caption, false, 0.5f, 0.5f);
        cx += w + small;
    };
    if (!a.emit.empty()) {
        const std::string word = a.emit == "message" ? "message"
                                 : a.emit == "vote"    ? "vote"
                                 : a.emit == "document" ? "document"
                                                        : a.emit;
        tag(word, p.textDim);
    }
    if (!a.vars.empty()) tag("vars", p.textDim);
    if (!a.capture.empty() || !a.into.empty())
        tag("save " + (a.into.empty() ? a.agent : a.into), p.textDim);
    (void)right;
    return y + rh + small;
}

// The definition as a tree of boxes, live state on them: the loop is a box, every step
// a box inside it (step[i], when, parallel, "now", "N out"), an action a line of words;
// on_converge its own box. Draws from (x, y) down and advances `y`.
void drawSquadDiagram(App& app, const Metrics& m, const SquadConfig& cfg, bool live, float x,
                      float& y, float width) {
    SquadUiState& ui = app.squadUi();
    const ui::Palette p = ui::palette();
    const float rh = rowH(m);
    const float small = tokens::spacePx(m, Space::Xs);
    const float gap = tokens::spacePx(m, Space::Sm);
    const float right = x + width;
    const std::vector<AgentStatus> sts =
        live ? app.squadAgentStatuses() : std::vector<AgentStatus>{};
    auto activityOf = [&sts](const std::string& id) -> int {
        for (const auto& s : sts) {
            if (s.id != id) continue;
            if (s.activity == AgentActivity::Working) return 2;
            if (s.activity == AgentActivity::Error) return 3;
            return 1;
        }
        return 0;
    };
    const std::vector<std::string> dispatchers = squadDispatchers(cfg);

    // a small text tag in a row: fills, writes, advances tx
    auto tag = [&](float& tx, float ty, const std::string& word, ImU32 fg) {
        const float w = ui::measure(m, word, Type::Caption, false) + 2.0f * small;
        const float h = tokens::linePx(m, Type::Caption) + 2.0f * small;
        const Rect tb{tx, ty + (rh - h) * 0.5f, w, h};
        ui::fillRound(tb, p.surfaceAlt, tokens::radiusPx(m, Radius::Sm));
        ui::textAt(m, tb, word, fg, Type::Caption, false, 0.5f, 0.5f);
        tx += w + small;
    };

    // 1. the agents strip: who is in the squad and who is busy right now
    {
        const std::string lab = "agents";
        const float lw = ui::measure(m, lab, Type::Small, false);
        ui::textAt(m, Rect{x, y, lw, rh}, lab, p.textDim, Type::Small, false, 0.0f, 0.5f);
        float cx = x + lw + gap;
        if (live) {
            int nw = 0, ne = 0, ni = 0;
            for (const SquadAgent& a : cfg.agents) {
                const int act = activityOf(a.id);
                if (act == 2) ++nw;
                else if (act == 3) ++ne;
                else ++ni;
            }
            std::string counts = std::to_string(nw) + " working";
            if (ne > 0) counts += " · " + std::to_string(ne) + " error";
            counts += " · " + std::to_string(ni) + " idle";
            ui::textAt(m, Rect{cx, y, std::max(1.0f, right - cx), rh},
                       ui::fitLine(m, counts, std::max(1.0f, right - cx), Type::Small, false),
                       p.textDim, Type::Small, false, 0.0f, 0.5f);
            y += rh + small;
            cx = x;
        }
        for (size_t i = 0; i < cfg.agents.size(); ++i) {
            const SquadAgent& a = cfg.agents[i];
            const std::string disp = a.displayName.empty() ? a.id : a.displayName;
            const bool star =
                std::find(dispatchers.begin(), dispatchers.end(), disp) != dispatchers.end();
            const int act = activityOf(a.id);
            const std::string label = (star ? "* " : "") + disp;
            const float cw = agentChipW(m, label, live);
            if (cx + cw > right && cx > x) {
                cx = x;
                y += rh + small;
            }
            std::string tip =
                "id: " + a.id + "\ndisplay_name: " + a.displayName + "\nprompt: " + a.promptFile +
                "\nthinking: " + (a.thinking.empty() ? std::string("(inherit)") : a.thinking);
            if (star) tip += "\ndispatcher: dynamic_dispatch";
            if (live) {
                for (const AgentStatus& s : sts)
                    if (s.id == a.id) {
                        tip += "\nmessages: " + std::to_string(s.msgCount);
                        if (!s.statusMessage.empty()) tip += "\nlast: " + s.statusMessage;
                    }
            }
            if (agentChipAt(&cfg.agents[i], 4000 + static_cast<int>(i), m, Rect{cx, y, cw, rh}, label,
                            act, live, tip))
                ui.contextAgent = static_cast<int>(i);
            cx += cw + small;
        }
        y += rh + gap;
    }

    // live: the step whose progress template matches squadStatus() is "now"; the
    // captured {{round}} is the round counter.
    const std::string status = live ? app.squadStatusText() : std::string();
    int nowRound = -1;
    std::vector<bool> hot(cfg.roundSteps.size(), false);
    bool hotExit = false;
    if (live && !status.empty()) {
        for (size_t si = 0; si < cfg.roundSteps.size(); ++si) {
            const SquadStep& st = cfg.roundSteps[si];
            if (st.progress.empty()) continue;
            int round = -1;
            if (!matchProgress(st.progress, status, &round)) continue;
            if (round >= 0) {
                if (st.when == "round==1" && round != 1) continue;
                if (st.when == "round>1" && round <= 1) continue;
                if (nowRound < 0) nowRound = round;
            }
            hot[si] = true;
        }
        for (const SquadStep& st : cfg.onConverge) {
            int round = -1;
            if (!st.progress.empty() && matchProgress(st.progress, status, &round)) {
                hotExit = true;
                break;
            }
        }
    }
    // outputs so far, per step: the run's lines whose speaker is one of the step's agents
    std::vector<int> produced(cfg.roundSteps.size(), 0);
    if (live) {
        const SquadRunView run = app.squadRun();
        for (const SquadCardData& card : app.squadCards()) {
            if (!run.runId.empty() && card.runId != run.runId) continue;
            for (const SquadCardLine& l : card.lines) {
                if (l.isSystem || l.speaker.empty()) continue;
                for (size_t si = 0; si < cfg.roundSteps.size(); ++si) {
                    bool mine = false;
                    for (const SquadAction& a : cfg.roundSteps[si].actions)
                        for (const SquadAgent& ag : cfg.agents)
                            if (ag.id == a.agent) {
                                const std::string dn =
                                    ag.displayName.empty() ? ag.id : ag.displayName;
                                if (l.speaker == dn || l.speaker == ag.id) mine = true;
                            }
                    if (mine) {
                        ++produced[si];
                        break;
                    }
                }
            }
        }
    }

    // 2 + 3. the loop box and the step boxes inside it
    if (!cfg.roundSteps.empty()) {
        const float boxTop = y;
        const float sx = x + gap;       // the step boxes sit inset inside the loop box
        const float sright = right - gap;
        y += small;
        {
            float hx = x + gap;
            const std::string lw = "loop";
            const float lww = ui::measure(m, lw, Type::Small, false);
            ui::textAt(m, Rect{hx, y, lww, rh}, lw, p.text, Type::Small, false, 0.0f, 0.5f);
            hx += lww + gap;
            const std::string rounds =
                (live && nowRound > 0)
                    ? ("round " + std::to_string(nowRound) + " / " + std::to_string(cfg.maxRounds))
                    : ("max " + std::to_string(cfg.maxRounds) + " rounds");
            tag(hx, y, rounds,
                (live && nowRound > 0) ? studio_theme::field(&ThemeColors::statusRunning) : p.textDim);
            if (cfg.converge != "none") tag(hx, y, "stop: votes agree", p.textDim);
            if (!cfg.loopDetect.empty())
                tag(hx, y, "stop: " + cfg.loopDetect + " unchanged", p.textDim);
            if (!cfg.stopWhenFlag.empty())
                tag(hx, y, "stop flag: " + cfg.stopWhenFlag, p.textDim);
            if (!cfg.stopWhenSlot.empty())
                tag(hx, y, "stop: " + cfg.stopWhenSlot +
                               (cfg.stopWhenValue.empty() ? "" : " == " + cfg.stopWhenValue),
                    p.textDim);
            if (cfg.dynamicDispatch) tag(hx, y, "dynamic dispatch", p.textDim);
            if (!cfg.dispatchTool.empty()) tag(hx, y, "dispatch: " + cfg.dispatchTool, p.textDim);
            y += rh + small;
        }
        for (size_t si = 0; si < cfg.roundSteps.size(); ++si) {
            const SquadStep& st = cfg.roundSteps[si];
            const float sTop = y;
            y += small;
            {
                float hx = sx + gap;
                ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(sx, y), ImVec2(sright, y + rh),
                                                          p.surfaceAlt,
                                                          tokens::radiusPx(m, Radius::Sm));
                const std::string sl = "step[" + std::to_string(si) + "]";
                const float sw = ui::measure(m, sl, Type::Small, false);
                ui::textAt(m, Rect{hx, y, sw, rh}, sl,
                           hot[si] ? studio_theme::field(&ThemeColors::statusRunning) : p.text,
                           Type::Small, false, 0.0f, 0.5f);
                hx += sw + gap;
                const std::string when = st.when == "round==1" ? "round 1 only"
                                         : st.when == "round>1" ? "round 2+"
                                         : (st.when.empty() ? "every round" : st.when);
                tag(hx, y, when, p.textDim);
                if (st.parallel) tag(hx, y, "parallel", p.textDim);
                if (hot[si]) tag(hx, y, "now", studio_theme::field(&ThemeColors::statusRunning));
                if (live) tag(hx, y, std::to_string(produced[si]) + " out", p.textDim);
                bool hov = false;
                hitBoxP(&st, 30, Rect{sx, y, sright - sx, rh}, &hov);
                if (hov && !st.progress.empty())
                    ImGui::SetTooltip("progress: %s", st.progress.c_str());
                y += rh + small;
            }
            const float ax = sx + gap + tokens::spacePx(m, Space::Md);
            for (size_t ai = 0; ai < st.actions.size();) {
                size_t aj = ai + 1;
                if (st.parallel) {
                    while (aj < st.actions.size() && st.actions[aj].tool == st.actions[ai].tool &&
                           st.actions[aj].emit == st.actions[ai].emit &&
                           st.actions[aj].capture == st.actions[ai].capture)
                        ++aj;
                }
                const size_t n = aj - ai;
                if (!st.parallel || n == 1) {
                    y = drawActionRow(app, m, st.actions[ai], cfg, sts, live, ax, y, right);
                    ai = aj;
                    continue;
                }
                const std::string key = std::string("sqfold:") + cfg.name + ":" +
                                        std::to_string(si) + ":" + std::to_string(ai);
                const bool open = app.isRowExpanded(key);
                std::string names;
                for (size_t k = ai; k < aj; ++k) {
                    std::string an = st.actions[k].agent;
                    for (const SquadAgent& ag : cfg.agents)
                        if (ag.id == st.actions[k].agent)
                            an = ag.displayName.empty() ? ag.id : ag.displayName;
                    names += (names.empty() ? "" : " / ") + an;
                }
                const std::string head = names + "  x" + std::to_string(n) + "  -> " +
                                         st.actions[ai].tool + (open ? "  (open)" : "  (open ...)");
                const float hw = ui::measure(m, head, Type::Small, false);
                bool hov = false;
                const Rect hbox{ax, y, std::min(hw, std::max(1.0f, right - ax)), rh};
                if (hitBoxP(&st.actions[ai], 200, hbox, &hov)) app.toggleRowCollapsed(key);
                ui::textAt(m, hbox, ui::fitLine(m, head, hbox.w, Type::Small, false),
                           hov ? p.text : p.textDim, Type::Small, false, 0.0f, 0.5f);
                if (!st.actions[ai].emit.empty()) {
                    float tx = ax + hw + gap;
                    const std::string w = st.actions[ai].emit == "message" ? "message"
                                          : st.actions[ai].emit == "vote"  ? "vote"
                                          : st.actions[ai].emit == "document" ? "document"
                                                                              : st.actions[ai].emit;
                    tag(tx, y, w + " x" + std::to_string(n), p.textDim);
                }
                y += rh + small;
                if (open)
                    for (size_t k = ai; k < aj; ++k)
                        y = drawActionRow(app, m, st.actions[k], cfg, sts, live, ax, y, right);
                ai = aj;
            }
            y += small;
            ImGui::GetWindowDrawList()->AddRect(ImVec2(sx, sTop), ImVec2(sright, y),
                                                hot[si] ? p.accent : p.border,
                                                tokens::radiusPx(m, Radius::Md), 0, m.hairline);
            y += small;
        }
        y += small;
        ImGui::GetWindowDrawList()->AddRect(ImVec2(x, boxTop), ImVec2(right, y), p.border,
                                            tokens::radiusPx(m, Radius::Md), 0, m.hairline);
        y += gap;
    }

    // 4. the exit box: on_converge runs after the loop
    if (!cfg.onConverge.empty()) {
        const float boxTop = y;
        y += small;
        {
            float hx = x + gap;
            const std::string el = "on_converge";
            const float ew = ui::measure(m, el, Type::Small, false);
            ui::textAt(m, Rect{hx, y, ew, rh}, el,
                       hotExit ? studio_theme::field(&ThemeColors::statusRunning) : p.text,
                       Type::Small, false, 0.0f, 0.5f);
            hx += ew + gap;
            if (hotExit) tag(hx, y, "now", studio_theme::field(&ThemeColors::statusRunning));
            tag(hx, y, "when the loop ends", p.textDim);
            y += rh + small;
        }
        const float ax = x + gap + tokens::spacePx(m, Space::Md);
        for (const SquadStep& st : cfg.onConverge)
            for (const SquadAction& a : st.actions)
                y = drawActionRow(app, m, a, cfg, sts, live, ax, y, right);
        y += small;
        ImGui::GetWindowDrawList()->AddRect(ImVec2(x, boxTop), ImVec2(right, y), p.border,
                                            tokens::radiusPx(m, Radius::Md), 0, m.hairline);
        y += gap;
    }

    // 5. the config fold: the fields that are not part of the diagram, verbatim.
    {
        static int foldKey = 0;
        const bool open = foldHeader(app, m, &foldKey, std::string("sqcfg:") + cfg.name, "config", x,
                                     y, width);
        y += rh;
        if (open) {
            const float tx = x + tokens::spacePx(m, Space::Md);
            const float tw = std::max(1.0f, width - tokens::spacePx(m, Space::Md));
            auto line = [&](const std::string& s) {
                if (s.empty()) return;
                ui::textAt(m, Rect{tx, y, tw, rh}, ui::fitLine(m, s, tw, Type::Small, false),
                           p.textDim, Type::Small, false, 0.0f, 0.5f);
                y += rh;
            };
            line("name: " + cfg.name);
            if (!cfg.description.empty()) line("description: " + cfg.description);
            line("max_rounds " + std::to_string(cfg.maxRounds) + " / max_tool_iters " +
                 std::to_string(cfg.maxToolIters) + " / max_parallel " +
                 std::to_string(cfg.maxParallel) + " / max_fanout " + std::to_string(cfg.maxFanout));
            line("converge " + cfg.converge + " / loop_detect " + cfg.loopDetect + " / stop_when flag '" +
                 cfg.stopWhenFlag + "' slot '" + cfg.stopWhenSlot + "' equals '" + cfg.stopWhenValue +
                 "'");
            line("tool_mode " + cfg.toolMode + " / thinking " + cfg.thinking + " / submit_reserve " +
                 std::to_string(cfg.submitReserve) + " / dynamic_dispatch " +
                 (cfg.dynamicDispatch ? "true" : "false") + " / dispatch_tool " + cfg.dispatchTool);
            std::string tools;
            for (const auto& t : cfg.tools) tools += (tools.empty() ? "" : ", ") + t;
            line("tools: " + (tools.empty() ? std::string("(all)") : tools));
        }
        y += small;
    }
}

// The context panel (design 05, P2-4, reworked): the agent's own bubbles for this run
// (message / vote / document, arrival order -- the Sessions reading), then its actions
// from the definition, then the prompt file. Read-only; nothing is persisted.
void drawSquadContext(App& app, const Metrics& m, const SquadConfig& cfg, bool live, float x,
                      float& y, float width) {
    SquadUiState& ui = app.squadUi();
    const ui::Palette p = ui::palette();
    const float rh = rowH(m);
    const float small = tokens::spacePx(m, Space::Xs);
    const float gap = tokens::spacePx(m, Space::Sm);
    if (ui.contextAgent < 0 || ui.contextAgent >= static_cast<int>(cfg.agents.size())) {
        ui.contextAgent = -1;
        return;
    }
    const SquadAgent& a = cfg.agents[static_cast<size_t>(ui.contextAgent)];
    const std::string disp = a.displayName.empty() ? a.id : a.displayName;

    // header: who, and the way back to the diagram
    const std::string head = disp + "  (" + a.id + ")";
    ui::textAt(m, Rect{x, y, std::min(ui::measure(m, head, Type::Body, false), width * 0.6f), rh}, head,
               p.text, Type::Body, false, 0.0f, 0.5f);
    {
        const float bw = ui::buttonWidth(m, "Back to diagram", ui::Btn::Ghost);
        if (ui::buttonAt(m, Rect{x + width - bw, y, bw, rh}, "Back to diagram", ui::Btn::Ghost))
            ui.contextAgent = -1;
    }
    y += rh + small;
    ImGui::GetWindowDrawList()->AddLine(ImVec2(x, y), ImVec2(x + width, y), p.divider, m.hairline);
    y += small;

    // live state of this agent (the same words as the strip)
    if (live) {
        for (const AgentStatus& s : app.squadAgentStatuses()) {
            if (s.id != a.id) continue;
            const std::string word = s.activity == AgentActivity::Working ? "working"
                                     : s.activity == AgentActivity::Error ? "error"
                                                                          : "idle";
            const ImU32 wc = s.activity == AgentActivity::Working
                                 ? studio_theme::field(&ThemeColors::statusRunning)
                                 : (s.activity == AgentActivity::Error
                                        ? studio_theme::field(&ThemeColors::statusError)
                                        : p.textDim);
            const std::string line =
                "state: " + word + " · " + std::to_string(s.msgCount) + " message(s)";
            ui::textAt(m, Rect{x, y, width, rh}, ui::fitLine(m, line, width, Type::Small, false), wc,
                       Type::Small, false, 0.0f, 0.5f);
            y += rh;
        }
    }

    // ---- this run's bubbles for this agent (arrival order) -----------------
    std::vector<SquadCardLine> mine;
    {
        const SquadRunView run = app.squadRun();
        for (const SquadCardData& card : app.squadCards()) {
            if (live && !run.runId.empty() && card.runId != run.runId) continue;
            for (const SquadCardLine& l : card.lines) {
                if (l.isSystem) continue;
                if (l.speaker != disp && l.speaker != a.id) continue;
                mine.push_back(l);
            }
        }
    }
    // A bubble drawn the way the chat pane draws one (drawChatRow): an auto-height
    // child on the theme's bubble background, the same radius and padding tokens, the
    // kind word above the wrapped text -- not a hand-rolled box with a colour edge.
    auto bubble = [&](const std::string& kind, const std::string& body, ImU32 kindCol) {
        ImGui::SetCursorScreenPos(ImVec2(x, y));
        ImGui::PushStyleColor(ImGuiCol_ChildBg,
                              studio_theme::field(&ThemeColors::bubbleAssistantBg));
        ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, tokens::radiusPx(m, Radius::Md));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,
                            ImVec2(tokens::spacePx(m, Space::Md), tokens::spacePx(m, Space::Sm)));
        const ImGuiChildFlags cf =
            ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding;
        if (ImGui::BeginChild("##sqbubble", ImVec2(width, 0.0f), cf,
                              ImGuiWindowFlags_NoScrollWithMouse)) {
            ui::text(m, kind, kindCol, Type::Caption);
            ImGui::Dummy(ImVec2(1.0f, tokens::spacePx(m, Space::Xs)));
            ui::pushType(m, Type::Small, false);
            ImGui::PushStyleColor(ImGuiCol_Text, p.text);
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextUnformatted(body.empty() ? "(empty)" : body.c_str());
            ImGui::PopTextWrapPos();
            ImGui::PopStyleColor();
            ui::popType();
        }
        ImGui::EndChild();
        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor();
        y = ImGui::GetItemRectMax().y + tokens::spacePx(m, Space::Xs);
    };
    std::string liveWord;
    std::string liveText;
    if (live) {
        for (const AgentStatus& s : app.squadAgentStatuses()) {
            if (s.id != a.id) continue;
            liveWord = s.activity == AgentActivity::Working ? "working"
                       : s.activity == AgentActivity::Error ? "error"
                                                             : "idle";
            liveText = s.statusMessage;
        }
    }
    ui::textAt(m, Rect{x, y, width, rh},
               "this run · " + std::to_string(mine.size()) + " line(s)", p.textDim, Type::Small,
               false, 0.0f, 0.5f);
    y += rh + small;
    for (const SquadCardLine& l : mine) {
        const std::string kind = l.document ? "document" : (l.vote ? "vote" : "message");
        const ImU32 kindCol = l.vote ? studio_theme::field(&ThemeColors::todoDone)
                                     : (l.document ? p.accent : p.textDim);
        bubble(kind, l.text, kindCol);
    }
    const bool liveBubble = live && !liveText.empty();
    if (liveBubble)
        bubble("live · " + liveWord, liveText, studio_theme::field(&ThemeColors::statusRunning));
    if (mine.empty() && !liveBubble) {
        ui::textAt(m, Rect{x + gap, y, width - gap, rh}, "(nothing yet)", p.textDim, Type::Small,
                   false, 0.0f, 0.5f);
        y += rh + small;
    }
    y += small;

    // ---- what it is asked to do (the definition's actions naming this agent) ----
    ui::textAt(m, Rect{x, y, width, rh}, "actions", p.textDim, Type::Small, false, 0.0f, 0.5f);
    y += rh;
    std::vector<AgentStatus> none;
    const float ax = x + tokens::spacePx(m, Space::Md);
    for (const SquadStep& st : cfg.roundSteps)
        for (const SquadAction& act : st.actions)
            if (act.agent == a.id) y = drawActionRow(app, m, act, cfg, none, false, ax, y, x + width);
    for (const SquadStep& st : cfg.onConverge)
        for (const SquadAction& act : st.actions)
            if (act.agent == a.id) y = drawActionRow(app, m, act, cfg, none, false, ax, y, x + width);
    y += small;

    // ---- the prompt file (folded) ------------------------------------------
    const std::string dir =
        (std::filesystem::path(app.squadsDir()) / (live ? app.squadRun().name : ui.selected)).string();
    if (!a.promptFile.empty()) {
        std::ifstream in(std::filesystem::path(dir) / a.promptFile, std::ios::binary);
        std::string promptText;
        if (in) promptText.assign((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        const std::string pl = "prompt   " + a.promptFile;
        ui::textAt(m, Rect{x, y, width, rh}, ui::fitLine(m, pl, width, Type::Small, false), p.textDim,
                   Type::Small, false, 0.0f, 0.5f);
        y += rh;
        static int promptKey = 0;
        if (foldHeader(app, m, &promptKey, "sqctx:prompt", "prompt text", x, y, width)) {
            y += rh;
            const float tw = std::max(1.0f, width - tokens::spacePx(m, Space::Md));
            const std::string body = promptText.empty() ? std::string("(cannot read the file)") : promptText;
            ImGui::PushStyleColor(ImGuiCol_Text, p.text);
            ui::pushType(m, Type::Small, true);
            ImGui::SetCursorScreenPos(ImVec2(x + tokens::spacePx(m, Space::Md), y));
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + tw);
            ImGui::TextWrapped("%s", body.c_str());
            ImGui::PopTextWrapPos();
            y = ImGui::GetItemRectMax().y + small;
            ui::popType();
            ImGui::PopStyleColor();
        } else {
            y += rh;
        }
        if (a.thinking == "off") {
            ui::textAt(m, Rect{x, y, width, rh}, "thinking: off", p.textDim, Type::Small, false, 0.0f, 0.5f);
            y += rh;
        }
    }
}

} // namespace

void drawSquadWindow(App& app, const Frame& frame) {
    SquadUiState& ui = app.squadUi();
    if (!ui.open) return;
    const Metrics& m = frame.metrics;
    const ui::Palette p = ui::palette();
    const SquadRunView run = app.squadRun();
    const bool runMode = run.running || ui.demoLive;
    const float pad = tokens::spacePx(m, Space::Md);
    const float small = tokens::spacePx(m, Space::Xs);
    const float gap = tokens::spacePx(m, Space::Sm);
    const float padY = gap;

    const float w = std::min(std::max(520.0f * m.factor, frame.chat.w - 80.0f), 780.0f * m.factor);
    const float h = std::min(std::max(360.0f * m.factor, frame.chat.h - 60.0f), 640.0f * m.factor);
    // First open: just LEFT of the chat rail. The rail holds the Squad button itself, and
    // the old spot (window right edge - w - 24) covered that button: the second click
    // landed inside the window instead of toggling it -- "the Squad button stops
    // working after a couple of clicks".
    float defX = frame.window.x + frame.window.w - w - 24.0f;
    if (!frame.chatRail.empty())
        defX = std::max(frame.window.x + 24.0f, frame.chatRail.x - w - 16.0f);
    ImGui::SetNextWindowPos(ImVec2(defX, frame.window.y + 84.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(w, h), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSizeConstraints(ImVec2(420.0f * m.factor, 320.0f * m.factor),
                                        ImVec2(1200.0f * m.factor, 1000.0f * m.factor));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(m.pagePad, padY));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, tokens::radiusPx(m, Radius::Md));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, p.window);
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                                   ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
                                   ImGuiWindowFlags_NoScrollbar |
                                   ImGuiWindowFlags_NoScrollWithMouse |
                                   ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking;
    if (ImGui::Begin("Squad", nullptr, flags)) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 wpos = ImGui::GetWindowPos();
        const ImVec2 wsz = ImGui::GetWindowSize();
        // the window's own frame: the OS window is borderless, so this is the border
        dl->AddRect(wpos, ImVec2(wpos.x + wsz.x, wpos.y + wsz.y), p.border,
                    tokens::radiusPx(m, Radius::Md), 0, m.hairline);

        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const float availW = ImGui::GetContentRegionAvail().x;
        const float headerH = m.iconButton;
        // The header is a band in the main window's own header language: surfaceAlt,
        // its content on the row, a hairline underneath that separates chrome from
        // content (drawHeader: bg surfaceAlt, hairline p.border).
        const float bandBottom = origin.y + headerH + padY;
        dl->AddRectFilled(wpos, ImVec2(wpos.x + wsz.x, bandBottom), p.surfaceAlt,
                          tokens::radiusPx(m, Radius::Md), ImDrawFlags_RoundCornersTop);
        dl->AddLine(ImVec2(wpos.x, bandBottom), ImVec2(wpos.x + wsz.x, bandBottom), p.border,
                    m.hairline);

        // ---- the header: "Squad - <name>", the mode chip, the selector (Edit),
        // [Open config] and the close cross -------------------------------------
        float rx = origin.x + availW;
        {
            const Rect closeBox{rx - headerH, origin.y, headerH, headerH};
            if (ui::iconButton(m, closeBox, "x")) ui.open = false;
            rx -= headerH + gap;
        }
        {
            const float bw = ui::buttonWidth(m, "Open config", ui::Btn::Ghost);
            const Rect bb{rx - bw, origin.y, bw, headerH};
            if (ui::buttonAt(m, bb, "Open config", ui::Btn::Ghost,
                             "open config.json in the default program")) {
                const std::string dir =
                    (std::filesystem::path(app.squadsDir()) / (runMode ? run.name : ui.selected))
                        .string();
                std::string err;
                if (!openLocalPath((std::filesystem::path(dir) / "config.json").string(), &err))
                    app.setReceipt("cannot open config.json: " + (err.empty() ? "refused" : err));
            }
            rx -= bw + gap;
        }
        if (!runMode) {
            const float selW = std::min(
                160.0f * m.factor, std::max(80.0f * m.factor, rx - (origin.x + 200.0f * m.factor)));
            const Rect selBox{rx - selW, origin.y, selW, headerH};
            bool hov = false;
            if (hitBox("sq_sel", selBox, &hov)) ImGui::OpenPopup("##squad_pick");
            const float radius = tokens::radiusPx(m, Radius::Sm);
            ui::fillRound(selBox, hov ? p.hover : p.surfaceAlt, radius);
            ui::stroke(selBox, p.border, m.hairline, radius);
            const std::string shown = ui.selected.empty() ? std::string("(choose)") : ui.selected;
            const float tw = std::max(1.0f, selBox.w - 3.0f * gap - 6.0f);
            ui::textAt(m, Rect{selBox.x + gap, selBox.y, tw, selBox.h},
                       ui::fitLine(m, shown, tw, Type::Small, false), p.text, Type::Small, false,
                       0.0f, 0.5f);
            {
                const float cx = selBox.x + selBox.w - gap - 4.0f;
                const float cy = selBox.y + selBox.h * 0.5f;
                dl->AddTriangleFilled(ImVec2(cx - 4.0f, cy - 2.5f), ImVec2(cx + 4.0f, cy - 2.5f),
                                      ImVec2(cx, cy + 3.0f), p.textDim);
            }
            // the list: studio rows in a popup of our own (no ImGui combo). The width
            // is stated (an auto-sizing popup whose rows ask for the available width
            // collapses to a sliver: the row measures the window that is measuring it).
            ImGui::PushStyleColor(ImGuiCol_PopupBg, p.overlay);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(small, small));
            ImGui::SetNextWindowSizeConstraints(ImVec2(selBox.w, 0.0f), ImVec2(selBox.w, FLT_MAX));
            if (ImGui::BeginPopup("##squad_pick")) {
                for (const std::string& n : app.installedSquads()) {
                    if (ui::listRow(m, n, n == ui.selected)) {
                        if (n != ui.selected) {
                            ui.selected = n;
                            ui.haveCfg = false;
                            ui.lastPollMs = 0;
                            ui.contextAgent = -1;
                        }
                        ImGui::CloseCurrentPopup();
                    }
                }
                ImGui::EndPopup();
            }
            ImGui::PopStyleVar();
            ImGui::PopStyleColor();
            rx -= selW + gap;
        }
        {
            const std::string name = runMode ? (run.name.empty() ? ui.selected : run.name) : ui.selected;
            const std::string title = "Squad - " + (name.empty() ? std::string("(none)") : name);
            // the wordmark's own treatment (drawHeader): a badge, Small tier, textDim on
            // surface, padded by spacePx(Sm)
            const float titlePadX = tokens::spacePx(m, Space::Sm);
            const float markH = tokens::linePx(m, Type::Small) + 2.0f * small;
            const float tw =
                std::min(ui::measure(m, title, Type::Small, false) + 2.0f * titlePadX,
                         std::max(1.0f, rx - origin.x));
            ui::badge(m, Rect{origin.x, origin.y + (headerH - markH) * 0.5f, tw, markH},
                      ui::fitLine(m, title, tw - 2.0f * titlePadX, Type::Small, false), p.textDim,
                      p.surface);
            float cx = origin.x + tw + gap;
            const std::string chip = runMode ? "running" : "edit";
            const ImU32 col =
                runMode ? studio_theme::field(&ThemeColors::statusRunning) : p.textDim;
            const float cw = ui::measure(m, chip, Type::Small, false) + 2.0f * gap;
            if (cx + cw <= rx)
                ui::badge(m, Rect{cx, origin.y + (headerH - markH) * 0.5f, cw, markH}, chip, col,
                          p.surface);
        }
        // The whole header is the drag handle: the window has no title bar of its own
        // (NoDecoration viewport). Submitted last so the buttons above keep their own
        // hover states.
        ImGui::SetCursorScreenPos(origin);
        ImGui::PushID("sq_drag");
        ImGui::InvisibleButton("##drag", ImVec2(availW, headerH));
        const bool dragging =
            ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left);
        ImGui::PopID();
        if (dragging) {
            const ImVec2 d = ImGui::GetIO().MouseDelta;
            ImGui::SetWindowPos(ImVec2(wpos.x + d.x, wpos.y + d.y));
        }

        // ---- the body, one scroll region -------------------------------------
        // bodyTop is a SCREEN y (the cursor position); the height is the window's own
        // size minus what is above the body -- relative to the window, not the screen
        // (a window dragged down the screen collapsed the body to 1 px otherwise).
        const float bodyTop = bandBottom + gap;
        const Rect bodyBox{wpos.x + m.pagePad, bodyTop,
                           std::max(1.0f, wsz.x - 2.0f * m.pagePad),
                           std::max(1.0f, wsz.y - padY - (bodyTop - wpos.y))};
        const bool bodyOpen = ui::beginScroll("##sqbody", bodyBox, m, p.window);
        if (bodyOpen) {
            const ImVec2 c0 = ImGui::GetCursorScreenPos();
            float y = c0.y;
            const float x = c0.x;
            const float width = std::max(1.0f, ImGui::GetContentRegionAvail().x);
            const float rh = rowH(m);
            if (runMode) {
                const std::string status = app.squadStatusText();
                if (!status.empty()) {
                    ui::textAt(m, Rect{x, y, width, rh},
                               ui::fitLine(m, status, width, Type::Small, false), p.text,
                               Type::Small, false, 0.0f, 0.5f);
                    y += rh + small;
                }
                if (!run.name.empty() && ui.snapRunId == run.runId && ui.snapValid) {
                    const std::string dir =
                        (std::filesystem::path(app.squadsDir()) / run.name).string();
                    if (squadDefinitionSignature(dir) != ui.snapSignature) {
                        ui::textAt(m, Rect{x, y, width, rh},
                                   "definition changed - takes effect on the next run", p.textDim,
                                   Type::Small, false, 0.0f, 0.5f);
                        y += rh + small;
                    }
                }
            }
            const SquadConfig* cfg = nullptr;
            bool live = false;
            if (runMode) {
                if (ui.snapRunId == run.runId && ui.snapValid) {
                    cfg = &ui.snapCfg;
                    live = true;
                }
            } else if (ui.haveCfg) {
                cfg = &ui.cfg;
            }
            if (!ui.cfgError.empty() && !runMode) {
                ui::textAt(m, Rect{x, y, width, rh},
                           ui::fitLine(m, ui.cfgError, width, Type::Small, false),
                           studio_theme::field(&ThemeColors::statusError), Type::Small, false, 0.0f,
                           0.5f);
                y += rh + small;
            }
            if (cfg) {
                for (const std::string& wmsg : cfg->warnings) {
                    ui::textAt(m, Rect{x, y, width, rh},
                               ui::fitLine(m, wmsg, width, Type::Small, false),
                               studio_theme::field(&ThemeColors::todoInProgress), Type::Small,
                               false, 0.0f, 0.5f);
                    y += rh + small;
                }
                if (ui.contextAgent >= 0)
                    drawSquadContext(app, m, *cfg, live, x, y, width);
                else
                    drawSquadDiagram(app, m, *cfg, live, x, y, width);
            } else {
                const std::string msg =
                    runMode ? std::string("(the running squad's definition was not captured)")
                            : (ui.selected.empty() ? std::string("(no squad installed)")
                                                   : std::string("(no definition loaded yet)"));
                ui::textAt(m, Rect{x, y, width, rh}, msg, p.textDim, Type::Small, false, 0.0f,
                           0.5f);
                y += rh;
            }
            ImGui::SetCursorScreenPos(ImVec2(x, y));
            ImGui::Dummy(ImVec2(1.0f, 1.0f));
        }
        ui::endScroll(false);
    }
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(3);
}

} // namespace studio
