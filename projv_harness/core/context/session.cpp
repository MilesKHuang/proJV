#include "core/context/session.h"
#include "core/context/image_input.h"
#include "json.hpp"
#include "common/debug_log.h"
#include "core/context/token_estimate.h"
#include <algorithm>
#include <set>
#include <sstream>

// ============================================================================
// Truncation / compaction strings (moved from prompts.h)
// ============================================================================
static constexpr const char* CONTEXT_COMPACT_SUMMARY_FULL_PREFIX =
    "\xf0\x9f\x93\x8c [Earlier work, summarized: ";  // a bookmark, not an alarm

// The one place the compaction message is worded (design 02, sections 3.3 and 3.5).
// It is rebuilt by Session::loadMessages()'s caller after a restart, so it must not
// depend on anything the database does not keep -- in particular not on a count.
std::string Session::compactionMessage(const std::string& summary) {
    // A checkpoint, not a limit: the summary is how the earlier turns travel forward,
    // and there is ample room left to keep working. Worded that way on purpose -- the
    // previous wording ("do not treat it as tight") read as a caution and was honoured
    // as one, which is the opposite of useful.
    return std::string(CONTEXT_COMPACT_SUMMARY_FULL_PREFIX) +
           "a routine checkpoint, room to spare. Keep going.]\n\n" +
           summary;
}

// -- Vision: charge a flat per-image budget (deepseek docs: <=1024/image) --
size_t Session::estimateImageTokens(size_t imageCount) {
    // One constant, in image_input.h: a second 1024 here would silently drift.
    return image_input::imageTokens(imageCount);
}

// -- Vision: the request-side image budget (see session.h) --------------------
namespace {
// Replace one message's attachments with a text note naming what was dropped.
// A message that was nothing but an image must not end up with empty content:
// the API answers 400 and the model would see a blank turn instead of history.
void dropAttachments(Message& msg, size_t& dropped) {
    if (msg.images.empty()) return;

    std::string names;
    for (const auto& img : msg.images) {
        if (!names.empty()) names += ", ";
        names += img.path.empty() ? std::string("(path unknown)") : img.path;
    }
    dropped += msg.images.size();
    msg.images.clear();

    // Attachments are only legal on user messages; to_json() already drops them
    // everywhere else, so only a user message is rewritten here.
    if (msg.role != "user") return;
    if (!msg.content.empty()) msg.content += "\n";
    msg.content += "[image omitted from this request: " + names +
                   " -- already analyzed earlier in this conversation; call the image tool "
                   "again if it must be looked at]";
}
} // namespace

size_t Session::stripAllImages(std::vector<Message>& msgs) {
    size_t dropped = 0;
    for (auto& m : msgs)
        dropAttachments(m, dropped);
    return dropped;
}

size_t Session::stripOldImages(std::vector<Message>& msgs) {
    // Newest first: the first message still carrying attachments is the one the
    // model most recently saw (the user's paste, or the view_image round).
    size_t keep = msgs.size();
    for (size_t i = msgs.size(); i-- > 0;) {
        if (msgs[i].role == "user" && !msgs[i].images.empty()) {
            keep = i;
            break;
        }
    }

    size_t dropped = 0;
    for (size_t i = 0; i < msgs.size(); ++i) {
        if (i != keep) dropAttachments(msgs[i], dropped);
    }
    return dropped;
}

// -- Token estimation: see core/token_estimate.h (official 0.3 / 0.6 per char) --
size_t Session::estimateTokens(const std::string& text) {
    return estimateTokensForText(text);
}

