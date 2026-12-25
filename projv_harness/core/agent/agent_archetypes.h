// Declarative agent construction (design 01, section 4.3) -- L1's declaration layer.
//
// An agent is described by a row in a table, not by a run of setRole* calls at the
// assembly site. Four kinds exist, and the table is the one place that says what each
// one may do:
//
//   kind         approval  publishes  plugins  report  own writes  children  dispatches
//   main         dialog    yes        yes      no      yes         read-only  yes
//   daily        deny      yes        yes      no      yes (narrow) read-only  yes
//   supervisor   auto      no         no       yes     yes         by roster  yes
//   worker       auto      no         no       yes     scoped      -          no
//
// This is a header of data and one apply() function, NOT an agents.json file: L2 (a
// user-editable file) is a later step and only replaces this table's source. There is
// also no subclass per kind -- one Agent, one loop, and these values.
//
// "Read-only children" is about the agents this one DISPATCHES, never about the body:
// daily writes weekly reports, so its own writes are allowed (inside its narrow tool
// set and its daily root); the general research helpers it fans out are the read-only
// side, and only a squad worker may be dispatched writable.
#pragma once

#include "core/agent/agent.h"
#include "core/agent/readonly_tools.h"
#include "core/tool/tool_paths.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

class ToolRegistry; // global: the factory hands each agent its own table
class IProcessRunner;

namespace agent_archetype {

enum class Kind { Main, Daily, Supervisor, Worker };

// What a kind of agent is. Pure data: every field is read at assembly time, so a
// wrong row changes behaviour immediately instead of being decoration.
struct Decl {
    const char* name;
    TurnPolicy policy;     // approval path, publishing, plugins (report is the entry point's)
    bool mayWrite;         // the agent's own writes (a worker's are bound to its scope)
    bool readonlyChildren; // the agents THIS one fans out are read-only
    bool mayDispatch;      // may call request_agent / the fan-out tool
    bool hasSubmitTool;    // a verb ends its turn
    bool sessionStorage;   // persists to the session database
    int defaultMaxIters;   // tool iterations for a report turn (0 = no cap)
};

inline const Decl& decl(Kind k) {
    static const Decl kMain{
        "main", TurnPolicy{ApprovalPath::Dialog, true, true, false}, true, true, true, false, true,
        0};
    static const Decl kDaily{
        "daily", TurnPolicy{ApprovalPath::Deny, true, true, false}, true, true, true, false, true,
        0};
    static const Decl kSupervisor{"supervisor", TurnPolicy{ApprovalPath::Auto, false, false, true},
                                  true,         false,
                                  true,         true,
                                  false,        3};
    static const Decl kWorker{"worker", TurnPolicy{ApprovalPath::Auto, false, false, true},
                              true,     false,
                              false,    true,
                              false,    3};
    switch (k) {
    case Kind::Daily:
        return kDaily;
    case Kind::Supervisor:
        return kSupervisor;
    case Kind::Worker:
        return kWorker;
    case Kind::Main:
    default:
        return kMain;
    }
}

// Apply a kind's declaration to an agent that is being assembled. Only the fixed half
// is applied here: the tools, the whitelist, the thinking override and the roster
// identity belong to the caller and are set afterwards (a later call wins).
inline void apply(Agent& a, Kind k) {
    const Decl& d = decl(k);
    a.setTurnPolicy(d.policy);
    if (k == Kind::Supervisor || k == Kind::Worker) {
        a.setRoleThinking(true);
        a.setRoleMaxIters(d.defaultMaxIters);
    }
}

// ---- the factory's input (design "Agent factory", Phase 1) ------------------
//
// `Decl` says what a KIND may do. `Spec` says what ONE agent is, on top of its kind:
// where its files live, which tools it gets, which prompt it carries. The two are
// separate on purpose -- a kind is shared by every instance, a spec belongs to one.
//
// The boundary fields are the substance of the plan's section 5.2.1: today `ToolPaths` is
// built once per session and captured by the tools, so every agent inside a session
// shares one boundary. A Spec carries its own `workspace/extraRoots/writeFiles`, and
// `Agent::create` will build a private `ToolPaths` from them -- "different workspace"
// then means "different agent", not "different session".
struct Spec {
    Kind kind = Kind::Worker;
    // --- the file boundary this agent's tools are built with -------------------
    std::string workspace;               // the root its relative paths use
    std::vector<std::string> extraRoots; // further roots (projv_files, shared)
    std::vector<std::string> writeFiles; // optional: narrow writes to these files
    // --- behaviour that belongs to the instance -------------------------------
    std::vector<std::string> toolWhitelist; // empty = the kind's full set
    // The exact schemas this agent shows the model. Empty = everything its table
    // holds. A squad worker needs this: its table carries the session's tools, but
    // the request may only offer the roster's verbs.
    std::vector<ToolDefinition> toolDefs;
    std::string roleName;        // roster identity ("reader"), "" = unnamed
    std::string systemPrompt;    // "" = the kind's own
    int defaultMaxIters = 0;     // 0 = the kind's row
    bool reportProtocol = false; // the entry point still decides for main
    // Give this agent its own IProcessRunner (design section 5.2.2 / R6b). A squad worker
    // must have one: sharing the session's means one lane's cancel kills another
    // lane's shell.
    bool ownsProcess = false;
};

// The physical tool registration, injected by the assembly point. `core` may not
// include `tools/` (check_deps), so the factory asks for it instead of calling it.
// `runner` is this agent's own process runner when the spec asked for one, else
// null. A builder that registers exec_shell must use it, never the session's.
using ToolBuilders = std::function<void(ToolRegistry&, const Spec&, IProcessRunner*)>;

// The read-only helper's spec (readonly_agent.cpp today): a worker with the read-only
// whitelist, no writes, depth 1 and a short iteration cap. The roots come from the
// caller so the helper's boundary is the dispatcher's, not a copy of a global.
inline Spec readonlyWorkerSpec(const ToolPaths& roots, int maxIters = 4) {
    Spec s;
    s.kind = Kind::Worker;
    s.workspace = roots.workspace();
    for (const ToolRoot& r : roots.roots())
        if (!r.path.empty() && r.path != s.workspace) s.extraRoots.push_back(r.path);
    s.toolWhitelist = readonly_tools::names();
    s.defaultMaxIters = maxIters;
    // Named, so an exhausted budget says who ran out instead of '' (the report the
    // fan-out's caller reads first). No submit verb on purpose: this whitelist holds
    // read-only tools only, so the helper answers in prose -- the loop knows that shape
    // and asks for prose instead of an empty tool name.
    s.roleName = "reader";
    // The helper's whole instruction, here and not at the call site: the two must not
    // drift, and every caller wants the same one (design "Agent factory", section 4).
    s.systemPrompt =
        "You are a read-only helper. You may read files, list directories, search files "
        "and content, and search or fetch the web. You cannot write, edit or run "
        "anything, and you have no background tasks.\n"
        "\n"
        "Answer the question you are given and stop. Be short: the answer goes back into "
        "another agent's context, so a paragraph that repeats the question is waste. "
        "Cite what you read as path:line. If something is not there, say so plainly -- "
        "that is a finding, not a failure.";
    return s;
}

// A squad worker's spec: a worker that may write, inside the batch's file scope.
inline Spec squadWorkerSpec(const ToolPaths& roots, std::vector<std::string> writeFiles,
                            int maxIters = 0) {
    Spec s;
    s.kind = Kind::Worker;
    s.workspace = roots.workspace();
    for (const ToolRoot& r : roots.roots())
        if (!r.path.empty() && r.path != s.workspace) s.extraRoots.push_back(r.path);
    s.writeFiles = std::move(writeFiles);
    s.defaultMaxIters = maxIters;
    return s;
}

// What `create()` hands back: the agent and the two things that now belong to it.
// The table comes first in the struct because the agent references it -- the handle is
// the owner, and that ownership is the whole difference from `new Agent(client, tools)`.
struct AgentHandle {
    // Out of line: `runner` is a unique_ptr to a forward-declared type, so the
    // destructor can only be instantiated where IProcessRunner is complete.
    AgentHandle();
    ~AgentHandle();
    AgentHandle(AgentHandle&&) noexcept;
    AgentHandle& operator=(AgentHandle&&) noexcept;
    AgentHandle(const AgentHandle&) = delete;
    AgentHandle& operator=(const AgentHandle&) = delete;

