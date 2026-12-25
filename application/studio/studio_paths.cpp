#include "studio/studio_paths.h"

#include "core/context/image_input.h"
#include "view/markdown_text.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>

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

// Can a candidate path end right before s[e]? Space/tab and the terminators a path
// is usually followed by: ASCII punctuation outside a path, and the UTF-8 CJK
// punctuation (U+FF0C, U+3002, U+FF1B, U+FF1A, U+FF01, U+FF1F, U+FF08, U+FF09 etc.)
// that directly follows a path in Chinese text --
// without this a path glued to a full-width paren ("...txt" + U+FF08 + text) never
// matched.
bool pathTerminatorAt(const std::string& s, size_t e) {
    if (e >= s.size()) return true;
    const unsigned char c = static_cast<unsigned char>(s[e]);
    if (c == ' ' || c == '\t') return true;
    if (c < 0x80) return std::strchr(",;:!?)]}\"'", c) != nullptr;
    // U+3000 block (U+3001, U+3002, U+3008..U+300B, U+300C, U+300D) and U+FF00 block
    // (U+FF01, U+FF1F, U+FF1A, U+FF1B, U+FF0C, U+FF08, U+FF09 fullwidth forms).
    if (e + 2 < s.size() && (c == 0xE3 || c == 0xEF)) {
        const unsigned char c1 = static_cast<unsigned char>(s[e + 1]);
        return (c == 0xE3 && c1 == 0x80) || (c == 0xEF && c1 == 0xBC);
    }
    return false;
}

// A URL (http:// / https://) is prose, not a file reference: skip the whole token.
// Without this the '/' after "https:" starts a "//host/..." candidate and
// resolveRegularFile stats it -- on Windows a UNC lookup on the UI thread.
size_t urlEnd(const std::string& s, size_t i) {
    size_t e = 0;
    if (s.compare(i, 7, "http://") == 0)
        e = i + 7;
    else if (s.compare(i, 8, "https://") == 0)
        e = i + 8;
    else
        return i;
    if (i > 0 && (std::isalnum(static_cast<unsigned char>(s[i - 1])) || s[i - 1] == '_'))
        return i; // not a word start ("xhttp://")
    while (e < s.size()) {
        const unsigned char c = static_cast<unsigned char>(s[e]);
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') break;
        if (c < 0x80) {
            if (c == '"' || c == '\'' || c == '<' || c == '>' || c == ')' || c == ']' || c == '}')
                break;
        } else if (pathTerminatorAt(s, e)) {
            break; // CJK punctuation ends the URL too (no space before it)
        }
        ++e;
    }
    return e;
}

// The image headers the engine accepts (sniffImageMime): JPEG, PNG, GIF, WebP.
bool sniffImageHead(const std::vector<unsigned char>& h) {
    if (h.size() >= 3 && h[0] == 0xFF && h[1] == 0xD8 && h[2] == 0xFF) return true; // JPEG
    if (h.size() >= 8 && h[0] == 0x89 && h[1] == 'P' && h[2] == 'N' && h[3] == 'G' &&
        h[4] == 0x0D && h[5] == 0x0A && h[6] == 0x1A && h[7] == 0x0A)
        return true; // PNG
    if (h.size() >= 6 && h[0] == 'G' && h[1] == 'I' && h[2] == 'F' && h[3] == '8' &&
        (h[4] == '7' || h[4] == '9') && h[5] == 'a')
        return true; // GIF
    if (h.size() >= 12 && h[0] == 'R' && h[1] == 'I' && h[2] == 'F' && h[3] == 'F' && h[8] == 'W' &&
        h[9] == 'E' && h[10] == 'B' && h[11] == 'P')
        return true; // WebP
    return false;
}

// Windows paths compare case-insensitively; POSIX ones do not.
std::string dropKey(const std::string& p) {
#ifdef _WIN32
    std::string k = p;
    for (char& c : k)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return k;
#else
    return p;
#endif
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
                if (const size_t ue = urlEnd(s, i); ue > i) {
                    i = ue;
                    continue;
                }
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
                        if (pathTerminatorAt(s, e)) ends.push_back(e);
                    ends.push_back(limit);
                    bool hit = false;
                    for (size_t k = ends.size(); k-- > 0;) {
                        size_t t = ends[k];
                        // trailing sentence punctuation is not part of the path
                        while (t > i && std::strchr(".,;:!?)]}\"'", s[t - 1]) != nullptr)
                            --t;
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

DropDecision classifyDrop(const std::string& raw, const DropContext& ctx) {
    DropDecision d;
    if (ctx.hasPill) {
        d.error = "remove the /wish, squad or skill chip before adding attachments";
        return d;
    }
    if (raw.empty()) return d;
    std::error_code ec;
    const std::filesystem::path given = std::filesystem::u8path(raw);
    if (!std::filesystem::exists(given, ec) || ec) {
        d.error = "not found: " + raw;
        return d;
    }
    std::filesystem::path abs = std::filesystem::absolute(given, ec);
    if (ec) abs = given;
    abs = abs.lexically_normal();
    const std::string target = abs.u8string();
    for (const std::string& t : ctx.targets)
        if (dropKey(t) == dropKey(target)) return d; // a duplicate: silently ignored
    const bool isDir = std::filesystem::is_directory(abs, ec);
    bool image = false;
    std::uintmax_t size = 0;
    if (!isDir) {
        size = std::filesystem::file_size(abs, ec);
        if (ec) {
            d.error = "cannot read: " + raw;
            return d;
        }
        std::ifstream f(abs, std::ios::binary);
        unsigned char head[12] = {0};
        f.read(reinterpret_cast<char*>(head), 12);
        const size_t got = static_cast<size_t>(f.gcount());
        image = sniffImageHead(std::vector<unsigned char>(head, head + got));
    }
    if (image) {
        if (target.find('"') != std::string::npos || target.find('\n') != std::string::npos ||
            target.find('\r') != std::string::npos) {
            d.error = "cannot quote the image path safely: " + raw;
            return d;
        }
        size_t count = 0;
        unsigned long long total = 0;
        for (size_t i = 0; i < ctx.targets.size() && i < ctx.isImage.size(); ++i) {
            if (!ctx.isImage[i]) continue;
            ++count;
            std::error_code e2;
            const auto sz = std::filesystem::file_size(std::filesystem::u8path(ctx.targets[i]), e2);
            if (!e2) total += static_cast<unsigned long long>(sz);
        }
        if (count + 1 > image_input::kMaxImagesPerMessage) {
            d.error = "at most " + std::to_string(image_input::kMaxImagesPerMessage) +
                      " images per message";
            return d;
        }
        if (static_cast<unsigned long long>(size) > image_input::kMaxImageBytes) {
            d.error = "image larger than 30 MiB: " + raw;
            return d;
        }
        // Conservative encoded size: 4/3 of the file bytes (design 06, section 4).
        const unsigned long long est =
            (total + static_cast<unsigned long long>(size)) * 4ull / 3ull;
        if (est > image_input::kMaxTotalEncodedBytes) {
            d.error = "images exceed the 32 MiB encoded budget: " + raw;
            return d;
        }
    }
    d.kind = image ? DropKind::Image : DropKind::File;
    d.target = target;
    d.label = abs.filename().u8string();
    if (d.label.empty()) d.label = target;
    return d;
}

} // namespace studio