// -- Prune session to fit within maxTokens context window --
void Session::pruneForContext(size_t maxTokens) {
    std::lock_guard<std::mutex> lock(mtx);

    // -- Helper: count current tokens --
    auto countTokens = [&]() -> size_t {
        size_t t = 0;
        for (const auto& msg : messages) {
            t += estimateTokens(msg.content);
            t += estimateTokens(msg.reasoningContent);
            t += estimateImageTokens(msg.images.size());
            for (const auto& tc : msg.toolCalls)
                t += estimateTokens(tc.name) + estimateTokens(tc.arguments);
        }
        return std::max<size_t>(t, 1);
    };

    size_t total = countTokens();

    if (total <= maxTokens) {
        debugLogf("[Session] Context OK: ~%zu tokens (limit %zu)", total, maxTokens);
        return;
    }

    size_t beforeMsgCount = messages.size();
    size_t beforeTokenCount = total;
    debugLogf("[Session] Context pruning: ~%zu tokens > %zu limit", total, maxTokens);

    // Track what gets pruned for the summary
    std::vector<std::string> truncatedToolNames;
    size_t truncatedUserTextCount = 0;
    size_t deletedMsgCount = 0;
    size_t deletedTokenCount = 0;

    // =============================================================
    // Step 1: Keep user & assistant intact - DO NOT TOUCH them
    // =============================================================

    // =============================================================
    // Step 2: Tool messages - keep last 10 full, older ones truncate
    // =============================================================
    {
        int totalToolMsgs = 0;
        for (const auto& msg : messages) {
            if (msg.role == "tool" || !msg.toolCalls.empty()) ++totalToolMsgs;
        }

        int toTruncate = totalToolMsgs - 10;
        size_t cutoffIdx = 0;

        if (toTruncate > 0) {
            int seen = 0;
            for (size_t i = 0; i < messages.size() && seen < toTruncate; ++i) {
                if (messages[i].role == "tool" || !messages[i].toolCalls.empty()) {
                    ++seen;
                    if (seen == toTruncate) cutoffIdx = i + 1;
                }
            }
        }

        for (size_t i = 0; i < cutoffIdx && i < messages.size(); ++i) {
            if (messages[i].role == "tool") {
                size_t before = estimateTokens(messages[i].content);
                if (!messages[i].name.empty() && truncatedToolNames.size() < 5) {
                    if (std::find(truncatedToolNames.begin(), truncatedToolNames.end(),
                                  messages[i].name) == truncatedToolNames.end())
                        truncatedToolNames.push_back(messages[i].name);
                }
                messages[i].content =
                    "[truncated " + std::to_string(messages[i].content.size()) + " bytes]";
                size_t after = estimateTokens(messages[i].content);
                total = total > (before - after) ? total - (before - after) : 1;
            }
        }
    }

    // =============================================================
    // Step 3: If still over, truncate old user/assistant text (keep last 5)
    // =============================================================
    {
        size_t systemCount = 0;
        while (systemCount < messages.size() && messages[systemCount].role == "system")
            ++systemCount;

        int totalTextMsgs = 0;
        for (const auto& msg : messages) {
            if (msg.role != "tool" && msg.toolCalls.empty() && msg.role != "system")
                ++totalTextMsgs;
        }

        int toTruncate = totalTextMsgs - 5;
        if (toTruncate > 0) {
            size_t cutoffIdx = 0;
            int seen = 0;
            for (size_t i = systemCount; i < messages.size() && seen < toTruncate; ++i) {
                if (messages[i].role != "tool" && messages[i].toolCalls.empty() &&
                    messages[i].role != "system") {
                    ++seen;
                    if (seen == toTruncate) cutoffIdx = i;
                }
            }
            for (size_t i = systemCount; i < cutoffIdx && i < messages.size(); ++i) {
                if (messages[i].role != "tool" && messages[i].toolCalls.empty() &&
                    messages[i].role != "system") {
                    size_t before = estimateTokens(messages[i].content);
                    if (before > 20) {
                        ++truncatedUserTextCount;
                        size_t byteSize = messages[i].content.size();
                        messages[i].content = "[Truncated: " + std::to_string(byteSize) + " bytes]";
                        size_t after = estimateTokens(messages[i].content);
                        total = total > (before - after) ? total - (before - after) : 1;
                    }
                }
            }
        }
    }

    // =============================================================
    // Step 4: If STILL over limit, delete oldest non-system messages
    // =============================================================
    if (total > maxTokens) {
        size_t systemCount = 0;
        while (systemCount < messages.size() && messages[systemCount].role == "system")
            ++systemCount;

        while (total > maxTokens && messages.size() > systemCount + 1) {
            size_t idx = systemCount;
            size_t removed = estimateTokens(messages[idx].content);
            int extraOrphans = 0;
            for (const auto& tc : messages[idx].toolCalls)
                removed += estimateTokens(tc.name) + estimateTokens(tc.arguments);
            // If deleting an assistant with tool_calls, also delete its orphaned
            // tool_result followers to prevent HTTP 400.
            if (!messages[idx].toolCalls.empty()) {
                while (idx + 1 < messages.size() && messages[idx + 1].role == "tool") {
                    removed += estimateTokens(messages[idx + 1].content);
                    messages.erase(messages.begin() + idx + 1);
                    ++extraOrphans;
                }
            }
            ++deletedMsgCount;
            deletedTokenCount += removed;
            messages.erase(messages.begin() + idx);
            total = total > removed ? total - removed : 1;
        }
    }

    // -- Build compact summary of what was pruned ----------------
    if (truncatedUserTextCount > 0 || deletedMsgCount > 0 || !truncatedToolNames.empty()) {
        std::string summary;
        summary += "[!] [Earlier work, summarized: ";
        if (deletedMsgCount > 0)
            summary += std::to_string(deletedMsgCount) + " old msgs deleted (" +
                       std::to_string(deletedTokenCount / 1000) + "K), ";
        if (truncatedUserTextCount > 0)
            summary += std::to_string(truncatedUserTextCount) + " text chunks shortened, ";
        if (!truncatedToolNames.empty()) {
            summary += "old tool results shortened: ";
            for (size_t i = 0; i < truncatedToolNames.size(); ++i) {
                if (i > 0) summary += ", ";
                summary += truncatedToolNames[i];
            }
            summary += " ";
        }
        if (summary.size() > 2 && summary.substr(summary.size() - 2) == ", ")
            summary.resize(summary.size() - 2);
        summary += "]";

        debugLogf("[Session] prune detail: %s", summary.c_str());
    }

    // Make the prune visible. The old code reported it to the log file and
    // nowhere else, so the model lost messages -- often the original
    // requirement -- with no trace in the conversation and no way to notice.
    if (deletedMsgCount > 0 || truncatedUserTextCount > 0) {
        std::string note = "[compacted: early " + std::to_string(deletedMsgCount) +
                           " message(s) omitted and " + std::to_string(truncatedUserTextCount) +
                           " shortened to fit the context window]";
        size_t sysCount = 0;
        while (sysCount < messages.size() && messages[sysCount].role == "system")
            ++sysCount;
        messages.insert(messages.begin() + static_cast<long>(sysCount), Message::System(note));
    }

    debugLogf("[Session] Pruned: %zu -> %zu msgs (%zuK -> %zuK tokens)", beforeMsgCount,
              messages.size(), beforeTokenCount / 1000, total / 1000);
}

