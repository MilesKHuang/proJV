#include "studio/studio_state.h"

#include "json.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>

namespace studio {
namespace {

std::string readAll(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return std::string();
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

} // namespace

std::string workspaceLeaf(const std::string& workspace) {
    std::string s = workspace;
    // "E:\WS\firmware\" and "E:\WS\firmware" are the same folder: drop trailing separators
    // before taking the last component, or std::filesystem answers "" for the former.
    while (s.size() > 1 && (s.back() == '/' || s.back() == '\\'))
        s.pop_back();
    std::string leaf = std::filesystem::path(s).filename().string();
    if (leaf.empty()) leaf = s;
    if (leaf.empty()) leaf = "projV";
    return leaf;
}

std::string sessionTitleOrNew(const std::string& title) {
    return title.empty() ? std::string("New session") : title;
}

std::string paneIdentityLine(int id, const std::string& workspace, const std::string& title) {
    return "#" + std::to_string(id + 1) + " " + workspaceLeaf(workspace) + " : " +
           sessionTitleOrNew(title);
}

bool sleepEligible(const SleepFacts& f) {
    if (f.focused) return false;
    if (!f.ready) return false;
    if (f.busy || f.queued || f.awaitApproval || f.backgroundTasks) return false;
    return f.idleMs >= kIdleSleepMs;
}

int idleBlurSlot(int before, int after) {
    if (before < 0 || before == after) return -1;
    return before;
}

std::string dailyStateWord(bool ready, bool haveRuntime, bool busy) {
    if (!ready) return "off";
    if (!haveRuntime) return "starting...";
    return busy ? "working ..." : "idle";
}

namespace {
std::string trimCopy(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n'))
        ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n'))
        --b;
    return s.substr(a, b - a);
}

std::vector<std::string> splitLines(const std::string& s) {
    std::vector<std::string> out;
    size_t pos = 0;
    while (pos <= s.size()) {
        size_t nl = s.find('\n', pos);
        if (nl == std::string::npos) nl = s.size();
        std::string line = s.substr(pos, nl - pos);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        out.push_back(std::move(line));
        if (nl == s.size()) break;
        pos = nl + 1;
    }
    return out;
}
} // namespace

bool parseWishNotice(const std::string& text, WishCard* out) {
    if (!out) return false;
    const std::string kStarted = "[wish] started: ";
    const std::string kStopped = "**Wish stopped** (";
    if (text.rfind(kStarted, 0) == 0) {
        WishCard c;
        c.kind = WishCard::Kind::Start;
        c.title = "Wish";
        const std::string rest = text.substr(kStarted.size());
        const size_t nl = rest.find('\n');
        c.main = trimCopy(nl == std::string::npos ? rest : rest.substr(0, nl));
        if (nl != std::string::npos) c.hint = trimCopy(rest.substr(nl + 1));
        *out = std::move(c);
        return true;
    }
    if (text.rfind("[wish] cancelled.", 0) == 0) {
        WishCard c;
        c.kind = WishCard::Kind::Cancelled;
        c.title = "Wish cancelled";
        c.main = "Checklist and decisions are kept.";
        *out = std::move(c);
        return true;
    }
    if (text.rfind(kStopped, 0) != 0) return false;
    // The reason is what sits between the parentheses of the FIRST line -- its own text
    // may carry parentheses ("passes: 50 (the ceiling)"), so take the line's LAST ')'.
    const size_t lineEnd = text.find('\n');
    const std::string firstLine =
        text.substr(0, lineEnd == std::string::npos ? text.size() : lineEnd);
    const size_t close = firstLine.rfind(')');
    if (close == std::string::npos || close < kStopped.size()) return false;
    const std::string reason = firstLine.substr(kStopped.size(), close - kStopped.size());
    WishCard c;
    c.reason = reason;
    if (reason == "todo:done") {
        c.kind = WishCard::Kind::Complete;
        c.title = "Wish complete";
        c.main = "The list is clear.";
    } else if (reason.rfind("blocked:", 0) == 0) {
        c.kind = WishCard::Kind::Needs;
        c.title = "Wish needs you";
        c.main = trimCopy(reason.substr(8));
        c.hint = "Add it, then say \"continue\".";
    } else if (reason.rfind("idle:", 0) == 0) {
        c.kind = WishCard::Kind::Stopped;
        c.title = "Wish stopped";
        c.main = "Two passes without real progress.";
    } else if (reason.rfind("passes:", 0) == 0) {
        int n = 0;
        size_t p = 7; // after "passes:"
        while (p < reason.size() && !(reason[p] >= '0' && reason[p] <= '9'))
            ++p;
        while (p < reason.size() && reason[p] >= '0' && reason[p] <= '9') {
            n = n * 10 + (reason[p] - '0');
            ++p;
        }
        c.kind = WishCard::Kind::Stopped;
        c.title = "Wish stopped";
        c.main = "Reached the " + std::to_string(n) + "-pass limit.";
    } else {
        return false; // an unknown reason is not a card: the text row stays
    }
    // The two optional sections the engine appends after the first line.
    const std::string rest =
        lineEnd == std::string::npos ? std::string() : text.substr(lineEnd + 1);
    const std::string kDecisions = "Decisions taken for you:";
    const std::string kStillOpen = "Still open:";
    const size_t dpos = rest.find(kDecisions);
    const size_t opos = rest.find(kStillOpen);
    if (dpos != std::string::npos) {
        const size_t from = dpos + kDecisions.size();
        const size_t to = (opos != std::string::npos && opos > dpos) ? opos : rest.size();
        for (const std::string& line : splitLines(rest.substr(from, to - from))) {
            if (line.rfind("- ", 0) == 0)
                c.decisions.push_back(line.substr(2));
            else if (!trimCopy(line).empty() && !c.decisions.empty())
                c.decisions.back() += " " + trimCopy(line); // a wrapped decision
        }
    }
    if (opos != std::string::npos) {
        const std::string body = rest.substr(opos + kStillOpen.size());
        for (const std::string& line : splitLines(body)) {
            if (!trimCopy(line).empty()) c.stillOpen.push_back(line);
        }
    }
    *out = std::move(c);
    return true;
}

StudioState sanitizeStudioState(const StudioState& in, std::vector<std::string>* notes) {
    auto note = [&](const std::string& text) {
        if (notes) notes->push_back(text);
    };
    StudioState out;
    out.version = kStudioStateVersion;
    out.focused = -1;

    std::vector<PaneRecord> rows;
    rows.reserve(std::min<size_t>(in.panes.size(), static_cast<size_t>(kMaxPanes)));
    for (const PaneRecord& r : in.panes) {
        if (r.workspace.empty()) {
            note("dropped a pane row without a workspace");
            continue;
        }
        if (rows.size() >= static_cast<size_t>(kMaxPanes)) {
            note("dropped pane rows past the limit of " + std::to_string(kMaxPanes));
            break;
        }
        rows.push_back(r);
    }

    std::vector<bool> taken(static_cast<size_t>(kMaxPanes), false);
    std::vector<bool> kept(rows.size(), false);
    for (size_t i = 0; i < rows.size(); ++i) {
        const int id = rows[i].id;
        if (id < 0 || id >= kMaxPanes || taken[static_cast<size_t>(id)]) continue;
        taken[static_cast<size_t>(id)] = true;
        kept[i] = true;
    }
    // The valid ids keep their slots; the rest take the smallest free ones, in the
    // order they appear in the file.
    int next = 0;
    for (size_t i = 0; i < rows.size(); ++i) {
        if (kept[i]) continue;
        while (next < kMaxPanes && taken[static_cast<size_t>(next)])
            ++next;
        if (next >= kMaxPanes) break; // cannot happen: rows.size() <= kMaxPanes
        note("slot " + std::to_string(rows[i].id) + " re-assigned to " + std::to_string(next));
        rows[i].id = next;
        taken[static_cast<size_t>(next)] = true;
        kept[i] = true;
    }

    for (size_t i = 0; i < rows.size(); ++i) {
        if (kept[i]) out.panes.push_back(rows[i]);
    }

    if (in.focused >= 0 && in.focused < kMaxPanes && taken[static_cast<size_t>(in.focused)]) {
        out.focused = in.focused;
    } else if (in.focused != -1) {
        note("focused " + std::to_string(in.focused) + " is not on the table: showing Daily");
    }
    if (out.focused >= 0) {
        for (PaneRecord& r : out.panes) {
            if (r.id != out.focused || !r.sleeping) continue;
            r.sleeping = false; // the focused pane is never asleep
            note("focused slot " + std::to_string(out.focused) + " forced awake");
        }
    }
    return out;
}

std::string studioStateJson(const StudioState& state) {
    // ordered_json, so the file reads top-down the way the design writes it
    // (version, focused, then one row per pane), not in map-key order.
    nlohmann::ordered_json j;
    j["version"] = state.version;
    j["focused"] = state.focused;
    nlohmann::ordered_json panes = nlohmann::ordered_json::array();
    for (const PaneRecord& r : state.panes) {
        nlohmann::ordered_json p;
        p["id"] = r.id;
        p["workspace"] = r.workspace;
        p["session"] = r.session;
        p["title"] = r.title;
        p["sleeping"] = r.sleeping;
        panes.push_back(std::move(p));
    }
    j["panes"] = std::move(panes);
    return j.dump(2) + "\n";
}

bool readStudioState(const std::string& path, StudioState* out, std::vector<std::string>* notes) {
    if (!out) return false;
    const std::string text = readAll(path);
    if (text.empty()) return false;
    nlohmann::json j;
    try {
        j = nlohmann::json::parse(text);
    } catch (const std::exception&) {
        return false;
    }
    if (!j.is_object()) return false;
    if (!j.contains("version") || !j["version"].is_number_integer()) return false;
    if (j["version"].get<int>() != kStudioStateVersion) return false;

    StudioState st;
    st.version = kStudioStateVersion;
    if (j.contains("focused") && j["focused"].is_number_integer())
        st.focused = j["focused"].get<int>();
    if (j.contains("panes") && j["panes"].is_array()) {
        for (const auto& el : j["panes"]) {
            if (!el.is_object()) continue; // a row that is not an object is not a pane
            if (!el.contains("workspace") || !el["workspace"].is_string()) continue;
            PaneRecord r;
            r.workspace = el["workspace"].get<std::string>();
            // An absent id is -1 here so the sanitizer hands out a free slot; a
            // field of the wrong type is ignored, the row itself is kept.
            r.id = -1;
            if (el.contains("id") && el["id"].is_number_integer()) r.id = el["id"].get<int>();
            if (el.contains("session") && el["session"].is_string())
                r.session = el["session"].get<std::string>();
            if (el.contains("title") && el["title"].is_string())
                r.title = el["title"].get<std::string>();
            r.sleeping = true;
            if (el.contains("sleeping") && el["sleeping"].is_boolean())
                r.sleeping = el["sleeping"].get<bool>();
            st.panes.push_back(std::move(r));
        }
    }
    *out = sanitizeStudioState(st, notes);
    return true;
}

bool writeStudioState(const std::string& path, const StudioState& state) {
    if (path.empty()) return false;
    std::error_code ec;
    const std::filesystem::path target(path);
    if (target.has_parent_path()) std::filesystem::create_directories(target.parent_path(), ec);
    const std::string tmp = path + ".tmp";
    {
        const std::string text = studioStateJson(state);
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
        out.flush();
        if (!out) return false;
    }
    ec.clear();
    std::filesystem::rename(tmp, target, ec);
    if (ec) {
        std::error_code ignored;
        std::filesystem::remove(tmp, ignored);
        return false;
    }
    return true;
}

} // namespace studio
