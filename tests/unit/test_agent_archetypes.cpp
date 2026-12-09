// The declarative agent table (design 01, section 4.3).
//
// Four kinds, one row each, and the row is what the assembly site reads. The test
// pins the two things a wrong row would silently change:
//
//   * who may dispatch and whose children are read-only -- the security boundary
//     ("a fan-out child is read-only") lives here, not in a comment;
//   * what each kind's turn looks like -- approval path, publishing, plugins --
//     because that is the whole content of "one loop, different strategy values".
#include "doctest.h"

#include "client/deepseek.h"
#include "core/agent/agent.h"
#include "core/agent/agent_archetypes.h"
#include "core/tool/registry.h"

using agent_archetype::Kind;

TEST_CASE("archetypes: the table says who dispatches and whose children are read-only") {
    // main and daily: own writes allowed, the agents they fan out may not write.
    CHECK(agent_archetype::decl(Kind::Main).mayWrite);
    CHECK(agent_archetype::decl(Kind::Main).readonlyChildren);
    CHECK(agent_archetype::decl(Kind::Daily).mayWrite);
    CHECK(agent_archetype::decl(Kind::Daily).readonlyChildren);
    // A supervisor dispatches writable workers: only a squad may do that.
    CHECK(agent_archetype::decl(Kind::Supervisor).mayDispatch);
    CHECK_FALSE(agent_archetype::decl(Kind::Supervisor).readonlyChildren);
    // A worker never dispatches, whatever tools it happens to be handed.
    CHECK_FALSE(agent_archetype::decl(Kind::Worker).mayDispatch);
    CHECK_FALSE(agent_archetype::decl(Kind::Supervisor).readonlyChildren);
}

TEST_CASE("archetypes: storage and the submit tool follow the kind") {
    CHECK(agent_archetype::decl(Kind::Main).sessionStorage);
    CHECK(agent_archetype::decl(Kind::Daily).sessionStorage);
    CHECK_FALSE(agent_archetype::decl(Kind::Supervisor).sessionStorage);
    CHECK_FALSE(agent_archetype::decl(Kind::Worker).sessionStorage);
    CHECK_FALSE(agent_archetype::decl(Kind::Main).hasSubmitTool);
    CHECK(agent_archetype::decl(Kind::Worker).hasSubmitTool);
    CHECK(agent_archetype::decl(Kind::Worker).defaultMaxIters >= 1);
}

TEST_CASE("archetypes: apply() sets the slots the loop reads") {
    DeepSeekClient client;
    ToolRegistry tools;

    Agent worker(client, tools);
    agent_archetype::apply(worker, Kind::Worker);
    const TurnPolicy w = worker.policyFor(true);
    CHECK(w.approval == ApprovalPath::Auto); // no dialog: the whitelist is the model
    CHECK_FALSE(w.publishStream);            // a role publishes nothing
    CHECK_FALSE(w.plugins);                  // and runs none of the plugin steps
    CHECK(w.reportProtocol);                 // it does produce a report

    Agent main(client, tools);
    agent_archetype::apply(main, Kind::Main);
    const TurnPolicy m = main.policyFor(false);
    CHECK(m.approval == ApprovalPath::Dialog); // the user answers
    CHECK(m.publishStream);
    CHECK(m.plugins);
    CHECK_FALSE(m.reportProtocol);

    Agent daily(client, tools);
    agent_archetype::apply(daily, Kind::Daily);
    CHECK(daily.policyFor(false).approval == ApprovalPath::Deny); // nobody can click
}

TEST_CASE("archetypes: an undeclared agent still runs the entry point's own row") {
    // Nothing calls apply() on the main agent's default path, on a readonly helper or
    // on any Agent a test builds. An undeclared role turn must still be a role turn:
    // running it as the main agent would publish its stream and open dialogs.
    DeepSeekClient client;
    ToolRegistry tools;
    Agent a(client, tools);
    const TurnPolicy asRole = a.policyFor(true);
    CHECK(asRole.approval == ApprovalPath::Auto);
    CHECK_FALSE(asRole.publishStream);
    CHECK_FALSE(asRole.plugins);
    CHECK(asRole.reportProtocol);

    Agent b(client, tools);
    const TurnPolicy asMain = b.policyFor(false);
    CHECK(asMain.approval == ApprovalPath::Dialog);
    CHECK(asMain.publishStream);
    CHECK(asMain.plugins);
    CHECK_FALSE(asMain.reportProtocol);
}
