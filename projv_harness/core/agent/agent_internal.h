// Shared by the four translation units agent.cpp was split into (design 11, P4).
//
// Nine string constants and four helpers are used from more than one of them, so
// they cannot stay file-local. The constants moved here verbatim; the helpers are
// still defined in agent.cpp and only declared here. A `constexpr` at namespace
// scope in a header has internal linkage, so every TU gets its own copy -- which
// is what a `static constexpr` meant in the single file.
#pragma once

#include "core/agent/agent.h"
#include "core/store/snapshot.h"

#include <cstddef>
#include <condition_variable>
#include <mutex>
#include <string>
#include <vector>

static constexpr const char* CONTEXT_WARNING_TEMPLATE =
    "Context is at ~%zuK/%zuK. Older turns are compacted automatically, so keep working: "
    "do not stop and do not cut the task down because of it. If you are mid-design, writing "
    "the current state to a file is cheaper than holding it in your head.";

static constexpr const char* ERROR_CONSECUTIVE_FAILURES =
    "Multiple tool calls failed in a row. That is a signal to change the approach, not to "
    "stop: find why they failed, then try a different route. Do not give a final answer yet.";

static constexpr const char* ERROR_STUCK_LOOP_PREFIX = "\xe2\x9a\xa0 [Auto-recovery] You called '";

static constexpr const char* ERROR_STUCK_LOOP_MIDDLE = "' repeatedly and it failed ";

static constexpr const char* ERROR_STUCK_LOOP_SUFFIX =
    " times.\n\nTool calls cleaned up, last result preserved. Continue differently.";

static constexpr const char* HTTP_RETRY_FAILED = "Error: API request failed after retry.\nError: ";

static constexpr const char* IMAGE_400_HINT =
    "\nHint: the current model may not support image input. Switch to a Flash "
    "model (F10) and resend, or send the message without @image paths.";

static constexpr const char* USER_REJECTED_PREFIX = "[User rejected the following tool call(s): ";

static constexpr const char* WS_VIOLATION_GUIDANCE_NO_WS = "(not set -- defaults to exe dir)";

static constexpr const char* SESSION_CLEARED = "Session cleared.";

static constexpr const char* WISH_SYSTEM_PREFIX = "[WISH] ";

// How often the turn thread may publish a status snapshot (design 01, 4.2.2).
// One frame at 60 Hz: a front-end cannot show more than that, and the publish is a
// copy of every string in the status -- hundreds per second is pure allocation.
static constexpr int64_t kStatusPublishIntervalMs = 16;

// At most n things at once -- the dispatch groups of one tool round. Lives here
// because the loop (agent_loop.cpp) and the fan-out tool both take a slot table.
class Slots {
  public:
    explicit Slots(int n) : free_(n < 1 ? 1 : n) {}
    void take() {
        std::unique_lock<std::mutex> lk(m_);
        cv_.wait(lk, [this] { return free_ > 0; });
        --free_;
    }
    void give() {
        {
            std::lock_guard<std::mutex> lk(m_);
            ++free_;
        }
        cv_.notify_one();
    }

  private:
    std::mutex m_;
    std::condition_variable cv_;
    int free_;
};

// The four helpers below are defined inline here (they were file-local in the
// single-file version, and two of them sat in an anonymous namespace), so every
// translation unit sees exactly one definition.

inline size_t estimateToolTokens(const std::vector<ToolDefinition>& defs) {
    size_t t = 0;
    for (const auto& d : defs) {
        t += Session::estimateTokens(d.name);
        t += Session::estimateTokens(d.description);
        t += Session::estimateTokens(d.inputSchemaJson);
        for (const auto& p : d.parameters) {
            t += Session::estimateTokens(p.name);
            t += Session::estimateTokens(p.type);
            t += Session::estimateTokens(p.description);
        }
    }
    return t;
}

inline std::string snapshotReportText(const char* cmd, const snapshot::Report& r) {
    if (r.needsForce) {
        return std::string("[Snapshot] Not executed: ") + std::to_string(r.skipped.size()) +
               " file(s) changed after that turn. Re-run " + cmd +
               (std::string(cmd) == "/undo" ? "!" : " <turn> confirm") +
               " to discard those changes as well.";
    }
    if (!r.error.empty()) return std::string("[Snapshot] Not executed: ") + r.error;

    std::string s = std::string("[Snapshot] Undid turn ") + std::to_string(r.turnSeq) + ": " +
                    std::to_string(r.restored.size()) + " restored, " +
                    std::to_string(r.removed.size()) + " removed";
    if (!r.skipped.empty()) s += ", " + std::to_string(r.skipped.size()) + " skipped";
    s += ".";
    if (!r.restored.empty() || !r.removed.empty()) {
        s += " Those edits no longer exist -- do not assume the files still contain them.\n";
        for (const std::string& p : r.restored)
            s += "  M " + p + "\n";
        for (const std::string& p : r.removed)
            s += "  D " + p + "\n";
    }
    return s;
}

inline std::string firstJsonValue(const std::string& json) {
    for (size_t i = 0; i + 1 < json.size(); ++i) {
        if (json[i] != ':' || json[i + 1] != '"') continue;
        std::string out;
        size_t j = i + 2;
        while (j < json.size() && json[j] != '"') {
            if (json[j] == '\\' && j + 1 < json.size()) {
                out += json[j + 1];
                j += 2;
                continue;
            }
            out += json[j++];
        }
        return out;
    }
    return json;
}

inline std::string oneLine(const std::string& in, size_t maxLen = 120) {
    std::string out;
    out.reserve(in.size());
    bool prevSpace = false;
    for (char ch : in) {
        const unsigned char c = static_cast<unsigned char>(ch);
        const bool space = (c < 0x20 || c == 0x7f);
        if (space) {
            if (!prevSpace && !out.empty()) out += ' ';
            prevSpace = true;
            continue;
        }
        prevSpace = false;
        out += ch;
        if (out.size() >= maxLen) break;
    }
    while (!out.empty() && out.back() == ' ')
        out.pop_back();
    return out;
}
