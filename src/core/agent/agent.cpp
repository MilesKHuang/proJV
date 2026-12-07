#include "core/agent/agent.h"
#include "core/context/prompts.h"
#include "core/runtime/help_text.h"
#include "core/agent/wish_tool.h"
#include "json.hpp"
#include "common/debug_log.h"
#include "core/store/snapshot.h"
#include "core/tool/diff_capture.h"
#include <cstdio>
#include <algorithm>
#include <chrono>
#include "client/api_errors.h"
#include <ctime>
#include <filesystem>
#include <iterator>
#include <sstream>
#include <set>
#include <unordered_map>

// ============================================================================
// Templates & error strings
// ============================================================================
// Wording rule for this file: a system message may tell the model what is true
// and what to do next; it may never order it to stop. The old texts ("Keep
// responses very concise", "Give your final answer now. Do not use more tools")
// were read as "wrap up", and on a long task wrapping up is the one thing the
// user does not want (design 08.7 §1).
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
// /help is generated from the shared command table (core/help_text.h): the "/"
// menu, the F1 panel and this message must not be able to disagree. The old
// QUICK_HELP string was a second copy and had already lost /approval and
// /workspace.
static constexpr const char* SESSION_CLEARED = "Session cleared.";
static constexpr const char* WISH_SYSTEM_PREFIX = "[WISH] ";
// ============================================================================
// Agent
// ============================================================================

Agent::Agent(DeepSeekClient& client, ToolRegistry& tools) : client(client), toolRegistry(tools) {
    registerTodoTool(tools, &todoData, &todoMutex);
    registerWishTools(tools, &todoData, &todoMutex, &wish_, &wishMutex_);
    contextBudget = Session::computeContextBudget(effectiveContextWindow(), configMaxTokens);
}

Agent::~Agent() {
    cancel();
}

void Agent::addPersistedMessage(const Message& msg) {
    session.addMessage(msg);
    contextTokensDirty_ = true;
    if (storage && storage->isOpen()) {
        Message copy = msg;
        auto write = [st = storage, c = std::move(copy)]() mutable { st->insertMessage(c); };
        if (enqueueWrite)
            enqueueWrite(std::move(write));
        else
            write();
    }
}

void Agent::loadFromStorage() {
    if (!storage || !storage->isOpen()) return;
    session.loadMessages(storage->queryMessages(0));
    contextTokensDirty_ = true;
}

// ========== Lifecycle: startTurn + run ==========