// -- Basic accessors ----------------------------------------------------

void Session::addMessage(const Message& msg) {
    std::lock_guard<std::mutex> lock(mtx);
    messages.push_back(msg);
}

std::vector<Message> Session::getContextMessages() const {
    std::lock_guard<std::mutex> lock(mtx);
    return messages;
}

size_t Session::messageCount() const {
    std::lock_guard<std::mutex> lock(mtx);
    return messages.size();
}

void Session::loadMessages(std::vector<Message>&& msgs) {
    {
        std::lock_guard<std::mutex> lock(mtx);
        messages = std::move(msgs);
    } // release lock: repairOrphanedToolCalls() acquires mtx itself
    // Auto-repair: fix orphaned tool pairs after loading (prevents HTTP 400
    // from stale stored sessions where tool_call/tool_result pairs got
    // misaligned during a crash or interrupted write).
    repairOrphanedToolCalls();
    debugLogf("[Session] loadMessages: %zu messages (after repair)", messages.size());
}

void Session::clear() {
    std::lock_guard<std::mutex> lock(mtx);
    messages.clear();
}

void Session::popLastAssistant() {
    std::lock_guard<std::mutex> lock(mtx);
    if (!messages.empty() && messages.back().role == "assistant" &&
        messages.back().toolCalls.empty()) {
        messages.pop_back();
        debugLog("[Session] popLastAssistant: removed orphaned assistant message");
    }
}

void Session::clearLastToolCalls(const std::string& prefix) {
    std::lock_guard<std::mutex> lock(mtx);
    if (messages.empty()) return;
    auto& last = messages.back();
    if (last.toolCalls.empty()) return;

    std::string rejection = prefix;
    for (size_t i = 0; i < last.toolCalls.size(); ++i) {
        if (i > 0) rejection += ", ";
        rejection += last.toolCalls[i].name;
    }
    rejection += "]";
    if (!last.content.empty())
        last.content += "\n" + rejection;
    else
        last.content = rejection;
    last.toolCalls.clear();
    debugLogf("[Session] clearLastToolCalls: cleared %zu tool calls", last.toolCalls.size());
}

void Session::stripOrphanedToolCalls() {
    std::lock_guard<std::mutex> lock(mtx);
    size_t total = messages.size();
    for (auto it = messages.rbegin(); it != messages.rend(); ++it) {
        if (it->role == "assistant" && !it->toolCalls.empty()) {
            size_t msgIdx = total - 1 - std::distance(messages.rbegin(), it);
            std::string tcNames;
            for (const auto& tc : it->toolCalls) {
                if (!tcNames.empty()) tcNames += ", ";
                tcNames += tc.name + "(" + tc.id + ")";
            }
            debugLogf("[Session] stripOrphanedToolCalls: msg[%zu/%zu] role=assistant content=%zu "
                      "bytes, stripping %zu tool_calls: [%s]",
                      msgIdx, total, it->content.size(), it->toolCalls.size(), tcNames.c_str());

            if (it->content.empty()) {
                it->content = "[Tool calls stripped due to consecutive errors]";
            }
            it->toolCalls.clear();

            // Count trailing tool messages that will become orphans
            size_t orphanCount = 0;
            for (size_t j = msgIdx + 1; j < messages.size(); ++j) {
                if (messages[j].role == "tool")
                    ++orphanCount;
                else if (messages[j].role != "system")
                    break;
            }
            debugLogf("[Session] stripOrphanedToolCalls: %zu trailing tool msg(s) now orphaned "
                      "(msg[%zu]..)",
                      orphanCount, msgIdx + 1);
            break;
        }
    }
}

