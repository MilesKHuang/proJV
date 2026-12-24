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

// The tools whose success counts as progress in a wish pass (design 05, P3-1). Every
// tool is work EXCEPT the bookkeeping ones: rewriting the plan (update_todo),
// recording a decision (wish_decide), ending the wish (wish_block) and editing the
// note file (update_memory) change no work product. Counting them was how
// "update_todo pass, empty pass, update_todo pass ..." kept idleRounds at 0 until
// the 50-pass ceiling.
inline bool isWorkTool(const std::string& name) {
    return name != "update_todo" && name != "wish_decide" && name != "wish_block" &&
           name != "update_memory";
}

// Does one tool call count as a wish pass's progress? A work tool that SUCCEEDED:
// the bookkeeping tools do not count, and a call that answered "Error: ..." did
// nothing either. The one place Agent::executeToolInner asks.
inline bool countsAsProgress(const std::string& toolName, bool isError) {
    return !isError && isWorkTool(toolName);
}

// The line a wish gets after its FIRST pass with no progress. State, not a verdict:
// the earlier wording ("nothing advanced", "not progress", "take the next action now")
// read as an accusation to a model that was thinking, and it answered by inventing
// work -- measured: ten passes in a row, none of them needed.
//
// "No progress" means no WORK tool ran (isWorkTool): a pass that only edited the
// checklist or the memory file moved no work product.
//
// The ending rule ("a second pass ends the wish") is told ONLY when nothing is open.
// A model with a live checklist must not be pressured by a countdown; a model whose
// list is clear gets the one fact it needs to stop cleanly. wishStopReason agrees:
// the idle stop only fires once nothing is open. `todoOpen` is the caller's
// hasUnfinishedTodo(), `todo` the remaining list (may be empty).
inline std::string idleNudge(bool todoOpen, const std::string& todo) {
    std::string nudge =
        "[wish] This pass did no work: no work tool ran (changing the checklist is not work).";
    if (todoOpen && !todo.empty()) nudge += " Still open:\n" + todo;
    nudge += "\nCall update_todo(action=\"done\") if the work is finished; otherwise continue.";
    if (!todoOpen) nudge += "\nA second pass without work ends the wish.";
    return nudge;
}

// Two passes in a row without real progress (no work tool succeeded) with the
// checklist clear: no amount of further passes will advance anything. Reported with
// the remaining checklist. An OPEN checklist keeps the wish alive (wishStopReason
// fires idle only when nothing is open) -- the same rule the nudge tells the model.
// The FIRST idle pass is not silent any more: the turn chain injects one state line
// (idleNudge above), because a model that is only talking cannot tell from its own
// transcript why the wish ended.
constexpr int kMaxIdleRounds = 2;
// Hard ceiling. 50 passes is roughly a day of file edits; past that the wish is
// almost certainly mis-specified rather than unfinished. The model is told the
// number now (wishSystemMessage), so "not enough turns" stops being an excuse.
constexpr int kMaxPasses = 50;

} // namespace wish_mode
