// examples/support.h -- the three things every goal file would otherwise repeat.
//
// A goal file is an EXAMPLE first: what a reader should see is the SDK call and the
// thing it proves. Boilerplate (a throwaway workspace, a PASS/FAIL line, an exit code,
// JSON escaping, "no key -> the in-process fake") lives here once, so six files do not
// each carry their own copy of it.
#pragma once

#include <projv/sdk.h>

#include <cstdio>
#include <filesystem>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace ex {

// One line per check; the exit code is 0 only when every line said PASS.
struct Checks {
    int failures = 0;
    void check(bool ok, const char* what) {
        std::printf("%s  %s\n", ok ? "PASS" : "FAIL", what);
        if (!ok) ++failures;
    }
    int exitCode(const char* name) const {
        std::printf("%s  %s: %d failure(s)\n", failures ? "FAIL" : "PASS", name, failures);
        return failures ? 1 : 0;
    }
};

// A fresh, empty workspace under the system temp directory.
inline std::filesystem::path tmpDir(const char* tag) {
    std::error_code ec;
    const std::filesystem::path p = std::filesystem::temp_directory_path(ec) / tag;
    std::filesystem::remove_all(p, ec);
    std::filesystem::create_directories(p, ec);
    return p;
}

// A harness in `ws`: with a key it talks to the API, without one the fake answers.
// The fake is what makes a goal file runnable in CI; it is never needed to *read* one.
using Fake = std::function<projv::TestReply(const std::vector<projv::TestMessage>&)>;
inline projv::HarnessConfig config(const std::filesystem::path& ws, int argc, char** argv,
                                   Fake fake = {}) {
    projv::HarnessConfig cfg;
    cfg.workspace = ws.string();
    cfg.dirs.sessions_dir = (ws / "sessions").string();
    if (argc > 1)
        cfg.apiKey = argv[1];
    else
        cfg.testResponder = std::move(fake);
    return cfg;
}

// A Windows path has backslashes and a quote, and a tool call's arguments are JSON:
// an unescaped one arrives as invalid JSON and the tool reports a missing argument.
inline std::string json(const std::string& raw) {
    std::string out = "\"";
    for (char c : raw) {
        if (c == '\\' || c == '"') out += '\\';
        if (c == '\n') {
            out += "\\n";
            continue;
        }
        if (c == '\r') {
            out += "\\r";
            continue;
        }
        if (c == '\t') {
            out += "\\t";
            continue;
        }
        out += c;
    }
    out += '"';
    return out;
}

// A shell command that takes far longer than the test: the cancel_goal needs the turn to
// still be running when the brake is pulled, and "ping -n 30" is Windows-only.
inline std::string slowCommand() {
#ifdef _WIN32
    return "cmd /c ping -n 30 127.0.0.1 >nul";
#else
    return "sleep 30";
#endif
}

// Delete one file, the way this platform spells it.
inline std::string deleteCommand(const std::string& path) {
#ifdef _WIN32
    return "del /q \"" + path + "\"";
#else
    return "rm -f '" + path + "'";
#endif
}

// How many times the assistant has spoken, i.e. which round this is. Every scripted
// fake in these files is "round 1 does this, round 2 does that".
inline size_t rounds(const std::vector<projv::TestMessage>& msgs) {
    size_t n = 0;
    for (const auto& m : msgs)
        if (m.role == "assistant") ++n;
    return n;
}

} // namespace ex