void Session::repairOrphanedToolCalls() {
    std::lock_guard<std::mutex> lock(mtx);

    size_t beforeCount = messages.size();
    debugLogf("[Session] repairOrphanedToolCalls: START with %zu messages", beforeCount);

    // Pass 1: fix orphaned tool_calls (assistant with tool_calls but missing results)
    size_t pass1Stripped = 0;
    for (size_t i = 0; i < messages.size(); ++i) {
        if (messages[i].role == "assistant" && !messages[i].toolCalls.empty()) {
            std::set<std::string> neededIds;
            for (const auto& tc : messages[i].toolCalls)
                if (!tc.id.empty()) neededIds.insert(tc.id);
            if (neededIds.empty()) continue;

            for (size_t j = i + 1; j < messages.size(); ++j) {
                if (messages[j].role == "tool" && !messages[j].toolCallId.empty()) {
                    neededIds.erase(messages[j].toolCallId);
                } else if (messages[j].role == "assistant") {
                    break;
                }
            }

            if (!neededIds.empty()) {
                debugLogWarnf(
                    "[Session] repair Pass1: stripping %zu orphaned tool_calls from msg[%zu] "
                    "(missing %zu tool results)",
                    messages[i].toolCalls.size(), i, neededIds.size());
                if (messages[i].content.empty()) {
                    messages[i].content = "[Tool calls repaired - results were missing]";
                }
                messages[i].toolCalls.clear();
                ++pass1Stripped;
            }
        }
    }
    debugLogf("[Session] repair Pass1: stripped %zu assistant tool_calls sets", pass1Stripped);

    // Pass 2: remove orphan tool results (tool messages with no preceding tool_calls)
    size_t pass2Removed = 0;
    for (auto it = messages.begin(); it != messages.end();) {
        if (it->role == "tool") {
            bool hasPrecedingToolCall = false;
            for (auto prev = messages.begin(); prev != it; ++prev) {
                if (prev->role == "assistant") {
                    for (const auto& tc : prev->toolCalls) {
                        if (!tc.id.empty() && tc.id == it->toolCallId) {
                            hasPrecedingToolCall = true;
                            break;
                        }
                    }
                    // Name fallback ONLY when toolCallId is empty (legacy tool msgs without IDs).
                    // If a toolCallId exists, it MUST match by ID -- never by name,
                    // because name-matching can wrongly link an orphan tool msg to
                    // an unrelated earlier assistant that happened to use the same tool.
                    if (!hasPrecedingToolCall && !it->name.empty() && it->toolCallId.empty()) {
                        for (const auto& tc : prev->toolCalls) {
                            if (tc.name == it->name) {
                                hasPrecedingToolCall = true;
                                debugLogf("[Session] repair Pass2: matched orphan tool by "
                                          "name='%s' to assistant with same tool",
                                          it->name.c_str());
                                break;
                            }
                        }
                    }
                }
                if (hasPrecedingToolCall) break;
            }
            if (!hasPrecedingToolCall) {
                std::string contentPreview =
                    it->content.size() > 80 ? it->content.substr(0, 80) + "..." : it->content;
                debugLogf("[Session] repair Pass2: removing orphan tool msg toolCallId='%s' "
                          "name='%s' content=%zu bytes: \"%s\"",
                          it->toolCallId.c_str(), it->name.c_str(), it->content.size(),
                          safeForLog(contentPreview).c_str());
                it = messages.erase(it);
                ++pass2Removed;
            } else {
                ++it;
            }
        } else {
            ++it;
        }
    }
    debugLogf("[Session] repair Pass2: removed %zu orphan tool messages", pass2Removed);

    // Final tally: count tool messages remaining
    size_t toolCount = 0;
    for (const auto& m : messages)
        if (m.role == "tool") ++toolCount;
    debugLogf(
        "[Session] repairOrphanedToolCalls: DONE %zu->%zu msgs (%zu removed), %zu tool msgs remain",
        beforeCount, messages.size(), beforeCount - messages.size(), toolCount);
}

void Session::validateToolCallPairs() const {
    std::lock_guard<std::mutex> lock(mtx);

    debugLogf(
        "[Session] validateToolCallPairs: scanning %zu messages for tool-call-pair violations",
        messages.size());

    size_t violations = 0;
    size_t toolCount = 0;

    for (size_t i = 0; i < messages.size(); ++i) {
        if (messages[i].role != "tool") continue;
        ++toolCount;

        // Find the nearest preceding assistant, then check for matching tool_calls
        bool found = false;
        for (size_t j = i; j > 0;) {
            --j;
            if (messages[j].role == "assistant") {
                if (!messages[j].toolCalls.empty()) {
                    for (const auto& tc : messages[j].toolCalls) {
                        if (!tc.id.empty() && !messages[i].toolCallId.empty() &&
                            tc.id == messages[i].toolCallId) {
                            found = true;
                            break;
                        }
                    }
                    if (!found && !messages[i].name.empty() && messages[i].toolCallId.empty()) {
                        for (const auto& tc : messages[j].toolCalls) {
                            if (tc.name == messages[i].name) {
                                found = true;
                                break;
                            }
                        }
                    }
                }
                break; // nearest assistant is the only one that matters
            } else if (messages[j].role == "tool") {
                continue; // skip over consecutive tool messages
            } else {
                break; // system/user/etc breaks the chain
            }
        }

        if (!found) {
            ++violations;
            std::string contentPreview = messages[i].content.size() > 100
                                             ? messages[i].content.substr(0, 100) + "..."
                                             : messages[i].content;
            LOG_F(WARNING,
                  "[Session] VIOLATION #%zu: msg[%zu] role=tool toolCallId='%s' name='%s' "
                  "content=%zu bytes: \"%s\"",
                  violations, i, messages[i].toolCallId.c_str(), messages[i].name.c_str(),
                  messages[i].content.size(), safeForLog(contentPreview).c_str());
        }
    }

    if (violations > 0) {
        LOG_F(ERROR,
              "[Session] validateToolCallPairs: *** %zu VIOLATION(S) *** in %zu messages (%zu tool "
              "msgs) -> HTTP 400 WILL OCCUR!",
              violations, messages.size(), toolCount);
    } else {
        debugLogf("[Session] validateToolCallPairs: ALL CLEAR - 0 violations in %zu messages (%zu "
                  "tool msgs)",
                  messages.size(), toolCount);
    }
}

