// SQUAD ENGINE -- blackboard interpreter (see SQUAD_ENGINE.md v1.1, section 4.3/4.4).
// Owns a pool of role Agents, runs a JSON-configured program round by round,
// merges results into named slots / votes, and emits unified events.
#pragma once
#include "client/models.h"
#include "core/agent/agent_archetypes.h"
#include "core/agent/squad_config.h"
#include "core/tool/registry.h"

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <vector>

class Agent;
class DeepSeekClient;

// Test seams: a role's answer can be scripted without the API -- one tool call,
// several in one reply, or prose only. They live on the Responder aliases below and
// are set per agent id (setResponder / setResponderMulti / setResponderText).

// True when a round is a wall rather than a bad round: at least one action ran, and
// every single one of them came back with an error. A squad stops there -- an HTTP
// 401, a dead endpoint or a spending limit is not something ten more rounds can fix,
// and retrying it only turns one clear failure into a wall of identical ones.
//
// The `actions > 0` half matters: an empty round (a converge step with nothing to do)
// is not a failure and must never stop the run.
inline bool roundIsWalled(int actions, int errors) {
    return actions > 0 && errors == actions;
}

class SquadRunner {
  public:
    struct Callbacks {
        // kind: "message" | "vote" | "document" | "system"
        std::function<void(const std::string& role, const std::string& kind,
                           const std::string& text)>
            onEvent;
        std::function<void(const std::string& status)> onProgress;
    };

    SquadRunner(AppConfig cfg, ToolRegistry* tools, Callbacks cbs, std::string sharedContext = "",
                std::string squadsDir = "");
    ~SquadRunner();

    // Blocking: runs the whole squad on the calling thread.
    void run(const std::string& squadName, const std::string& topic);
    void cancel();

    // External cancel probe. When the runner is owned by a tool executor
    // (run_squad), the TUI's ESC chain only reaches Agent::cancel() ->
    // ToolRegistry::cancelAll(); it can never touch this object. Injecting
    // a probe lets every action/round boundary notice that flag and cancel
    // itself instead of running the whole program to completion.
    void setCancelProbe(std::function<bool()> probe) { cancelProbe_ = std::move(probe); }

    // Test seam: scripted reply for one agent (empty == real API).
    using Responder = std::function<ToolCall(const std::string&, const std::vector<Message>&)>;
    void setResponder(const std::string& agentId, Responder r) {
        responders_[agentId] = std::move(r);
    }
    // Test seam: scripted MULTI-call reply (parallel tool calls). Empty == unset.
    using MultiResponder =
        std::function<std::vector<ToolCall>(const std::string&, const std::vector<Message>&)>;
    void setResponderMulti(const std::string& agentId, MultiResponder r) {
        multiResponders_[agentId] = std::move(r);
    }
    // Test seam: scripted narration text for one response ("" == none).
    using TextResponder =
        std::function<std::string(const std::string&, const std::vector<Message>&)>;
    void setResponderText(const std::string& agentId, TextResponder r) {
        textResponders_[agentId] = std::move(r);
    }
    bool converged() const { return converged_; }
    int lastRounds() const { return lastRounds_; }
    const std::string& lastDoc() const { return lastDoc_; }

    // Coarse activity state for the TUI agent sidebar. Mirrors the main
    // agent's status line (idle / working / error) so each role can show a
    // colored state word + a live spinner while it is busy.
    //
    // It IS the main agent's type now (design 01, 4.4): `AgentStatus` carries id,
    // displayName, activity and msgCount, and a role fills those sparsely. The old
    // squad-only status pair said the same thing in a second type -- which is how the
    // dock and the status line could disagree about the same agent.
    //
    // Mutex-protected copy of the agent pool; safe to call from the TUI thread.
    std::vector<AgentStatus> agentStatuses() const;

    // Directory helpers / seeding (mirror ensureDefaultPrompts).
    static std::vector<std::string> listSquads(const std::string& squadsDir);
    static void ensureDefaultSquads(const std::string& squadsDir);

