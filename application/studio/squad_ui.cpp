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

#include "imgui.h"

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
    Round1, RoundN, Loop, Parallel, Msg, Vote, Doc, Capture, Dots, Converge, NoLoop, Flag,
    Dispatch, MaxRounds, Gear, Info, Unknown
};

// One key of the icon dictionary, painted from primitives (one colour, the rail's
// stroke weight) -- never a text character. `box` is the square it lives in.
void drawSqIcon(ImDrawList* dl, const Rect& box, SqIcon id, ImU32 col, float th) {
    const float cx = box.x + box.w * 0.5f;
    const float cy = box.y + box.h * 0.5f;
    const float r = std::min(box.w, box.h) * 0.30f;
    switch (id) {
    case SqIcon::Round1: // a circle with one tick: the first round only
        dl->AddCircle(ImVec2(cx, cy), r, col, 14, th);
        dl->AddLine(ImVec2(cx, cy - r * 0.5f), ImVec2(cx, cy + r * 0.45f), col, th);
        break;
    case SqIcon::RoundN: // a circle with a small arrow: round 2 and later
        dl->AddCircle(ImVec2(cx, cy), r, col, 14, th);
        dl->AddLine(ImVec2(cx - r * 0.45f, cy + r * 0.5f), ImVec2(cx, cy - r * 0.45f), col, th);
        dl->AddLine(ImVec2(cx, cy - r * 0.45f), ImVec2(cx + r * 0.45f, cy + r * 0.5f), col, th);
        break;
    case SqIcon::Loop: // a circular arrow: every round
        dl->PathArcTo(ImVec2(cx, cy), r, 0.6f, 5.4f, 14);
        dl->PathStroke(col, 0, th);
        dl->AddLine(ImVec2(cx + r * 0.55f, cy - r * 0.85f), ImVec2(cx + r * 0.95f, cy - r * 0.30f),
                    col, th);
        dl->AddLine(ImVec2(cx + r * 0.55f, cy - r * 0.85f), ImVec2(cx + r * 0.10f, cy - r * 0.92f),
                    col, th);
        break;
    case SqIcon::Parallel: // two bars
        dl->AddLine(ImVec2(cx - r * 0.35f, cy - r), ImVec2(cx - r * 0.35f, cy + r), col, th * 1.4f);
        dl->AddLine(ImVec2(cx + r * 0.35f, cy - r), ImVec2(cx + r * 0.35f, cy + r), col, th * 1.4f);
        break;
    case SqIcon::Msg: { // an envelope
        const ImVec2 a(cx - r, cy - r * 0.65f), b(cx + r, cy + r * 0.65f);
        dl->AddRect(a, b, col, 0.0f, 0, th);
        dl->AddLine(a, ImVec2(cx, cy + r * 0.1f), col, th);
        dl->AddLine(b, ImVec2(cx, cy + r * 0.1f), col, th);
        break;
    }
    case SqIcon::Vote: { // a ticked box
        const ImVec2 a(cx - r, cy - r), b(cx + r, cy + r);
        dl->AddRect(a, b, col, 0.0f, 0, th);
        dl->AddLine(ImVec2(cx - r * 0.5f, cy), ImVec2(cx - r * 0.1f, cy + r * 0.45f), col, th);
        dl->AddLine(ImVec2(cx - r * 0.1f, cy + r * 0.45f), ImVec2(cx + r * 0.55f, cy - r * 0.45f),
                    col, th);
        break;
    }
    case SqIcon::Doc: // a page with lines
        dl->AddRect(ImVec2(cx - r * 0.8f, cy - r), ImVec2(cx + r * 0.8f, cy + r), col, 0.0f, 0, th);
        dl->AddLine(ImVec2(cx - r * 0.45f, cy - r * 0.35f), ImVec2(cx + r * 0.45f, cy - r * 0.35f), col, th);
        dl->AddLine(ImVec2(cx - r * 0.45f, cy + r * 0.1f), ImVec2(cx + r * 0.45f, cy + r * 0.1f), col, th);
        dl->AddLine(ImVec2(cx - r * 0.45f, cy + r * 0.55f), ImVec2(cx + r * 0.1f, cy + r * 0.55f), col, th);
        break;
    case SqIcon::Capture: // an arrow into a box
        dl->AddRect(ImVec2(cx - r, cy - r * 0.5f), ImVec2(cx + r, cy + r), col, 0.0f, 0, th);
        dl->AddLine(ImVec2(cx - r * 1.1f, cy - r * 0.9f), ImVec2(cx + r * 0.1f, cy - r * 0.9f), col, th);
        dl->AddLine(ImVec2(cx + r * 0.1f, cy - r * 0.9f), ImVec2(cx - r * 0.2f, cy - r * 1.15f), col, th);
        break;
    case SqIcon::Dots: // three dots: vars
        dl->AddCircleFilled(ImVec2(cx - r * 0.8f, cy), th * 0.9f, col);
        dl->AddCircleFilled(ImVec2(cx, cy), th * 0.9f, col);
        dl->AddCircleFilled(ImVec2(cx + r * 0.8f, cy), th * 0.9f, col);
        break;
    case SqIcon::Converge: { // a diamond with a tick
        dl->AddQuad(ImVec2(cx, cy - r), ImVec2(cx + r, cy), ImVec2(cx, cy + r), ImVec2(cx - r, cy), col, th);
        dl->AddLine(ImVec2(cx - r * 0.4f, cy), ImVec2(cx - r * 0.05f, cy + r * 0.4f), col, th);
        dl->AddLine(ImVec2(cx - r * 0.05f, cy + r * 0.4f), ImVec2(cx + r * 0.45f, cy - r * 0.4f), col, th);
        break;
    }
    case SqIcon::NoLoop: { // a circle with a slash: loop_detect
        dl->AddCircle(ImVec2(cx, cy), r, col, 14, th);
        dl->AddLine(ImVec2(cx - r * 0.7f, cy + r * 0.7f), ImVec2(cx + r * 0.7f, cy - r * 0.7f), col, th);
        break;
    }
    case SqIcon::Flag: { // a flag
        dl->AddLine(ImVec2(cx - r * 0.6f, cy - r), ImVec2(cx - r * 0.6f, cy + r), col, th);
        dl->AddLine(ImVec2(cx - r * 0.6f, cy - r), ImVec2(cx + r * 0.8f, cy - r * 0.45f), col, th);
        dl->AddLine(ImVec2(cx + r * 0.8f, cy - r * 0.45f), ImVec2(cx - r * 0.6f, cy + r * 0.15f), col, th);
        break;
    }
    case SqIcon::Dispatch: { // a fork: dynamic_dispatch / dispatch_tool
        dl->AddLine(ImVec2(cx - r * 0.7f, cy + r), ImVec2(cx - r * 0.7f, cy), col, th);
        dl->AddLine(ImVec2(cx - r * 0.7f, cy), ImVec2(cx + r * 0.1f, cy - r * 0.7f), col, th);
        dl->AddLine(ImVec2(cx - r * 0.7f, cy), ImVec2(cx + r * 0.1f, cy + r * 0.7f), col, th);
        dl->AddCircleFilled(ImVec2(cx + r * 0.35f, cy - r * 0.75f), th * 0.8f, col);
        dl->AddCircleFilled(ImVec2(cx + r * 0.35f, cy + r * 0.75f), th * 0.8f, col);
        break;
    }
    case SqIcon::MaxRounds: // a circle with a stop mark: max_rounds
        dl->AddCircle(ImVec2(cx, cy), r, col, 14, th);
        dl->AddRectFilled(ImVec2(cx - r * 0.4f, cy - r * 0.4f), ImVec2(cx + r * 0.4f, cy + r * 0.4f), col);
        break;
    case SqIcon::Gear: // settings
        dl->AddCircle(ImVec2(cx, cy), r * 0.45f, col, 10, th);
        for (int i = 0; i < 6; ++i) {
            const float a = 3.14159f / 3.0f * static_cast<float>(i);
            dl->AddLine(ImVec2(cx + std::cos(a) * r * 0.7f, cy + std::sin(a) * r * 0.7f),
                        ImVec2(cx + std::cos(a) * r, cy + std::sin(a) * r), col, th);
        }
        break;
    case SqIcon::Info: // a circle with the i: the progress hint
        dl->AddCircle(ImVec2(cx, cy), r, col, 14, th);
        dl->AddLine(ImVec2(cx, cy - r * 0.15f), ImVec2(cx, cy + r * 0.55f), col, th);
        dl->AddCircleFilled(ImVec2(cx, cy - r * 0.5f), th * 0.8f, col);
        break;
    case SqIcon::Unknown:
    default: // a question mark drawn from an arc and a dot
        dl->PathArcTo(ImVec2(cx, cy - r * 0.25f), r * 0.45f, 3.4f, 6.9f, 8);
        dl->PathStroke(col, 0, th);
        dl->AddCircleFilled(ImVec2(cx, cy + r * 0.62f), th * 0.8f, col);
        break;
    }
}

