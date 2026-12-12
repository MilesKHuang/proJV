// proJV -- the /wish mode state.
//
// A wish is "I want this built; decide the details yourself and do not stop until
// the TODO list is empty". It is NOT a goal in the CodeWhale sense: there is no
// external verification, the TODO checklist the model wrote IS the definition of
// done, and the user can watch it in the dock.
//
// Deliberately tiny: everything a wish needs (the original request, the TODO, the
// overview) is already injected every turn by Agent::buildChatRequest(). All this
// struct adds is a switch, a pass counter and two stop conditions.
#pragma once
#include <string>

struct Wish {
    bool active = false;
    std::string objective;

    // Completed passes through runAgentTurnLoop while active.
    int passes = 0;
    // Consecutive passes that called no tool at all (the model talked instead of
    // working). Two in a row means it is stuck, not thinking.
    int idleRounds = 0;
    // wish_decide calls recorded under this wish.
    int decisions = 0;

    // Set by the wish_block tool: the model says it cannot continue.
    bool blocked = false;
    std::string blockReason;

    // Internal: any tool call in the current pass sets this. Reset per pass.
    bool progressedThisPass = false;
    // A TODO list was seen at least once. Without it "the TODO is empty" would mean
    // both "finished" and "never started", and every wish would end after one pass.
    bool sawTodo = false;

    void reset(const std::string& objectiveText) {
        active = true;
        objective = objectiveText;
        passes = 0;
        idleRounds = 0;
        decisions = 0;
        blocked = false;
        blockReason.clear();
        progressedThisPass = false;
        sawTodo = false;
    }
    void clear() {
        active = false;
        objective.clear();
        passes = 0;
        idleRounds = 0;
        decisions = 0;
        blocked = false;
        blockReason.clear();
        progressedThisPass = false;
        sawTodo = false;
    }
};

namespace wish_mode {

// The line a wish gets after its FIRST pass with no tool call. State, not a verdict:
// the earlier wording ("nothing advanced", "not progress", "take the next action now")
// read as an accusation to a model that was thinking, and it answered by inventing
// work -- measured: ten passes in a row, none of them needed.
//
// The ending rule ("a second pass ends the wish") is told ONLY when nothing is open.
// A model with a live checklist must not be pressured by a countdown; a model whose
// list is clear gets the one fact it needs to stop cleanly. `todoOpen` is the caller's
// hasUnfinishedTodo(), `todo` the remaining list (may be empty).
inline std::string idleNudge(bool todoOpen, const std::string& todo) {
    std::string nudge = "[wish] This pass ended without a tool call.";
    if (todoOpen && !todo.empty()) nudge += " Still open:\n" + todo;
    nudge += "\nCall update_todo(action=\"done\") if the work is finished; otherwise continue.";
    if (!todoOpen) nudge += "\nA second pass without a tool call ends the wish.";
    return nudge;
}

// Two idle passes in a row: the model produced no tool call twice, so no amount of
// further passes will advance the TODO. Reported with the remaining checklist.
// The FIRST idle pass is not silent any more: the turn chain injects one state line
// (idleNudge above), because a model that is only talking cannot tell from its own
// transcript why the wish ended.
constexpr int kMaxIdleRounds = 2;
// Hard ceiling. 50 passes is roughly a day of file edits; past that the wish is
// almost certainly mis-specified rather than unfinished. The model is told the
// number now (wishSystemMessage), so "not enough turns" stops being an excuse.
constexpr int kMaxPasses = 50;

} // namespace wish_mode
