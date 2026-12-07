#include "tools/agent/memory_tool.h"

#include "platform/app/paths.h"
#include "common/debug_log.h"
#include "common/json_utils.h"
#include "core/tool/registry.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace memory {

namespace {

// Section headings. ASCII on purpose: this file is compiled without /utf-8 on
// MSVC, and a non-ASCII literal in a shared translation unit is an encoding
// hazard. The section KEYS the tool takes are profile / doing / achievement and
// they are also what the file holds -- the content is the user's, in any script.
const char* const kNames[3] = {"Profile", "Doing", "Achievement"};
const size_t kLimits[3] = {kMaxProfile, kMaxDoing, kMaxAchievement};

const char* const kBlockHeader =
    "[MEMORY] Long-term memory of this user (cross-session): how they work, recent\n"
    "progress, meaningful results. Never project architecture or file lists.\n"
    "Keep it current with update_memory; one line per item.\n";

std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n'))
        ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n'))
        --b;
    return s.substr(a, b - a);
}

// UTF-8 code points, not bytes: a Chinese item is 3 bytes per character and a
// byte cap would cut it at a third of the intended length.
size_t utf8Length(const std::string& s) {
    size_t n = 0;
    for (unsigned char c : s) {
        if ((c & 0xC0) != 0x80) ++n;
    }
    return n;
}

// Cut at a code-point boundary, never inside one.
std::string utf8Head(const std::string& s, size_t maxCp) {
    if (maxCp == 0) return std::string();
    size_t n = 0, i = 0;
    while (i < s.size() && n < maxCp) {
        ++i;
        while (i < s.size() && (static_cast<unsigned char>(s[i]) & 0xC0) == 0x80)
            ++i;
        ++n;
    }
    return s.substr(0, i);
}

// One item, always a single line: newlines/tabs become spaces, runs collapse.
std::string normalizeItem(const std::string& raw) {
    std::string out;
    bool prevSpace = true;
    for (char ch : raw) {
        const unsigned char c = static_cast<unsigned char>(ch);
        const bool isSpace = c == ' ' || c == '\t' || c == '\r' || c == '\n';
        if (isSpace) {
            if (!prevSpace) out.push_back(' ');
            prevSpace = true;
            continue;
        }
        out.push_back(ch);
        prevSpace = false;
    }
    out = trim(out);
    if (utf8Length(out) <= kMaxItemChars) return out;
    // Leave room for the ellipsis INSIDE the cap, so "<=120 chars" stays true.
    return utf8Head(out, kMaxItemChars - 3) + "...";
}

struct Doc {
    std::vector<std::string> items[3];
};

int indexOfName(const std::string& name) {
    for (int i = 0; i < 3; ++i) {
        if (name == kNames[i]) return i;
    }
    return -1;
}

bool isItemLine(const std::string& line, std::string& out) {
    if (line == "-") {
        out.clear();
        return true;
    }
    if (line.size() >= 2 && (line[0] == '-' || line[0] == '*') && line[1] == ' ') {
        out = trim(line.substr(2));
        return true;
    }
    return false;
}

Doc parse(const std::string& text) {
    Doc d;
    int cur = -1;
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const std::string t = trim(line);
        if (t.rfind("## ", 0) == 0) {
            cur = indexOfName(trim(t.substr(3)));
            continue;
        }
        if (!t.empty() && t[0] == '#') { // the "# Memory" title, or anything else
            cur = -1;
            continue;
        }
        std::string item;
        if (cur >= 0 && isItemLine(t, item) && !item.empty())
            d.items[cur].push_back(normalizeItem(item));
    }
    return d;
}

std::string render(const Doc& d) {
    std::ostringstream out;
    out << "# Memory\n\n";
    for (int i = 0; i < 3; ++i) {
        out << "## " << kNames[i] << "\n";
        for (const auto& it : d.items[i])
            out << "- " << it << "\n";
        if (!d.items[i].empty() || i + 1 < 3) out << "\n";
    }
    std::string s = out.str();
    while (!s.empty() && s.back() == '\n')
        s.pop_back();
    s += "\n";
    return s;
}

// Oldest first, newest last: append pushes to the end, so a trim drops from the
// front. Section counts first, then the total-size cap, which drops in the order
// Doing -> Achievement -> Profile (the profile changes slowest and is the most
// expensive to re-learn).
void trimToLimits(Doc& d, int& pruned) {
    for (int i = 0; i < 3; ++i) {
        while (d.items[i].size() > kLimits[i]) {
            d.items[i].erase(d.items[i].begin());
            ++pruned;
        }
    }
    static const int kDropOrder[3] = {1, 2, 0};
    while (render(d).size() > kMaxFileBytes) {
        int pick = -1;
        for (int k = 0; k < 3 && pick < 0; ++k) {
            if (!d.items[kDropOrder[k]].empty()) pick = kDropOrder[k];
        }
        if (pick < 0) break;
        d.items[pick].erase(d.items[pick].begin());
        ++pruned;
    }
}