// One icon badge: the glyph in its square, and the dictionary's hover text
// ("key: raw value -- what it means").
void iconBadge(const Metrics& m, SqIcon id, const std::string& tip, ImU32 col) {
    const float side = tokens::linePx(m, Type::Small) + tokens::spacePx(m, Space::Xs);
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(side, side));
    drawSqIcon(ImGui::GetWindowDrawList(), Rect{at.x, at.y, side, side}, id,
               col, std::max(1.0f, m.hairline));
    if (!tip.empty() && ImGui::IsMouseHoveringRect(at, ImVec2(at.x + side, at.y + side)))
        ImGui::SetTooltip("%s", tip.c_str());
    ImGui::SameLine(0.0f, tokens::spacePx(m, Space::Xs));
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
        const std::string lit = open == std::string::npos ? tpl.substr(ti) : tpl.substr(ti, open - ti);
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

// One action row: [agent] -> tool -> emit icon -> slot. The agent is a button (its
// context panel); the tool carries the raw keys on hover.
void drawActionRow(App& app, const Metrics& m, const SquadAction& a, const SquadConfig& cfg,
                   const std::vector<AgentStatus>& sts, bool live) {
    SquadUiState& ui = app.squadUi();
    const ui::Palette p = ui::palette();
    int agentIndex = -1;
    std::string agent = a.agent;
    for (size_t i = 0; i < cfg.agents.size(); ++i) {
        if (cfg.agents[i].id != a.agent) continue;
        agentIndex = static_cast<int>(i);
        agent = cfg.agents[i].displayName.empty() ? cfg.agents[i].id : cfg.agents[i].displayName;
    }
    ImU32 col = p.text;
    if (live) {
        for (const auto& s : sts) {
            if (s.id != a.agent) continue;
            if (s.activity == AgentActivity::Working) col = studio_theme::field(&ThemeColors::statusRunning);
            else if (s.activity == AgentActivity::Error) col = studio_theme::field(&ThemeColors::statusError);
        }
    }
    ImGui::Bullet();
    ImGui::PushID(static_cast<const void*>(&a));
    ImGui::PushStyleColor(ImGuiCol_Text, col);
    if (ImGui::SmallButton(agent.c_str()) && agentIndex >= 0) ui.contextAgent = agentIndex;
    ImGui::PopStyleColor();
    ImGui::PopID();
    if (agentIndex >= 0 && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem)) {
        const SquadAgent& ag = cfg.agents[static_cast<size_t>(agentIndex)];
        ImGui::SetTooltip("id: %s\ndisplay_name: %s\nprompt: %s\nthinking: %s", ag.id.c_str(),
                          ag.displayName.c_str(), ag.promptFile.c_str(),
                          ag.thinking.empty() ? "(inherit)" : ag.thinking.c_str());
    }
    ImGui::SameLine();
    ImGui::TextUnformatted("->");
    ImGui::SameLine();
    ImGui::TextUnformatted(a.tool.empty() ? "(none)" : a.tool.c_str());
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("tool: %s\nshape: %s\ncapture: %s\ninto: %s\nemit: %s\nmessage: %s",
                          a.tool.c_str(), a.shape.c_str(), a.capture.c_str(),
                          (a.into.empty() ? a.agent : a.into).c_str(), a.emit.c_str(),
                          a.message.c_str());
    }
    if (!a.emit.empty()) {
        ImGui::SameLine();
        iconBadge(m, emitIcon(a.emit), "emit: " + a.emit + (a.shape == "vote" ? " (shape: vote)" : ""),
                  p.textDim);
    }
    const std::string into = a.into.empty() ? a.agent : a.into;
    if (!a.vars.empty()) {
        std::string vs;
        for (const auto& kv : a.vars) vs += (vs.empty() ? "" : ", ") + kv.first + "=" + kv.second;
        ImGui::SameLine();
        iconBadge(m, SqIcon::Dots, "vars: {" + vs + "}", p.textDim);
    }
    if (!a.capture.empty() || !a.into.empty()) {
        iconBadge(m, SqIcon::Capture, "capture: " + a.capture + " -> into: " + into +
                                          " (the result lands in slot " + into + ")", p.textDim);
        ImGui::TextUnformatted(("-> " + into).c_str());
        ImGui::SameLine();
    }
    ImGui::NewLine();
}

