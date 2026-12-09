// What goes into a request: the prefix, the compaction rules and the send gate.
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
#include "client/request.h"

namespace {

// The compaction timestamp, in the one format the sessions table stores (design 02,
// 3.2). Local time: it is a diagnostic for a human reading the row.
std::string nowIso8601() {
    const std::time_t t = std::time(nullptr);
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%S", &tm);
    return std::string(buf);
}

} // namespace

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

void Agent::emergencyShrink() {
    compactSession(true);
    session.pruneForContext(contextBudget.availableInput);
    repairSession();
    contextTokensDirty_ = true;
    contextWarningSent_ = false;
    checkpointSent_ = false;
}

bool Agent::historyOverSendCeiling(size_t historyTokens, size_t availableInput) {
    if (availableInput == 0) return false; // a window we cannot reason about
    const size_t sendMax = availableInput - availableInput / 20; // 95%, same as the gate
    return historyTokens >= sendMax;
}

bool Agent::compactHistoryIfNeeded() {
    // Only the history is measured here: getEstimatedContextTokens() counts the session
    // and the tool schemas, never the derived blocks (they live in the request).
    const size_t avail = contextBudget.availableInput;
    if (!historyOverSendCeiling(getEstimatedContextTokens(), avail)) return false;
    // Same remedy the gate uses, in the same order: summary, prune, repair.
    const CompactionResult r = compactSession(true);
    if (r == CompactionResult::Done) {
        session.pruneForContext(avail);
        repairSession();
        contextWarningSent_ = false;
        checkpointSent_ = false;
    }
    contextTokensDirty_ = true;
    debugLogf("[Compact] history-first: %s (budget %zu)", r == CompactionResult::Done ? "compacted"
                                                                                     : "kept",
              avail);
    return r == CompactionResult::Done;
}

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

bool Agent::ensureRequestFits(ChatRequest& req, const std::function<ChatRequest()>& rebuild,
                              bool checkpoints) {
    const size_t avail = contextBudget.availableInput;
    if (avail == 0) return true; // a window we cannot reason about: send, do not block

    // The caller's own builder: a role's request is not the main agent's, so the
    // gate must re-measure the request the caller will actually send.
    auto rebuildRequest = [this, &req, &rebuild]() {
        if (rebuild)
            req = rebuild();
        else
            req = buildChatRequest();
    };

    size_t est = estimateRequestTokens(req);
    // 90%: a checkpoint. It changes what the model writes down, not what we send.
    // A worker gets no such instruction: `checkpoints` is the plugin switch.
    if (checkpoints && est >= avail - avail / 10) {
        if (!checkpointSent_) {
            injectCheckpoint();
            checkpointSent_ = true;
            rebuildRequest();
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
        rebuildRequest();
        est = estimateRequestTokens(req);
    }
    if (est < sendMax) return true;

    char msg[512];
    snprintf(msg, sizeof(msg),
             "[context] Compression %s: the request is still ~%zuK of a %zuK send limit "
             "(window %zuK), so this turn was not sent. The history is intact. Retry with "
             "/compress, or start a new chat.",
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
    const int64_t cursor = session.applyCompaction(plan, s);
    // The state row records what was summarized (design 02, 3.3). Written here, in the
    // one place a summary is ever applied, so no caller can forget it -- and the
    // summarized message rows stay in the database; the cursor is what a later load
    // starts from.
    if (storage && storage->isOpen()) {
        // A live session's messages carry id 0 in memory (the row is written by a queued
        // insert), so applyCompaction() cannot name the last row it covered and the
        // cursor would be 0 -- which on reload loads EVERYTHING back on top of the
        // summary. The database knows the transcript order: the cursor is the row that
        // is (the rows we did not summarize) from the end.
        int64_t effective = cursor;
        if (effective <= 0) {
            const int unsummarized =
                static_cast<int>(session.messageCount()) -
                static_cast<int>(plan.summarizeIndices.size());
            effective = storage->messageIdBeforeTail(unsummarized);
            debugLogf("[Compact] cursor from the database: %lld (in memory it was %lld, "
                      "%d row(s) kept)",
                      (long long)effective, (long long)cursor, unsummarized);
        }
        storage->setCompactState(effective, s, nowIso8601());
    }
    debugLogf("[Compact] applied: summarized %zu messages -> summary %zu bytes (cursor %lld)",
              plan.summarizeIndices.size(), s.size(), static_cast<long long>(cursor));
    return CompactionResult::Done;
}

std::string Agent::summarizeConversationForSharing() {
    // 1. The three per-turn blocks are summaries the model already wrote. They are the
    //    anchor for a squad -- "what am I supposed to be doing" -- so they are kept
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
    //    applied to the session, so a squad run can never rewrite the conversation.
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
    // request must not be the only thing a squad sees.
    return s + "\n\n" + blocks;
}

ChatRequest Agent::buildChatRequest() const {
    // Vision: the history's attachments would otherwise be re-encoded and re-sent on
    // every single request (see Session::stripOldImages). Only the newest image
    // message keeps its bytes; this copy is what leaves the process, so the
    // transcript and the DB are untouched.
    std::vector<Message> messages = session.getContextMessages();
    {
        const size_t dropped = Session::stripOldImages(messages);
        if (dropped > 0)
            debugLogf("[Image] request: dropped %zu older attachment(s), newest kept", dropped);
    }
    ChatRequest req = buildBaseRequest(model_, configMaxTokens, configTemperature,
                                       std::move(messages), getFilteredToolDefinitions());
    req.reasoningEffort = configReasoningEffort;
    // The matched market skills (design 13, 7.2). This copy is what leaves the
    // process: the transcript and the database never see it, so a squad that matched
    // once does not follow the conversation around, and a turn with no match adds
    // exactly nothing.
    if (!turnSkillBlock_.empty()) {
        const size_t at = req.messages.empty() || req.messages.front().role != "system" ? 0 : 1;
        req.messages.insert(req.messages.begin() + static_cast<std::ptrdiff_t>(at),
                            Message::System(turnSkillBlock_));
    }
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
