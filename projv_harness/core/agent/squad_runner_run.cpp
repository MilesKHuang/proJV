// squad_runner_run.cpp -- split out of squad_runner (design 11, P4).
// Moved verbatim; the include block is repeated.
#include "core/agent/squad_runner.h"
#include "core/agent/agent.h"
#include "core/agent/squad_text.h"
#include "core/store/config.h"
#include "json.hpp"
#include "common/debug_log.h"
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <thread>
#include "platform/app/paths.h"
namespace fs = std::filesystem;
#include "core/agent/squad_runner_internal.h"

void SquadRunner::run(const std::string& squadName, const std::string& topic) {
    topic_ = topic;
    // A runner must behave the same on its first and only run: a leftover finish
    // flag from an earlier run would stop this one in round 1.
    stopRequested_ = false;
    finishDeliverable_.clear();
    auto isTrivialDeliverable = [](const std::string& s) { return isTrivialDeliverableImpl(s); };
    auto firstLine = [](const std::string& s) { return firstLineImpl(s); };
    // A stale cancel flag is the one failure that used to be completely silent: the
    // probe hit, every step was skipped, and run() returned without a single event.
    // Agent::cancel() -> ToolRegistry::cancelAll() sets it on ESC, F3 and F4,
    // and only Agent::newTurn() cleared it -- a squad never calls newTurn().
    if (checkCancel()) {
        if (cbs_.onEvent)
            cbs_.onEvent("system", "system",
                         "[squad] cancelled before the first round: the tool registry still had "
                         "its cancel flag set when the squad started.");
        // Same progress contract as the mid-run cancel path below.
        if (cbs_.onProgress) cbs_.onProgress("Cancelled");
        return;
    }
    if (!modelSupportsTools(cfg_.model)) {
        std::string msg =
            "[squad] model '" + cfg_.model + "' does not support tool calls; cannot run.";
        if (cbs_.onEvent) cbs_.onEvent("system", "system", msg);
        return;
    }

    std::string err;
    if (!SquadConfig::loadFromJson(squadsDir_ + "/" + squadName + "/config.json", config_, err)) {
        if (cbs_.onEvent) cbs_.onEvent("system", "system", "[squad] " + err);
        return;
    }
    // Non-fatal config findings (unknown / legacy keys). Visible, not fatal.
    for (const auto& w : config_.warnings)
        if (cbs_.onEvent) cbs_.onEvent("system", "system", "[squad] config: " + w);
    // The global ceiling (design 01 section 7, risk 8): `subagent_max_parallel` clamps
    // a squad's own max_parallel and can never fail a load. Lowering it must not turn
    // a squad that never dispatches into a load error -- bigbang does not even write
    // the key.
    N_ = cfg_.subagentMaxParallel > 0 ? cfg_.subagentMaxParallel : 16;
    if (config_.maxParallel > N_) {
        if (cbs_.onEvent)
            cbs_.onEvent("system", "system",
                         "[squad] max_parallel " + std::to_string(config_.maxParallel) +
                             " is above the global ceiling " + std::to_string(N_) +
                             "; running at " + std::to_string(N_) +
                             " (config.toml: "
                             "subagent_max_parallel).");
        config_.maxParallel = N_;
    }
    if (config_.maxFanout > N_) config_.maxFanout = N_;
    loadAgents();

    for (int round = 1; round <= config_.maxRounds; ++round) {
        if (checkCancel()) break;
        roundActions_ = 0;
        roundErrors_ = 0;
        lastRounds_ = round;
        const size_t before = contentEvents_;
        executeSteps(config_.roundSteps, round);
        // Every round leaves one line in the chat, always. A round where the model
        // dispatched without prose used to leave NOTHING: monica ran ten rounds and
        // the chat showed a single "DONE", so the round count -- the only progress
        // signal a long squad gives -- was invisible. With narration the line is a
        // header; without it, it is the only evidence the round happened.
        // A round that already carried the finish flag must not leave a "dispatch"
        // line behind it: the report needs to be the last thing before "finished".
        // Nothing is lost -- lastRounds_ carries the round number into that line.
        if (cbs_.onEvent && !stopRequested_) {
            std::string label;
            if (!config_.roundSteps.empty())
                label = fill(config_.roundSteps.front().progress, round, {});
            if (label.empty())
                label = "Round " + std::to_string(round) + "/" + std::to_string(config_.maxRounds);
            cbs_.onEvent("system", "system",
                         "[squad] " + label +
                             (contentEvents_ == before ? " -- no narration from the model" : ""));
        }
        if (checkCancel()) break;
        // A round where every action returned `[error]` is a wall, not a bad round:
        // ten more identical attempts only make the log longer. 401/402/403 and a
        // dead endpoint all land here.
        if (roundIsWalled(roundActions_, roundErrors_)) {
            stopRequested_ = true;
            if (cbs_.onEvent)
                cbs_.onEvent("system", "system",
                             "[squad] stopped after round " + std::to_string(round) +
                                 ": every action failed, so repeating it cannot help. "
                                 "The first error is above -- fix that, then run it again.");
            break;
        }
        if (stopRule(round)) {
            converged_ = true;
            break;
        }
        roundContext_ = voteSummary();
        prevSlots_ = slots_;
    }

    if (cancelRequested_.load()) {
        if (cbs_.onProgress) cbs_.onProgress("Cancelled");
        if (cbs_.onEvent)
            cbs_.onEvent("system", "system",
                         "[squad] cancelled after " + std::to_string(lastRounds_) + " round(s).");
        return;
    }
    // The final step is the deliverable. It is normal for the model to answer "DONE"
    // there as well (it was just told to stop), which leaves the user with no report
    // at all -- monica did exactly that. One retry with a blunt instruction, then say
    // so instead of returning silently.
    // A finishing call that already carried a real report IS the deliverable: there
    // is nothing left for on_converge to write, so skip it (one model call saved,
    // and the report is the one the model wrote in the call that ended the job).
    if (!finishDeliverable_.empty()) slots_["report"] = finishDeliverable_;

    if (!config_.onConverge.empty() && finishDeliverable_.empty()) {
        executeSteps(config_.onConverge, lastRounds_);
        if (isTrivialDeliverable(slots_.count("report") ? slots_["report"] : lastDoc_)) {
            debugLogWarnf("[Squad] on_converge produced no deliverable; retrying once");
            const std::string prev = slots_.count("report") ? slots_["report"] : lastDoc_;
            if (cbs_.onEvent)
                cbs_.onEvent("system", "system",
                             "[squad] the final step replied '" + firstLine(prev) +
                                 "' instead of a report -- retrying once.");
            // An identical retry cannot succeed: the model sees the same prompt and
            // answers the same way. Tell it what was wrong with the last answer.
            for (const auto& st : config_.onConverge) {
                for (const auto& act : st.actions) {
                    if (Agent* ag = agentById(act.agent))
                        ag->addRoleUserNudge(
                            "Your last submission was '" + firstLine(prev) +
                            "'. That is the completion signal, not a report. Write the report "
                            "now: put the whole text in the '" +
                            (act.capture.empty() ? std::string("summary") : act.capture) +
                            "' argument, and do not answer with a single word.");
                }
            }
            slots_.erase("report");
            executeSteps(config_.onConverge, lastRounds_);
        }
        const std::string deliverable = slots_.count("report") ? slots_["report"] : lastDoc_;
        if (isTrivialDeliverable(deliverable) && cbs_.onEvent)
            cbs_.onEvent("system", "system",
                         "[squad] no deliverable was produced: the last step still answered '" +
                             firstLine(deliverable) +
                             "'. Its output is above; re-run with a narrower topic or fix the "
                             "squad's on_converge prompt.");
    }
    if (cbs_.onProgress)
        cbs_.onProgress(converged_ ? "Done (converged)" : "Done (round cap reached)");
    // A squad that ends must SAY it ended. The per-round marker is emitted after
    // that round's content, so on the finishing round it is the last line the user
    // sees -- and it reads like a dispatch, not like "done". The dock cannot carry
    // this: the runtime clears squadStatus_ the moment the run returns.
    {
        const std::string report = !finishDeliverable_.empty()
                                       ? finishDeliverable_
                                       : (slots_.count("report") ? slots_["report"] : lastDoc_);
        const bool delivered = !squad_text::isTrivialDeliverable(report);
        if (cbs_.onEvent)
            cbs_.onEvent("system", "system",
                         "[squad] finished after " + std::to_string(lastRounds_) + " round(s): " +
                             (delivered
                                  ? "report delivered (" + std::to_string(report.size()) + " chars)"
                                  : std::string("no report was produced")));
    }
}