// The definition as the block diagram: agents strip, the loop (its limits as icons),
// the step blocks, and the on_converge exit block. Nothing per-squad: the shape is
// the JSON's shape.
void drawSquadDiagram(App& app, const Metrics& m, const SquadConfig& cfg, bool live) {
    SquadUiState& ui = app.squadUi();
    const ui::Palette p = ui::palette();
    const std::vector<AgentStatus> sts = live ? app.squadAgentStatuses() : std::vector<AgentStatus>{};
    auto activityOf = [&sts](const std::string& id) -> int {
        for (const auto& s : sts) {
            if (s.id != id) continue;
            if (s.activity == AgentActivity::Working) return 2;
            if (s.activity == AgentActivity::Error) return 3;
            return 1;
        }
        return 0;
    };
    auto colourOf = [&p](int act) -> ImU32 {
        if (act == 2) return studio_theme::field(&ThemeColors::statusRunning);
        if (act == 3) return studio_theme::field(&ThemeColors::statusError);
        if (act == 1) return p.text;
        return p.textDim;
    };
    const std::vector<std::string> dispatchers = squadDispatchers(cfg);

    // 1. agents strip: every agent one clickable chip; clicking opens its context.
    ImGui::TextUnformatted("agents");
    ImGui::SameLine();
    for (size_t i = 0; i < cfg.agents.size(); ++i) {
        const SquadAgent& a = cfg.agents[i];
        const std::string disp = a.displayName.empty() ? a.id : a.displayName;
        const bool star = std::find(dispatchers.begin(), dispatchers.end(), disp) != dispatchers.end();
        const int act = activityOf(a.id);
        const std::string label = (star ? "* " : "") + disp + (act == 2 ? "  *" : act == 3 ? "  !" : "");
        ImGui::PushID(static_cast<int>(i) + 4000);
        ImGui::PushStyleColor(ImGuiCol_Text, colourOf(act));
        if (ImGui::SmallButton(label.c_str())) ui.contextAgent = static_cast<int>(i);
        ImGui::PopStyleColor();
        ImGui::PopID();
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("id: %s\ndisplay_name: %s\nprompt: %s\nthinking: %s%s", a.id.c_str(),
                              a.displayName.c_str(), a.promptFile.c_str(),
                              a.thinking.empty() ? "(inherit)" : a.thinking.c_str(),
                              star ? "\ndispatcher: dynamic_dispatch" : "");
        ImGui::SameLine();
    }
    ImGui::NewLine();

    // 2 + 3. the loop container and its steps. An empty round_steps draws neither
    // (the design's rule: no loop, nothing to show).
    const std::string status = live ? app.squadStatusText() : std::string();
    bool hotExit = false;
    if (live && !status.empty()) {
        for (const SquadStep& st : cfg.onConverge) {
            int round = -1;
            if (!st.progress.empty() && matchProgress(st.progress, status, &round)) {
                hotExit = true;
                break;
            }
        }
    }
    if (!cfg.roundSteps.empty()) {
        ImGui::Separator();
        ImGui::TextUnformatted("loop");
        ImGui::SameLine();
        iconBadge(m, SqIcon::MaxRounds, "max_rounds: " + std::to_string(cfg.maxRounds) +
                                            " -- at most this many rounds", p.textDim);
        if (cfg.converge != "none")
            iconBadge(m, SqIcon::Converge, "converge: " + cfg.converge + " -- every vote agrees stops the loop",
                      p.textDim);
        if (!cfg.loopDetect.empty())
            iconBadge(m, SqIcon::NoLoop, "loop_detect: " + cfg.loopDetect + " -- stops when the slot stops changing",
                      p.textDim);
        if (!cfg.stopWhenFlag.empty())
            iconBadge(m, SqIcon::Flag, "stop_when.flag: " + cfg.stopWhenFlag + " -- a verb call carrying it stops",
                      p.textDim);
        if (!cfg.stopWhenSlot.empty())
            iconBadge(m, SqIcon::Flag,
                      "stop_when.slot: " + cfg.stopWhenSlot +
                          (cfg.stopWhenValue.empty() ? "" : " == " + cfg.stopWhenValue),
                      p.textDim);
        if (cfg.dynamicDispatch)
            iconBadge(m, SqIcon::Dispatch, "dynamic_dispatch: true -- the dispatcher summons roles at run time",
                      p.textDim);
        if (!cfg.dispatchTool.empty())
            iconBadge(m, SqIcon::Dispatch, "dispatch_tool: " + cfg.dispatchTool, p.textDim);
        iconBadge(m, SqIcon::Gear,
                  "max_tool_iters " + std::to_string(cfg.maxToolIters) + " / max_parallel " +
                      std::to_string(cfg.maxParallel) + " / max_fanout " + std::to_string(cfg.maxFanout) +
                      " / submit_reserve " + std::to_string(cfg.submitReserve) + " / tool_mode " +
                      cfg.toolMode + " / thinking " + cfg.thinking,
                  p.textDim);
        ImGui::NewLine();

        // Live: the step whose progress template matches squadStatus() (and, when
        // {{round}} was captured, whose `when` allows that round) is "current".
        std::vector<bool> hot(cfg.roundSteps.size(), false);
        if (live && !status.empty()) {
            for (size_t si = 0; si < cfg.roundSteps.size(); ++si) {
                const SquadStep& st = cfg.roundSteps[si];
                if (st.progress.empty()) continue;
                int round = -1;
                if (!matchProgress(st.progress, status, &round)) continue;
                if (round >= 0) {
                    if (st.when == "round==1" && round != 1) continue;
                    if (st.when == "round>1" && round <= 1) continue;
                }
                hot[si] = true;
            }
        }
        for (size_t si = 0; si < cfg.roundSteps.size(); ++si) {
            const SquadStep& st = cfg.roundSteps[si];
            ImGui::PushStyleColor(ImGuiCol_Text, hot[si] ? studio_theme::field(&ThemeColors::statusRunning) : p.text);
            ImGui::TextUnformatted(("step[" + std::to_string(si) + "]" + (hot[si] ? "   <- now" : "")).c_str());
            ImGui::PopStyleColor();
            ImGui::SameLine();
            iconBadge(m, whenIcon(st.when),
                      "when: " + (st.when.empty() ? std::string("(empty) -- every round") : st.when),
                      p.textDim);
            if (st.parallel) iconBadge(m, SqIcon::Parallel, "parallel: true -- these actions run at once", p.textDim);
            if (!st.progress.empty())
                iconBadge(m, SqIcon::Info, "progress: " + st.progress, p.textDim);
            ImGui::NewLine();
            // Parallel actions that share tool + emit + capture fold into one xN row;
            // opening it lists them one by one.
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
                    drawActionRow(app, m, st.actions[ai], cfg, sts, live);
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
                const std::string head = names + "   x" + std::to_string(n) + "   -> " +
                                         st.actions[ai].tool + (open ? "   (open)" : "   (open ...)");
                ImGui::Bullet();
                ImGui::PushID(key.c_str());
                if (ImGui::SmallButton(head.c_str())) app.toggleRowCollapsed(key);
                ImGui::PopID();
                if (!st.actions[ai].emit.empty()) {
                    ImGui::SameLine();
                    iconBadge(m, emitIcon(st.actions[ai].emit),
                              "emit: " + st.actions[ai].emit + " (x" + std::to_string(n) + ")", p.textDim);
                }
                ImGui::NewLine();
                if (open)
                    for (size_t k = ai; k < aj; ++k) drawActionRow(app, m, st.actions[k], cfg, sts, live);
                ai = aj;
            }
        }
    }

    // 4. the exit block: on_converge runs after the loop and carries the deliverable.
    if (!cfg.onConverge.empty()) {
        ImGui::Separator();
        ImGui::PushStyleColor(ImGuiCol_Text, hotExit ? studio_theme::field(&ThemeColors::statusRunning) : p.text);
        ImGui::TextUnformatted(hotExit ? "on_converge   <- now" : "on_converge");
        ImGui::PopStyleColor();
        ImGui::SameLine();
        iconBadge(m, SqIcon::Converge, "on_converge -- the closing step of the run", p.textDim);
        ImGui::NewLine();
        for (const SquadStep& st : cfg.onConverge)
            for (const SquadAction& a : st.actions) drawActionRow(app, m, a, cfg, sts, live);
    }

    // 5. the config fold: the fields that are not part of the diagram, verbatim.
    if (ImGui::CollapsingHeader("config")) {
        ImGui::TextWrapped("name: %s", cfg.name.c_str());
        if (!cfg.description.empty()) ImGui::TextWrapped("description: %s", cfg.description.c_str());
        ImGui::TextWrapped("max_rounds %d / max_tool_iters %d / max_parallel %d / max_fanout %d",
                           cfg.maxRounds, cfg.maxToolIters, cfg.maxParallel, cfg.maxFanout);
        ImGui::TextWrapped("converge %s / loop_detect %s / stop_when flag '%s' slot '%s' equals '%s'",
                           cfg.converge.c_str(), cfg.loopDetect.c_str(), cfg.stopWhenFlag.c_str(),
                           cfg.stopWhenSlot.c_str(), cfg.stopWhenValue.c_str());
        ImGui::TextWrapped("tool_mode %s / thinking %s / submit_reserve %d / dynamic_dispatch %s / dispatch_tool %s",
                           cfg.toolMode.c_str(), cfg.thinking.c_str(), cfg.submitReserve,
                           cfg.dynamicDispatch ? "true" : "false", cfg.dispatchTool.c_str());
        std::string tools;
        for (const auto& t : cfg.tools) tools += (tools.empty() ? "" : ", ") + t;
        ImGui::TextWrapped("tools: %s", tools.empty() ? "(all)" : tools.c_str());
    }
}