// ============================================================================
// Compaction -- WorkingSet + semantic pinning + LLM summary
// ============================================================================

#include <regex>
#include <algorithm>
#include <cctype>

// -- path-like pattern: matches relative file paths in tool args and content --
static bool looksLikeFilePath(const std::string& s) {
    if (s.empty() || s.size() > 256) return false;
    // Must contain a dot extension or be a known root file
    if (s.find('.') == std::string::npos && s != "Makefile" && s != "CMakeLists.txt") return false;
    // No spaces, no control chars
    for (char c : s) {
        if (c <= 32 || c == '"' || c == '\'') return false;
    }
    return true;
}

Session::WorkingSet Session::deriveWorkingSet() const {
    WorkingSet ws;
    // Scan from most recent to oldest, collecting up to maxPaths
    auto msgs = getContextMessages();
    // Known tool argument keys that hold file paths
    static const std::vector<std::string> pathKeys = {"path",   "file", "old_path", "new_path",
                                                      "target", "cwd",  "paths",    "files"};

    for (size_t idx = msgs.size(); idx-- > 0;) {
        if (ws.filePaths.size() >= (size_t)ws.maxPaths) break;
        const auto& msg = msgs[idx];
        auto add = [&ws, idx](const std::string& p) {
            if (ws.filePaths.insert(p).second) ws.pathOrigin[p] = idx;
        };

        // 1) Extract from tool_call arguments (JSON parsing)
        for (const auto& tc : msg.toolCalls) {
            if (tc.arguments.empty()) continue;
            try {
                auto args = nlohmann::json::parse(tc.arguments);
                for (const auto& key : pathKeys) {
                    if (args.contains(key)) {
                        if (args[key].is_string()) {
                            std::string p = args[key].get<std::string>();
                            if (looksLikeFilePath(p)) add(p);
                        } else if (args[key].is_array()) {
                            for (const auto& item : args[key]) {
                                if (item.is_string()) {
                                    std::string p = item.get<std::string>();
                                    if (looksLikeFilePath(p)) add(p);
                                }
                            }
                        }
                    }
                }
            } catch (...) {
            }
        }

        // 2) Extract from content text (simple regex for path patterns)
        if (!msg.content.empty()) {
            std::regex pathRe(R"(([A-Za-z0-9._\-]+/)+[A-Za-z0-9._\-]+\.\w{1,8})");
            auto begin = std::sregex_iterator(msg.content.begin(), msg.content.end(), pathRe);
            auto end = std::sregex_iterator();
            for (auto i = begin; i != end && ws.filePaths.size() < (size_t)ws.maxPaths; ++i) {
                // A URL is not a file on this machine. Without this check every
                // web_search result (full of "site.com/path/page.html") put its own
                // URLs into the working set, then pinned itself by containing them,
                // and a conversation that was all search results had nothing left
                // that compaction was allowed to summarize.
                const size_t pos = static_cast<size_t>(i->position());
                const size_t len = static_cast<size_t>(i->length());
                if (pos >= 2 && msg.content[pos - 1] == '/' && msg.content[pos - 2] == '/')
                    continue; // scheme://host/... or //host/...
                const size_t slash = msg.content.find('/', pos);
                const size_t segEnd = slash == std::string::npos ? pos + len : slash;
                if (msg.content.substr(pos, segEnd - pos).find('.') != std::string::npos)
                    continue; // first segment has a dot: a host name, not a folder
                add(i->str());
            }
        }
    }
    debugLogf("[Session] deriveWorkingSet: found %zu file paths", ws.filePaths.size());
    return ws;
}

bool Session::shouldPinMessage(size_t msgIdx, const WorkingSet& ws) const {
    auto msgs = getContextMessages();
    if (msgIdx >= msgs.size()) return false;
    const auto& msg = msgs[msgIdx];

    std::string lower = msg.content;
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char c) { return (char)std::tolower(c); });

    // 1) Mentions a working-set file path. Never a path that this very message
    // introduced: the text a path was read out of is its source, not a reference.
    for (const auto& path : ws.filePaths) {
        if (msg.content.find(path) == std::string::npos) continue;
        const auto origin = ws.pathOrigin.find(path);
        if (origin != ws.pathOrigin.end() && msgIdx >= origin->second) continue;
        return true;
    }

    // 2) Contains error markers
    static const std::vector<std::string> errMarkers = {
        "error:",    "error ",      "failed",           "panic",
        "traceback", "stack trace", "assertion failed", "test failed"};
    for (const auto& m : errMarkers) {
        if (lower.find(m) != std::string::npos) return true;
    }

    // 3) Contains patch/diff markers
    static const std::vector<std::string> patchMarkers = {"diff --git", "+++ b/", "--- a/",
                                                          "```diff", "apply_patch"};
    for (const auto& m : patchMarkers) {
        if (lower.find(m) != std::string::npos) return true;
    }

    // 4) Mentions explicit TODO/checklist markers. A bare "todo" substring is
    // deliberately avoided: agent sessions use update_todo so often that the
    // bare match pins nearly every message and leaves nothing to summarize.
    if (lower.find("[todo") != std::string::npos || lower.find("todo:") != std::string::npos ||
        lower.find("checklist") != std::string::npos)
        return true;

    return false;
}

