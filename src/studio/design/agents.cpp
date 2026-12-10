// studio/design/agents.cpp -- a published role status as one card (see agents.h).
#include "studio/design/agents.h"

#include "view/speaker_slots.h"

namespace studio::design {

view_model::AgentRow agentRow(const AgentStatus& status) {
    view_model::AgentRow row;
    row.name = status.displayName;
    row.tag = "[" + view_model::truncateToCols(status.displayName, 10) + "]";
    // "idle" is a flag the card draws a muted lamp from, and an activity string the
    // detail line and the spinner read. Both come from the same enum, so they cannot
    // say different things.
    row.idle = status.activity == AgentActivity::Idle;
    row.activity =
        row.idle ? "idle" : (status.activity == AgentActivity::Error ? "error" : "working");
    // The role's colour is its name hashed into the theme's speaker slots -- the same
    // rule a squad role's bubbles use, so a card and its bubbles are one colour.
    row.slot = static_cast<int>(speaker_slots::paletteSlot(status.displayName));
    // The caption: the tail of what the role last said. A working role that has not
    // spoken yet says so, rather than showing an empty second line that reads as a
    // card that failed to load.
    std::string detail = view_model::lastNarrationLine(status.statusMessage);
    if (detail.empty()) detail = row.idle ? std::string() : (row.activity + "...");
    const int room = row.unitCols - static_cast<int>(row.tag.size()) - 2;
    if (room > 0) row.detail = view_model::truncateToCols(detail, room);
    // The one hierarchical fact this window draws: may this role dispatch? It is the
    // backend's answer (SquadRunner::drivers_), never a guess from the name or from
    // the position in the strip -- two screens would end up disagreeing.
    row.isSupervisor = status.supervisor;
    return row;
}

} // namespace studio::design
