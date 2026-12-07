#pragma once

// What the agent loop is doing right now -- and nothing else.
//
// It sits apart from core/agent/agent.h because the view model needs exactly this
// enum to describe a session, and it must not pull in the largest class in the
// tree to name a phase (design 11, P3 section 3.3). AgentStatus and AgentState --
// the other two status types -- already live in client/models.h, which is what the
// wire format uses.
enum class AgentPhase { Idle, Streaming, ExecutingTools, AwaitApproval, Error };
