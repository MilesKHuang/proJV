// The SDK's internal glue: the one-way mappings out of the engine's types, and the
// Harness instance every SDK translation unit shares.
//
// Not installed, not part of the public surface: `include/projv/sdk.h` is what a host
// includes, and it knows nothing about this file. The split exists because the
// mappings are needed by both harness_session.cpp (the assembly) and harness_api.cpp
// (the methods), and two copies of "events::Kind -> EventKind" is exactly how the SDK
// event stream would drift from the engine's.
#pragma once

// Angle brackets on purpose: projv/sdk.h is an INSTALLED header (include/, not src/),
// so it is an interface this tree consumes, not a file relative to src/.
#include <projv/sdk.h>

#include "client/models.h"
#include "core/agent/agent.h"
#include "core/runtime/events.h"
#include "core/runtime/engine.h"
#include "platform/process/iprocess_runner.h"

#include <condition_variable>
#include <deque>
#include <future>
#include <mutex>
#include <thread>

namespace projv {

// ---- the one-way mappings (defined in harness.cpp) ----------------------
::ApprovalMode toEngine(ApprovalMode m);
::ApprovalAnswer toEngine(ApprovalAnswer a);
Engine::BuiltinTools toEngine(BuiltinTools b);
ToolParameter toEngine(const ToolParam& p);
Agent::ScriptedReply toEngine(const TestReply& r);
std::vector<TestMessage> toSdk(const std::vector<Message>& msgs);
EventKind toSdk(events::Kind k);
// The platform singleton (exe dir, config dir) exists before any path is resolved.
// Idempotent, and the first harness in the process does it.
void ensurePlatform();

// ---- the grant record (defined in harness_state.cpp) -------------------
// One command per line. A host that names a file in `rememberGrantsIn` gets exactly
// that: the record survives the process, and nothing else is written anywhere.
std::vector<std::string> readGrantFile(const std::string& path);
void appendGrantFile(const std::string& path, const std::string& command);

// ---- the instance ------------------------------------------------------

struct Harness::Impl {
    struct AskResult {
        std::string text;
        std::string error;
    };
    struct Item {
        std::string text;
        std::vector<ImageAttachment> images;
        bool answer = false; // ask(): wait for the text, and hand it back
        std::shared_ptr<std::promise<AskResult>> done;
    };

    Harness* owner = nullptr;
    HarnessConfig cfg;
    // The runner is declared BEFORE rt on purpose: members are destroyed in reverse
    // order, and ~Engine() calls agent_->cancel() -> tools_.cancelAll() ->
    // procRunner_->Cancel(). With the runner declared after rt, that pointer was
    // already freed and the first destructor ran off the end of a dead object.
    // (The TUI gets this for free: its runner is owned by main and outlives everything.)
    std::unique_ptr<IProcessRunner> runner;
    Engine rt;
    bool ok = false;
    std::string error;
    std::string askError;

    std::mutex mutex;
    std::condition_variable wake; // "there is work" / "stop"
    std::condition_variable idle; // "a turn finished"
    std::deque<Item> queue;
    std::thread worker;
    bool started = false;
    bool stopRequested = false;
    bool working = false;
    // Completed turns, ask() and submitAsync() alike. A host asserts "one line in, one
    // turn out" against this instead of counting events.
    int turnsDone = 0;

    ~Impl();
    // Stop the worker thread and join it. Idempotent; ~Harness calls it before any
    // member declared after impl_ (the callbacks) is destroyed. The turn in flight is
    // cancelled first (the same request ESC makes), so the join comes back after the
    // turn unwinds rather than after it finishes its work.
    void stop();
    void enqueue(Item item);
    void loop();
    // Push the current state to owner->onState, if the host subscribed.
    void pushState();
};

} // namespace projv
