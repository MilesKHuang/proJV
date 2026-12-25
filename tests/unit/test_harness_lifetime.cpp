// tests/unit/test_harness_lifetime.cpp
//
// Destroying a Harness while its worker thread is in the middle of a turn.
//
// The callbacks (onEvent, onTurnComplete, ...) are declared after impl_ in
// sdk.h, so the implicit destruction order destroyed them first and ~Impl only
// joined the worker afterwards. A turn still finishing then called a destroyed
// std::function. The Android demo hit exactly that (SIGSEGV inside the onEvent
// lambda) when closing a harness while the model was in a tool call: the "Places"
// app closed its harness mid-turn.
//
// The test: start a turn whose scripted reply takes a moment, destroy the
// harness while it is running, and require that the worker was joined before
// the callbacks died -- the reply completes and the events were delivered.
#include "doctest.h"

#include <projv/sdk.h>

#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

TEST_CASE("harness: destroying it mid-turn joins the worker before the callbacks are destroyed") {
    std::atomic<bool> entered{false};
    std::atomic<bool> finished{false};
    std::atomic<int> events{0};

    projv::HarnessConfig cfg;
    cfg.testResponder = [&](const std::vector<projv::TestMessage>&) {
        entered = true;
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
        finished = true;
        projv::TestReply r;
        r.text = "late reply";
        return r;
    };
    auto h = std::make_unique<projv::Harness>(cfg);
    REQUIRE(h->ok());
    h->onEvent = [&](const projv::Event&) { events.fetch_add(1); };
    h->submitAsync("hello");
    for (int i = 0; i < 400 && !entered.load(); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    REQUIRE(entered.load());

    // Mid-turn: the worker must be stopped and joined while onEvent is still alive.
    h.reset();

    CHECK(finished.load());
    CHECK(events.load() > 0);
}

// Closing the window is a stop request, the same one ESC makes. Before this the
// destructor only joined: the turn in flight was never cancelled, so it ran to its
// natural end under a window that was already closing -- a dispatched batch for as
// long as its helpers kept going.
TEST_CASE("harness: destroying it mid-turn cancels the turn instead of letting it finish") {
    std::atomic<bool> entered{false};
    std::mutex endMutex;
    std::string endReason;

    projv::HarnessConfig cfg;
    cfg.testResponder = [&](const std::vector<projv::TestMessage>&) {
        entered = true;
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
        projv::TestReply r;
        r.text = "late reply";
        return r;
    };
    auto h = std::make_unique<projv::Harness>(cfg);
    REQUIRE(h->ok());
    h->onEvent = [&](const projv::Event& e) {
        if (e.kind != projv::EventKind::TurnEnd) return;
        std::lock_guard<std::mutex> lk(endMutex);
        endReason = e.reason;
    };
    h->submitAsync("hello");
    for (int i = 0; i < 400 && !entered.load(); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    REQUIRE(entered.load());

    h.reset(); // what closing the window does

    std::lock_guard<std::mutex> lk(endMutex);
    // The turn ended as cancelled, not as a turn that answered and went idle.
    CHECK(endReason == "cancelled");
}
