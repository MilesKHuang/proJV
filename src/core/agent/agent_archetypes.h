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

namespace agent_archetype {

enum class Kind { Main, Daily, Supervisor, Worker };

// What a kind of agent is. Pure data: every field is read at assembly time, so a
// wrong row changes behaviour immediately instead of being decoration.
struct Decl {
    const char* name;
    TurnPolicy policy;        // approval path, publishing, plugins (report is the entry point's)
    bool mayWrite;            // the agent's own writes (a worker's are bound to its scope)
    bool readonlyChildren;    // the agents THIS one fans out are read-only
    bool mayDispatch;         // may call request_agent / the fan-out tool
    bool hasSubmitTool;       // a verb ends its turn
    bool sessionStorage;      // persists to the session database
    int defaultMaxIters;      // tool iterations for a report turn (0 = no cap)
};

inline const Decl& decl(Kind k) {
    static const Decl kMain{"main",
                            TurnPolicy{ApprovalPath::Dialog, true, true, false},
                            true,
                            true,
                            true,
                            false,
                            true,
                            0};
    static const Decl kDaily{"daily",
                             TurnPolicy{ApprovalPath::Deny, true, true, false},
                             true,
                             true,
                             true,
                             false,
                             true,
                             0};
    static const Decl kSupervisor{"supervisor",
                                  TurnPolicy{ApprovalPath::Auto, false, false, true},
                                  true,
                                  false,
                                  true,
                                  true,
                                  false,
                                  3};
    static const Decl kWorker{"worker",
                              TurnPolicy{ApprovalPath::Auto, false, false, true},
                              true,
                              false,
                              false,
                              true,
                              false,
                              3};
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

} // namespace agent_archetype