void SquadRunner::executeSteps(const std::vector<SquadStep>& steps, int round) {
    for (const auto& st : steps) {
        if (checkCancel()) return;
        if (!whenMatches(st.when, round)) continue;
        if (!st.progress.empty() && cbs_.onProgress) cbs_.onProgress(fill(st.progress, round, {}));

        // force = "verb" mode: pin the action tool; "auto": let the model choose
        // (needed for capability tools). dynamic_dispatch always implies auto.
        const bool force = (config_.toolMode != "auto") && !config_.dynamicDispatch;
        std::vector<std::string> results(st.actions.size());
        // char, not bool: vector<bool> packs bits, so two action threads writing
        // different indices would race on the same word.
        std::vector<char> finished(st.actions.size(), 0);
        if (st.parallel && st.actions.size() > 1) {
            std::vector<std::thread> th;
            th.reserve(st.actions.size());
            for (size_t i = 0; i < st.actions.size(); ++i)
                th.emplace_back([&, i] {
                    if (checkCancel()) return; // probe hit -> skip this action
                    const SquadAction& a = st.actions[i];
                    try {
                        if (Agent* ag = agentById(a.agent)) {
                            {
                                TurnParams rp;
                                rp.maxChildren = config_.maxParallel; // how many run at once
                                rp.maxFanout = config_.maxFanout; // how many one reply may carry
                                rp.submitTool = a.tool;
                                rp.forceSubmit = force;
                                results[i] =
                                    ag->runRoleTurn(fill(a.message, round, a.vars), rp).text;
                                ++roundActions_;
                                if (!results[i].empty() && results[i].rfind("[error]", 0) == 0)
                                    ++roundErrors_;
                            }
                            finished[i] = ag->roleLastFinishFlag() ? 1 : 0;
                            appendSquadMetric(a.agent, a.tool, ag->roleLastIterations(),
                                              results[i].size(), ag->roleLastWasReport());
                        }
                    } catch (const std::exception& e) {
                        results[i] = std::string("[error] ") + e.what();
                    } catch (...) {
                        results[i] = "[error] unknown exception in action thread";
                    }
                });
            for (auto& t : th)
                t.join();
        } else {
            for (size_t i = 0; i < st.actions.size(); ++i) {
                if (checkCancel()) return;
                const SquadAction& a = st.actions[i];
                try {
                    if (Agent* ag = agentById(a.agent)) {
                        {
                            TurnParams rp;
                            rp.maxChildren = config_.maxParallel; // how many run at once
                            rp.maxFanout = config_.maxFanout;     // how many one reply may carry
                            rp.submitTool = a.tool;
                            rp.forceSubmit = force;
                            results[i] = ag->runRoleTurn(fill(a.message, round, a.vars), rp).text;
                            ++roundActions_;
                            if (!results[i].empty() && results[i].rfind("[error]", 0) == 0)
                                ++roundErrors_;
                        }
                        finished[i] = ag->roleLastFinishFlag() ? 1 : 0;
                        appendSquadMetric(a.agent, a.tool, ag->roleLastIterations(),
                                          results[i].size(), ag->roleLastWasReport());
                    }
                } catch (const std::exception& e) {
                    results[i] = std::string("[error] ") + e.what();
                } catch (...) {
                    results[i] = "[error] unknown exception in action";
                }
            }
        }
        if (cancelRequested_.load()) return;
        for (size_t i = 0; i < st.actions.size(); ++i)
            mergeAction(st.actions[i], results[i], round, finished[i] != 0);
    }
}

