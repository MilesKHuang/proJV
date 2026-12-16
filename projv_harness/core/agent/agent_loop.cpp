// The one turn loop (design 01, section 4.2 -- L1).
//
// Two consumers ran two different loops before this file existed: run() was a phase
// state machine with approval, compaction and 400/413 recovery; runRoleTurn() was a
// closed for-loop with none of them -- not switched off, simply absent from the code.
// They are the same nine steps with different strategy values, so they are one
// function here, `runTurnLoop(params, policy)`, and the strategy is data
// (TurnPolicy), not a subclass and not a second copy of the loop.
//
// The floor is INLINE, never a nullable hook:
//   * step 3, the send gate -- a role that runs 90 rounds has a context too, and a
//     request we know is over the ceiling must never go out;
//   * step 5, 400/413 recovery -- without it an over-long request dies as [error].
// The 90% checkpoint protocol is a plugin (a worker gets no "write doc/checkpoint.md"
// instruction), and compaction rides inside the gate's 95% branch.
#include "core/agent/agent.h"
#include "core/context/prompts.h"
#include "core/runtime/help_text.h"
#include "core/agent/wish_tool.h"
#include "json.hpp"
#include "common/debug_log.h"
#include "core/store/snapshot.h"
#include "core/tool/diff_capture.h"
#include "core/tool/tool_paths.h"
#include <cstdio>
#include <algorithm>
#include <chrono>
#include "client/api_errors.h"
#include <ctime>
#include "platform/fs_compat.h"
#include <iterator>
#include <map>
#include <sstream>
#include <set>
#include <thread>
#include <unordered_map>
#include "core/agent/agent_internal.h"
#include "client/request.h"

namespace {

// 400/413 recovery attempts (the same number the main loop always used).
constexpr int kMaxHttpRetries = 3;

// A lambda as the request rebuilder the send gate calls when it changed the history.
inline std::function<ChatRequest()> rebuildWith(std::function<ChatRequest()> f) {
    return f;
}

} // namespace

ChatRequest Agent::buildTurnRequest(const TurnParams& params, const TurnPolicy& policy) const {
    // The main consumer's request is the whole prefix machinery; a report turn asks
    // for its own tool table, its tool_choice and its thinking flag and nothing else.
    if (!policy.reportProtocol) return buildChatRequest();
    ChatRequest req = buildBaseRequest(model_, configMaxTokens, configTemperature,
                                       session.getContextMessages(), roleToolDefs_);
    req.toolChoice = params.forceSubmit ? params.submitTool : std::string("auto");
    req.thinking = params.forceSubmit ? false : roleThinking_;
    return req;
}

bool Agent::exchangeOnce(const ChatRequest& req, const TurnParams& params,
                         const TurnPolicy& policy) {
    // Step 4: one model exchange. The accumulation is unconditional; only the
    // PUBLISHING is a strategy value (a role still needs the text as its report).
    //
    // The scripted main-turn responder sits here, before the stream: it is a test
    // seam with the same shape as a reply (text + calls), not a second loop. The
    // role seams below are theirs because a role's request differs; the main turn
    // needs nothing from `req` but the conversation it already has.
    if (!policy.reportProtocol && turnResponder_) {
        const ScriptedReply reply = turnResponder_(session.getContextMessages());
        currentContent_ = reply.text;
        currentToolCalls_ = reply.calls;
        for (size_t i = 0; i < currentToolCalls_.size(); ++i)
            currentToolCalls_[i].index = static_cast<int>(i);
        currentToolCalls_.erase(std::remove_if(currentToolCalls_.begin(), currentToolCalls_.end(),
                                               [](const ToolCall& c) { return c.name.empty(); }),
                                currentToolCalls_.end());
        // The fake answers in one chunk, so the stream sees one delta. Without this
        // the event stream would be silent for a scripted turn -- and ask() reads the
        // answer out of exactly those deltas.
        if (onDelta && !currentContent_.empty()) onDelta(currentContent_, false);
        return true;
    }
    if (policy.reportProtocol && (roleMultiResponder_ || roleResponder_)) {
        const std::vector<Message> msgs = session.getContextMessages();
        const std::string& verb = params.submitTool;
        if (roleTextResponder_) currentContent_ = roleTextResponder_(verb, msgs);
        if (roleMultiResponder_) {
            currentToolCalls_ = roleMultiResponder_(verb, msgs);
        } else {
            ToolCall c = roleResponder_(verb, msgs);
            if (c.valid) currentToolCalls_.push_back(c);
        }
        // A call with no name is not a call: `ToolCall{}` is what a responder seam
        // returns for "prose only", and pushing it would write an empty-name tool
        // row into the transcript.
        currentToolCalls_.erase(std::remove_if(currentToolCalls_.begin(), currentToolCalls_.end(),
                                               [](const ToolCall& c) { return c.name.empty(); }),
                                currentToolCalls_.end());
        for (size_t i = 0; i < currentToolCalls_.size(); ++i)
            currentToolCalls_[i].index = static_cast<int>(i);
        return true;
    }
    return client.streamBlocking(req, makeCallbacks(policy.publishStream));
}

