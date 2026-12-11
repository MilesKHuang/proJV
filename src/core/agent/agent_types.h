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

// Who answers "may this command run" for a turn (design 01, 4.2.1). Declared here,
// next to the policy that carries it, so the two can never drift apart.
enum class ApprovalPath { Dialog, Deny, Auto };

// What a host is asked at the approval point (design 01 SDK, 3.6): the exact
// command text that would run, and the one-line reason the policy gave for asking.
// A host that installs a callback answers it without a dialog; with no callback the
// turn blocks on the front-end rendezvous, exactly as before.
struct ApprovalRequest {
    std::string command;
    std::string summary;
};

// The three answers a host can give (design 02, 3.3): the dialog had two, and "always
// allow" lived beside it as an action on a pending call. Always is what makes the
// second identical command free; Strict refuses it, because that mode exists to
// remember nothing.
enum class ApprovalAnswer { Deny, Once, Always };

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
    int maxChildren = 0; // how many groups may run at once
    int maxFanout = 0;   // how many a single reply may carry (0 = 4)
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

// --- the strategy slots (design 01, section 4.2.1) ---------------------------
//
// One loop, one state machine, and these are the only values a consumer changes.
// They are data on purpose: a subclass per consumer would put the loop back in two
// places the first time one of them needed a different step order.
//
// The floor is NOT here (send gate, 400/413 recovery): it is inline in the loop,
// because "may this request go out" is not a per-consumer opinion.
//
// `TurnParams` stays what it is -- how THIS turn runs (submit tool, depth, write
// scope). A policy is what KIND of turn it is.
struct TurnPolicy {
    // Who answers "may this command run":
    //   Dialog -- ask the user and wait (main: the rendezvous with the dialog);
    //   Deny   -- answer it ourselves with "no" (the resident pane, nobody can click);
    //   Auto   -- no dialog and no policy: a role's whitelist is the whole model.
    ApprovalPath approval = ApprovalPath::Dialog;
    // Publish streaming text into the status snapshot (and tick the front-end).
    // False switches the PUBLISHING only: `currentContent_` still accumulates,
    // because a role needs the text as its report.
    bool publishStream = true;
    // The plugin steps: turn snapshot, one-shot nudge, /compress request, context
    // warning, workspace-violation note, turn-end request, stuck-loop detection.
    // False is a role turn: none of them has a meaning without a user watching.
    bool plugins = true;
    // This turn produces a report for its caller: a submit tool ends it, narration
    // feeds the dock, an iteration cap and the [no report] / [error] markers apply.
    bool reportProtocol = false;
};

// What a turn produced. The main agent never reads `text`: its answer is already in
// the transcript. A role's `text` is its report, with the same `[no report]` /
// `[error]` prefixes it has today.
struct TurnResult {
    TurnEnd end = TurnEnd::Stopped;
    std::string text;
    bool finishFlagSet = false;
};
