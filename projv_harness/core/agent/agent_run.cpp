// The turn loop's main-agent consumer.
//
// The loop itself lives in agent_loop.cpp (design 01, section 4.2): run() is the
// wrapper that says "this is the main agent's turn" and hands the loop the strategy
// values the main agent uses. Nothing else in the tree calls run() on a role, and
// nothing in this file knows about roles.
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
#include <sstream>
#include <set>
#include <unordered_map>
#include "core/agent/agent_internal.h"

void Agent::run() {
    debugLog("[Agent] run: BEGIN");
    // Everything a main turn differs by comes from this agent's declaration
    // (agent_archetypes.h): the user answers approvals, the stream is published, the
    // plugins run. The entry point itself says "this is not a report turn".
    TurnPolicy policy = policyFor(false);
    policy.reportProtocol = false;
    (void)runTurnLoop(TurnParams{}, policy);
    debugLog("[Agent] run: END");
}

StreamCallbacks Agent::makeCallbacks(bool publish) {
    StreamCallbacks cb;
    Agent* self = this;
    auto batchCnt = std::make_shared<int>(0);
    // R1: flush every token so the TUI streams reasoning/content in real time.
    // Publishing (the snapshot copy + the repaint request) is throttled to one per
    // frame inside publishStatus; accumulating the text is not.
    static constexpr int BATCH_INTERVAL = 1;
    auto publishedSince = [self](int64_t before) {
        return self->lastPublishMs_.load(std::memory_order_relaxed) != before;
    };
    cb.onText = [self, batchCnt, publish, publishedSince](const std::string& t) {
        // The accumulation is unconditional: a role that does not publish still
        // needs the text as its report (design 01, 4.2.1).
        self->currentContent_ += t;
        if (self->onDelta) self->onDelta(t, false);
        if (!publish) return;
        if (++(*batchCnt) % BATCH_INTERVAL == 0) {
            self->statusDraft_.state = AgentState::Thinking;
            self->statusDraft_.streamingText = self->currentContent_;
            self->statusDraft_.reasoningText = self->currentReasoning_;
            const int64_t before = self->lastPublishMs_.load(std::memory_order_relaxed);
            self->publishStatus();
            // The repaint request rides on the publish decision: a tick whose
            // snapshot was not published would only redraw the previous frame.
            if (publishedSince(before) && self->onStreamingTick) self->onStreamingTick();
        }
    };
    cb.onThinking = [self, batchCnt, publish, publishedSince](const std::string& t) {
        self->currentReasoning_ += t;
        if (self->onDelta) self->onDelta(t, true);
        if (!publish) return;
        if (++(*batchCnt) % BATCH_INTERVAL == 0) {
            self->statusDraft_.state = AgentState::Thinking;
            self->statusDraft_.streamingText = self->currentContent_;
            self->statusDraft_.reasoningText = self->currentReasoning_;
            const int64_t before = self->lastPublishMs_.load(std::memory_order_relaxed);
            self->publishStatus();
            if (publishedSince(before) && self->onStreamingTick) self->onStreamingTick();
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
    cb.onFinish = [self, publish]() {
        self->streamFinished_ = true;
        if (!publish) return; // flush final state so the UI sees the complete text
        self->statusDraft_.streamingText = self->currentContent_;
        self->statusDraft_.reasoningText = self->currentReasoning_;
        self->publishStatus(true);
    };
    cb.onUsage = [self](int p, int c) {
        self->streamPromptTokens_ = p;
        self->streamCompletionTokens_ = c;
        // Reported here as well as once per round by the loop, exactly as before
        // the loop was extracted: the front-ends count what this hook hands them.
        if (self->onTokenUsage) self->onTokenUsage(p, c);
    };
    cb.onError = [self](const std::string& e) {
        self->streamError_ = true;
        self->streamErrorMsg_ = e;
    };
    return cb;
}