TurnResult Agent::runTurnLoop(const TurnParams& params, const TurnPolicy& policy) {
    TurnResult result;
    // The host's write veto lives on the turn thread, installed when the turn
    // starts and cleared on every exit path -- the lifetime the batch write
    // scope has (agent_role.cpp). No hook = nothing installed, desktop as before.
    struct HostWriteHookGuard {
        ~HostWriteHookGuard() { clearHostWriteHook(); }
    } hostWriteHookGuard;
    // Qualified: Agent has a member that stores the hook, and an unqualified call
    // here would reach the member instead of the thread_local installer.
    if (hostWriteHook_) ::setHostWriteHook(hostWriteHook_);
    const bool report = policy.reportProtocol;
    const std::string verb = params.submitTool;
    const int maxIters =
        params.maxToolIters > 0 ? params.maxToolIters : (report ? roleMaxIters_ : mainMaxIters_);
    const int reserve = params.submitReserve > 0 ? params.submitReserve : roleSubmitReserve_;
    const std::string finishFlag = params.finishFlag.empty() ? roleFinishFlag_ : params.finishFlag;
    // Tool rounds already taken this turn (incremented at every exchange). Declared
    // before the rebuild lambda so the budget counter can read it.
    int iter = 0;
    // Auto-continues spent on finish_reason=length this turn (the reply was cut).
    int lengthContinues = 0;
    const auto rebuild = rebuildWith([this, &params, &policy, &iter, maxIters] {
        ChatRequest r = buildTurnRequest(params, policy);
        if (maxIters > 0) {
            // The budget, in one bare line at the very end of the request: the last
            // thing the model reads before answering. No adjectives, no advice --
            // the wording of earlier context notices ("do not treat it as tight",
            // "keep working") was itself what made long tasks go conservative.
            const int left = maxIters - (iter - 1);
            if (left <= 0) {
                // Budget spent: this request carries no tools, so the model can only
                // answer in prose. The model never has to stop itself.
                r.tools.clear();
                r.toolChoice.clear();
            }
            r.messages.push_back(Message::System("[tools left: " + std::to_string(left < 0 ? 0 : left) +
                                                 "/" + std::to_string(maxIters) + "]"));
        }
        // The --dump-request seam sees the request exactly as it will be sent, the
        // budget line and the tool strip included.
        if (onRequestBody) onRequestBody(client.buildRequestBody(r));
        return r;
    });

    // ---- step 1: the start of the turn (plugins) -------------------------
    int snapSeq = -1;
    bool done = false;
    if (policy.plugins) {
        std::string snapErr;
        snapSeq = snapshot::beginTurn(snapshotStore_, sessionId(), snapErr);
        if (snapSeq < 0 && !snapErr.empty())
            debugLogInfof("[Agent] snapshots off: %s", snapErr.c_str());

        // One-shot nudge for this turn (e.g. "the squad finished, report it").
        if (!turnNudge_.empty()) {
            addPersistedMessage(Message::System(turnNudge_));
            turnNudge_.clear();
        }
        if (compactRequested_.exchange(false)) {
            setPhase(AgentPhase::Streaming);
            updateSnapshot();
            const size_t before = getEstimatedContextTokens();
            debugLogf("[Compact] request: before=%zu tokens, %zu msgs", before,
                      session.messageCount());
            const CompactionResult cr = doCompaction(true);
            const size_t after = getEstimatedContextTokens();
            debugLogf("[Compact] request: after=%zu tokens, %zu msgs", after,
                      session.messageCount());
            // Report what actually happened: "Compressed / Saved: 0" on a failed
            // summariser call reads like a successful no-op and hides the error.
            if (cr == CompactionResult::Done) {
                addPersistedMessage(Message::Assistant(
                    "### Compressed\n\n**Before:** ~" + std::to_string(before) +
                    " tok\n**After:** ~" + std::to_string(after) + " tok\n**Saved:** ~" +
                    std::to_string(before > after ? before - after : 0) + " tok\n"));
            } else if (cr == CompactionResult::Skipped) {
                addPersistedMessage(Message::Assistant(
                    "### Compression skipped\n\nThere was nothing to compress: the session is "
                    "too short, or every message is pinned (the recent turns, and the files in "
                    "the working set). History untouched.\n"));
            } else {
                addPersistedMessage(Message::Assistant(
                    "### Compression failed\n\nThe summariser call did not come back -- a "
                    "network or HTTP error, or an empty/too-short summary. History is intact: "
                    "nothing was dropped. Try /compress again later, or start a new chat "
                    "fresh.\n"));
            }
            setPhase(AgentPhase::Idle);
            done = true; // /compress ends the turn: the model is not called
        } else {
            if (contextNotices_) checkContextWarning();
            reasoningLengthRetries_ = 0;
            setPhase(AgentPhase::Streaming);
            updateSnapshot();
        }
    }

    // ---- the one state machine -------------------------------------------
    // Two steps and the loop between them: exchange (2..6), then tools (7..8).
    // Everything a consumer does differently is a TurnPolicy value, read where it
    // matters -- there is no second loop and no second state machine.
    enum class Step { Exchange, Tools };
    Step step = Step::Exchange;
    std::string narration;
    bool nudged = false;
    bool budgetNudged = false;

    auto setNarration = [this, report](const std::string& text) {
        if (!report) return;
        std::lock_guard<std::mutex> lk(roleNarrMutex_);
        roleNarration_ = text;
    };

    while (!done && !cancelRequested_.load()) {
        if (step == Step::Tools) {
            // ---- steps 7 and 8: approve, execute, record, stop -----------
            if (policy.plugins) updateSnapshot();
            const int callCount = static_cast<int>(pendingToolCalls_.size());
            toolResults_.assign(static_cast<size_t>(callCount), ToolResult{});
            for (int i = 0; i < callCount; ++i) {
                ToolResult& slot = toolResults_[static_cast<size_t>(i)];
                slot.toolCallId = pendingToolCalls_[static_cast<size_t>(i)].id;
                slot.name = pendingToolCalls_[static_cast<size_t>(i)].name;
            }

            // The submit call is the report, not work: its arguments travel to the
            // caller and the transcript only ever sees "OK".
            int verbIdx = -1;
            if (!verb.empty())
                for (int i = 0; i < callCount; ++i)
                    if (pendingToolCalls_[static_cast<size_t>(i)].name == verb) {
                        verbIdx = i;
                        break;
                    }
            bool finishSet = false;
            if (verbIdx >= 0) {
                if (!finishFlag.empty()) {
                    try {
                        finishSet = nlohmann::json::parse(
                                        pendingToolCalls_[static_cast<size_t>(verbIdx)].arguments)
                                        .value(finishFlag, false);
                    } catch (...) {
                    }
                }
                roleLastFinishFlag_ = finishSet;
            }

            // Three buckets, and the order they run in is the order the consumers
            // have always had: the submit call is answered first; then everything
            // that runs in place; then the dispatch groups, one per target, in
            // parallel for different targets and in order for the same one.
            std::vector<int> serialIdx;
            std::map<std::string, std::vector<int>> groups;
            for (int i = 0; i < callCount; ++i) {
                if (i == verbIdx) continue;
                if (pendingToolCalls_[static_cast<size_t>(i)].name != "request_agent") {
                    serialIdx.push_back(i);
                    continue;
                }
                std::string target;
                try {
                    target =
                        nlohmann::json::parse(pendingToolCalls_[static_cast<size_t>(i)].arguments)
                            .value("agent_id", std::string(""));
                } catch (...) {
                }
                if (target.empty())
                    serialIdx.push_back(i);
                else
                    groups[target].push_back(i);
            }

            // One call: the approval slot, then the one execution funnel.
            // `rejected` is the APPROVAL answer and nothing else: a tool may report
            // itself cancelled (a registry cancel -- a short-lived helper Agent's
            // destructor raises one), and that is not the user refusing anything.
            auto runOne = [&](int i, bool& rejected) -> ToolResult {
                rejected = false;
                const ToolCall& call = pendingToolCalls_[static_cast<size_t>(i)];
                ToolResult r;
                r.toolCallId = call.id;
                r.name = call.name;
                // Depth is a rule, not an accident of which tools the caller
                // happened to hand out (design 12, 4.4).
                if (call.name == "request_agent" && params.depth >= 1) {
                    r.content = std::string("[error] this turn is already a dispatch (depth ") +
                                std::to_string(params.depth) +
                                "); a dispatched agent may not dispatch further.";
                    r.isError = true;
                    return r;
                }
                if (policy.approval != ApprovalPath::Auto) {
                    // Policy runs per call, not per batch: "allow this command" is
                    // granted for one exact command text.
                    const std::string command = commandOf(call);
                    const delete_guard::Verdict verdict = call.name == "exec_shell"
                                                              ? evaluateCommandPolicy(command)
                                                              : delete_guard::Verdict{};
                    const bool refuse = verdict.decision == delete_guard::Decision::Deny ||
                                        (policy.approval == ApprovalPath::Deny &&
                                         verdict.decision == delete_guard::Decision::Ask);
                    if (refuse) {
                        const std::string why = verdict.decision == delete_guard::Decision::Deny
                                                    ? verdict.reason
                                                    : std::string("this session approves nothing");
                        debugLogWarnf("[Agent] policy denied %s: %s", call.name.c_str(),
                                      why.c_str());
                        r.content = "Error: blocked by policy: " + why;
                        r.isError = true;
                        return r;
                    }
                    if (policyNeedsApproval(verdict, command)) {
                        if (!awaitApproval(call)) {
                            rejected = true;
                            r.isCancelled = true; // the caller drops the whole batch
                            return r;
                        }
                    }
                }
                return executeTool(call);
            };

            bool wasCancelled = false, wasRejected = false;
            for (int i : serialIdx) {
                if (cancelRequested_.load()) {
                    wasCancelled = true;
                    break;
                }
                if (policy.plugins) {
                    statusDraft_.toolProgressCurrent = i + 1;
                    statusDraft_.toolProgressTotal = callCount;
                    statusDraft_.currentToolName = pendingToolCalls_[static_cast<size_t>(i)].name;
                    statusDraft_.state = AgentState::ExecutingTool;
                    publishStatus(true);
                    setPhase(AgentPhase::ExecutingTools,
                             "tool: " + pendingToolCalls_[static_cast<size_t>(i)].name);
                }
                try {
                    bool rejected = false;
                    toolResults_[static_cast<size_t>(i)] = runOne(i, rejected);
                    if (rejected) {
                        wasRejected = true;
                        break;
                    }
                } catch (const std::exception& e) {
                    ToolResult& r = toolResults_[static_cast<size_t>(i)];
                    r.content = std::string("[error] ") + e.what();
                    r.isError = true;
                } catch (...) {
                    ToolResult& r = toolResults_[static_cast<size_t>(i)];
                    r.content = "[error] unknown exception";
                    r.isError = true;
                }
                // A tool that says it was cancelled is not a refusal. Only the agent's
                // own cancel flag ends the turn (ESC, a new chat, a new turn): a helper
                // Agent dying inside a tool raises the registry's flag, and reading
                // that as "the user rejected" wrote a false row into the transcript.
                if (cancelRequested_.load()) {
                    wasCancelled = true;
                    break;
                }
            }

            if (wasRejected) {
                toolResults_.clear();
                pendingToolCalls_.clear();
                session.clearLastToolCalls(USER_REJECTED_PREFIX);
                if (policy.plugins) {
                    setPhase(AgentPhase::Streaming);
                    updateSnapshot();
                }
                step = Step::Exchange;
                continue;
            }
            if (cancelRequested_.load() || wasCancelled) {
                session.stripOrphanedToolCalls();
                done = true;
                break;
            }

            // The dispatch groups: at most maxFanout distinct targets per reply,
            // then maxChildren (or the role default) at a time.
            const int fanout = params.maxFanout > 0 ? std::min(params.maxFanout, 16) : 4;
            if (static_cast<int>(groups.size()) > fanout) {
                const int asked = static_cast<int>(groups.size());
                int kept = 0;
                for (auto it = groups.begin(); it != groups.end();) {
                    if (kept++ >= fanout) {
                        for (int i : it->second) {
                            ToolResult& r = toolResults_[static_cast<size_t>(i)];
                            r.content =
                                "[error] fan-out limit reached: this reply may dispatch to " +
                                std::to_string(fanout) + " agents, not " + std::to_string(asked) +
                                ". Split the work over several rounds.";
                            r.isError = true;
                        }
                        it = groups.erase(it);
                    } else {
                        ++it;
                    }
                }
            }
            if (!groups.empty()) {
                Slots slots(params.maxChildren > 0 ? params.maxChildren : roleMaxParallel_);
                std::vector<std::thread> workers;
                std::mutex writeMutex;
                for (const auto& kv : groups) {
                    slots.take();
                    workers.emplace_back([&, kv] {
                        for (int i : kv.second) {
                            ToolResult r;
                            bool rejected = false;
                            try {
                                r = runOne(i, rejected);
                            } catch (const std::exception& e) {
                                r.content = std::string("[error] ") + e.what();
                                r.isError = true;
                            } catch (...) {
                                r.content = "[error] unknown exception";
                                r.isError = true;
                            }
                            // A dispatch group runs only for a report turn, whose
                            // approval path is Auto: a rejection cannot come from here,
                            // and a registry cancel is not one either.
                            (void)rejected;
                            std::lock_guard<std::mutex> lk(writeMutex);
                            toolResults_[static_cast<size_t>(i)] = r;
                        }
                        slots.give();
                    });
                }
                for (auto& t : workers)
                    if (t.joinable()) t.join();
                if (cancelRequested_.load()) {
                    session.stripOrphanedToolCalls();
                    done = true;
                    break;
                }
            }

            // Record the results in call order. The submit call's row comes first:
            // it is answered before the work it started.
            if (verbIdx >= 0) {
                addPersistedMessage(
                    Message::Tool(pendingToolCalls_[static_cast<size_t>(verbIdx)].id, verb, "OK"));
            }
            bool hasWV = false;
            std::string wvDetails;
            for (int i = 0; i < callCount; ++i) {
                if (i == verbIdx) continue;
                const ToolResult& r = toolResults_[static_cast<size_t>(i)];
                const size_t p = r.content.find("__WORKSPACE_VIOLATION__:");
                if (p != std::string::npos) {
                    hasWV = true;
                    std::string d = r.content.substr(p + 23);
                    const auto s = d.find_first_not_of(" \t\n\r");
                    if (s != std::string::npos) d = d.substr(s);
                    wvDetails += "  - " + r.name + " -> " + d + "\n";
                }
                // The 4-argument factory does not know about the display-only diff.
                Message toolMsg =
                    Message::Tool(pendingToolCalls_[static_cast<size_t>(i)].id,
                                  pendingToolCalls_[static_cast<size_t>(i)].name,
                                  r.content.empty() ? std::string("OK") : r.content, r.isError);
                toolMsg.diff = r.diff;
                toolMsg.durationMs = r.durationMs;
                addPersistedMessage(toolMsg);
            }
            if (policy.plugins && hasWV) {
                addPersistedMessage(Message::System(
                    std::string("[!] Workspace restriction: Outside workspace.\n\n") + wvDetails +
                    "\nCurrent workspace: " +
                    (workspacePath_.empty() ? WS_VIOLATION_GUIDANCE_NO_WS : workspacePath_)));
            }

            // The submit call ends the turn, and its arguments ARE the report.
            if (verbIdx >= 0) {
                roleLastIters_ = iter;
                roleLastMarker_ = true;
                result.end = TurnEnd::Stopped;
                result.finishFlagSet = roleLastFinishFlag_;
                result.text = pendingToolCalls_[static_cast<size_t>(verbIdx)].arguments;
                pendingToolCalls_.clear();
                toolResults_.clear();
                done = true;
                break;
            }

            // A tool may ask to end the turn here (run_squad). Tool results are
            // already written, so the assistant -> tool pairing is intact.
            if (policy.plugins && toolRegistry.consumeTurnEndRequest()) {
                debugLog("[Agent] turn end requested by a tool -- stopping after this round");
                pendingToolCalls_.clear();
                toolResults_.clear();
                setPhase(AgentPhase::Idle);
                updateSnapshot();
                done = true;
                break;
            }

            if (policy.plugins) {
                // Stuck loop: two failures in a row are already the signal, so there
                // is no counter to wait for. The message names the failing tool.
                int consec = 0;
                for (auto it = toolResults_.rbegin(); it != toolResults_.rend(); ++it) {
                    if (it->isError)
                        ++consec;
                    else
                        break;
                }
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
                    step = Step::Exchange;
                    continue;
                }
            }

            repairSession();
            session.validateToolCallPairs();
            // update_todo and wish_decide ran in this round: the state row is the
            // truth, so it is written before the next model call (design 02, 3.4).
            persistStateRow();
            pendingToolCalls_.clear();
            toolResults_.clear();
            if (policy.plugins) {
                setPhase(AgentPhase::Streaming);
                updateSnapshot();
            }
            step = Step::Exchange;
            continue;
        }

        // ---- steps 2..6: build, gate, exchange, recover, record ----------
        if (report && iter >= maxIters) {
            roleLastIters_ = maxIters;
            roleLastMarker_ = false;
            result.end = TurnEnd::IterationsExhausted;
            // The marker has to say why, and which tool it wanted: "[no report]" alone
            // cannot tell a silent model from an exhausted budget. A report turn with no
            // submit verb is a real shape -- a read-only helper answers in prose, its
            // whitelist holds no verb to call -- so that case must not print an empty
            // name, which read as a broken tool ('') and told the model nothing.
            const std::string who = roleName_.empty() ? std::string("the helper") : roleName_;
            result.text = "[no report] '" + who + "' ran out of tool budget (" +
                          std::to_string(maxIters) + " iterations) and never answered";
            if (!verb.empty()) result.text += " via '" + verb + "'";
            done = true;
            break;
        }
        ++iter;

        currentContent_.clear();
        currentReasoning_.clear();
        currentToolCalls_.clear();
        streamFinished_ = false;
        streamError_ = false;
        streamErrorMsg_.clear();
        lastFinishReason_.clear();
        streamPromptTokens_ = streamCompletionTokens_ = 0;

        // `reserve` exists to keep a call for the submit verb. A turn with no verb has
        // nothing to reserve, but it still needs the warning: without it the helper
        // explores until the budget is gone and the caller gets "[no report]".
        const int warningAt = verb.empty() ? 1 : reserve;
        if (report && !budgetNudged && warningAt > 0 && iter - 1 >= maxIters - warningAt) {
            budgetNudged = true;
            // With a verb, "call it now". Without one (a read-only helper's whitelist
            // holds no verb), asking for an empty tool name is worse than saying nothing:
            // it reads as a broken tool and the model keeps exploring until the budget is
            // gone -- which is exactly how a helper ran out at 4 iterations and returned
            // an empty report.
            const std::string left = std::to_string(maxIters - (iter - 1));
            addPersistedMessage(Message::User(
                "Tool budget nearly exhausted (" + left + " call(s) left of " +
                std::to_string(maxIters) + "). " +
                (verb.empty()
                     ? std::string("Stop exploring and answer in prose now, with what "
                                   "you already have.")
                     : "Stop exploring and call the '" + verb + "' tool now with what you have.")));
        }

        // Step 2a (design 02, section 3.6): pressure is measured on the HISTORY before
        // the derived blocks are added. Compacting after they are in the request mixes
        // "the conversation is too long" with "the panel text is long", and the rebuild
        // then has to happen twice. Compact first, assemble once, gate last -- and the
        // request is built exactly once here, so --dump-request prints one body.
        if (report || policy.plugins) compactHistoryIfNeeded();
        ChatRequest req = rebuild();
        // The send-time gate: one place decides whether this request may go out, and
        // it is the same place on every path (first send, retry, overflow recovery).
        if (!ensureRequestFits(req, rebuild, policy.plugins && contextNotices_)) {
            if (report) {
                // A report turn has no chat to explain itself in: the refusal IS the
                // report, so the caller can see it instead of an empty slot.
                const std::string out =
                    "[error] the context is over the send limit, so this turn was not sent. "
                    "The history is intact.";
                roleLastIters_ = iter;
                roleLastMarker_ = false;
                addPersistedMessage(Message::Assistant(out));
                setNarration(out);
                result.text = out;
            } else {
                setPhase(AgentPhase::Idle);
            }
            result.end = TurnEnd::Failed;
            done = true;
            break;
        }

        bool ok = exchangeOnce(req, params, policy);
        if (cancelRequested_.load()) break;

        // A forced tool_choice the API refuses: one retry with "auto" (a role pins
        // its submit tool, and a model without forced-choice support must still be
        // able to answer).
        if (report && params.forceSubmit && currentToolCalls_.empty() &&
            streamErrorMsg_.find("tool_choice") != std::string::npos) {
            debugLogWarnf("[Role][%s] forced tool_choice rejected, retrying with auto",
                          roleName_.c_str());
            TurnParams loose = params;
            loose.forceSubmit = false;
            currentContent_.clear();
            currentReasoning_.clear();
            currentToolCalls_.clear();
            streamError_ = false;
            streamErrorMsg_.clear();
            ChatRequest retry = buildTurnRequest(loose, policy);
            const auto retryBuild =
                rebuildWith([this, &loose, &policy] { return buildTurnRequest(loose, policy); });
            if (!ensureRequestFits(retry, retryBuild, policy.plugins && contextNotices_)) {
                result.end = TurnEnd::Failed;
                done = true;
                break;
            }
            ok = exchangeOnce(retry, loose, policy);
            if (cancelRequested_.load()) break;
        }

        if (!ok || streamError_) {
            std::string err = streamError_ ? streamErrorMsg_ : "stream failed";
            const int status = api_errors::statusOf(err);
            // Only a 400 (the server refused the body as sent) and a 413 (the
            // gateway's size limit) can be fixed by changing the request. 401, 402
            // and 429 are facts about the key, the balance and the rate.
            if (status != 400 && status != 413) {
                turnFailed_ = true;
                turnError_ = err;
                if (policy.plugins) {
                    // Error text first: the phase callback reads it to build the
                    // one-line report for the host terminal.
                    statusDraft_.errorMessage = err;
                    publishStatus(true);
                    setPhase(AgentPhase::Error);
                    setPhase(AgentPhase::Idle);
                    updateSnapshot();
                    done = true;
                    break;
                }
                const std::string out = "[error] " + err;
                roleLastIters_ = iter;
                roleLastMarker_ = false;
                addPersistedMessage(Message::Assistant(out));
                setNarration(out);
                result.end = TurnEnd::Stopped;
                result.text = out;
                done = true;
                break;
            }
            int httpRetry = 0;
            bool refusedToSend = false;
            while (httpRetry < kMaxHttpRetries) {
                ++httpRetry;
                if (status == 413 || api_errors::isContextOverflow(err)) {
                    // The overflow body prints the real window. When it is smaller
                    // than the one we assumed, adopt it: otherwise every long turn
                    // fails the same way.
                    const size_t apiWindow = api_errors::windowFrom(err);
                    if (apiWindow > 0 && apiWindow < effectiveContextWindow()) {
                        debugLogWarnf("[Context] API window %zu < assumed %zu: adopting", apiWindow,
                                      effectiveContextWindow());
                        configContextWindow = apiWindow;
                        contextBudget = Session::computeContextBudget(effectiveContextWindow(),
                                                                      configMaxTokens);
                        contextTokensDirty_ = true;
                        checkpointSent_ = false;
                    }
                    emergencyShrink();
                } else {
                    // A malformed body is our bug; an orphaned tool pair is the
                    // usual cause.
                    repairSession();
                }
                req = rebuild();
                // 413 = the body is over the gateway's limit: one attempt with every
                // attachment replaced by a note.
                if (status == 413) {
                    const size_t n = Session::stripAllImages(req.messages);
                    debugLogWarnf("[Image] HTTP 413: retrying with %zu attachment(s) dropped", n);
                }
                currentContent_.clear();
                currentReasoning_.clear();
                currentToolCalls_.clear();
                streamFinished_ = false;
                streamError_ = false;
                streamErrorMsg_.clear();
                streamPromptTokens_ = streamCompletionTokens_ = 0;
                // The recovery changed the history, so the gate runs again: a request
                // we know is over the ceiling is never sent.
                if (!ensureRequestFits(req, rebuild, policy.plugins && contextNotices_)) {
                    refusedToSend = true;
                    break;
                }
                ok = exchangeOnce(req, params, policy);
                if (cancelRequested_.load()) break;
                if (ok && !streamError_) break;
                err = streamError_ ? streamErrorMsg_ : "stream failed";
                const int again = api_errors::statusOf(err);
                if (again != 400 && again != 413) break;
            }
            if (cancelRequested_.load()) break;
            if (refusedToSend || !ok || streamError_) {
                session.popLastAssistant();
                std::string failMsg;
                if (refusedToSend) {
                    failMsg = "Error: the context is still over the send limit after "
                              "compression, so this turn was not sent. Nothing was lost -- the "
                              "history is intact. Retry with /compress, or start a new session "
                              "(start a new chat).";
                } else {
                    failMsg = std::string(HTTP_RETRY_FAILED) + err;
                    if (api_errors::statusOf(err) == 400) {
                        // Vision: a 400 is the usual symptom of sending images to a
                        // model that does not accept them.
                        bool hasImages = false;
                        for (const auto& m : session.getContextMessages())
                            if (!m.images.empty()) {
                                hasImages = true;
                                break;
                            }
                        if (hasImages) failMsg += IMAGE_400_HINT;
                    } else if (api_errors::statusOf(err) == 413) {
                        failMsg += "\nHint: the request body is over the 48 MiB gateway limit even "
                                   "with every image dropped. Start a new chat -- this "
                                   "history cannot shrink any further.";
                    }
                }
                addPersistedMessage(Message::Assistant(failMsg));
                turnFailed_ = true;
                turnError_ = failMsg;
                if (policy.plugins) {
                    setPhase(AgentPhase::Error);
                    setPhase(AgentPhase::Idle);
                    updateSnapshot();
                } else {
                    result.end = TurnEnd::Stopped;
                    result.text = failMsg;
                    setNarration(failMsg);
                }
                done = true;
                break;
            }
        }

        // The exchange produced something: record it (step 6).
        if (streamPromptTokens_ > 0 || streamCompletionTokens_ > 0)
            if (onTokenUsage) onTokenUsage(streamPromptTokens_, streamCompletionTokens_);
        if (report) {
            // The dock shows what the agent is doing NOW: its prose, or the call it is
            // about to make. Never the previous round's text.
            if (!currentContent_.empty())
                setNarration(currentContent_);
            else if (!currentToolCalls_.empty())
                setNarration("\u2192 " + currentToolCalls_.front().name);
        }

        if (!currentToolCalls_.empty()) {
            Message asst = Message::Assistant(currentContent_);
            asst.toolCalls = currentToolCalls_;
            asst.reasoningContent = currentReasoning_;
            addPersistedMessage(asst);
            pendingToolCalls_ = std::move(currentToolCalls_);
            toolResults_.clear();
            if (policy.plugins) {
                setPhase(AgentPhase::ExecutingTools);
                updateSnapshot();
            }
            step = Step::Tools;
            continue;
        }

        if (!currentContent_.empty()) {
            if (!report) {
                Message asst = Message::Assistant(currentContent_);
                asst.reasoningContent = currentReasoning_;
                addPersistedMessage(asst);
                // finish_reason=length with prose in hand: the API keeps the half
                // sentence and stops. Same treatment as the reasoning-length recovery
                // below -- continue inside the same turn with a model-facing note
                // (never user copy), at most twice.
                if (lastFinishReason_.find("length") != std::string::npos && lengthContinues < 2 &&
                    !cancelRequested_.load()) {
                    ++lengthContinues;
                    addPersistedMessage(Message::System(
                        "[Auto-recovery] The previous reply stopped at the output length limit "
                        "(finish_reason=length). Continue from exactly where it stopped without "
                        "repeating what you already wrote; if it was already complete, just end."));
                    setPhase(AgentPhase::Streaming);
                    updateSnapshot();
                    continue;
                }
                setPhase(AgentPhase::Idle);
                updateSnapshot();
                done = true;
                break;
            }
            // A report turn: prose with no submit call is nudged once, then taken as
            // the report -- a model that answers in prose still answered.
            //
            // A turn with NO verb has nothing to nudge towards: the read-only helper's
            // whitelist holds no submit tool, so "please call the '' tool" named an empty
            // name, cost an iteration and drew a complaint from the model ("there is no
            // tool with an empty name") instead of an answer. For that shape the prose
            // below IS the report, first time.
            if (!verb.empty() && !nudged && streamErrorMsg_.empty() && iter < maxIters) {
                nudged = true;
                addPersistedMessage(Message::Assistant(currentContent_));
                addPersistedMessage(
                    Message::User("Please call the '" + verb + "' tool to submit your result."));
                continue;
            }
            roleLastIters_ = iter;
            roleLastMarker_ = false;
            addPersistedMessage(Message::Assistant(currentContent_));
            setNarration(currentContent_);
            result.end = TurnEnd::Stopped;
            result.text = currentContent_;
            done = true;
            break;
        }

        if (!report && !currentReasoning_.empty()) {
            // Stream finished with reasoning but no content.
            const bool hitLength = lastFinishReason_.find("length") != std::string::npos;
            if (hitLength && reasoningLengthRetries_ < 2 && !cancelRequested_.load()) {
                // Reasoning consumed the whole output budget, so no answer was
                // generated: retry with a bigger budget and a blunt instruction.
                ++reasoningLengthRetries_;
                const int doubled = (configMaxTokens > kMaxOutputTokens / 2) ? kMaxOutputTokens
                                                                             : configMaxTokens * 2;
                configMaxTokens = std::max(configMaxTokens, doubled);
                addPersistedMessage(Message::System(
                    "[Auto-recovery] Reasoning consumed the entire output budget "
                    "(finish_reason=length) and no answer was produced. Act in this message: "
                    "call the tool that makes progress, or give the final answer. Keep the "
                    "thinking to a few lines -- do not re-plan the same step."));
                setPhase(AgentPhase::Streaming);
                updateSnapshot();
                continue;
            }
            Message asst =
                Message::Assistant("[Stream ended after reasoning - no response generated]");
            asst.reasoningContent = currentReasoning_;
            addPersistedMessage(asst);
            setPhase(AgentPhase::Idle);
            updateSnapshot();
            done = true;
            break;
        }

        if (report) {
            // A report turn that got nothing usable: say so instead of staying silent.
            const std::string out =
                !streamErrorMsg_.empty()
                    ? "[error] " + streamErrorMsg_
                    : "[no report] '" + roleName_ + "' returned no text and no tool call";
            roleLastIters_ = iter;
            roleLastMarker_ = out.rfind("[no report]", 0) == 0;
            addPersistedMessage(Message::Assistant(out));
            setNarration(out);
            result.end = TurnEnd::Stopped;
            result.text = out;
            done = true;
            break;
        }

        setPhase(AgentPhase::Idle);
        updateSnapshot();
        done = true;
    }

    // ---- step 9: the end of the turn -------------------------------------
    if (!report) {
        statusDraft_.state = AgentState::Idle;
        statusDraft_.statusMessage = "Ready";
        statusDraft_.streamingText.clear();
        statusDraft_.reasoningText.clear();
        statusDraft_.toolProgressCurrent = statusDraft_.toolProgressTotal = 0;
        statusDraft_.currentToolName.clear();
        publishStatus(true);
        setPhase(AgentPhase::Idle);
    }
    if (snapSeq >= 0) {
        std::string endErr;
        if (!snapshot::endTurn(snapshotStore_, snapSeq, endErr))
            debugLogWarnf("[Agent] snapshot end failed: %s", endErr.c_str());
    }
    return result;
}
