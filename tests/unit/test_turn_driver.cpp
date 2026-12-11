// The turn chain's vocabulary (design "SDK", 7.0).
//
// The loop itself needs a whole session to exercise; what it must never lose is the
// PRIORITY: image before squad before task before queue before wish, in that order.
// That order used to be the order of five `if` blocks inside runTurnLoop, so a
// refactor could change it without a single line looking wrong. It is a value of the
// type now, and this file pins the value.
#include "doctest.h"

#include "core/runtime/turn_driver.h"

TEST_CASE("turn chain: the order is the enum's, and it is the loop's") {
    using turn_driver::Order;
    REQUIRE(turn_driver::kChainLength == 5);
    CHECK(turn_driver::kChain[0] == Order::Image);
    CHECK(turn_driver::kChain[1] == Order::Squad);
    CHECK(turn_driver::kChain[2] == Order::Task);
    CHECK(turn_driver::kChain[3] == Order::Queue);
    CHECK(turn_driver::kChain[4] == Order::Wish);
    // Strictly increasing: a row registered out of order would be visible here rather
    // than as a squad running before an image nobody can explain.
    for (int i = 1; i < turn_driver::kChainLength; ++i)
        CHECK(static_cast<int>(turn_driver::kChain[i - 1]) <
              static_cast<int>(turn_driver::kChain[i]));
}

TEST_CASE("turn chain: a decision says who acts and who leaves") {
    using turn_driver::Decision;
    // Stop is the only answer that hands the question to the next driver.
    CHECK_FALSE(turn_driver::actsOnTurn(Decision::Stop));
    CHECK(turn_driver::actsOnTurn(Decision::Continue));
    CHECK(turn_driver::actsOnTurn(Decision::Break));
    // Only Break leaves the loop; Continue runs one more turn with new input.
    CHECK_FALSE(turn_driver::leavesLoop(Decision::Continue));
    CHECK(turn_driver::leavesLoop(Decision::Break));
    CHECK_FALSE(turn_driver::leavesLoop(Decision::Stop));
}