void Session::enforceToolCallPairs(CompactionPlan& plan) const {
    auto msgs = getContextMessages();
    // Build maps: tool_call_id -> message index
    std::map<std::string, size_t> callIdToIdx;
    std::map<std::string, size_t> resultIdToIdx;

    for (size_t i = 0; i < msgs.size(); ++i) {
        for (const auto& tc : msgs[i].toolCalls) {
            if (!tc.id.empty()) callIdToIdx[tc.id] = i;
        }
        if (!msgs[i].toolCallId.empty()) resultIdToIdx[msgs[i].toolCallId] = i;
    }

    // If a tool result is pinned, its call must also be pinned.
    // If a call is pinned, its result must also be pinned.
    std::set<size_t> pinned(plan.pinnedIndices.begin(), plan.pinnedIndices.end());
    bool changed = true;
    int maxIter = 10;
    while (changed && maxIter-- > 0) {
        changed = false;
        for (size_t idx : pinned) {
            // Is this a tool result?
            if (!msgs[idx].toolCallId.empty()) {
                auto it = callIdToIdx.find(msgs[idx].toolCallId);
                if (it != callIdToIdx.end() && pinned.insert(it->second).second) changed = true;
            }
            // Is this a call?
            for (const auto& tc : msgs[idx].toolCalls) {
                if (!tc.id.empty()) {
                    auto it = resultIdToIdx.find(tc.id);
                    if (it != resultIdToIdx.end() && pinned.insert(it->second).second)
                        changed = true;
                }
            }
        }
    }
    plan.pinnedIndices.assign(pinned.begin(), pinned.end());
}

Session::CompactionPlan Session::planCompaction(size_t keepRecent) const {
    auto msgs = getContextMessages();
    CompactionPlan plan;
    size_t n = msgs.size();
    if (n <= keepRecent) {
        // Not enough messages -- pin everything
        for (size_t i = 0; i < n; ++i)
            plan.pinnedIndices.push_back(i);
        return plan;
    }

    std::set<size_t> pinned;

    // 1) Pin the tail (most recent messages)
    for (size_t i = n - keepRecent; i < n; ++i)
        pinned.insert(i);

    // 1b) Pin the leading system block (system prompt / project context), but
    // deliberately do NOT pin a previous compaction summary: it must be fed
    // back into the summarizer so its content is merged into the new summary
    // instead of being silently dropped.
    size_t sysCount = 0;
    while (sysCount < n && msgs[sysCount].role == "system")
        ++sysCount;
    for (size_t i = 0; i < sysCount; ++i) {
        if (msgs[i].content.rfind(CONTEXT_COMPACT_SUMMARY_FULL_PREFIX, 0) == 0) continue;
        pinned.insert(i);
    }

    // 2) Derive working set from all messages, then pin semantically important ones
    WorkingSet ws = deriveWorkingSet();
    for (size_t i = 0; i < n - keepRecent; ++i) {
        if (shouldPinMessage(i, ws)) pinned.insert(i);
    }

    // 3) Enforce tool-call pairs
    plan.pinnedIndices.assign(pinned.begin(), pinned.end());
    enforceToolCallPairs(plan);
    pinned.insert(plan.pinnedIndices.begin(), plan.pinnedIndices.end());

    // 4) Ensure at least one user message is in pinned set (API requirement)
    bool hasUser = false;
    for (size_t idx : pinned) {
        if (idx < n && msgs[idx].role == "user") {
            hasUser = true;
            break;
        }
    }
    if (!hasUser) {
        for (size_t i = n; i > 0; --i) {
            if (msgs[i - 1].role == "user") {
                pinned.insert(i - 1);
                break;
            }
        }
    }

    // 4b) Previous compaction summaries must NEVER stay pinned. Change 1b
    // already skips them in the leading system block, but shouldPinMessage()
    // can still re-pin them because summaries usually contain file paths,
    // error markers, and TODO text. Drop them here so they are fed back into
    // the summarizer and merged, keeping exactly one summary message.
    for (auto it = pinned.begin(); it != pinned.end();) {
        if (*it < n && msgs[*it].role == "system" &&
            msgs[*it].content.rfind(CONTEXT_COMPACT_SUMMARY_FULL_PREFIX, 0) == 0)
            it = pinned.erase(it);
        else
            ++it;
    }

    // 5) Build summarize list from non-pinned indices
    plan.pinnedIndices.assign(pinned.begin(), pinned.end());
    for (size_t i = 0; i < n; ++i) {
        if (pinned.find(i) == pinned.end()) plan.summarizeIndices.push_back(i);
    }

    debugLogf("[Session] planCompaction: %zu msgs total -> %zu pinned, %zu to summarize", n,
              plan.pinnedIndices.size(), plan.summarizeIndices.size());
    return plan;
}