void SquadRunner::mergeAction(const SquadAction& a, const std::string& r, int round,
                              bool finishFlag) {
    (void)round;
    if (a.shape == "vote") {
        VoteResult vr;
        bool ok = false;
        if (!r.empty()) {
            try {
                auto j = nlohmann::json::parse(r);
                if (j.is_object()) {
                    ok = true;
                    if (j.contains("agree") && j["agree"].is_boolean())
                        vr.agree = j["agree"].get<bool>();
                    vr.agreedPoints = strArr(j, "agreed_points");
                    vr.concerns = strArr(j, "concerns");
                    vr.suggestedTweak = j.value("suggested_tweak", std::string("none"));
                }
            } catch (...) {
            }
        }
        if (!ok) {
            vr.agree = false;
            vr.concerns.clear();
            vr.concerns.push_back(r.empty() ? "[high] (no structured vote)" : "[high] " + r);
        }
        votes_[a.agent] = vr;
        ++contentEvents_;
        if (a.emit == "vote" && cbs_.onEvent) cbs_.onEvent(display(a.agent), "vote", voteLine(vr));
        return;
    }

    std::string s;
    if (!r.empty()) {
        bool got = false;
        nlohmann::json j;
        bool parsed = false;
        try {
            j = nlohmann::json::parse(r);
            parsed = j.is_object();
        } catch (...) {
        }
        if (!a.capture.empty() && parsed && j.contains(a.capture) && j[a.capture].is_string()) {
            s = j[a.capture].get<std::string>();
            got = true;
        }
        if (!got) s = r; // fallback: raw text (narration / non-JSON reply)
    }
    slots_[a.into] = s;
    // The finish flag rides on the same call as the payload, so a call can both end
    // the job and carry the report. When the payload is a real report it IS the
    // deliverable; when it is a bare "DONE" the converge step still runs.
    if (finishFlag) {
        stopRequested_ = true;
        if (squad_text::isSubstantive(s)) finishDeliverable_ = s;
    }
    if (a.emit == "document") lastDoc_ = s; // independent of callback presence
    if (!s.empty()) ++contentEvents_;
    if (!s.empty() && cbs_.onEvent) {
        if (a.emit == "message")
            cbs_.onEvent(display(a.agent), "message", s);
        else if (a.emit == "document")
            cbs_.onEvent(display(a.agent), "document", s);
    }
}

