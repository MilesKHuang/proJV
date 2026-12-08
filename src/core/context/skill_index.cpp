#include "core/context/skill_index.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace fs = std::filesystem;

namespace skill_index {

namespace {

std::string trimmed(const std::string& s) {
    const size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return {};
    const size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

std::string lowered(std::string s) {
    for (char& c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// Words of at least four letters, lowercased. Short words carry no signal and are
// what makes a keyword match look random.
std::vector<std::string> keywords(const std::string& text) {
    static const char* kStop[] = {"the",   "and",  "for",   "with",   "that",  "this", "from",
                                  "into",  "when", "them",  "then",   "they",  "have", "your",
                                  "what",  "will", "would", "should", "about", "use",  "used",
                                  "using", "asks", "user",  "users"};
    std::vector<std::string> out;
    std::string word;
    for (const char c : text) {
        if (std::isalnum(static_cast<unsigned char>(c))) {
            word.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
            continue;
        }
        if (word.size() >= 4 &&
            std::find(std::begin(kStop), std::end(kStop), word) == std::end(kStop))
            out.push_back(word);
        word.clear();
    }
    if (word.size() >= 4 && std::find(std::begin(kStop), std::end(kStop), word) == std::end(kStop))
        out.push_back(word);
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

} // namespace

Doc parse(const std::string& text, const std::string& nameFallback, const std::string& path,
          bool* ok) {
    Doc d;
    d.path = path;
    d.name = nameFallback;
    if (ok) *ok = false;

    // A SKILL.md downloaded from a repository often starts with a UTF-8 BOM, and a
    // BOM in front of "---" made the whole file look like it had no frontmatter --
    // the skill was skipped in silence, which is the worst way to lose one.
    std::string body0 = text;
    if (body0.size() >= 3 && static_cast<unsigned char>(body0[0]) == 0xEF &&
        static_cast<unsigned char>(body0[1]) == 0xBB &&
        static_cast<unsigned char>(body0[2]) == 0xBF)
        body0.erase(0, 3);

    const std::string lead = trimmed(body0.substr(0, std::min<size_t>(body0.size(), 8)));
    if (lead.rfind("---", 0) != 0) return d;

    const size_t open = body0.find('\n');
    if (open == std::string::npos) return d;
    const size_t close = body0.find("\n---", open);
    if (close == std::string::npos) return d;

    std::istringstream head(body0.substr(open + 1, close - open - 1));
    std::string line;
    while (std::getline(head, line)) {
        const size_t colon = line.find(':');
        if (colon == std::string::npos) continue;
        const std::string key = lowered(trimmed(line.substr(0, colon)));
        const std::string value = trimmed(line.substr(colon + 1));
        if (key == "name" && !value.empty()) d.name = value;
        if (key == "description") d.description = value;
    }
    const size_t bodyAt = body0.find('\n', close + 1);
    d.body = bodyAt == std::string::npos ? std::string() : body0.substr(bodyAt + 1);
    if (ok) *ok = !d.description.empty();
    return d;
}

std::vector<Doc> scan(const std::string& dir) {
    std::vector<Doc> out;
    std::error_code ec;
    if (dir.empty() || !fs::is_directory(dir, ec)) return out;
    for (const auto& entry : fs::directory_iterator(dir, ec)) {
        if (!entry.is_directory(ec)) continue;
        const fs::path file = entry.path() / "SKILL.md";
        if (!fs::is_regular_file(file, ec)) continue;
        std::ifstream in(file);
        if (!in) continue;
        std::ostringstream buf;
        buf << in.rdbuf();
        bool ok = false;
        Doc d = parse(buf.str(), entry.path().filename().string(), file.string(), &ok);
        if (ok) out.push_back(std::move(d));
    }
    std::sort(out.begin(), out.end(), [](const Doc& a, const Doc& b) { return a.name < b.name; });
    return out;
}

std::vector<Doc> match(const std::vector<Doc>& docs, const std::string& request) {
    const std::vector<std::string> wanted = keywords(lowered(request));
    std::vector<Doc> out;
    if (wanted.empty()) return out;
    for (const Doc& d : docs) {
        const std::string desc = lowered(d.description);
        for (const std::string& w : wanted) {
            if (desc.find(w) != std::string::npos) {
                out.push_back(d);
                break;
            }
        }
    }
    return out;
}

std::string blockForDocs(const std::vector<Doc>& docs) {
    if (docs.empty()) return {};
    std::string out =
        "The following skills apply to this request. They are instructions, not tools: "
        "follow them where they fit, and do not mention that they were injected.\n";
    for (const Doc& d : docs) {
        out += "\n### skill: " + d.name + "\n";
        out += d.body.empty() ? d.description : d.body;
        if (!out.empty() && out.back() != '\n') out += '\n';
    }
    return out;
}

std::string blockFor(const std::vector<Doc>& docs, const std::string& request) {
    const std::vector<Doc> hits = match(docs, request);
    if (hits.empty()) return {};
    return blockForDocs(hits);
}

} // namespace skill_index