std::string Session::buildCompactionInput(const CompactionPlan& plan) const {
    auto msgs = getContextMessages();
    std::ostringstream out;

    for (size_t idx : plan.summarizeIndices) {
        if (idx >= msgs.size()) continue;
        const auto& msg = msgs[idx];
        out << "[" << msg.role << "]";
        if (!msg.name.empty()) out << " (" << msg.name << ")";
        // Vision: the image bytes are not part of the text summary, but the
        // FACT that the message carried images must survive compaction (the
        // DB keeps the paths, so the next request can still replay them).
        if (!msg.images.empty()) out << " [+" << msg.images.size() << " images]";
        out << ":\n";

        // Truncate long content. These caps were 2000 / 500 / 24000 characters,
        // which fed the compactor roughly 8K tokens -- a twentieth of the working
        // room between the checkpoint and the send ceiling. A bigger input buys a
        // summary of the same shape with far fewer "what was I doing" gaps.
        size_t maxLen = 4000;
        if (msg.role == "tool") maxLen = 2000;
        std::string text = msg.content;
        if (text.size() > maxLen) {
            text = text.substr(0, maxLen) + "\n... [truncated " +
                   std::to_string(text.size() - maxLen) + " bytes]";
        }
        out << text << "\n\n";

        // Tool calls: show name + args
        for (const auto& tc : msg.toolCalls) {
            std::string args = tc.arguments;
            if (args.size() > 500) args = args.substr(0, 500) + "...";
            out << "  [tool_call: " << tc.name << " " << args << "]\n";
        }

        if (out.tellp() > 96000) {
            out << "... (truncated at 96K chars)\n";
            break;
        }
    }
    return out.str();
}

int64_t Session::applyCompaction(const CompactionPlan& plan, const std::string& summary) {
    std::lock_guard<std::mutex> lock(mtx);

    if (plan.summarizeIndices.empty()) return 0;
    if (summary.empty()) return 0;

    // The cursor: the largest id among the rows about to be summarized. Pinned rows
    // are not in this list, so they stay after the cursor and are loaded again.
    int64_t cursor = 0;
    for (size_t idx : plan.summarizeIndices)
        if (idx < messages.size() && messages[idx].id > cursor) cursor = messages[idx].id;

    // Collect target indices in descending order (erase from back to front)
    std::vector<size_t> targets = plan.summarizeIndices;
    std::sort(targets.rbegin(), targets.rend());

    // Remove all target messages
    for (size_t idx : targets) {
        if (idx < messages.size()) messages.erase(messages.begin() + idx);
    }

    // Insert summary at a fixed position: right after all system messages.
    // This keeps the system prefix stable: the system block always occupies
    // indices [0, sysCount), and user/assistant/tool messages start at
    // sysCount.  Without this, the summary would be inserted at the old
    // position of the first compacted message, shifting everything after it
    // and breaking DeepSeek's KV prefix cache.
    size_t sysCount = 0;
    while (sysCount < messages.size() && messages[sysCount].role == "system")
        ++sysCount;
    size_t insertAt = sysCount;

    // Insert summary as system message (one wording, shared with the load path)
    messages.insert(messages.begin() + insertAt,
                    Message::System(compactionMessage(summary)));

    // Repair orphaned tool calls inline (no lock -- mtx is already held).
    // We cannot call repairOrphanedToolCalls() here because it tries to
    // lock mtx again, causing a double-lock (undefined behavior -> crash).
    // Compaction already enforces pairs via enforceToolCallPairs, so
    // orphaned pairs after compaction are rare; do a quick inline scan.
    {
        // Pass 1: strip orphaned tool_calls (assistant with tool_calls but no results)
        for (auto& m : messages) {
            if (m.role == "assistant" && !m.toolCalls.empty()) {
                bool hasResult = false;
                for (size_t j = 0; j < messages.size(); ++j) {
                    if (messages[j].role == "tool") {
                        for (const auto& tc : m.toolCalls) {
                            if (!tc.id.empty() && messages[j].toolCallId == tc.id) {
                                hasResult = true;
                                break;
                            }
                        }
                        if (hasResult) break;
                    }
                }
                if (!hasResult) {
                    if (m.content.empty()) m.content = "[Tool calls cleaned up]";
                    m.toolCalls.clear();
                }
            }
        }
        // Pass 2: remove orphan tool results (no preceding tool_calls)
        for (auto it = messages.begin(); it != messages.end();) {
            if (it->role == "tool" && !it->toolCallId.empty()) {
                bool found = false;
                for (auto prev = messages.begin(); prev != it; ++prev) {
                    if (prev->role == "assistant") {
                        for (const auto& tc : prev->toolCalls) {
                            if (!tc.id.empty() && tc.id == it->toolCallId) {
                                found = true;
                                break;
                            }
                        }
                        if (found) break;
                    }
                }
                if (!found)
                    it = messages.erase(it);
                else
                    ++it;
            } else {
                ++it;
            }
        }
    }

    debugLogf("[Session] Compaction applied: %zu msgs -> summary at index %zu", targets.size(),
              insertAt);
    // The header promises this value (session.h: "Returns the compaction CURSOR ...").
    // The function fell off its end without returning: with -O3 that is undefined
    // behaviour, and on arm64 the Android build took a SIGSEGV inside this function
    // (Agent::compactHistoryIfNeeded -> compactSession -> applyCompaction).
    return cursor;
}