bool SquadRunner::stopRule(int round) const {
    // A verb call this round carried the finish flag: the job is done.
    if (stopRequested_) return true;
    if (!config_.stopWhenSlot.empty()) {
        auto it = slots_.find(config_.stopWhenSlot);
        if (it != slots_.end() && it->second == config_.stopWhenValue) return true;
    }
    if (!config_.loopDetect.empty() && round > 1) {
        auto it = slots_.find(config_.loopDetect);
        auto pit = prevSlots_.find(config_.loopDetect);
        if (it != slots_.end() && pit != prevSlots_.end() && !it->second.empty() &&
            it->second == pit->second)
            return true;
    }
    if (config_.converge == "all_agree" && !votes_.empty()) {
        for (const auto& kv : votes_)
            if (!kv.second.agree) return false;
        return true;
    }
    return false;
}

bool SquadRunner::whenMatches(const std::string& when, int round) const {
    if (when.empty()) return true;
    if (when == "round==1") return round == 1;
    if (when == "round>1") return round > 1;
    return true;
}

std::string SquadRunner::fill(const std::string& tmpl, int round,
                              const std::map<std::string, std::string>& vars) const {
    std::string out;
    out.reserve(tmpl.size() + 64);
    size_t i = 0;
    while (i < tmpl.size()) {
        size_t b = tmpl.find("{{", i);
        if (b == std::string::npos) {
            out += tmpl.substr(i);
            break;
        }
        out += tmpl.substr(i, b - i);
        size_t e = tmpl.find("}}", b + 2);
        if (e == std::string::npos) {
            out += tmpl.substr(b);
            break;
        }
        std::string key = tmpl.substr(b + 2, e - b - 2);
        size_t s = key.find_first_not_of(" \t");
        size_t t = key.find_last_not_of(" \t");
        key = (s == std::string::npos) ? std::string() : key.substr(s, t - s + 1);

        std::string val;
        if (key == "topic")
            val = topic_;
        else if (key == "round")
            val = std::to_string(round);
        else if (key == "max_rounds")
            val = std::to_string(config_.maxRounds);
        else if (key == "round_context")
            val = roundContext_;
        else if (key == "residual_concerns")
            val = residualConcerns();
        else if (key == "round_outputs")
            val = roundOutputs();
        else if (key == "squads_dir")
            val = squadsDir_;
        // Retired spelling: this always held the SQUADS directory, so an old
        // template that still says {{skills_dir}} keeps working instead of
        // silently expanding to nothing.
        else if (key == "skills_dir")
            val = squadsDir_;
        else {
            auto vit = vars.find(key);
            if (vit != vars.end())
                val = vit->second;
            else if (key.size() > 8 && key.compare(key.size() - 8, 8, ".current") == 0) {
                auto it = slots_.find(key.substr(0, key.size() - 8));
                if (it != slots_.end()) val = it->second;
            } else if (key.size() > 5 && key.compare(key.size() - 5, 5, ".prev") == 0) {
                auto it = prevSlots_.find(key.substr(0, key.size() - 5));
                if (it != prevSlots_.end()) val = it->second;
            }
        }
        out += val;
        i = e + 2;
    }
    return out;
}

