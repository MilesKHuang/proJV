#pragma once

#include <string>
#include <vector>

// What the agent loop is doing right now -- and nothing else.
//
// It sits apart from core/agent/agent.h because the view model needs exactly this
// enum to describe a session, and it must not pull in the largest class in the
// tree to name a phase (design 11, P3 section 3.3). AgentStatus and AgentState --
// the other two status types -- already live in client/models.h, which is what the
// wire format uses.
enum class AgentPhase { Idle, Streaming, ExecutingTools, AwaitApproval, Error };

// --- one turn, described instead of subclassed (design 12, section 3) ---------
//
// `verb`, `force`, `finishFlag` and `maxToolIters` are not an agent's identity,
// they are how THIS turn runs. A role and the main agent differ in these values,
// not in their type; that is the whole premise of design 12.
//
// The defaults are the main agent: no submit tool, no iteration cap, may write.
// A role fills in the rest.
struct TurnParams {
    // The tool whose call ends the turn. Empty == the turn ends when the model
    // stops calling tools (the main agent).
    std::string submitTool;
    // Pin tool_choice to submitTool. Mutually exclusive with thinking, which the
    // API rejects (decisions.md 6).
    bool forceSubmit = false;
    // Name of the boolean parameter that means "this call ends the job".
    std::string finishFlag;
    // Upper bound on tool iterations. 0 == no limit.
    int maxToolIters = 0;
    // Iterations kept free for the submit tool, so a role cannot spend the whole
    // budget and then fail to report. 0 == off.
    int submitReserve = 0;
    // Dispatch depth (design 12, 4.4): 0 == this turn may dispatch at all; 1 == this
    // turn was itself dispatched and may not dispatch further. A rule, not an
    // accident of which tools the caller happened to hand out.
    int depth = 0;
    int maxChildren = 0;   // how many groups may run at once
    int maxFanout = 0;     // how many a single reply may carry (0 = 4)
    // False == the write tools are refused for this turn (design 12, section 4.3).
    bool mayWrite = true;
    // The files this turn may write (design 12, 4.3/4.4). The dispatcher declares
    // them and ToolPaths enforces them; empty means "no extra scope", which is
    // every session but a role in a batch.
    std::vector<std::string> writeFiles;
};

// Why a turn ended. The main agent ignores this; a role and the dispatcher read it.
enum class TurnEnd {
    Stopped,             // the model stopped calling tools
    IterationsExhausted, // maxToolIters reached
    Cancelled,           // the user asked to stop
    Failed,              // a request failed and recovery gave up
};

// What a turn produced. The main agent never reads `text`: its answer is already in
// the transcript. A role's `text` is its report, with the same `[no report]` /
// `[error]` prefixes it has today.
struct TurnResult {
    TurnEnd end = TurnEnd::Stopped;
    std::string text;
    bool finishFlagSet = false;
};
