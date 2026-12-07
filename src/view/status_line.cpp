// proJV TUI -- status line implementation.
#include "view/status_line.h"

#include <string>

namespace status_line {

Line render(const AgentStatus& status) {
    // Stopping comes first: once the user has asked to stop, that request is the
    // most important thing on the line. Without it, Esc during a long skill looked
    // like it did nothing at all until the turn finally ended.
    if (status.cancelling && status.state != AgentState::Idle)
        return {"Stopping...", &ThemeColors::phaseAwaitApproval};
    switch (status.state) {
    case AgentState::Thinking: {
        bool hasReasoning = !status.reasoningText.empty();
        bool hasText = !status.streamingText.empty();
        if (hasReasoning && !hasText) {
            return {"Reasoning... (" + std::to_string(status.reasoningText.size()) + " chars)",
                    &ThemeColors::reasoningTextColor};
        }
        std::string s = "Generating... (" + std::to_string(status.streamingText.size()) + " chars)";
        if (hasReasoning) {
            s += " | reasoned " + std::to_string(status.reasoningText.size()) + " chars";
        }
        return {s, &ThemeColors::phaseStreaming};
    }
    case AgentState::ExecutingTool:
        return {"Running: " + status.currentToolName + " (" +
                    std::to_string(status.toolProgressCurrent) + "/" +
                    std::to_string(status.toolProgressTotal) + ")",
                &ThemeColors::statusRunning};
    case AgentState::AwaitingApproval:
        return {"Awaiting approval...", &ThemeColors::statusAwaiting};
    case AgentState::Error:
        return {status.errorMessage, &ThemeColors::statusError};
    case AgentState::Idle:
    default:
        return {"Idle", &ThemeColors::statusIdle};
    }
}

} // namespace status_line
