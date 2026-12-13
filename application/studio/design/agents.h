// studio/design/agents.h -- one published role status, seen as a card.
//
// Why this file exists. `AgentRow` is what the window draws for a squad role, and
// the studio built it inline in App::buildSource from six fields of AgentStatus.
// That mapping carries rules -- `idle` is a flag AND an activity string, the caption
// is the last narration line or a stand-in, the accent slot is the name hashed into
// the theme palette -- and a rule that lives inside a draw-time copy is a rule no
// test can reach.
//
// It also cost a feature. `supervisor` (SquadRunner::drivers_, published on
// AgentStatus) was never copied across, so the crown on the card could only ever
// appear in the demo rows: a driver squad ran with no badge at all. Design 03,
// section 4.1 says that badge is the ONE piece of hierarchy the window draws, and
// section 10.2 that the field has to travel from drivers_ to AgentRow. It travels
// here, once, and a unit test pins it.
//
// ImGui-free on purpose -- the same contract as actions.cpp and chrome.cpp: what a
// status becomes on screen is arithmetic, so it needs no window, no GPU, no frame.
#pragma once

#include "client/models.h"
#include "view/view_model.h"

namespace studio::design {

// The card for one role: name, tag, activity, caption, palette slot, and whether
// the role may dispatch. Pure: the same status gives the same row, every time.
view_model::AgentRow agentRow(const AgentStatus& status);

} // namespace studio::design
