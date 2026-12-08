// proJV -- "/<skill> <topic>" trigger resolution (see squad_trigger.h).
#include "core/agent/squad_trigger.h"

#include <cctype>

namespace squad_trigger {
namespace {

std::string toLowerAscii(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s)
        out += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

std::string trimCopy(const std::string& s) {
    auto b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return "";
    auto e = s.find_last_not_of(" \t\r\n");
    return s.substr(b, e - b + 1);
}

} // namespace

bool isReservedCommand(const std::string& lowerToken) {
    // `squad` and `skill` are both reserved: a squad may not be named either, or
    // `/squad` (the list) would be shadowed by a squad called "squad".
    static const char* kReserved[] = {"clear", "help",   "workspace", "compress",
                                      "squad", "squads", "skill",     "skills"};
    for (const char* k : kReserved)
        if (lowerToken == k) return true;
    return false;
}

Result parse(const std::string& input, const std::vector<std::string>& installed,
             const std::vector<std::string>& skills) {
    Result r;
    const std::string text = trimCopy(input);
    if (text.size() < 2 || text[0] != '/') return r;

    const size_t sp = text.find_first_of(" \t\r\n");
    const std::string token = (sp == std::string::npos) ? text.substr(1) : text.substr(1, sp - 1);
    if (token.empty()) return r;

    const std::string rest = (sp == std::string::npos) ? std::string() : text.substr(sp + 1);
    const std::string lower = toLowerAscii(token);

    // `/squad` lists the orchestrations, `/skill` the market skills (design 13).
    // A squad runs by its own name, `/monica <topic>`; a skill is injected by name.
    if (lower == "squad" || lower == "squads") {
        r.kind = Result::Kind::List;
        return r;
    }
    if (lower == "skill" || lower == "skills") {
        const std::string arg = trimCopy(rest);
        if (arg.empty()) {
            r.kind = Result::Kind::SkillList;
            return r;
        }
        // `/skill <name> [text]`: the name is the first token, the rest is the text
        // that goes with the turn.
        const size_t gap = arg.find_first_of(" \t\r\n");
        r.kind = Result::Kind::SkillTrigger;
        r.name = gap == std::string::npos ? arg : arg.substr(0, gap);
        r.topic = gap == std::string::npos ? std::string() : trimCopy(arg.substr(gap + 1));
        return r;
    }
    if (isReservedCommand(lower)) return r;

    for (const auto& folder : installed) {
        if (toLowerAscii(folder) == lower) {
            r.kind = Result::Kind::Trigger;
            r.name = folder;
            r.topic = trimCopy(rest);
            return r;
        }
    }
    return r; // unknown token -> ordinary message
}

} // namespace squad_trigger
