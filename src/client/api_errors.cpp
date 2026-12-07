#include "client/api_errors.h"

#include <cstddef>

namespace api_errors {
namespace {

// Every marker is lower case, and the body is searched case-insensitively: the
// client copies the server's bytes verbatim, and providers do not agree on
// capitalisation ("Input token exceed the limit" vs "input tokens exceed").
bool containsIgnoreCase(const std::string& haystack, const char* needle) {
    const size_t n = std::char_traits<char>::length(needle);
    if (n == 0 || haystack.size() < n) return false;
    for (size_t i = 0; i + n <= haystack.size(); ++i) {
        size_t j = 0;
        for (; j < n; ++j) {
            char a = haystack[i + j];
            char b = needle[j];
            if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
            if (b >= 'A' && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
            if (a != b) break;
        }
        if (j == n) return true;
    }
    return false;
}

} // namespace

int statusOf(const std::string& err) {
    const std::string marker = "HTTP ";
    size_t p = err.find(marker);
    if (p == std::string::npos) return 0;
    p += marker.size();
    int code = 0;
    int digits = 0;
    while (p < err.size() && err[p] >= '0' && err[p] <= '9' && digits < 3) {
        code = code * 10 + (err[p] - '0');
        ++p;
        ++digits;
    }
    return digits == 3 ? code : 0;
}

bool isContextOverflow(const std::string& err) {
    static const char* const kMarkers[] = {
        "maximum context length",       // DeepSeek / legacy OpenAI wording
        "input token exceed the limit", // DeepSeek production variant
        "context_length_exceeded",      // current OpenAI code
        "exceeds the context window",   // current OpenAI message
        "range of input length",        // DashScope-compatible gateways
        // What an over-long prompt is called when it comes back as a size error
        // instead of a context error: DeepSeek answers with 413 and the bytes for
        // "request body too large". The repair is the same (drop attachments,
        // shrink, resend), so both shapes share one classifier rather than two
        // paths that can drift.
        "\xe8\xaf\xb7\xe6\xb1\x82\xe4\xbd\x93\xe8\xbf\x87\xe5\xa4\xa7", // request body too large
        "request too large",
        "request entity too large",
        "payload too large",
    };
    for (const char* m : kMarkers)
        if (containsIgnoreCase(err, m)) return true;
    return false;
}

size_t windowFrom(const std::string& err) {
    // Only the phrase that carries the number: "maximum context length is 131072
    // tokens". A wrong guess here silently shrinks every request, so anything
    // that is not a plausible window (>= 4096) is treated as absent.
    static const char* const kPhrase = "maximum context length is ";
    const size_t n = std::char_traits<char>::length(kPhrase);
    size_t best = 0;
    size_t p = 0;
    while ((p = err.find(kPhrase, p)) != std::string::npos) {
        p += n;
        size_t v = 0;
        int digits = 0;
        while (p < err.size() && err[p] >= '0' && err[p] <= '9') {
            v = v * 10 + static_cast<size_t>(err[p] - '0');
            ++p;
            ++digits;
        }
        if (digits > 0 && v >= 4096) best = v;
    }
    return best;
}

bool isBodyTooLarge(const std::string& err) {
    return statusOf(err) == 413;
}

bool isRepairableBadRequest(const std::string& err) {
    return statusOf(err) == 400 && !isContextOverflow(err);
}

} // namespace api_errors