std::string readFile(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return std::string();
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

bool writeFile(const std::string& path, const std::string& text) {
    std::error_code ec;
    const fs::path parent = fs::path(path).parent_path();
    if (!parent.empty()) fs::create_directories(parent, ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out << text;
    return out.good();
}

} // namespace

std::string memoryPath() {
    const std::string dir = getProjvDir();
    if (dir.empty()) return std::string();
    return (fs::path(dir) / "memory.md").string();
}

std::string readMemoryFile() {
    return readFile(memoryPath());
}

bool ensureMemoryFile() {
    const std::string path = memoryPath();
    if (path.empty()) return false;
    std::error_code ec;
    if (fs::is_regular_file(path, ec)) return true;
    Doc empty;
    if (!writeFile(path, render(empty))) {
        debugLogWarnf("[Memory] cannot create %s", path.c_str());
        return false;
    }
    debugLogf("[Memory] seeded %s", path.c_str());
    return true;
}

std::string buildBlockFromText(const std::string& text) {
    if (text.empty()) return std::string();
    Doc d = parse(text);
    int pruned = 0;
    trimToLimits(d, pruned);
    bool any = false;
    for (int i = 0; i < 3 && !any; ++i)
        any = !d.items[i].empty();
    if (!any) return std::string();

    std::string out = kBlockHeader;
    for (int i = 0; i < 3; ++i) {
        if (d.items[i].empty()) continue;
        out += "## ";
        out += kNames[i];
        out += "\n";
        for (const auto& it : d.items[i]) {
            out += "- ";
            out += it;
            out += "\n";
        }
    }
    if (pruned > 0) {
        out += "(trimmed to the size cap: ";
        out += std::to_string(pruned);
        out += " older item(s) dropped)\n";
    }
    return out;
}

std::string applyUpdate(const std::string& text, const std::string& section,
                        const std::string& action, const std::string& itemText, int& pruned,
                        std::string& error) {
    pruned = 0;
    error.clear();
    int idx = -1;
    if (section == "profile")
        idx = 0;
    else if (section == "doing")
        idx = 1;
    else if (section == "achievement")
        idx = 2;
    if (idx < 0) {
        error = "Error: section must be profile, doing or achievement";
        return text;
    }

    Doc d = parse(text);
    if (action == "append") {
        const std::string item = normalizeItem(itemText);
        if (item.empty()) {
            error = "Error: text is empty after trimming";
            return text;
        }
        d.items[idx].push_back(item);
    } else if (action == "replace") {
        std::vector<std::string> items;
        std::istringstream in(itemText);
        std::string line;
        while (std::getline(in, line)) {
            std::string item = trim(line);
            if (item.rfind("- ", 0) == 0 || item.rfind("* ", 0) == 0) item = trim(item.substr(2));
            item = normalizeItem(item);
            if (!item.empty()) items.push_back(item);
        }
        if (items.empty()) {
            error = "Error: replace needs at least one non-empty line";
            return text;
        }
        d.items[idx] = std::move(items);
    } else {
        error = "Error: action must be append or replace";
        return text;
    }

    trimToLimits(d, pruned);
    return render(d);
}

std::string buildMemoryBlock() {
    const std::string path = memoryPath();
    if (path.empty()) return std::string();
    return buildBlockFromText(readFile(path));
}

void registerMemoryTool(ToolRegistry& registry, const ToolPaths& paths) {
    ToolDefinition def;
    def.name = "update_memory";
    def.description =
        "Maintain projv_files/memory.md across sessions. Three sections: profile (how the "
        "user works: language, timezone, stack, style, goals -- not private identity), doing "
        "(recent one-line progress by day/project), achievement (verifiable results the user "
        "accepted). Skip architecture, file lists, code, logs, configs. One line per item, "
        "<=120 chars.";
    def.parameters = {
        {"section", "string", "profile | doing | achievement", true},
        {"action", "string", "append (add one item) | replace (rewrite that section)", true},
        {"text", "string",
         "append: one single-line item; replace: the section's complete new body (a - list)",
         true}};

    registry.registerTool(def, [paths](const std::string& args) -> std::string {
        const std::string section = trim(extractStringArg(args, "section"));
        const std::string action = trim(extractStringArg(args, "action"));
        const std::string text = extractStringArg(args, "text");

        const std::string path = memoryPath();
        if (path.empty()) return "Error: projv_files directory not found";

        // The only path this tool may ever write, still checked against the
        // session's roots: a session that cannot write projv_files is refused with
        // the same sentence every other tool uses.
        std::string resolved;
        const std::string violation = paths.resolve(path, true, resolved);
        if (!violation.empty()) return violation;

        int pruned = 0;
        std::string error;
        const std::string body = applyUpdate(readFile(path), section, action, text, pruned, error);
        if (!error.empty()) return error;
        if (!writeFile(path, body)) return "Error: cannot write projv_files/memory.md";

        Doc d = parse(body);
        size_t total = 0;
        for (int i = 0; i < 3; ++i)
            total += d.items[i].size();
        debugLogf("[Memory] %s/%s -> %zu item(s), pruned %d, %zu bytes", section.c_str(),
                  action.c_str(), total, pruned, body.size());
        return "ok section=" + section + " action=" + action + " items=" + std::to_string(total) +
               " pruned=" + std::to_string(pruned) + " bytes=" + std::to_string(body.size());
    });
}

} // namespace memory