void Agent::startTurn(const std::string& text, std::vector<ImageAttachment> images) {
    debugLogf("[Agent] startTurn: \"%s\" (%zu image(s))", truncateForLog(text, 200).c_str(),
              images.size());
    if (phase_.load() != AgentPhase::Idle) {
        cancel();
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    if (ensureStorage) ensureStorage();
    {
        std::lock_guard<std::mutex> lk(todoMutex);
        todoData.incomingUserPrompt = text;
    }
    cancelRequested_.store(false, std::memory_order_release);
    // Persist the user message synchronously (main thread) so the frontend can
    // display it immediately on the next redraw, instead of waiting for the
    // background agent thread's run() to reach it.
    Message msg = Message::User(text);
    msg.images = std::move(images);
    addPersistedMessage(msg);
    approvalDone_ = false;
}

// --- Phase bookkeeping -----------------------------------------------------
namespace {
// The first JSON string value in `json` -- for a shell tool that is the
// command, which is exactly what a host terminal should show next to
// "waiting for approval". Falls back to the raw head of the arguments.
std::string firstJsonValue(const std::string& json) {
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

// Single line, control characters flattened, hard cap. Hosts show this in a
// tab or a notification body, never in a multi-line box.
std::string oneLine(const std::string& in, size_t maxLen = 120) {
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
// One message for both readers: the user sees what happened, and the model is
// told in plain words that the files it edited are gone. Without that sentence
// the next reply still talks about the reverted edits.
static std::string snapshotReportText(const char* cmd, const snapshot::Report& r) {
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

} // namespace

std::string Agent::sessionId() const {
    if (storage) {
        const std::string id = storage->sessionId();
        if (!id.empty()) return id;
    }
    // No database yet (lazy creation): one stable id per process, so /undo
    // still works inside this run.
    static const std::string fallback = [] {
        const std::time_t t = std::time(nullptr);
        std::tm tm{};
#ifdef _WIN32
        localtime_s(&tm, &t);
#else
        localtime_r(&t, &tm);
#endif
        char buf[40];
        std::strftime(buf, sizeof(buf), "session_%Y%m%d_%H%M%S", &tm);
        return std::string(buf);
    }();
    return fallback;
}

std::string Agent::approvalSummary() const {
    std::lock_guard<std::mutex> lk(approvalMutex_);
    if (!pendingApproval_) return "approval needed";
    const ToolCall& c = *pendingApproval_;
    std::string detail = oneLine(firstJsonValue(c.arguments), 80);
    std::string s = "approve " + c.name;
    if (!detail.empty()) s += ": " + detail;
    return oneLine(s, 120);
}

std::optional<ToolCall> Agent::pendingApproval() const {
    std::lock_guard<std::mutex> lk(approvalMutex_);
    return pendingApproval_;
}

void Agent::setPhase(AgentPhase p, const std::string& msgIn) {
    phase_.store(p);
    if (!phaseCallback_) return;
    std::string msg = msgIn;
    if (msg.empty()) {
        switch (p) {
        case AgentPhase::Streaming:
            msg = "thinking";
            break;
        case AgentPhase::ExecutingTools: {
            std::lock_guard<std::mutex> lk(snapshotMutex_);
            msg = status_.currentToolName.empty() ? "tool" : ("tool: " + status_.currentToolName);
            break;
        }
        case AgentPhase::AwaitApproval:
            msg = approvalSummary();
            break;
        case AgentPhase::Error: {
            std::lock_guard<std::mutex> lk(snapshotMutex_);
            std::string e = status_.errorMessage;
            const size_t nl = e.find('\n');
            if (nl != std::string::npos) e = e.substr(0, nl);
            msg = e.empty() ? "error" : oneLine(e);
            break;
        }
        case AgentPhase::Idle:
            msg = "turn finished";
            break;
        }
    }
    phaseCallback_(p, msg);
}

void Agent::run() {
    debugLog("[Agent] run: BEGIN");

    // Snapshot turn: the baseline for /undo. Non-fatal by design -- a
    // read-only store or an oversized workspace switches undo off, it never
    // blocks the turn.
    std::string snapErr;
    const int snapSeq = snapshot::beginTurn(snapshotStore_, sessionId(), snapErr);
    if (snapSeq < 0 && !snapErr.empty())
        debugLogInfof("[Agent] snapshots off: %s", snapErr.c_str());

    // One-shot nudge for this turn (e.g. "the skill finished, report it").
    // Persisted as a System message: invisible in the chat bubble list, present
    // in the context for every request of this turn (retries included).
    if (!turnNudge_.empty()) {
        addPersistedMessage(Message::System(turnNudge_));
        turnNudge_.clear();
    }

    if (compactRequested_.exchange(false)) {
        setPhase(AgentPhase::Streaming);
        updateSnapshot();
        size_t before = getEstimatedContextTokens();
        debugLogf("[Compact] request: before=%zu tokens, %zu msgs", before, session.messageCount());
        const CompactionResult cr = doCompaction(true);
        size_t after = getEstimatedContextTokens();
        debugLogf("[Compact] request: after=%zu tokens, %zu msgs", after, session.messageCount());
        // Report what actually happened. This used to print "Compressed / Saved: 0"
        // whenever the summariser call failed, which reads like a successful no-op
        // and hides the network error that caused it.
        if (cr == CompactionResult::Done) {
            addPersistedMessage(Message::Assistant("### Compressed\n\n"
                                                   "**Before:** ~" +
                                                   std::to_string(before) +
                                                   " tok\n"
                                                   "**After:** ~" +
                                                   std::to_string(after) +
                                                   " tok\n"
                                                   "**Saved:** ~" +
                                                   std::to_string(before > after ? before - after : 0) +
                                                   " tok\n"));
        } else if (cr == CompactionResult::Skipped) {
            addPersistedMessage(Message::Assistant(
                "### Compression skipped\n\nThere was nothing to compress: the session is too "
                "short, or every message is pinned (the recent turns, and the files in the "
                "working set). History untouched.\n"));
        } else {
            addPersistedMessage(Message::Assistant(
                "### Compression failed\n\nThe summariser call did not come back -- a network or "
                "HTTP error, or an empty/too-short summary. History is intact: nothing was "
                "dropped. Try /compress again later, or /clear to start fresh.\n"));
        }
        setPhase(AgentPhase::Idle);
    } else {
        checkContextWarning();
        reasoningLengthRetries_ = 0;
        setPhase(AgentPhase::Streaming);
        updateSnapshot();
    }

    while (phase_ != AgentPhase::Idle && !cancelRequested_.load()) {
        switch (phase_.load()) {

        case AgentPhase::Streaming: {
            updateSnapshot();
            ChatRequest req = buildChatRequest();
            currentContent_.clear();
            currentReasoning_.clear();
            currentToolCalls_.clear();
            streamFinished_ = false;
            streamError_ = false;
            streamErrorMsg_.clear();
            lastFinishReason_.clear();
            streamPromptTokens_ = streamCompletionTokens_ = 0;

            // The send-time gate: one place decides whether this request may go
            // out, and it is the same place on every path (first send, retry,
            // overflow recovery). Nothing below re-checks.
            if (!ensureRequestFits(req)) {
                setPhase(AgentPhase::Idle);
                break;
            }

            bool ok = client.streamBlocking(req, makeCallbacks());
            if (cancelRequested_.load()) break;

            if (!ok || streamError_) {
                std::string err = streamError_ ? streamErrorMsg_ : "stream failed";
                int status = api_errors::statusOf(err);
                // Only a 400 (the server refused the body as sent) and a 413 (the
                // gateway's size limit) can be fixed by changing the request. A 401,
                // a 402 and a 429 are facts about the key, the balance and the rate:
                // answering those with three compactions burns four requests and
                // hides the reason. The old test was err.find("HTTP 4"), which caught
                // all of them, and err.find("token"), which caught "invalid token".
                if (status == 400 || status == 413) {
                    static constexpr int MAX_HTTP_RETRIES = 3;
                    int httpRetry = 0;
                    bool refusedToSend = false;
                    while (httpRetry < MAX_HTTP_RETRIES) {
                        ++httpRetry;
                        // A 413 and a 400 that names the size are the same fact:
                        // the request as sent is too big. DeepSeek reports an
                        // over-long prompt as 413 ("request body too large"), so the
                        // status code itself is a signal -- this path must shrink,
                        // not resend the same bytes and hope.
                        if (status == 413 || api_errors::isContextOverflow(err)) {
                            // The overflow body prints the real window. When it is
                            // smaller than the one we assumed, adopt it: otherwise
                            // every long turn fails the same way. No config, no guess.
                            const size_t apiWindow = api_errors::windowFrom(err);
                            if (apiWindow > 0 && apiWindow < effectiveContextWindow()) {
                                debugLogWarnf("[Context] API window %zu < assumed %zu: adopting",
                                              apiWindow, effectiveContextWindow());
                                configContextWindow = apiWindow;
                                contextBudget = Session::computeContextBudget(
                                    effectiveContextWindow(), configMaxTokens);
                                contextTokensDirty_ = true;
                                checkpointSent_ = false;
                            }
                            emergencyShrink();
                        } else {
                            // A malformed body is our bug; an orphaned tool pair is
                            // the usual cause. One repair pass can fix that, and
                            // compaction would only throw history away.
                            repairSession();
                        }
                        req = buildChatRequest();
                        // 413 = the body is over the gateway's 48 MiB limit. The
                        // image budget above makes that nearly impossible, so this
                        // is the belt: one attempt with every attachment replaced by
                        // a note. The text history is untouched -- that is what keeps
                        // the in-flight edit alive instead of losing the turn.
                        if (status == 413) {
                            const size_t n = Session::stripAllImages(req.messages);
                            debugLogWarnf(
                                "[Image] HTTP 413: retrying with %zu attachment(s) dropped", n);
                        }
                        currentContent_.clear();
                        currentReasoning_.clear();
                        currentToolCalls_.clear();
                        streamFinished_ = false;
                        streamError_ = false;
                        streamErrorMsg_.clear();
                        streamPromptTokens_ = streamCompletionTokens_ = 0;
                        // The recovery above changed the history, so the gate runs
                        // again: a request we know is over the ceiling is never sent.
                        if (!ensureRequestFits(req)) {
                            refusedToSend = true;
                            break;
                        }
                        ok = client.streamBlocking(req, makeCallbacks());
                        if (cancelRequested_.load()) break;
                        if (ok && !streamError_) break;
                        err = streamError_ ? streamErrorMsg_ : "stream failed";
                        status = api_errors::statusOf(err);
                        if (status != 400 && status != 413) break;
                    }
                    if (cancelRequested_.load()) break; // bail out cleanly on cancel
                    if (refusedToSend || !ok || streamError_) {
                        session.popLastAssistant();
                        std::string failMsg;
                        if (refusedToSend) {
                            failMsg =
                                "Error: the context is still over the send limit after "
                                "compression, so this turn was not sent. Nothing was lost -- "
                                "the history is intact. Retry with /compress, or start a new "
                                "session (/clear).";
                        } else {
                            failMsg = std::string(HTTP_RETRY_FAILED) + err;
                            // Vision: a 400 is the usual symptom of sending images to
                            // a model that does not accept them.
                            if (status == 400) {
                                bool hasImages = false;
                                for (const auto& m : session.getContextMessages())
                                    if (!m.images.empty()) {
                                        hasImages = true;
                                        break;
                                    }
                                if (hasImages) failMsg += IMAGE_400_HINT;
                            } else if (status == 413) {
                                // The fuse already dropped every attachment, so the
                                // text is what is too big: only a new session can
                                // recover.
                                failMsg +=
                                    "\nHint: the request body is over the 48 MiB gateway limit "
                                    "even with every image dropped. Start a new session "
                                    "(/clear) -- this history cannot shrink any further.";
                            }
                        }
                        addPersistedMessage(Message::Assistant(failMsg));
                        turnFailed_ = true;
                        turnError_ = failMsg;
                        setPhase(AgentPhase::Idle);
                        break;
                    }
                } else {
                    // Error text first: the phase callback reads status_.errorMessage
                    // to build the one-line report for the host terminal.
                    {
                        std::lock_guard<std::mutex> lk(snapshotMutex_);
                        status_.errorMessage = err;
                    }
                    turnFailed_ = true;
                    turnError_ = err;
                    setPhase(AgentPhase::Error);
                    break;
                }
            }
            if (cancelRequested_.load()) break;

            if (streamPromptTokens_ > 0 || streamCompletionTokens_ > 0) {
                if (onTokenUsage) onTokenUsage(streamPromptTokens_, streamCompletionTokens_);
            }

            if (!currentToolCalls_.empty()) {
                {
                    Message asst = Message::Assistant(currentContent_);
                    asst.toolCalls = currentToolCalls_;
                    asst.reasoningContent = currentReasoning_;
                    addPersistedMessage(asst);
                }
                pendingToolCalls_ = std::move(currentToolCalls_);
                toolIndex_ = 0;
                toolResults_.clear();

                setPhase(AgentPhase::ExecutingTools);
                updateSnapshot();
            } else if (!currentContent_.empty()) {
                Message asst = Message::Assistant(currentContent_);
                asst.reasoningContent = currentReasoning_;
                addPersistedMessage(asst);
                setPhase(AgentPhase::Idle);
                updateSnapshot();
            } else if (!currentReasoning_.empty()) {
                // Stream finished with reasoning but no content.
                bool hitLength = (lastFinishReason_.find("length") != std::string::npos);
                if (hitLength && reasoningLengthRetries_ < 2 && !cancelRequested_.load()) {
                    // Reasoning consumed the whole output budget (max_tokens),
                    // so no final answer was generated. Retry with a bigger
                    // budget and an explicit instruction to stop over-thinking.
                    ++reasoningLengthRetries_;
                    // Never shrink the budget on a retry: the old
                    // min(x*2, 65536) left the 65536 default unchanged and cut a
                    // larger configured value in half.
                    const int doubled = (configMaxTokens > kMaxOutputTokens / 2)
                                            ? kMaxOutputTokens
                                            : configMaxTokens * 2;
                    configMaxTokens = std::max(configMaxTokens, doubled);
                    addPersistedMessage(Message::System(
                        "[Auto-recovery] Reasoning consumed the entire output budget "
                        "(finish_reason=length) and no answer was produced. Act in this "
                        "message: call the tool that makes progress, or give the final answer. "
                        "Keep the thinking to a few lines -- do not re-plan the same step."));
                    setPhase(AgentPhase::Streaming);
                    updateSnapshot();
                    break;
                }
                // Save reasoning so the user can see what happened,
                // and add a visible placeholder so the UI doesn't
                // silently jump to Idle.
                Message asst =
                    Message::Assistant("[Stream ended after reasoning - no response generated]");
                asst.reasoningContent = currentReasoning_;
                addPersistedMessage(asst);
                setPhase(AgentPhase::Idle);
                updateSnapshot();
            } else {
                setPhase(AgentPhase::Idle);
                updateSnapshot();
            }
            break;
        }

        case AgentPhase::ExecutingTools: {
            updateSnapshot();
            bool wasCancelled = false;
            bool wasRejected = false;
            while (toolIndex_ < (int)pendingToolCalls_.size()) {
                if (cancelRequested_.load()) {
                    wasCancelled = true;
                    break;
                }
                auto& call = pendingToolCalls_[toolIndex_];
                {
                    std::lock_guard<std::mutex> lk(snapshotMutex_);
                    status_.toolProgressCurrent = toolIndex_ + 1;
                    status_.toolProgressTotal = (int)pendingToolCalls_.size();
                    status_.currentToolName = call.name;
                    status_.state = AgentState::ExecutingTool;
                }
                // Policy runs per call, not per batch: "allow this command" is
                // granted for one exact command text, so each call has to be
                // looked at on its own. A red line is refused without asking.
                const std::string command = commandOf(call);
                const delete_guard::Verdict verdict = call.name == "exec_shell"
                                                          ? evaluateCommandPolicy(command)
                                                          : delete_guard::Verdict{};
                if (verdict.decision == delete_guard::Decision::Deny) {
                    debugLogWarnf("[Agent] policy denied %s: %s", call.name.c_str(),
                                  verdict.reason.c_str());
                    ToolResult blocked;
                    blocked.toolCallId = call.id;
                    blocked.name = call.name;
                    blocked.content = "Error: blocked by policy: " + verdict.reason;
                    blocked.isError = true;
                    toolResults_.push_back(blocked);
                    ++toolIndex_;
                    continue;
                }
                if (policyNeedsApproval(verdict, command)) {
                    const bool granted = awaitApproval(call);
                    if (cancelRequested_.load()) {
                        wasCancelled = true;
                        break;
                    }
                    if (!granted) {
                        // Same semantics as before: the whole batch is dropped
                        // and the model is told, then the turn continues.
                        toolResults_.clear();
                        pendingToolCalls_.clear();
                        session.clearLastToolCalls(USER_REJECTED_PREFIX);
                        setPhase(AgentPhase::Streaming);
                        updateSnapshot();
                        wasRejected = true;
                        break;
                    }
                }
                // Per-tool report ("tool: read_file") -- the host can show which
                // tool is running instead of a generic "working".
                setPhase(AgentPhase::ExecutingTools, "tool: " + call.name);
                ToolResult r = executeTool(call);
                toolResults_.push_back(r);
                ++toolIndex_;
                if (r.isCancelled) {
                    wasCancelled = true;
                    break;
                }
            }
            if (wasRejected) break;
            if (cancelRequested_.load() || wasCancelled) {
                session.stripOrphanedToolCalls();
                break;
            }
            // Add results to session
            bool hasWV = false;
            std::string wvDetails;
            for (auto& r : toolResults_) {
                auto p = r.content.find("__WORKSPACE_VIOLATION__:");
                if (p != std::string::npos) {
                    hasWV = true;
                    std::string d = r.content.substr(p + 23);
                    auto s = d.find_first_not_of(" \t\n\r");
                    if (s != std::string::npos) d = d.substr(s);
                    wvDetails += "  - " + r.name + " -> " + d + "\n";
                }
                // The 4-argument factory does not know about the display-only
                // diff, so it is attached here; dropping it would break the
                // bubble silently and no tool-level test would notice.
                Message toolMsg = Message::Tool(r.toolCallId, r.name, r.content, r.isError);
                toolMsg.diff = r.diff;
                toolMsg.durationMs = r.durationMs;
                addPersistedMessage(toolMsg);
            }
            if (hasWV) {
                addPersistedMessage(Message::System(
                    std::string("[!] Workspace restriction: Outside workspace.\n\n") + wvDetails +
                    "\nCurrent workspace: " +
                    (workspacePath_.empty() ? WS_VIOLATION_GUIDANCE_NO_WS : workspacePath_)));
            }

            // A tool may ask to end the turn here (run_skill). Tool results are
            // already written, so the assistant(tool_calls) -> tool pairing is
            // intact; stopping before the next request keeps the model out of
            // the skill phase entirely.
            if (toolRegistry.consumeTurnEndRequest()) {
                debugLog("[Agent] turn end requested by a tool -- stopping after this round");
                pendingToolCalls_.clear();
                toolResults_.clear();
                setPhase(AgentPhase::Idle);
                updateSnapshot();
                break;
            }
            // Error detection
            int consec = 0;
            for (auto it = toolResults_.rbegin(); it != toolResults_.rend(); ++it) {
                if (it->isError)
                    ++consec;
                else
                    break;
            }
            // Stuck-loop detection: two failures in a row are already the signal, so
            // there is no counter to wait for. The message names the tool that keeps
            // failing, which is the actionable part.
            if (consec >= 2) {
                std::unordered_map<std::string, int> fcnt;
                for (auto& r : toolResults_)
                    if (r.isError) fcnt[r.name]++;
                int mr = 0;
                std::string wt;
                for (auto& [n, c] : fcnt)
                    if (c > mr) {
                        mr = c;
                        wt = n;
                    }
                session.stripOrphanedToolCalls();
                if (mr >= 2)
                    addPersistedMessage(Message::System(
                        std::string(ERROR_STUCK_LOOP_PREFIX) + wt + ERROR_STUCK_LOOP_MIDDLE +
                        std::to_string(mr) + ERROR_STUCK_LOOP_SUFFIX));
                else
                    addPersistedMessage(Message::System(ERROR_CONSECUTIVE_FAILURES));
                setPhase(AgentPhase::Streaming);
                pendingToolCalls_.clear();
                toolResults_.clear();
                updateSnapshot();
                break;
            }
            // No compaction here: the send-time gate (ensureRequestFits) owns
            // both thresholds now, so a tool round cannot shrink the history
            // behind the back of the request that was just measured.
            repairSession();
            session.validateToolCallPairs();
            pendingToolCalls_.clear();
            toolResults_.clear();
            setPhase(AgentPhase::Streaming);
            updateSnapshot();
            break;
        }

        case AgentPhase::AwaitApproval:
        case AgentPhase::Error:
            setPhase(AgentPhase::Idle);
            updateSnapshot();
            break;
        }
    }
    setPhase(AgentPhase::Idle);
    {
        std::lock_guard<std::mutex> lk(snapshotMutex_);
        status_.state = AgentState::Idle;
        status_.statusMessage = "Ready";
        status_.streamingText.clear();
        status_.reasoningText.clear();
        status_.toolProgressCurrent = status_.toolProgressTotal = 0;
        status_.currentToolName.clear();
    }
    if (snapSeq >= 0) {
        std::string endErr;
        if (!snapshot::endTurn(snapshotStore_, snapSeq, endErr))
            debugLogWarnf("[Agent] snapshot end failed: %s", endErr.c_str());
    }
    debugLog("[Agent] run: END");
}

// ========== Public API ==========

void Agent::approveTool(int action) {
    std::string toPersist;
    {
        std::lock_guard<std::mutex> lk(approvalMutex_);
        // "Always" binds to the exact command text of the call on screen, and is
        // refused in Strict mode: that mode exists so nothing can be remembered.
        if (action == 2 && pendingApproval_ && approvalMode() != ApprovalMode::Strict) {
            const std::string cmd = commandOf(*pendingApproval_);
            if (!cmd.empty() && std::find(grants_.begin(), grants_.end(), cmd) == grants_.end()) {
                grants_.push_back(cmd);
                toPersist = cmd;
            }
        }
        approvalAction_ = action;
        approvalDone_ = true;
        approvalGranted_ = (action != 0);
    }
    // Outside the lock: the callback writes config.toml, which must never run while
    // the agent thread is waiting on approvalMutex_.
    if (!toPersist.empty() && onGrantPersist) onGrantPersist(toPersist);
    approvalCv_.notify_one();
}

void Agent::cancel() {
    cancelRequested_.store(true, std::memory_order_release);
    client.cancel();
    toolRegistry.cancelAll();
    {
        std::lock_guard<std::mutex> lk(approvalMutex_);
        approvalDone_ = true;
        approvalGranted_ = false;
    }
    approvalCv_.notify_one();
}

void Agent::newTurn() {
    cancelRequested_.store(false, std::memory_order_release);    toolRegistry.resetCancel();
    turnFailed_ = false;
    turnError_.clear();
    // Defensive: a turn-end request raised by a tool must never leak into the
    // next turn (e.g. the turn was cancelled before it could be honoured).
    (void)toolRegistry.consumeTurnEndRequest();
    {
        std::lock_guard<std::mutex> lk(approvalMutex_);
        approvalDone_ = false;
        approvalGranted_ = false;
    }
    currentToolCalls_.clear();
    pendingToolCalls_.clear();
    toolResults_.clear();
    currentContent_.clear();
    currentReasoning_.clear();
}

bool Agent::isCancelling() const {
    return cancelRequested_.load(std::memory_order_acquire);
}

AgentStatus Agent::getStatus() const {    std::lock_guard<std::mutex> lk(snapshotMutex_);
    AgentStatus out = status_;
    // Read outside the snapshot lock's scope in spirit: the flag is atomic and the
    // status line wants the freshest value, not the one from the last update.
    out.cancelling = cancelRequested_.load(std::memory_order_acquire);
    return out;
}

void Agent::clearSession() {
    cancel();
    session.clear();
    contextTokensDirty_ = true;
    {
        std::lock_guard<std::mutex> lk(wishMutex_);
        // /clear ends the wish but keeps nothing: the TODO is reset below with the
        // rest of the session state.
        wish_.clear();
    }
    {
        std::lock_guard<std::mutex> lk(approvalMutex_);
        // Grants are policy, not session state: they live in config.toml now, so
        // /clear must not silently revoke what the user allowed forever.
        pendingApproval_.reset();
    }
    setPhase(AgentPhase::Idle);
    {
        // R2: new session must not carry over overview/TODO/user-request context.
        // Previously only the message session was cleared; todoData survived and
        // kept injecting [OVERVIEW]/[TODO]/[USER REQUEST] system messages via
        // buildChatRequest(). Reset it here so new chat / open dialog / /clear
        // all start with a clean todo state.
        std::lock_guard<std::mutex> lk(todoMutex);
        todoData = TodoData{};
    }
    {
        std::lock_guard<std::mutex> lk(snapshotMutex_);
        status_.state = AgentState::Idle;
        status_.statusMessage = "Ready";
        status_.streamingText.clear();
        status_.reasoningText.clear();
        status_.toolProgressCurrent = status_.toolProgressTotal = 0;
        status_.currentToolName.clear();
    }
}

bool Agent::replaceEnvironmentBlock(const std::string& text) {
    const std::string marker = "[ENVIRONMENT]";
    auto msgs = session.getContextMessages();
    for (auto& msg : msgs) {
        if (msg.role != "system") continue;
        if (msg.content.compare(0, marker.size(), marker) != 0) continue;
        if (msg.content == text) return true; // nothing moved: keep the bytes
        msg.content = text;
        session.loadMessages(std::move(msgs));
        contextTokensDirty_ = true;
        return true;
    }
    return false;
}

void Agent::replaceSystemPrompt(const std::string& newPrompt) {
    systemPrompt_ = newPrompt;
    reloadAllowedTools();

    auto msgs = session.getContextMessages();
    for (auto& msg : msgs) {
        if (msg.role == "system") {
            msg.content = newPrompt;
            session.loadMessages(std::move(msgs));
            contextTokensDirty_ = true;
            return;
        }
    }
    // No existing system message -- add one (shouldn't normally happen)
    addPersistedMessage(Message::System(newPrompt));
}

void Agent::updateSnapshot() {
    std::lock_guard<std::mutex> lk(snapshotMutex_);
    switch (phase_.load()) {
    case AgentPhase::Idle:
        status_.state = AgentState::Idle;
        break;
    case AgentPhase::Streaming:
        status_.state = AgentState::Thinking;
        break;
    case AgentPhase::ExecutingTools:
        status_.state = AgentState::ExecutingTool;
        break;
    case AgentPhase::AwaitApproval:
        status_.state = AgentState::AwaitingApproval;
        break;
    case AgentPhase::Error:
        status_.state = AgentState::Error;
        break;
    }
}

// ========== Streaming callbacks ==========

StreamCallbacks Agent::makeCallbacks() {
    StreamCallbacks cb;
    Agent* self = this;
    auto batchCnt = std::make_shared<int>(0);
    // R1: flush every token so the TUI streams reasoning/content in real time.
    // (Legacy batched by 16 to reduce mutex contention; the UI reads the
    // snapshot at most once per frame, far slower than token arrival.)
    static constexpr int BATCH_INTERVAL = 1;
    cb.onText = [self, batchCnt](const std::string& t) {
        self->currentContent_ += t;
        if (self->onDelta) self->onDelta(t, false);
        if (++(*batchCnt) % BATCH_INTERVAL == 0) {
            {
                std::lock_guard<std::mutex> lk(self->snapshotMutex_);
                self->status_.state = AgentState::Thinking;
                self->status_.streamingText = self->currentContent_;
                self->status_.reasoningText = self->currentReasoning_;
            }
            if (self->onStreamingTick) self->onStreamingTick();
        }
    };
    cb.onThinking = [self, batchCnt](const std::string& t) {
        self->currentReasoning_ += t;
        if (self->onDelta) self->onDelta(t, true);
        if (++(*batchCnt) % BATCH_INTERVAL == 0) {
            {
                std::lock_guard<std::mutex> lk(self->snapshotMutex_);
                self->status_.state = AgentState::Thinking;
                self->status_.streamingText = self->currentContent_;
                self->status_.reasoningText = self->currentReasoning_;
            }
            if (self->onStreamingTick) self->onStreamingTick();
        }
    };
    cb.onToolCall = [self](const ToolCall& call) {
        if (!call.name.empty()) {
            ToolCall tc;
            tc.index = call.index;
            tc.id = call.id.empty() ? "call_" + std::to_string(call.index) : call.id;
            tc.name = call.name;
            tc.arguments = call.arguments;
            bool found = false;
            for (auto& e : self->currentToolCalls_) {
                if (e.index == call.index) {
                    e = tc;
                    found = true;
                    break;
                }
            }
            if (!found) self->currentToolCalls_.push_back(tc);
        } else if (!call.arguments.empty()) {
            for (auto& e : self->currentToolCalls_) {
                if (e.index == call.index) {
                    e.arguments += call.arguments;
                    return;
                }
            }
            if (!self->currentToolCalls_.empty())
                self->currentToolCalls_.back().arguments += call.arguments;
        }
    };
    cb.onFinishReason = [self](const std::string& reason) { self->lastFinishReason_ = reason; };
    // The conversation title, when this request asked for one (first request of a
    // session). Kept as a pending value: the turn thread stores it into
    // session_meta after the turn, where a database handle is guaranteed.
    cb.onTitle = [self](const std::string& title) { self->pendingTitle_ = title; };
    cb.onFinish = [self]() {
        self->streamFinished_ = true;
        // Flush final state so UI sees the complete text
        std::lock_guard<std::mutex> lk(self->snapshotMutex_);
        self->status_.streamingText = self->currentContent_;
        self->status_.reasoningText = self->currentReasoning_;
    };
    cb.onUsage = [self](int p, int c) {
        self->streamPromptTokens_ = p;
        self->streamCompletionTokens_ = c;
        if (self->onTokenUsage) self->onTokenUsage(p, c);
    };
    cb.onError = [self](const std::string& e) {
        self->streamError_ = true;
        self->streamErrorMsg_ = e;
    };
    return cb;
}

// ========== Compaction ==========

Agent::CompactionResult Agent::doCompaction(bool force) {
    if (cancelRequested_.load()) return CompactionResult::Skipped;
    contextTokensDirty_ = true;
    // Only a finished summary may drop the originals it covers. A skipped or
    // failed pass keeps the transcript whole: losing history to a network error
    // is worse than a turn that stops and says so.
    const CompactionResult r = compactSession(force);
    if (r == CompactionResult::Done) {
        session.pruneForContext(contextBudget.availableInput);
        repairSession();
        contextWarningSent_ = false;
        checkpointSent_ = false;
    }
    contextTokensDirty_ = true;
    return r;
}

// The API has already rejected the request as too big, so this is not the place
// to be gentle: the summary is a bonus, shrinking is the job. Compaction first
// (it keeps the meaning), then the prune, whatever the summary did.
void Agent::emergencyShrink() {
    compactSession(true);
    session.pruneForContext(contextBudget.availableInput);
    repairSession();
    contextTokensDirty_ = true;
    contextWarningSent_ = false;
    checkpointSent_ = false;
}

namespace {
// The tool schemas travel with every request and are not part of the conversation,
// so the estimate used to forget them entirely. Twenty tools -- plus whatever MCP
// servers are enabled -- add several thousand tokens, and the send ceiling is a
// hard line now, not a hint. Counting them keeps the status bar, the pressure
// warning and the gate on the same number.
size_t estimateToolTokens(const std::vector<ToolDefinition>& defs) {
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
} // namespace

size_t Agent::estimateRequestTokens(const ChatRequest& req) const {
    // Exactly what goes on the wire. The old compaction trigger counted content
    // and reasoning only, which under-read every request that carried tool-call
    // arguments or images -- the two things that grow fastest in a long task.
    size_t t = 0;
    for (const auto& m : req.messages) {
        t += Session::estimateTokens(m.content);
        t += Session::estimateTokens(m.reasoningContent);
        t += Session::estimateImageTokens(m.images.size());
        for (const auto& tc : m.toolCalls)
            t += Session::estimateTokens(tc.name) + Session::estimateTokens(tc.arguments);
    }
    t += estimateToolTokens(req.tools);
    return t;
}

void Agent::injectCheckpoint() {
    addPersistedMessage(Message::System(
        "[context] This session is past 90% of the context budget. It is compacted "
        "automatically, so nothing is lost and nothing has to be cut short -- keep working. "
        "Before you continue, write the state down so a later summary cannot lose it: create "
        "or update `doc/checkpoint.md` with (1) what is finished, (2) the decisions already "
        "taken and why, (3) the open problems, (4) the single next step. Then carry on with "
        "the task; update that file as the state changes instead of re-writing it every turn."));
    debugLogf("[Context] checkpoint protocol injected");
}

bool Agent::ensureRequestFits(ChatRequest& req) {
    const size_t avail = contextBudget.availableInput;
    if (avail == 0) return true; // a window we cannot reason about: send, do not block

    size_t est = estimateRequestTokens(req);
    // 90%: a checkpoint. It changes what the model writes down, not what we send.
    if (est >= avail - avail / 10) {
        if (!checkpointSent_) {
            injectCheckpoint();
            checkpointSent_ = true;
            req = buildChatRequest();
            est = estimateRequestTokens(req);
        }
    } else if (checkpointSent_ && est < avail * 8 / 10) {
        // Well below the line again (after a compaction): the next crossing is
        // news, so it may say so once more.
        checkpointSent_ = false;
    }

    const size_t sendMax = avail - avail / 20; // 95%
    if (est < sendMax) {
        contextWarningSent_ = contextWarningSent_ && est >= avail * 3 / 4;
        return true;
    }

    // 95% is the send ceiling, not a suggestion: try to shrink, then re-measure.
    const CompactionResult r = compactSession(true);
    if (r == CompactionResult::Done) {
        session.pruneForContext(avail);
        repairSession();
        contextWarningSent_ = false;
        req = buildChatRequest();
        est = estimateRequestTokens(req);
    }
    if (est < sendMax) return true;

    char msg[512];
    snprintf(msg, sizeof(msg),
             "[context] Compression %s: the request is still ~%zuK of a %zuK send limit "
             "(window %zuK), so this turn was not sent. The history is intact. Retry with "
             "/compress, or start a new session (/clear).",
             r == CompactionResult::Done ? "finished but did not get far enough" : "did not run",
             est / 1000, sendMax / 1000, effectiveContextWindow() / 1000);
    addPersistedMessage(Message::System(msg));
    return false;
}

void Agent::checkContextWarning() {
    auto msgs = session.getContextMessages();
    size_t total = 0;
    for (auto& m : msgs) {
        total += Session::estimateTokens(m.content) + Session::estimateTokens(m.reasoningContent);
        total += Session::estimateImageTokens(m.images.size());
        for (auto& tc : m.toolCalls)
            total += Session::estimateTokens(tc.name) + Session::estimateTokens(tc.arguments);
    }
    size_t w = effectiveContextWindow();
    if (total < w * 3 / 4) {
        contextWarningSent_ = false; // pressure gone: a later crossing is news again
        return;
    }
    // Once per crossing. This used to fire on EVERY turn above 75%, so a long task
    // collected one more "keep it concise" system message per turn -- context spent
    // telling the model to stop, which is the opposite of what wish mode wants.
    if (contextWarningSent_) return;
    contextWarningSent_ = true;
    char b[640];
    snprintf(b, sizeof(b), CONTEXT_WARNING_TEMPLATE, total / 1000, w / 1000);
    addPersistedMessage(Message::System(b));
}

Agent::CompactionResult Agent::compactSession(bool force) {
    if (cancelRequested_.load()) {
        debugLogWarnf("[Compact] skipped: cancelled");
        return CompactionResult::Skipped;
    }
    if (!force && session.messageCount() < 8) {
        debugLogWarnf("[Compact] skipped: <8 messages (%zu)", session.messageCount());
        return CompactionResult::Skipped;
    }
    // Same basis as everything else that decides about sending: the whole request
    // (content + reasoning + tool arguments + images), measured against
    // availableInput. The old count here was content + reasoning against the raw
    // window, which is why the trigger and the sender disagreed.
    size_t est = getEstimatedContextTokens();
    const size_t avail = contextBudget.availableInput;
    if (!force && avail > 0 && est < avail - avail / 10) {
        debugLogWarnf("[Compact] skipped: below 90%% of the input budget (%zu < %zu)", est,
                      avail - avail / 10);
        return CompactionResult::Skipped;
    }
    auto plan = session.planCompaction(4);
    if (plan.summarizeIndices.empty()) {
        debugLogWarnf("[Compact] skipped: plan has 0 messages to summarize (all pinned)");
        return CompactionResult::Skipped;
    }
    std::string input;
    {
        std::lock_guard<std::mutex> lk(todoMutex);
        std::string tc = buildTodoSystemMessage(todoData),
                    ov = buildOverviewSystemMessage(todoData);
        if (!ov.empty()) input += ov + "\n\n";
        if (!tc.empty()) input += tc + "\n\n";
    }
    input += session.buildCompactionInput(plan);
    if (input.size() < 200) {
        debugLogWarnf("[Compact] skipped: compaction input too small (%zu bytes)", input.size());
        return CompactionResult::Skipped;
    }
    ChatRequest req;
    req.model = model_;
    req.messages.push_back(Message::System(loadPromptFile("compactor.md")));
    req.messages.push_back(Message::User(input));
    req.stream = false;
    req.maxTokens = configMaxTokens;
    req.temperature = 0.0;
    std::string err;
    ChatResponse resp = client.sendMessage(req, &err);
    if (!err.empty() || resp.messages.empty()) {
        debugLogWarnf("[Compact] LLM call failed: %s",
                      err.empty() ? "empty response" : err.c_str());
        // A real failure, not a decision: the caller must keep the history and
        // report it, never quietly drop the messages it could not summarise.
        return CompactionResult::Failed;
    }
    std::string s = resp.messages.back().content;
    if (s.size() < 50) {
        debugLogWarnf("[Compact] summary too short (%zu bytes)", s.size());
        return CompactionResult::Failed;
    }
    session.applyCompaction(plan, s);
    debugLogf("[Compact] applied: summarized %zu messages -> summary %zu bytes",
              plan.summarizeIndices.size(), s.size());
    return CompactionResult::Done;
}

std::string Agent::summarizeConversationForSharing() {
    // 1. The three per-turn blocks are summaries the model already wrote. They are the
    //    anchor for a skill -- "what am I supposed to be doing" -- so they are kept
    //    alongside the model summary below, never replaced by it.
    std::string blocks;
    {
        std::lock_guard<std::mutex> lk(todoMutex);
        const std::string ur = buildUserRequestSystemMessage(todoData);
        const std::string ov = buildOverviewSystemMessage(todoData);
        const std::string tc = buildTodoSystemMessage(todoData);
        if (!ur.empty()) blocks += ur + "\n";
        if (!ov.empty()) blocks += ov + "\n";
        if (!tc.empty()) blocks += tc + "\n";
    }
    std::string local = blocks;

    // 2. A bounded slice of the conversation, newest first. 12 KB is roughly 4k
    //    tokens: enough for the compactor to see what the work was, small enough that
    //    the summary request itself can never become the problem it solves.
    constexpr size_t kSliceBudget = 12 * 1024;
    constexpr size_t kPerMessageCap = 1500;
    auto msgs = session.getContextMessages();
    std::string tail;
    for (auto it = msgs.rbegin(); it != msgs.rend(); ++it) {
        if (it->role == "system") continue; // the fixed prefix is not conversation
        std::string body = it->content;
        if (body.size() > kPerMessageCap) body = body.substr(0, kPerMessageCap) + " [...]";
        std::string line = it->role + ": " + body + "\n";
        if (tail.size() + line.size() > kSliceBudget) break;
        tail = line + tail; // keep chronological order
    }
    if (tail.empty() && local.empty()) return std::string();
    local += tail;

    // Small session: the digest IS the summary, no API call needed.
    if (local.size() < 6000) return local;

    // 3. Ask the model, with the compactor's own prompt. Read-only: nothing is
    //    applied to the session, so a skill run can never rewrite the conversation.
    ChatRequest req;
    req.model = model_;
    req.messages.push_back(Message::System(loadPromptFile("compactor.md")));
    req.messages.push_back(Message::User(local));
    req.stream = false;
    req.maxTokens = std::min(configMaxTokens, 2048);
    req.temperature = 0.0;
    std::string err;
    const ChatResponse resp = client.sendMessage(req, &err);
    if (!err.empty() || resp.messages.empty()) {
        debugLogWarnf("[Agent] shared-context summary failed (%s); using the local digest",
                      err.empty() ? "empty response" : err.c_str());
        return local;
    }
    const std::string s = resp.messages.back().content;
    if (s.size() < 50) {
        debugLogWarnf("[Agent] shared-context summary too short (%zu bytes); using the local "
                      "digest",
                      s.size());
        return local;
    }
    debugLogf("[Agent] shared context: %zu bytes of transcript -> %zu byte summary", local.size(),
              s.size());
    // Summary first, then the anchor blocks: a summary that quietly drops the user's
    // request must not be the only thing a skill sees.
    return s + "\n\n" + blocks;
}

// ========== Tool execution ==========
ToolResult Agent::executeTool(const ToolCall& call) {
    // One funnel, two projections: the tool row the UI shows and the headless
    // event stream. Both callbacks are optional and both are unset in the TUI and
    // the studio, which is why they cost a null check and nothing else.
    if (onToolCallStart) onToolCallStart(call);
    ToolResult r = executeToolInner(call);
    if (onToolResultDone) onToolResultDone(call, r);
    return r;
}

ToolResult Agent::executeToolInner(const ToolCall& call) {
    ToolResult r;
    r.toolCallId = call.id;
    r.name = call.name;
    // Drop anything a previous call left behind on this thread before the tool
    // runs (the writing tools record into a thread_local slot). Reset before the
    // allowlist check as well, so the early returns stay clean.
    diff_capture::reset();
    if (!isToolAllowed(call.name)) {
        r.content = "Error: Tool '" + call.name + "' not allowed.";
        r.isError = true;
        return r;
    }
    // Wall time of the call itself: the chat puts "12.4s" on the tool row, and the
    // model never sees it (to_json writes its keys explicitly).
    const auto startedAt = std::chrono::steady_clock::now();
    r.content = toolRegistry.execute(call.name, call.arguments);
    r.durationMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                       std::chrono::steady_clock::now() - startedAt)
                       .count();
    r.isError = (r.content.compare(0, 6, "Error:") == 0);
    // A wish pass counts as progress when the model did anything at all -- reading,
    // grepping and running commands are work. Only a pass with no tool call is idle.
    if (call.name != "wish_block") {
        std::lock_guard<std::mutex> lk(wishMutex_);
        if (wish_.active) wish_.progressedThisPass = true;
    }
    if (toolRegistry.isCancelled()) r.isCancelled = true;
    // A file-writing tool leaves the unified diff of what it changed here. It
    // rides on the ToolResult and the tool row, never inside `content`.
    diff_capture::Entry captured = diff_capture::take();
    if (!captured.unified.empty()) r.diff = std::move(captured.unified);
    return r;
}

std::string Agent::commandOf(const ToolCall& call) {
    try {
        return nlohmann::json::parse(call.arguments).value("command", "");
    } catch (...) {
        return std::string();
    }
}

bool Agent::hasGrant(const std::string& command) const {
    if (command.empty()) return false;
    std::lock_guard<std::mutex> lk(approvalMutex_);
    return std::find(grants_.begin(), grants_.end(), command) != grants_.end();
}

delete_guard::Verdict Agent::evaluateCommandPolicy(const std::string& command) const {
    delete_guard::Verdict v;
    const std::string& cmd = command;
    if (cmd.empty()) return v;
    v = delete_guard::evaluate(cmd);
    if (v.decision == delete_guard::Decision::Ask && v.needsExistenceCheck) {
        // `cp a b` only overwrites when b is already there. The classifier is
        // pure, so the stat happens here; a relative path resolves against the
        // shell's working directory, which is the process CWD (the workspace).
        std::error_code ec;
        std::filesystem::path target(v.checkTarget);
        if (target.is_relative()) target = std::filesystem::current_path(ec) / target;
        if (!ec && !std::filesystem::exists(target, ec)) v.decision = delete_guard::Decision::Allow;
    }
    return v;
}

bool Agent::policyNeedsApproval(const delete_guard::Verdict& v, const std::string& command) const {
    if (v.decision != delete_guard::Decision::Ask) return false;
    // A command the user allowed forever never asks again, in any mode.
    if (hasGrant(command)) return false;
    switch (approvalMode()) {
    case ApprovalMode::Strict:
        // Every Ask asks. Nothing is offered to remember.
        return true;
    case ApprovalMode::Loose:
        // Only the red line (Deny) is refused; it never reaches this point.
        debugLogf("[Agent] approval_mode=loose: %s", command.c_str());
        return false;
    case ApprovalMode::Balanced:
    default:
        // Functional overwrites (`build > log.txt`) run; destructive ones ask.
        if (v.kind == delete_guard::Kind::Functional) {
            debugLogf("[Agent] approval_mode=balanced: %s", command.c_str());
            return false;
        }
        return true;
    }
}

bool Agent::policyNeedsApproval(const std::string& command) const {
    return policyNeedsApproval(evaluateCommandPolicy(command), command);
}

bool Agent::awaitApproval(const ToolCall& call) {
    {
        std::lock_guard<std::mutex> lk(approvalMutex_);
        pendingApproval_ = call;
        approvalDone_ = false;
        approvalGranted_ = false;
        approvalAction_ = 0;
    }
    setPhase(AgentPhase::AwaitApproval);
    updateSnapshot();
    std::unique_lock<std::mutex> lk(approvalMutex_);
    approvalCv_.wait(lk, [this]() { return approvalDone_ || cancelRequested_.load(); });
    const bool granted = approvalGranted_;
    pendingApproval_.reset();
    return granted;
}
// ========== Build request ==========

ChatRequest Agent::buildChatRequest() const {
    ChatRequest req;
    req.messages = session.getContextMessages();
    // Vision: the history's attachments would otherwise be re-encoded and
    // re-sent on every single request (see Session::stripOldImages). Only the
    // newest image message keeps its bytes; this copy is what leaves the process,
    // so the transcript and the DB are untouched.
    {
        const size_t dropped = Session::stripOldImages(req.messages);
        if (dropped > 0)
            debugLogf("[Image] request: dropped %zu older attachment(s), newest kept",
                      dropped);
    }
    req.stream = true;
    req.model = model_;
    req.maxTokens = configMaxTokens;
    req.temperature = configTemperature;
    req.reasoningEffort = configReasoningEffort;
    req.tools = getFilteredToolDefinitions();
    // The title rule lives in requestWantsTitle() so it can be tested without a
    // turn: "the session has no title yet" AND "nothing has been answered here".
    req.title = requestWantsTitle(titleWanted_, req.messages);
    if (!req.messages.empty()) {
        auto td = copyTodoData();
        std::string ur = buildUserRequestSystemMessage(td), tm = buildTodoSystemMessage(td),
                    ov = buildOverviewSystemMessage(td);
        std::vector<Message> inj;
        // P3: the capability map. Opaque text from the TUI, one string per turn.
        if (!capabilitiesBlock_.empty()) inj.push_back(Message::System(capabilitiesBlock_));
        // P0: the cross-session memory. Right after the map and before the wish
        // block: it is context about the PERSON, so it must be read before the
        // per-turn instructions that act on it. Rebuilt once per turn by the
        // runtime, byte-stable while the file does not change.
        if (!memoryBlock_.empty()) inj.push_back(Message::System(memoryBlock_));
        const Wish w = wishSnapshot();
        if (w.active) inj.push_back(Message::System(wishSystemMessage(w)));
        if (!ur.empty()) inj.push_back(Message::System(ur));
        if (!tm.empty()) inj.push_back(Message::System(tm));
        if (!ov.empty()) inj.push_back(Message::System(ov));
        if (!inj.empty()) {
            // Insert right after the FIXED system block -- the same rule
            // Session::applyCompaction() uses for the compaction summary. P0 (role)
            // + P1 (environment) + P2 (project) then keep indices [0, sysCount), so
            // a changing todo or tool table never shifts them and DeepSeek's KV
            // prefix cache keeps hitting.
            size_t sysCount = 0;
            while (sysCount < req.messages.size() && req.messages[sysCount].role == "system")
                ++sysCount;
            req.messages.insert(req.messages.begin() + static_cast<std::ptrdiff_t>(sysCount),
                                std::make_move_iterator(inj.begin()),
                                std::make_move_iterator(inj.end()));
        }
    }
    // --dump-request seam (design 08). Serialized here, not in the client, so the
    // bytes are exactly what this request will send.
    if (onRequestBody) onRequestBody(client.buildRequestBody(req));
    return req;
}

bool Agent::isToolAllowed(const std::string& name) const {
    // Auto-registered tools (MCP) win first: they are not in the prompt and
    // never will be.
    if (autoToolNames_.count(name)) return true;
    // Then the old rule, unchanged: an empty allowlist means "no restriction".
    if (allowedTools_.empty()) return true;
    return std::find(allowedTools_.begin(), allowedTools_.end(), name) != allowedTools_.end();
}

void Agent::addAutoTools(const std::vector<std::string>& names) {
    for (const auto& n : names)
        if (!n.empty()) autoToolNames_.insert(n);
}

void Agent::removeAutoTools(const std::vector<std::string>& names) {
    for (const auto& n : names)
        autoToolNames_.erase(n);
}

std::vector<ToolDefinition> Agent::getFilteredToolDefinitions() const {
    auto all = toolRegistry.getToolDefinitions();
    // ToolRegistry iterates an unordered_map, so this order used to change when MCP
    // rehashed it -- which breaks the request prefix cache for no benefit. Sort
    // once here, at the single read point, instead of relying on the map.
    std::sort(all.begin(), all.end(),
              [](const ToolDefinition& a, const ToolDefinition& b) { return a.name < b.name; });
    // /wish tools exist only in /wish mode. Filtered, not unregistered: the registry
    // is read by the agent thread and written by syncTools on a turn boundary, so
    // registering and unregistering at runtime would need a lock it does not have.
    if (!wishSnapshot().active) {
        all.erase(std::remove_if(all.begin(), all.end(),
                                 [](const ToolDefinition& d) {
                                     return d.name == "wish_decide" || d.name == "wish_block";
                                 }),
                  all.end());
    }
    // Fast path: nothing is restricted and nothing was auto-registered, so the
    // whole registry goes out (the pre-MCP behaviour).
    if (allowedTools_.empty() && autoToolNames_.empty()) return all;
    std::vector<ToolDefinition> f;
    for (auto& d : all)
        if (isToolAllowed(d.name)) f.push_back(d);
    return f;
}

void Agent::repairSession() {
    session.repairOrphanedToolCalls();
}

// ========== Misc ==========

std::vector<Message> Agent::getNewMessagesSince(int64_t id) const {
    return (storage && storage->isOpen()) ? storage->queryMessages(id) : std::vector<Message>{};
}

void Agent::setModel(const std::string& m) {
    model_ = m;
    contextBudget = Session::computeContextBudget(effectiveContextWindow(), configMaxTokens);
}
Session::PressureLevel Agent::getContextPressure() const {
    return contextBudget.getPressure(getEstimatedContextTokens());
}

size_t Agent::getEstimatedContextTokens() const {
    if (contextTokensDirty_) {
        size_t t = 0;
        auto msgs = session.getContextMessages();
        for (auto& m : msgs) {
            t += Session::estimateTokens(m.content) + Session::estimateTokens(m.reasoningContent);
            t += Session::estimateImageTokens(m.images.size());
            for (auto& tc : m.toolCalls)
                t += Session::estimateTokens(tc.name) + Session::estimateTokens(tc.arguments);
        }
        // Same schema overhead the sender pays: without it the status bar reports a
        // number the gate would refuse, which is the drift this budget just lost.
        t += estimateToolTokens(getFilteredToolDefinitions());
        cachedContextTokens_ = t;
        contextTokensDirty_ = false;
    }
    return cachedContextTokens_;
}

void Agent::setRequestParams(int mt, double t) {
    configMaxTokens = mt;
    configTemperature = t;
}

// ========== /wish ==========

void Agent::startWish(const std::string& objective) {
    std::lock_guard<std::mutex> lk(wishMutex_);
    wish_.reset(objective);
}

void Agent::cancelWish() {
    std::lock_guard<std::mutex> lk(wishMutex_);
    wish_.clear();
}

Wish Agent::wishSnapshot() const {
    std::lock_guard<std::mutex> lk(wishMutex_);
    return wish_;
}

Wish Agent::endWishPass() {
    std::lock_guard<std::mutex> lk(wishMutex_);
    if (!wish_.active) return wish_;
    // Remember that a checklist existed: update_todo(done) empties it, and an empty
    // TODO must only mean "finished" once there was something to finish.
    if (hasUnfinishedTodo()) wish_.sawTodo = true;
    ++wish_.passes;
    if (wish_.progressedThisPass)
        wish_.idleRounds = 0;
    else
        ++wish_.idleRounds;
    wish_.progressedThisPass = false;
    return wish_;
}

bool Agent::hasUnfinishedTodo() const {
    // Read the data, not the panel: F9 can hide the dock while the checklist
    // is still the definition of done.
    std::lock_guard<std::mutex> lk(todoMutex);
    return !todoData.pendingTodo.empty();
}

std::string Agent::unfinishedTodoText() const {
    std::lock_guard<std::mutex> lk(todoMutex);
    return todoData.pendingTodo;
}

std::vector<std::string> Agent::wishDecisions() const {
    std::lock_guard<std::mutex> lk(todoMutex);
    return todoData.decisions;
}

std::string Agent::wishStopReason(const Wish& w) const {
    if (!w.active) return std::string();
    if (w.blocked) return "blocked: " + w.blockReason;
    if (w.sawTodo && !hasUnfinishedTodo()) return std::string("todo:done");
    if (w.idleRounds >= wish_mode::kMaxIdleRounds)
        return "idle: two passes without a single tool call";
    if (w.passes >= wish_mode::kMaxPasses)
        return "passes: " + std::to_string(w.passes) + " (the ceiling)";
    return std::string();
}

std::string Agent::wishSystemMessage(const Wish& w) {
    if (!w.active) return std::string();
    const int pass = w.passes + 1; // the pass about to run
    return std::string(WISH_SYSTEM_PREFIX) +
           "Mode: decide and proceed. This overrides the normal \"ask when ambiguous\" rule.\n"
           "Wish: " +
           w.objective +
           "\n"
           "- Step 1: call update_todo(init) with a full checklist. That list IS the "
           "definition of done; every part of the wish needs its own line.\n"
           "- When a choice would change what you build (language, data model, public API, "
           "destructive step), do NOT ask. Pick the most defensible option, call "
           "wish_decide, and continue in the same turn.\n"
           "- Budget: this is pass " +
           std::to_string(pass) + " of " + std::to_string(wish_mode::kMaxPasses) +
           ". You are not running out of turns and you are not running out of context: the "
           "history is compacted automatically. Never report those as the reason you "
           "stopped.\n"
           "- Rework is normal work. When you find an earlier design was wrong, redo it and "
           "say what changed. A redraw is progress, not a reason to stop.\n"
           "- A pass in which you call no tool at all advances nothing. If you are not "
           "finished, call the tool that moves the checklist.\n"
           "- Never end a turn with a question. If the wish is impossible as written -- "
           "not merely hard -- call wish_block with the reason.\n"
           "- The wish is done when every TODO line is marked done.\n";
}

bool Agent::handleQuickCommand(const std::string& input) {
    std::string c = input;
    auto s = c.find_first_not_of(" \t\r\n");
    if (s == std::string::npos) return false;
    auto e = c.find_last_not_of(" \t\r\n");
    c = c.substr(s, e - s + 1);
    if (c == "/clear") {
        clearSession();
        addPersistedMessage(Message::Assistant(SESSION_CLEARED));
        return true;
    }
    if (c == "/help") {
        addPersistedMessage(Message::Assistant(help_text::commandHelp()));
        return true;
    }
    if (c == "/undo" || c == "/undo!") {
        const bool force = (c == "/undo!");
        const snapshot::Report r = snapshot::undoLast(snapshotStore_, sessionId(), force);
        addPersistedMessage(Message::System(snapshotReportText("/undo", r)));
        return true;
    }
    if (c.rfind("/restore", 0) == 0) {
        std::istringstream iss(c.substr(std::string("/restore").size()));
        int turn = -1;
        iss >> turn;
        bool confirm = false;
        std::string word;
        while (iss >> word)
            if (word == "confirm") confirm = true;
        if (turn < 0) {
            addPersistedMessage(
                Message::System("[Snapshot] Usage: /restore <turn> confirm -- see /help."));
            return true;
        }
        const snapshot::Report r = snapshot::restoreTo(snapshotStore_, sessionId(), turn, confirm);
        addPersistedMessage(Message::System(snapshotReportText("/restore", r)));
        return true;
    }
    return false;
}