// The context panel (design 05, P2-4): one agent's prompt, what it can see in this
// run, what it is asked to do, what it produced. Read-only; nothing is persisted.
void drawSquadContext(App& app, const Metrics& m, const SquadConfig& cfg, bool live) {
    SquadUiState& ui = app.squadUi();
    if (ui.contextAgent < 0 || ui.contextAgent >= static_cast<int>(cfg.agents.size())) {
        ui.contextAgent = -1;
        return;
    }
    const SquadAgent& a = cfg.agents[static_cast<size_t>(ui.contextAgent)];
    const std::string disp = a.displayName.empty() ? a.id : a.displayName;
    ImGui::TextUnformatted((disp + "   (" + a.id + ")").c_str());
    ImGui::SameLine();
    if (ImGui::SmallButton("Back to diagram")) ui.contextAgent = -1;
    ImGui::Separator();

    // prompt: the role's markdown file, verbatim.
    const std::string dir =
        (std::filesystem::path(app.squadsDir()) / (live ? app.squadRun().name : ui.selected)).string();
    if (!a.promptFile.empty()) {
        std::ifstream in(std::filesystem::path(dir) / a.promptFile, std::ios::binary);
        std::string text;
        if (in) text.assign((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        ImGui::TextUnformatted(("prompt   " + a.promptFile).c_str());
        if (ImGui::CollapsingHeader("prompt text")) {
            if (text.empty()) ImGui::TextUnformatted("(cannot read the file)");
            else ImGui::TextWrapped("%s", text.c_str());
        }
        if (a.thinking == "off") ImGui::TextUnformatted("thinking: off");
    }

    // what it can see: the run's topic and the shared record so far.
    const SquadRunView run = app.squadRun();
    if (live && run.running) ImGui::TextWrapped("topic: %s", run.topic.c_str());
    int mine = 0, votes = 0;
    std::string produced;
    for (const SquadCardData& card : app.squadCards()) {
        if (live && card.runId != run.runId) continue;
        for (const SquadCardLine& l : card.lines) {
            if (l.speaker != disp && l.speaker != a.id) continue;
            if (l.vote) ++votes;
            else ++mine;
            if (!produced.empty()) produced += "\n";
            produced += l.text.substr(0, 400);
        }
    }
    ImGui::TextWrapped("this run so far: %d message(s), %d vote(s)", mine, votes);

    // what it is asked to do: every action of the definition that names this agent.
    ImGui::TextUnformatted("actions");
    std::vector<AgentStatus> none;
    for (const SquadStep& st : cfg.roundSteps)
        for (const SquadAction& act : st.actions)
            if (act.agent == a.id) drawActionRow(app, m, act, cfg, none, false);
    for (const SquadStep& st : cfg.onConverge)
        for (const SquadAction& act : st.actions)
            if (act.agent == a.id) drawActionRow(app, m, act, cfg, none, false);

    // what it produced in this run: the raw lines, verbatim.
    if (ImGui::CollapsingHeader("produced in this run")) {
        if (produced.empty()) ImGui::TextUnformatted("(nothing yet)");
        else ImGui::TextWrapped("%s", produced.c_str());
    }
}

} // namespace

void drawSquadWindow(App& app, const Frame& frame) {
    SquadUiState& ui = app.squadUi();
    if (!ui.open) return;
    const Metrics& m = frame.metrics;
    const ui::Palette p = ui::palette();
    const SquadRunView run = app.squadRun();
    const bool runMode = run.running;

    // A window of its own, NOT a panel painted over the chat: with multi-viewport on
    // (main_studio.cpp) a floating window never auto-merges into the main one, so this
    // is its own OS window with an opaque background, a title bar and a close button.
    // A --screenshot run turns viewports off; the same window then floats inside the
    // main one, legible because it keeps its own background.
    const float w = std::min(std::max(420.0f, frame.chat.w - 80.0f), 780.0f * m.factor);
    const float h = std::min(std::max(300.0f, frame.chat.h - 60.0f), 640.0f * m.factor);
    // First open: a spot that does not sit on the reading column (the right half of
    // the main window). After that the user's own position and size are kept.
    ImGui::SetNextWindowPos(ImVec2(frame.window.x + frame.window.w - w - 24.0f, frame.window.y + 84.0f),
                            ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(w, h), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSizeConstraints(ImVec2(360.0f * m.factor, 240.0f * m.factor),
                                        ImVec2(1200.0f * m.factor, 1000.0f * m.factor));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,
                        ImVec2(tokens::spacePx(m, Space::Md), tokens::spacePx(m, Space::Sm)));
    if (ImGui::Begin("Squad", &ui.open)) {
        // --- title bar ---
        const std::string name = runMode ? run.name : ui.selected;
        ImGui::TextUnformatted((name.empty() ? std::string("(none)") : name).c_str());
        ImGui::SameLine();
        if (runMode) {
            ImGui::PushStyleColor(ImGuiCol_Text, studio_theme::field(&ThemeColors::statusRunning));
            ImGui::TextUnformatted("Running");
            ImGui::PopStyleColor();
        } else {
            ImGui::PushStyleColor(ImGuiCol_Text, p.textDim);
            ImGui::TextUnformatted("Edit");
            ImGui::PopStyleColor();
        }
        ImGui::SameLine();
        if (!runMode) {
            // Edit: the squad selector (the installed squads).
            ImGui::SetNextItemWidth(110.0f * m.factor);
            if (ImGui::BeginCombo("##sq_pick", ui.selected.empty() ? "(choose)" : ui.selected.c_str())) {
                const std::vector<std::string> names = app.installedSquads();
                for (const std::string& n : names) {
                    const bool sel = n == ui.selected;
                    if (ImGui::Selectable(n.c_str(), sel) && !sel) {
                        ui.selected = n;
                        ui.haveCfg = false;
                        ui.lastPollMs = 0;
                        ui.contextAgent = -1;
                    }
                }
                ImGui::EndCombo();
            }
            ImGui::SameLine();
        }
        if (ImGui::SmallButton("Open config")) {
            const std::string dir = (std::filesystem::path(app.squadsDir()) /
                                     (runMode ? run.name : ui.selected)).string();
            std::string err;
            if (!openLocalPath((std::filesystem::path(dir) / "config.json").string(), &err))
                app.setReceipt("cannot open config.json: " + (err.empty() ? "refused" : err));
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Close")) ui.open = false;
        ImGui::Separator();

        // --- body ---
        const SquadConfig* cfg = nullptr;
        bool live = false;
        if (runMode) {
            if (ui.snapRunId == run.runId && ui.snapValid) {
                cfg = &ui.snapCfg;
                live = true;
            }
            const std::string status = app.squadStatusText();
            if (!status.empty()) ImGui::TextWrapped("%s", status.c_str());
            // the definition's files changed since the run started: next run only
            if (cfg) {
                const std::string dir = (std::filesystem::path(app.squadsDir()) / run.name).string();
                if (squadDefinitionSignature(dir) != ui.snapSignature)
                    ImGui::TextUnformatted("definition changed - takes effect on the next run");
            }
        } else {
            if (ui.haveCfg) cfg = &ui.cfg;
        }
        if (!ui.cfgError.empty() && !runMode) {
            ImGui::PushStyleColor(ImGuiCol_Text, studio_theme::field(&ThemeColors::statusError));
            ImGui::TextWrapped("%s", ui.cfgError.c_str());
            ImGui::PopStyleColor();
        }
        if (cfg) {
            for (const std::string& wmsg : cfg->warnings) {
                ImGui::PushStyleColor(ImGuiCol_Text, studio_theme::field(&ThemeColors::todoInProgress));
                ImGui::TextWrapped("%s", wmsg.c_str());
                ImGui::PopStyleColor();
            }
            if (ui.contextAgent >= 0) drawSquadContext(app, m, *cfg, live);
            else drawSquadDiagram(app, m, *cfg, live);
        } else if (runMode) {
            ImGui::TextUnformatted("(the running squad's definition was not captured)");
        } else {
            ImGui::TextUnformatted(ui.selected.empty() ? "(no squad installed)"
                                                       : "(no definition loaded yet)");
        }
    }
    ImGui::End();
    ImGui::PopStyleVar();
}

} // namespace studio