    // Declared first on purpose: members are destroyed in reverse order, so the runner
    // outlives the table whose tools captured it.
    std::unique_ptr<IProcessRunner> runner; // this agent's own process runner, if any
    std::unique_ptr<ToolRegistry> tools;    // this agent's own table, when it has one
    ToolRegistry* table = nullptr;          // the table it uses: `tools` or a borrowed one
    ToolPaths paths;                        // this agent's own file boundary
    std::unique_ptr<Agent> agent;
};

// The factory. Builds the boundary from `spec`, registers the tools through
// `builders` against that boundary, and hands the agent its own table. The three
// construction sites in the repo still call the constructor directly; moving them
// here is the next step (Phase 1 of the plan).
AgentHandle create(DeepSeekClient& client, const Spec& spec, const ToolBuilders& builders);

// The boundary a spec describes. Public because a builder that registers a worker's
// tools needs the SAME roots the factory gave that worker -- one implementation, so
// the table and the boundary cannot disagree.
ToolPaths boundaryOf(const Spec& spec);

// The main agent's shape (plan section 5.2: "main borrows tools_"): the session owns the table
// -- MCP syncs into it, the capability map describes it -- and the agent borrows it.
// The handle's `tools` stays null, so destroying the handle never frees the session's
// registry.
AgentHandle create(DeepSeekClient& client, const Spec& spec, ToolRegistry& borrowed,
                   const ToolBuilders& builders = {});

} // namespace agent_archetype
