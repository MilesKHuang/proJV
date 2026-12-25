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

// ---- the factory's input (design "Agent factory", Phase 1) ---------------------

TEST_CASE("spec: a preset carries its own boundary, not a session's") {
    // The plan's section 5.2.1 in one assertion: two agents may live inside one session and
    // still have different file boundaries, because the boundary travels in the Spec
    // instead of being captured once by every tool at registration.
    ToolPaths a("D:/work/alpha");
    a.addRoot("D:/work/alpha/projv_files", true);
    ToolPaths b("D:/work/beta");
    b.addRoot("D:/work/beta/projv_files", true);

    const agent_archetype::Spec sa = agent_archetype::readonlyWorkerSpec(a);
    const agent_archetype::Spec sb = agent_archetype::readonlyWorkerSpec(b);
    // Compared against what ToolPaths reports, not against the literal above: the
    // roots are lexically normalised (separators, drive case), and pinning the
    // normalised spelling would make this a test of the platform, not of the spec.
    const bool workspaceFollows = sa.workspace == a.workspace() && sb.workspace == b.workspace();
    CHECK(workspaceFollows);
    const bool different = sa.workspace != sb.workspace;
    CHECK(different);
    // The extra roots are the OTHER roots, not a copy of the workspace itself.
    const bool oneExtra = sa.extraRoots.size() == 1;
    CHECK(oneExtra);
    const bool extraIsTheOther = oneExtra && sa.extraRoots[0] == a.roots().back().path;
    CHECK(extraIsTheOther);
}

TEST_CASE("spec: the read-only preset is a worker with the read-only whitelist") {
    ToolPaths roots("D:/work/alpha");
    const agent_archetype::Spec s = agent_archetype::readonlyWorkerSpec(roots);

    // Never Main, never Supervisor: it cannot dispatch further.
    const bool isWorker = s.kind == Kind::Worker;
    CHECK(isWorker);
    const bool cannotDispatch = !agent_archetype::decl(s.kind).mayDispatch;
    CHECK(cannotDispatch);
    // Its whitelist IS the read-only table, not a copy that could drift from it.
    const bool sameList = s.toolWhitelist == readonly_tools::names();
    CHECK(sameList);
    const bool notEmpty = !s.toolWhitelist.empty();
    CHECK(notEmpty);
    // A short cap, as the helper has today: one question, a few tools, done.
    const bool shortCap = s.defaultMaxIters >= 1 && s.defaultMaxIters <= 8;
    CHECK(shortCap);
    // No writes are granted by the spec; a worker's writes are bound by its scope.
    const bool noWrites = s.writeFiles.empty();
    CHECK(noWrites);
}

TEST_CASE("spec: the squad worker preset keeps the batch's write scope") {
    ToolPaths roots("D:/work/alpha");
    const agent_archetype::Spec s =
        agent_archetype::squadWorkerSpec(roots, {"D:/work/alpha/src/a.cpp"}, 3);

    const bool isWorker = s.kind == Kind::Worker;
    CHECK(isWorker);
    const bool oneFile = s.writeFiles.size() == 1;
    CHECK(oneFile);
    const bool scoped = oneFile && s.writeFiles[0] == "D:/work/alpha/src/a.cpp";
    CHECK(scoped);
    const bool threeIters = s.defaultMaxIters == 3;
    CHECK(threeIters);
    // A squad worker's tools are its roster's, so it does not pin the read-only list.
    const bool rosterDecides = s.toolWhitelist.empty();
    CHECK(rosterDecides);
}

TEST_CASE("spec: a default spec is a worker with nothing pinned") {
    // The defaults are the caution: an empty whitelist means "the kind's full set",
    // so a spec built and forgotten is a worker, not a main agent with a session.
    const agent_archetype::Spec s;
    const bool isWorker = s.kind == Kind::Worker;
    CHECK(isWorker);
    const bool nothingPinned = s.toolWhitelist.empty() && s.workspace.empty();
    CHECK(nothingPinned);
    const bool noReport = !s.reportProtocol;
    CHECK(noReport);
    const bool kindDefaultIters = s.defaultMaxIters == 0; // 0 = the kind's own row
    CHECK(kindDefaultIters);
}
// ---- the factory (design "Agent factory", Phase 1) -----------------------------

