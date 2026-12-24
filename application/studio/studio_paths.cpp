#include "studio/studio_paths.h"

#include "view/markdown_text.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>

namespace studio {
namespace {

// Does a token at s[i] look like the start of a path? Absolute (drive, rooted,
// UNC) and explicitly relative (./, ../) forms only -- a bare word is not a path.
bool isPathStart(const std::string& s, size_t i) {
    const size_t n = s.size();
    if (i + 2 < n && std::isalpha(static_cast<unsigned char>(s[i])) && s[i + 1] == ':' &&
        (s[i + 2] == '\\' || s[i + 2] == '/'))
        return true;
    if (i + 1 < n && s[i] == '.' && (s[i + 1] == '/' || s[i + 1] == '\\')) return true;
    if (i + 2 < n && s[i] == '.' && s[i + 1] == '.' && (s[i + 2] == '/' || s[i + 2] == '\\'))
        return true;
    if (s[i] == '/') return true;
    if (s[i] == '\\' && i + 1 < n && s[i + 1] == '\\') return true; // UNC \\server\share
    return false;
}

// A path starts at a word boundary: the character before it is not part of a word
// (so "and/or", "1/2" and "a@b" are not candidates).
bool boundaryBefore(const std::string& s, size_t i) {
    if (i == 0) return true;
    const unsigned char c = static_cast<unsigned char>(s[i - 1]);
    return std::isspace(c) || c == '(' || c == '[' || c == '{' || c == '"' || c == '\'' ||
           c == ',' || c == ';' || c == '=' || c == '<' || c == ':' || c == '|';
}

// Does the candidate look like a path shape at all (used for quoted strings)?
bool pathShaped(const std::string& s) {
    for (size_t i = 0; i < s.size(); ++i)
        if (isPathStart(s, i)) return true;
    return false;
}

// Resolve one candidate and answer whether it is an existing regular FILE (a
// directory is not a reference). Relative candidates resolve against `workspace`.
// On success *out is the absolute, normalised path (UTF-8).
bool resolveRegularFile(const std::string& raw, const std::string& workspace, std::string* out) {
    if (raw.empty()) return false;
    std::error_code ec;
    std::filesystem::path p = std::filesystem::u8path(raw);
    if (!p.is_absolute() && !p.has_root_directory()) {
        if (workspace.empty()) return false;
        p = std::filesystem::u8path(workspace) / p;
    }
    if (!std::filesystem::is_regular_file(p, ec) || ec) return false;
    if (out) {
        std::error_code ec2;
        const std::filesystem::path abs =
            p.is_absolute() ? p.lexically_normal()
                            : std::filesystem::absolute(p, ec2).lexically_normal();
        *out = (ec2 ? p.lexically_normal() : abs).u8string();
    }
    return true;
}

void addRef(std::vector<std::string>& out, const std::string& abs) {
    if (std::find(out.begin(), out.end(), abs) == out.end()) out.push_back(abs);
}

} // namespace

std::vector<std::string> findFileRefs(const std::string& text, const std::string& workspace) {
    std::vector<std::string> out;
    const std::vector<markdown_text::Line> lines = markdown_text::parseMarkdown(text);
    for (const markdown_text::Line& line : lines) {
        for (const markdown_text::Segment& seg : line.segs) {
            if (seg.style == markdown_text::Style::CodeBlock ||
                seg.style == markdown_text::Style::Code || seg.style == markdown_text::Style::Link)
                continue; // code and links are not file references
            const std::string& s = seg.text;
            size_t i = 0;
            while (i < s.size()) {
                // A quoted path: "C:\my folder\a.txt" / './notes.md'.
                if ((s[i] == '"' || s[i] == '\'') &&
                    (i == 0 || !std::isalnum(static_cast<unsigned char>(s[i - 1])))) {
                    const size_t close = s.find(s[i], i + 1);
                    if (close != std::string::npos && close > i + 1) {
                        const std::string cand = s.substr(i + 1, close - i - 1);
                        std::string abs;
                        if (pathShaped(cand) && resolveRegularFile(cand, workspace, &abs)) {
                            addRef(out, abs);
                            i = close + 1;
                            continue;
                        }
                    }
                }
                if (isPathStart(s, i) && boundaryBefore(s, i)) {
                    // Candidate ends: every space boundary within 400 chars (longest
                    // tried first, so a path with spaces hits at its full length), and
                    // the end of the segment.
                    std::vector<size_t> ends;
                    const size_t limit = std::min(s.size(), i + 400);
                    for (size_t e = i + 1; e < limit; ++e)
                        if (s[e] == ' ' || s[e] == '\t') ends.push_back(e);
                    ends.push_back(limit);
                    bool hit = false;
                    for (size_t k = ends.size(); k-- > 0;) {
                        size_t t = ends[k];
                        // trailing sentence punctuation is not part of the path
                        while (t > i && std::strchr(".,;:!?)]}\"'", s[t - 1]) != nullptr) --t;
                        if (t <= i) continue;
                        std::string abs;
                        if (resolveRegularFile(s.substr(i, t - i), workspace, &abs)) {
                            addRef(out, abs);
                            i = t;
                            hit = true;
                            break;
                        }
                    }
                    if (hit) continue;
                }
                ++i;
            }
        }
    }
    return out;
}

} // namespace studio
