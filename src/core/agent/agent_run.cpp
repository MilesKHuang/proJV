// The turn loop: one model exchange per iteration, the tool calls it asks for, and the stop
// conditions.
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
#include "core/agent/agent_internal.h"

void Agent::run() {
    debugLog("[Agent] run: BEGIN");

    // Snapshot turn: the baseline for /undo. Non-fatal by design -- a
    // read-only store or an oversized workspace switches undo off, it never
    // blocks the turn.
    std::string snapErr;
    const int snapSeq = snapshot::beginTurn(snapshotStore_, sessionId(), snapErr);
    if (snapSeq < 0 && !snapErr.empty())
        debugLogInfof("[Agent] snapshots off: %s", snapErr.c_str());

    // One-shot nudge for this turn (e.g. "the squad finished, report it").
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
            addPersistedMessage(
                Message::Assistant("### Compressed\n\n"
                                   "**Before:** ~" +
                                   std::to_string(before) +
                                   " tok\n"
                                   "**After:** ~" +
                                   std::to_string(after) +
                                   " tok\n"
                                   "**Saved:** ~" +
                                   std::to_string(before > after ? before - after : 0) + " tok\n"));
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
                            failMsg = "Error: the context is still over the send limit after "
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
                    // Error text first: the phase callback reads status's errorMessage
                    // to build the one-line report for the host terminal.
                    statusDraft_.errorMessage = err;
                    publishStatus(true);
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
                    statusDraft_.toolProgressCurrent = toolIndex_ + 1;
                    statusDraft_.toolProgressTotal = (int)pendingToolCalls_.size();
                    statusDraft_.currentToolName = call.name;
                    statusDraft_.state = AgentState::ExecutingTool;
                    publishStatus(true);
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

            // A tool may ask to end the turn here (run_squad). Tool results are
            // already written, so the assistant(tool_calls) -> tool pairing is
            // intact; stopping before the next request keeps the model out of
            // the squad phase entirely.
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
    statusDraft_.state = AgentState::Idle;
    statusDraft_.statusMessage = "Ready";
    statusDraft_.streamingText.clear();
    statusDraft_.reasoningText.clear();
    statusDraft_.toolProgressCurrent = statusDraft_.toolProgressTotal = 0;
    statusDraft_.currentToolName.clear();
    publishStatus(true);
    if (snapSeq >= 0) {
        std::string endErr;
        if (!snapshot::endTurn(snapshotStore_, snapSeq, endErr))
            debugLogWarnf("[Agent] snapshot end failed: %s", endErr.c_str());
    }
    debugLog("[Agent] run: END");
}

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
            self->statusDraft_.state = AgentState::Thinking;
            self->statusDraft_.streamingText = self->currentContent_;
            self->statusDraft_.reasoningText = self->currentReasoning_;
            // Throttled: one publish per frame, and the repaint request rides on
            // the same decision -- a tick whose snapshot was not published would
            // only redraw the previous frame.
            const int64_t before = self->lastPublishMs_.load(std::memory_order_relaxed);
            self->publishStatus();
            if (self->lastPublishMs_.load(std::memory_order_relaxed) != before &&
                self->onStreamingTick)
                self->onStreamingTick();
        }
    };
    cb.onThinking = [self, batchCnt](const std::string& t) {
        self->currentReasoning_ += t;
        if (self->onDelta) self->onDelta(t, true);
        if (++(*batchCnt) % BATCH_INTERVAL == 0) {
            self->statusDraft_.state = AgentState::Thinking;
            self->statusDraft_.streamingText = self->currentContent_;
            self->statusDraft_.reasoningText = self->currentReasoning_;
            const int64_t before = self->lastPublishMs_.load(std::memory_order_relaxed);
            self->publishStatus();
            if (self->lastPublishMs_.load(std::memory_order_relaxed) != before &&
                self->onStreamingTick)
                self->onStreamingTick();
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
        self->statusDraft_.streamingText = self->currentContent_;
        self->statusDraft_.reasoningText = self->currentReasoning_;
        self->publishStatus(true);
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
