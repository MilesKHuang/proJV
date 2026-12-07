#include "doctest.h"

#include "core/agent/agent_types.h"

TEST_CASE("turn params: the defaults are the main agent") {
    // Design 12, section 3: the main agent is not a special case, it is the turn
    // with nothing set. If a default ever changes, the main agent changes with it.
    const TurnParams p;
    CHECK(p.submitTool.empty());
    CHECK_FALSE(p.forceSubmit);
    CHECK(p.finishFlag.empty());
    CHECK(p.maxToolIters == 0);   // no cap
    CHECK(p.submitReserve == 0);  // nothing reserved
    CHECK(p.depth == 0);          // may not dispatch
    CHECK(p.maxChildren == 0);
    CHECK(p.mayWrite);            // the main agent may write
}

TEST_CASE("turn params: a role is the same struct with different values") {
    TurnParams role;
    role.submitTool = "research_turn";
    role.forceSubmit = true;
    role.finishFlag = "finish";
    role.maxToolIters = 8;
    role.submitReserve = 1;
    role.mayWrite = false;

    CHECK(role.submitTool == "research_turn");
    CHECK(role.maxToolIters == 8);
    CHECK_FALSE(role.mayWrite);
    // A role may not dispatch: depth stays 0 unless the host raises it (3a).
    CHECK(role.depth == 0);

    const TurnResult r;
    CHECK(r.end == TurnEnd::Stopped);
    CHECK(r.text.empty());
    CHECK_FALSE(r.finishFlagSet);
}