    // How a worker's tool table is filled (design "Agent 工厂化", §5.2.2). The
    // assembly point supplies this: only that layer may name tools/, and it registers
    // each worker's shell against THAT worker's own process runner -- which is what
    // stops one lane's cancel from killing another lane's child.
    using ChildTools = std::function<void(ToolRegistry&, const ToolPaths&, IProcessRunner*)>;
    // The session's roots, handed over with the registrar: a worker's tools must be
    // built against the SAME boundary the session uses. Without it `boundaryOf(spec)`
    // is empty, and an empty ToolPaths allows everything (tool_paths.h).
    void setChildTools(ChildTools builder, const ToolPaths& paths) {
        childTools_ = std::move(builder);
        childPaths_ = paths;
    }

  private:
    void loadAgents();
    void executeSteps(const std::vector<SquadStep>& steps, int round);
    void mergeAction(const SquadAction& a, const std::string& result, int round, bool finishFlag);
    bool stopRule(int round) const;
    bool whenMatches(const std::string& when, int round) const;
    std::string fill(const std::string& tmpl, int round,
                     const std::map<std::string, std::string>& vars) const;
    std::string roundOutputs() const;
    std::string voteSummary() const;
    std::string residualConcerns() const;
    std::string voteLine(const VoteResult& vr) const;
    std::string display(const std::string& agentId) const;
    std::string handleRequestAgent(const std::string& id, const std::string& msg,
                                   const std::vector<std::string>& files);
    Agent* agentById(const std::string& id);
    // True when cancel was requested locally or by the injected probe.
    // Promotes a probe hit into a full cancel() (flag + sub-agent abort).
    bool checkCancel();

    AppConfig cfg_;
    ToolRegistry* tools_ = nullptr;
    // The global ceiling (config.toml subagent_max_parallel): this run's max_parallel
    // and max_fanout are clamped to it, never rejected (design 01, risk 8).
    int N_ = 16;
    Callbacks cbs_;
    std::string sharedContext_;
    std::string squadsDir_;
    std::string topic_;
    SquadConfig config_;

    // clients_ is declared FIRST on purpose: members are destroyed in reverse
    // declaration order, ~Agent() calls cancel() (which touches its client by
    // reference), so an Agent must die before the client it points at.
    std::map<std::string, std::unique_ptr<DeepSeekClient>> clients_;
    // One handle per role: the agent AND the table it owns (design "Agent 工厂化",
    // Phase 1). The map used to hold a bare unique_ptr<Agent>, which required the
    // registry to live somewhere else -- and that somewhere was the session's, shared
    // by every worker.
    ChildTools childTools_;
    ToolPaths childPaths_;
    std::map<std::string, agent_archetype::AgentHandle> agents_;
    // Stands in for a missing registry: the tests build a runner with `nullptr`
    // because every tool call is answered by a responder.
    ToolRegistry noTools_;
    mutable std::mutex snapMutex_; // guards agents_ / displayNames_ for agentStatuses()
    std::map<std::string, Responder> responders_;
    std::map<std::string, MultiResponder> multiResponders_;
    std::map<std::string, TextResponder> textResponders_;
    std::map<std::string, std::string> slots_;     // text slots (this round)
    std::map<std::string, std::string> prevSlots_; // snapshot at end of round
    std::map<std::string, VoteResult> votes_;      // keyed by voting agent id
    std::map<std::string, std::string> displayNames_;
    std::set<std::string> drivers_; // agents allowed to dispatch (one layer only)
    std::string roundContext_;      // last round's vote summary

    bool converged_ = false;
    int lastRounds_ = 0;
    // Per round: how many actions ran and how many came back `[error]`. A round
    // where every action failed is a wall, not a bad round (design 12, 2b: a 401
    // must not be retried ten times and then reported as a delivery).
    int roundActions_ = 0;
    int roundErrors_ = 0;
    std::string lastDoc_;
    // A verb call carried the finish flag ("finish": true). Set in mergeAction,
    // read by stopRule().
    bool stopRequested_ = false;
    // The finishing call's payload when it was a real report: on_converge then has
    // nothing left to produce and is skipped -- the deliverable is the text the
    // model wrote in the call that also ended the job.
    std::string finishDeliverable_;
    // Content events (message/document/vote) emitted so far. A round that adds none
    // gets a synthetic "round N completed without narration" line, so the chat shows
    // the real round count instead of one line for ten rounds.
    size_t contentEvents_ = 0;
    std::atomic<bool> cancelRequested_{false};
    std::function<bool()> cancelProbe_; // optional external cancel source
};