TEST_CASE("factory: two agents from two specs have their own table and boundary") {
    // The two things that used to be shared, in one case: the tool table (so a helper
    // could take update_todo over -- test_readonly_agent.cpp's probe) and the file
    // boundary (so "may write here" meant "this session may write here").
    DeepSeekClient client;
    ToolPaths rootsA("D:/work/alpha");
    ToolPaths rootsB("D:/work/beta");

    const agent_archetype::Spec sa = agent_archetype::readonlyWorkerSpec(rootsA);
    const agent_archetype::Spec sb = agent_archetype::readonlyWorkerSpec(rootsB);
    agent_archetype::AgentHandle ha = agent_archetype::create(client, sa, {});
    agent_archetype::AgentHandle hb = agent_archetype::create(client, sb, {});

    REQUIRE(ha.agent != nullptr);
    REQUIRE(hb.agent != nullptr);
    REQUIRE(ha.tools != nullptr);
    REQUIRE(hb.tools != nullptr);

    // Two tables, not one: this is what the probe found missing.
    const bool differentTables = ha.tools.get() != hb.tools.get();
    CHECK(differentTables);
    // ...and two boundaries, each built from its own spec.
    const bool differentWorkspaces = ha.paths.workspace() != hb.paths.workspace();
    CHECK(differentWorkspaces);
}

TEST_CASE("factory: an update_todo call through one agent's table stays there") {
    // The probe in test_readonly_agent.cpp shows two Agentes on ONE registry stealing
    // each other's checklist. Through the factory each has its own table, so the same
    // call reaches exactly the agent it was made for -- symptom 5, removed.
    DeepSeekClient client;
    ToolPaths roots("D:/work/alpha");
    const agent_archetype::Spec spec = agent_archetype::squadWorkerSpec(roots, {}, 3);
    agent_archetype::AgentHandle first = agent_archetype::create(client, spec, {});
    agent_archetype::AgentHandle second = agent_archetype::create(client, spec, {});

    const std::string init = "{\"action\":\"init\",\"tasks\":\"1. Build\\n2. Test\"}";
    first.tools->execute("update_todo", init);

    const bool firstHasIt =
        first.agent->copyTodoData().pendingTodo.find("Build") != std::string::npos;
    CHECK(firstHasIt);
    const bool secondIsEmpty = second.agent->copyTodoData().pendingTodo.empty();
    CHECK(secondIsEmpty);
}

// ---- Phase 3: an agent can own its processes ----------------------------------

TEST_CASE("factory: a spec that owns its processes gets its own runner") {
    // The plan's section 5.2.2 / R6b: one lane's cancel must not reach another lane's shell.
    // That needs a runner per agent, and the property to pin is that two agents from
    // two specs do not share one.
    DeepSeekClient client;
    ToolPaths roots("D:/work/alpha");

    agent_archetype::Spec plain = agent_archetype::readonlyWorkerSpec(roots);
    agent_archetype::AgentHandle withoutRunner = agent_archetype::create(client, plain, {});
    const bool noRunner = withoutRunner.runner == nullptr;
    CHECK(noRunner);

    agent_archetype::Spec owning = agent_archetype::readonlyWorkerSpec(roots);
    owning.ownsProcess = true;
    agent_archetype::AgentHandle first = agent_archetype::create(client, owning, {});
    agent_archetype::AgentHandle second = agent_archetype::create(client, owning, {});
    REQUIRE(first.runner != nullptr);
    REQUIRE(second.runner != nullptr);
    const bool differentRunners = first.runner.get() != second.runner.get();
    CHECK(differentRunners);
}

TEST_CASE("factory: a helper is shown only what its whitelist lets it call") {
    // The report that started this: a read-only helper listed update_todo, wish_decide
    // and wish_block among its tools. Its own whitelist refuses all three -- so the
    // request was advertising tools it could never call, and the wish pair was shown
    // outside wish mode, which the main path filters.
    DeepSeekClient client;
    ToolPaths roots("D:/work/alpha");
    agent_archetype::Spec spec = agent_archetype::readonlyWorkerSpec(roots);
    const agent_archetype::ToolBuilders builders =
        [](ToolRegistry& reg, const agent_archetype::Spec&, IProcessRunner*) {
            ToolDefinition read;
            read.name = "read_file";
            ToolDefinition write;
            write.name = "write_file";
            reg.registerTool(read, [](const std::string&) { return std::string("ok"); });
            reg.registerTool(write, [](const std::string&) { return std::string("ok"); });
        };
    agent_archetype::AgentHandle h = agent_archetype::create(client, spec, builders);

    // update_todo / wish_decide are on the table (the factory put them there) ...
    bool tableHasTodo = false;
    for (const ToolDefinition& d : h.tools->getToolDefinitions())
        if (d.name == "update_todo") tableHasTodo = true;
    CHECK(tableHasTodo);

    // ... and none of them, nor write_file, is offered to the model.
    bool offersRead = false, offersTodo = false, offersWish = false, offersWrite = false;
    for (const ToolDefinition& d : h.agent->roleToolDefs())
        if (d.name == "read_file")
            offersRead = true;
        else if (d.name == "update_todo")
            offersTodo = true;
        else if (d.name == "wish_decide")
            offersWish = true;
        else if (d.name == "write_file")
            offersWrite = true;
    CHECK(offersRead);
    const bool onlyWhitelisted = !offersTodo && !offersWish && !offersWrite;
    CHECK(onlyWhitelisted);
}