// ============================================================================
// hasOrphanedTools -- O(n) quick detection, does NOT modify messages
// ============================================================================

bool Session::hasOrphanedTools() const {
    std::lock_guard<std::mutex> lock(mtx);

    // Scan: find any tool message without a matching preceding assistant
    for (size_t i = 0; i < messages.size(); ++i) {
        if (messages[i].role == "tool") {
            bool found = false;
            for (size_t j = i; j > 0;) {
                --j;
                if (messages[j].role == "assistant") {
                    if (!messages[j].toolCalls.empty()) {
                        for (const auto& tc : messages[j].toolCalls) {
                            if (!tc.id.empty() && !messages[i].toolCallId.empty() &&
                                tc.id == messages[i].toolCallId) {
                                found = true;
                                break;
                            }
                        }
                        if (!found && !messages[i].name.empty() && messages[i].toolCallId.empty()) {
                            for (const auto& tc : messages[j].toolCalls) {
                                if (tc.name == messages[i].name) {
                                    found = true;
                                    break;
                                }
                            }
                        }
                    }
                    break;
                } else if (messages[j].role == "tool") {
                    continue;
                } else {
                    break;
                }
            }
            if (!found) {
                debugLogf("[Session] hasOrphanedTools: found orphan tool msg[%zu] toolCallId='%s' "
                          "name='%s'",
                          i, messages[i].toolCallId.c_str(), messages[i].name.c_str());
                return true;
            }
        }
        // Also check: assistant with tool_calls but missing tool results
        if (messages[i].role == "assistant" && !messages[i].toolCalls.empty()) {
            for (const auto& tc : messages[i].toolCalls) {
                if (tc.id.empty()) continue;
                bool hasResult = false;
                for (size_t k = i + 1; k < messages.size(); ++k) {
                    if (messages[k].role == "tool" && messages[k].toolCallId == tc.id) {
                        hasResult = true;
                        break;
                    }
                    if (messages[k].role == "assistant") break;
                }
                if (!hasResult) {
                    debugLogf(
                        "[Session] hasOrphanedTools: msg[%zu] has tool_call '%s' with no result", i,
                        tc.name.c_str());
                    return true;
                }
            }
        }
    }
    return false;
}

// ============================================================================
// ContextBudget -- pressure level computation
// ============================================================================

Session::PressureLevel Session::ContextBudget::getPressure(size_t estimatedTokens) const {
    if (availableInput == 0) return PressureLevel::Low;
    double pct = 100.0 * static_cast<double>(estimatedTokens) / static_cast<double>(availableInput);
    if (pct >= criticalTrigger * 100.0) return PressureLevel::Critical;
    if (pct >= compactionTrigger * 100.0) return PressureLevel::High;
    if (pct >= 40.0) return PressureLevel::Medium;
    return PressureLevel::Low;
}

Session::ContextBudget Session::computeContextBudget(size_t windowTokens, size_t maxTokens) {
    ContextBudget budget;
    budget.windowTokens = windowTokens;
    budget.reservedOutput = (maxTokens > 0) ? maxTokens : 16384;
    budget.headroomTokens = 1024;
    // availableInput = window - maxOutputTokens - headroom, guaranteed >= 1024
    if (windowTokens > budget.reservedOutput + budget.headroomTokens) {
        budget.availableInput = windowTokens - budget.reservedOutput - budget.headroomTokens;
    } else {
        // Window too small for meaningful reserve -- set minimum
        budget.availableInput = windowTokens / 2;
    }
    return budget;
}

std::string sessionTitleFallback(const std::vector<Message>& messages) {
    for (const auto& m : messages) {
        if (m.role != "user") continue;
        std::string out;
        bool space = true;
        for (char ch : m.content) {
            const unsigned char c = static_cast<unsigned char>(ch);
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                if (!space) out.push_back(' ');
                space = true;
                continue;
            }
            out.push_back(ch);
            space = false;
        }
        while (!out.empty() && out.back() == ' ')
            out.pop_back();
        constexpr size_t kMaxTitleCp = 24;
        size_t n = 0, i = 0;
        while (i < out.size() && n < kMaxTitleCp) {
            ++i;
            while (i < out.size() && (static_cast<unsigned char>(out[i]) & 0xC0) == 0x80)
                ++i;
            ++n;
        }
        if (i < out.size()) out = out.substr(0, i) + "...";
        return out;
    }
    return std::string();
}
