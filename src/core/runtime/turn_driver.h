// The turn chain: does this turn continue? (design "SDK", 7.0)
//
// runTurnLoop used to decide that with a run of `if`s inside a `for(;;)`: an image
// the model asked to see, a squad that just finished, a background task that ended, a
// queued user line, a wish with an open checklist. Each of them said "run another
// turn" or "stop". Nobody could see the priority order without reading the whole
// function, and adding a sixth reason meant editing the middle of the loop.
//
// It is a chain now: one row per reason, ordered by a value of the type rather than by
// the order somebody happened to register them, and the loop is a walk over it. This
// header is the part a test can reach -- the enums, the order, and what a decision
// means -- while the drivers themselves are SessionRuntime member functions (they read
// private session state, and a public driver interface would have to expose it).
//
// This is NOT a user-facing feature: the design explicitly refuses to make it
// configurable (7.0), because every reason a turn continues is engine state, not a
// user's opinion.
#pragma once

namespace turn_driver {

// One reason a turn continues. The integer values ARE the priority: lower runs first.
enum class Order {
    Image = 0, // a view_image round: inject the attachments, then keep going
    Squad = 1, // a squad finished inside the turn: report it, then keep going
    Task = 2,  // a background task ended: feed its output back
    Queue = 3, // the user queued a line: leave the loop so it is not hidden
    Wish = 4,  // a wish with an open checklist: another pass
};

// What one driver decided.
//   Stop     -- not mine, ask the next one;
//   Continue -- I changed the turn's input; run another turn;
//   Break    -- leave this turn loop now (the queue has work, or the user cancelled).
// The design's `BreakToQueue` is this Break: the queue is the only driver that wants
// it, and a second name for one effect is how two names drift apart.
enum class Decision { Stop, Continue, Break };

// The chain, in the order the loop has always used. `SessionRuntime::driverChain()`
// builds its rows from exactly this list, and tests/unit/test_turn_driver.cpp pins it:
// a registration that reorders these would be a behaviour change nobody asked for.
inline constexpr Order kChain[] = {Order::Image, Order::Squad, Order::Task, Order::Queue,
                                   Order::Wish};
inline constexpr int kChainLength = 5;

// The one rule the loop applies to a driver's answer.
inline constexpr bool actsOnTurn(Decision d) {
    return d != Decision::Stop;
}
inline constexpr bool leavesLoop(Decision d) {
    return d == Decision::Break;
}

} // namespace turn_driver