std::string SquadRunner::roundOutputs() const {
    std::string out;
    for (const auto& st : config_.roundSteps)
        for (const auto& a : st.actions)
            if (a.shape == "text" && a.emit == "message") {
                auto it = slots_.find(a.into);
                if (it != slots_.end() && !it->second.empty())
                    out += "[" + display(a.agent) + "]\n" + it->second + "\n\n";
            }
    return out;
}

std::string SquadRunner::voteSummary() const {
    std::string out;
    for (const auto& ag : config_.agents) {
        auto it = votes_.find(ag.id);
        if (it == votes_.end()) continue;
        const VoteResult& v = it->second;
        out += ag.displayName;
        out += v.agree ? ": agree" : ": dissent";
        out += " (concerns: ";
        if (v.concerns.empty())
            out += "none";
        else
            for (size_t k = 0; k < v.concerns.size(); ++k) {
                if (k) out += "; ";
                out += v.concerns[k];
            }
        out += "); tweak: " + v.suggestedTweak + "\n";
    }
    return out;
}

std::string SquadRunner::residualConcerns() const {
    std::string out;
    for (const auto& ag : config_.agents) {
        auto it = votes_.find(ag.id);
        if (it == votes_.end() || it->second.agree) continue;
        for (const auto& c : it->second.concerns)
            out += "- " + ag.displayName + ": " + c + "\n";
    }
    if (out.empty()) out = "(none)\n";
    return out;
}

std::string SquadRunner::voteLine(const VoteResult& vr) const {
    std::string s = vr.agree ? "AGREE" : "DISSENT";
    if (!vr.concerns.empty()) {
        s += " (concerns: ";
        for (size_t k = 0; k < vr.concerns.size(); ++k) {
            if (k) s += "; ";
            s += vr.concerns[k];
        }
        s += ")";
    }
    return s;
}

std::string SquadRunner::display(const std::string& agentId) const {
    std::lock_guard<std::mutex> lk(snapMutex_);
    auto it = displayNames_.find(agentId);
    return it != displayNames_.end() ? it->second : agentId;
}

Agent* SquadRunner::agentById(const std::string& id) {
    std::lock_guard<std::mutex> lk(snapMutex_);
    auto it = agents_.find(id);
    return it == agents_.end() ? nullptr : it->second.agent.get();
}

std::vector<AgentStatus> SquadRunner::agentStatuses() const {
    std::vector<AgentStatus> out;
    std::lock_guard<std::mutex> lk(snapMutex_);
    out.reserve(agents_.size());
    for (const auto& kv : agents_) {
        // The role's own status, in the main agent's type: one dock cell per agent,
        // one type for the whole tree.
        AgentStatus s;
        if (kv.second.agent) s = kv.second.agent->roleStatus();
        s.id = kv.first;
        // The one hierarchical fact the UI draws (a crown on the card). Read under
        // the same lock as the table of agents, so a snapshot cannot claim a
        // supervisor the runner no longer has.
        s.supervisor = drivers_.count(kv.first) > 0;
        auto dn = displayNames_.find(kv.first);
        s.displayName = dn != displayNames_.end() ? dn->second : kv.first;
        out.push_back(std::move(s));
    }
    return out;
}

std::string SquadRunner::handleRequestAgent(const std::string& id, const std::string& msg,
                                            const std::vector<std::string>& files) {
    if (id.empty()) return "[error] request_agent needs an 'agent_id'";
    if (drivers_.count(id)) return "[error] cannot dispatch to a driver agent ('" + id + "')";
    Agent* ag = agentById(id);
    if (!ag) return "[error] unknown agent '" + id + "'";
    if (checkCancel()) return "[cancelled]";
    std::string verb = config_.dispatchTool;
    if (verb.empty()) verb = ag->roleFirstToolName();
    if (verb.empty()) return "[error] no tool for agent '" + id + "'";
    TurnParams rp;
    rp.maxChildren = config_.maxParallel; // how many run at once
    rp.maxFanout = config_.maxFanout;     // how many one reply may carry
    rp.submitTool = verb;
    rp.forceSubmit = false;
    // The dispatcher names the files this worker may write (design "Agent 工厂化",
    // §5.5): before this, `TurnParams::writeFiles` had a consumer and no producer, so
    // the batch scope could never be narrower than the whole workspace.
    rp.writeFiles = files;
    const std::string result = ag->runRoleTurn(msg, rp).text;
    appendSquadMetric(id, verb, ag->roleLastIterations(), result.size(), ag->roleLastWasReport());
    return result;
}
