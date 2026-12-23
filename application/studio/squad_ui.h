// proJV studio -- the Squad window and the run card (design 05, P2).
//
// Studio-only: the engine has no idea any of this exists. Everything shown comes
// from surfaces that already are: squadRun() (P1) for the run's identity, the squad's
// config.json through SquadConfig::loadFromJson for the definition, squadStatus() /
// squadAgentStatuses() for the live state, and the run's own bubbles for the card.
#pragma once

#include <string>
#include <vector>

#include "core/agent/squad_config.h"

namespace studio {

// The Squad window's state. Edit or Run is not a field: it is decided every frame
// from squadRun().running (a run in flight is the Run view, otherwise Edit).
struct SquadUiState {
    bool open = false;     // the window is shown
    std::string selected;  // the squad the Edit view shows (folder name)
    int contextAgent = -1; // index into cfg.agents whose context panel is open; -1 = diagram
    // The parsed definition of `selected` (Edit mode) and the signature it was read at.
    SquadConfig cfg;
    bool haveCfg = false;
    std::string cfgError;  // the last parse error ("" = none)
    std::string signature; // see squadDefinitionSignature()
    long long lastPollMs = 0;
    // The run snapshot: the definition frozen when the run was first seen.
    std::string snapRunId;
    SquadConfig snapCfg;
    std::string snapSignature;
    bool snapValid = false;
    // The last run this session saw (name + id), for "back to Edit" after it ends.
    std::string lastRunName;
    std::string lastRunId;
    // --demo-squad-live only: draw the Run view (working/idle stripes) without a run.
    bool demoLive = false;
    // The narration history of each agent in the current run (statusMessage stack):
    // Studio-side pseudo transcript for the context panel. Sized when the run starts
    // (ui.snapCfg.agents.size()), reset on a new runId.
    std::string narrRunId;
    std::vector<std::vector<std::string>> narr;
};

// One run message, reduced to what the card draws.
struct SquadCardLine {
    std::string speaker; // display name, or "" for a document
    std::string text;
    bool vote = false;
    bool isSystem = false;
    bool document = false;
};

// One run as the chat shows it: the whole run in one card.
struct SquadCardData {
    std::string runId;
    std::string name; // "" when unknown (a run restored from the database)
    bool running = false;
    std::string progress;             // squadStatus() while running
    std::string status;               // running | done | stopped | cancelled
    std::vector<SquadCardLine> lines; // the run's raw output, in arrival order
    int deliverable = -1;             // index into lines, -1 = none
};

// A signature of one squad's definition files: config.json, every prompt file it
// names, every tools/*.json: path + mtime + size. Cheap enough for a once-a-second
// poll, and a changed byte in any of them changes the signature.
std::string squadDefinitionSignature(const std::string& squadDir);

// Agents that may dispatch other agents: dynamic_dispatch only, and only the agents
// that appear in some action of some step (they are the ones a dispatch can reach).
std::vector<std::string> squadDispatchers(const SquadConfig& cfg);

// The deliverable of a run, given the frozen definition: the agent of the last
// on_converge action (its display name), or "" when the config has no on_converge.
std::string squadDeliverableAgent(const SquadConfig& cfg);

// Split one run message (a bubble's speaker + content) into a card line: live
// messages already had their "**[Name]**" prefix stripped into `speaker`; a message
// restored from the database still carries the prefix in `text`, and this reads it.
SquadCardLine squadCardLineFrom(const std::string& speaker, const std::string& text, bool vote);

class App;
struct Frame;

// Draw the Squad window (design 05, P2-1..P2-4): the floating panel the rail's Squad
// button opens. Run mode while the active pane's squad runs (frozen definition),
// Edit mode otherwise (polled definition). The context panel replaces the diagram
// while an agent is open.
void drawSquadWindow(App& app, const Frame& frame);

} // namespace studio
