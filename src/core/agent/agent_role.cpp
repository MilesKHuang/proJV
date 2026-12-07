// The role half of Agent (design 12, stage 2b).
//
// This is `SubAgent::turn()` moved onto `Agent`, step for step, with one difference:
// nothing calls it yet. Keeping it dead for one commit is deliberate -- the port can
// be reviewed, and the four baselines must not move. Only then does the runner
// switch types.
//
// It never touches the main turn's state (status_, phase_, approval, snapshots). A
// role's tools run straight through the registry against a local whitelist, exactly
// as they did in SubAgent: no approval dialog, no diff capture on a role's call.
#include "core/agent/agent.h"
#include "core/tool/tool_paths.h"

#include "client/request.h"
#include "common/debug_log.h"
#include "json.hpp"

#include <map>
#include <mutex>
#include <set>
#include <thread>

namespace {

// "path#L120-L480" -> path, 120, 480: the rule SubAgent used.
void parseSpec(const std::string& spec, std::string& path, int& startLine, int& endLine) {
    path = spec;
    startLine = 0;
    endLine = 0;
    const size_t hash = spec.find('#');
    if (hash == std::string::npos) return;
    path = spec.substr(0, hash);
    const std::string range = spec.substr(hash + 1);
    const size_t l = range.find('L');
    if (l == std::string::npos) return;
    const size_t dash = range.find('-', l);
    auto toInt = [](const std::string& s) {
        try {
            return std::stoi(s);
        } catch (...) {
            return 0;
        }
    };
    startLine = toInt(range.substr(l + 1, dash == std::string::npos ? std::string::npos
                                                                   : dash - l - 1));
    if (dash != std::string::npos) endLine = toInt(range.substr(dash + 2));
}

// At most n dispatch groups at once: the gate SubAgent used for request_agent.
class Slots {
  public:
    explicit Slots(int n) : free_(n < 1 ? 1 : n) {}
    void take() {
        std::unique_lock<std::mutex> lk(m_);
        cv_.wait(lk, [this] { return free_ > 0; });
        --free_;
    }
    void give() {
        {
            std::lock_guard<std::mutex> lk(m_);
            ++free_;
        }
        cv_.notify_one();
    }

  private:
    std::mutex m_;
    std::condition_variable cv_;
    int free_;
};

} // namespace

void Agent::setRoleSystemPrompt(const std::string& prompt) {
    if (!prompt.empty()) session.addMessage(Message::System(prompt));
}

void Agent::setRoleTools(std::vector<ToolDefinition> defs, std::vector<std::string> whitelist,
                         int maxIters) {
    roleToolDefs_ = std::move(defs);
    roleWhitelist_ = std::move(whitelist);
    roleMaxIters_ = maxIters < 1 ? 1 : maxIters;
}

std::string Agent::roleNarration() const {
    std::lock_guard<std::mutex> lk(roleNarrMutex_);
    return roleNarration_;
}

TurnResult Agent::runRoleTurn(const std::string& message, const TurnParams& params) {
    TurnResult result;
    std::lock_guard<std::mutex> turnLock(roleTurnMutex_);
    roleBusy_.store(true, std::memory_order_relaxed);
    struct BusyGuard {
        std::atomic<bool>* f;
        ~BusyGuard() { f->store(false, std::memory_order_relaxed); }
    } guard{&roleBusy_};

    // The batch write scope (design 12, 4.3): the dispatcher declares the files,
    // ToolPaths enforces them for the whole turn, and every exit path clears it.
    struct ScopeGuard {
        bool active;
        ~ScopeGuard() {
            if (active) clearWriteScope();
        }
    } scopeGuard{!params.writeFiles.empty()};
    if (!params.writeFiles.empty()) setWriteScope(params.writeFiles);

    const std::string verb = params.submitTool;
    const int maxIters = params.maxToolIters > 0 ? params.maxToolIters : roleMaxIters_;
    const int reserve = params.submitReserve > 0 ? params.submitReserve : roleSubmitReserve_;
    const std::string finishFlag =
        params.finishFlag.empty() ? roleFinishFlag_ : params.finishFlag;

    session.addMessage(Message::User(message));
    std::string narration;
    bool nudged = false;
    bool budgetNudged = false;

    // One model exchange: responders first, then the real stream. Every call in the
    // response is returned (parallel tool calling), not just the first.
    auto exchange = [&](bool force, std::string& outText) -> std::vector<ToolCall> {
        std::vector<Message> msgs = session.getContextMessages();
        if (roleMultiResponder_) {
            outText = roleTextResponder_ ? roleTextResponder_(verb, msgs) : std::string();
            roleLastError_.clear();
            return roleMultiResponder_(verb, msgs);
        }
        if (roleResponder_) {
            outText = roleTextResponder_ ? roleTextResponder_(verb, msgs) : std::string();
            roleLastError_.clear();
            ToolCall c = roleResponder_(verb, msgs);
            if (!c.valid) return {};
            return {c};
        }
        ChatRequest req =
            buildBaseRequest(model_, configMaxTokens, configTemperature, std::move(msgs),
                             roleToolDefs_);
        req.toolChoice = force ? verb : std::string("auto");
        req.thinking = force ? false : roleThinking_;

        std::vector<ToolCall> parts;
        bool got = false;
        outText.clear();
        roleLastError_.clear();
        roleReasoning_.clear();

        StreamCallbacks cb;
        cb.onText = [&outText](const std::string& t) { outText += t; };
        cb.onThinking = [this](const std::string& t) { roleReasoning_ += t; };
        cb.onToolCall = [&parts, &got](const ToolCall& tc) {
            int idx = tc.index < 0 ? 0 : tc.index;
            if (static_cast<int>(parts.size()) <= idx) parts.resize(idx + 1);
            if (!tc.id.empty()) parts[idx].id = tc.id;
            if (!tc.name.empty()) parts[idx].name = tc.name;
            parts[idx].arguments += tc.arguments;
            parts[idx].index = idx;
            got = true;
        };
        cb.onError = [this](const std::string& e) { roleLastError_ = e; };
        client.streamBlocking(req, cb);

        std::vector<ToolCall> out;
        if (got)
            for (auto& p : parts)
                if (!p.name.empty()) out.push_back(p);
        return out;
    };

    for (int r = 0; r < maxIters; ++r) {
        if (!budgetNudged && reserve > 0 && r >= maxIters - reserve) {
            budgetNudged = true;
            session.addMessage(Message::User(
                "Tool budget nearly exhausted (" + std::to_string(maxIters - r) +
                " call(s) left of " + std::to_string(maxIters) +
                "). Stop exploring and call the '" + verb + "' tool now with what you have."));
        }
        std::string text;
        std::vector<ToolCall> calls = exchange(params.forceSubmit, text);
        if (calls.empty() && params.forceSubmit &&
            roleLastError_.find("tool_choice") != std::string::npos) {
            debugLogWarnf("[Role][%s] forced tool_choice rejected, retrying with auto",
                          roleName_.c_str());
            calls = exchange(false, text);
        }
        if (!text.empty())
            narration = text;
        else if (!calls.empty())
            narration = "\u2192 " + calls[0].name;
        {
            std::lock_guard<std::mutex> lk(roleNarrMutex_);
            roleNarration_ = narration;
        }

        if (calls.empty()) {
            if (!nudged && roleLastError_.empty() && !text.empty() && r < maxIters - 1) {
                nudged = true;
                session.addMessage(Message::Assistant(text));
                session.addMessage(
                    Message::User("Please call the '" + verb + "' tool to submit your result."));
                continue;
            }
            std::string out;
            if (!roleLastError_.empty())
                out = "[error] " + roleLastError_;
            else if (!text.empty())
                out = text;
            else
                out = "[no report] '" + roleName_ + "' returned no text and no tool call";
            roleLastIters_ = r + 1;
            roleLastMarker_ = out.rfind("[no report]", 0) == 0;
            session.addMessage(Message::Assistant(out));
            {
                std::lock_guard<std::mutex> lk(roleNarrMutex_);
                roleNarration_ = out;
            }
            result.end = TurnEnd::Stopped;
            result.text = out;
            return result;
        }

        Message am = Message::Assistant();
        am.toolCalls = calls;
        am.reasoningContent = roleReasoning_;
        session.addMessage(am);

        int verbIdx = -1;
        for (int i = 0; i < static_cast<int>(calls.size()); ++i)
            if (calls[i].name == verb) {
                verbIdx = i;
                break;
            }

        auto executeOne = [&](const ToolCall& tc) -> std::string {
            if (tc.name == "request_agent") {
                // Depth is a rule, not an accident of which tools the caller
                // happened to hand out (design 12, 4.4).
                if (params.depth >= 1)
                    return std::string("[error] this turn is already a dispatch (depth ") +
                           std::to_string(params.depth) +
                           "); a dispatched agent may not dispatch further.";
                if (toolInterceptor_) return toolInterceptor_(tc.name, tc.arguments);
            }
            for (const auto& w : roleWhitelist_)
                if (w == tc.name) return toolRegistry.execute(tc.name, tc.arguments);
            return "Error: tool '" + tc.name + "' not allowed";
        };

        if (verbIdx >= 0) {
            bool finishSet = false;
            if (!finishFlag.empty()) {
                try {
                    finishSet = nlohmann::json::parse(calls[verbIdx].arguments)
                                    .value(finishFlag, false);
                } catch (...) {
                }
            }
            roleLastFinishFlag_ = finishSet;
            // The submit call's arguments are the report: they travel to the caller,
            // not into the transcript, so the tool result is just "OK".
            session.addMessage(Message::Tool(calls[verbIdx].id, verb, "OK"));
        }

        // Every call gets a result, in call order. request_agent groups run in
        // parallel for different targets and in order for the same one.
        std::vector<std::string> sideResults(calls.size());
        std::vector<int> serialIdx;
        std::map<std::string, std::vector<int>> groups;
        for (int i = 0; i < static_cast<int>(calls.size()); ++i) {
            if (i == verbIdx) continue;
            if (calls[i].name != "request_agent") {
                serialIdx.push_back(i);
                continue;
            }
            std::string target;
            try {
                target = nlohmann::json::parse(calls[i].arguments)
                             .value("agent_id", std::string(""));
            } catch (...) {
            }
            if (target.empty())
                serialIdx.push_back(i);
            else
                groups[target].push_back(i);
        }
        for (int i : serialIdx) {
            try {
                sideResults[i] = executeOne(calls[i]);
            } catch (const std::exception& e) {
                sideResults[i] = std::string("[error] ") + e.what();
            } catch (...) {
                sideResults[i] = "[error] unknown exception in tool '" + calls[i].name + "'";
            }
        }
        // Fan-out cap (design 12, section 4.4): one reply may ask at most this many
        // distinct targets; the rest are refused with a sentence naming the cap.
        // 4 by default and never more than 8 -- cost grows linearly with fan-out.
        const int fanout = params.maxChildren > 0 ? std::min(params.maxChildren, 8) : 4;
        if (static_cast<int>(groups.size()) > fanout) {
            int kept = 0;
            const int asked = static_cast<int>(groups.size());
            for (auto it = groups.begin(); it != groups.end();) {
                if (kept++ >= fanout) {
                    for (int i : it->second)
                        sideResults[i] =
                            "[error] fan-out limit reached: this reply may dispatch to " +
                            std::to_string(fanout) + " agents, not " + std::to_string(asked) +
                            ". Split the work over several rounds.";
                    it = groups.erase(it);
                } else {
                    ++it;
                }
            }
        }
        if (!groups.empty()) {
            Slots slots(params.maxChildren > 0 ? params.maxChildren : roleMaxParallel_);            std::vector<std::thread> workers;
            std::mutex writeMutex;
            for (const auto& kv : groups) {
                slots.take();
                workers.emplace_back([&, kv] {
                    for (int i : kv.second) {
                        std::string r;
                        try {
                            r = executeOne(calls[i]);
                        } catch (const std::exception& e) {
                            r = std::string("[error] ") + e.what();
                        } catch (...) {
                            r = "[error] unknown exception";
                        }
                        std::lock_guard<std::mutex> lk(writeMutex);
                        sideResults[i] = r;
                    }
                    slots.give();
                });
            }
            for (auto& t : workers)
                if (t.joinable()) t.join();
        }
        for (int i = 0; i < static_cast<int>(calls.size()); ++i) {
            if (i == verbIdx) continue;
            session.addMessage(Message::Tool(calls[i].id, calls[i].name,
                                             sideResults[i].empty() ? std::string("OK")
                                                                    : sideResults[i]));
        }

        if (verbIdx >= 0) {
            roleLastIters_ = r + 1;
            roleLastMarker_ = true;
            result.end = TurnEnd::Stopped;
            result.finishFlagSet = roleLastFinishFlag_;
            result.text = calls[verbIdx].arguments;
            return result;
        }
    }

    roleLastIters_ = maxIters;
    roleLastMarker_ = false;
    result.end = TurnEnd::IterationsExhausted;
    // The marker has to say why and which tool it wanted: a caller reading
    // "[no report]" alone cannot tell a silent model from an exhausted budget.
    result.text = "[no report] '" + roleName_ + "' ran out of tool budget (" +
                  std::to_string(maxIters) + " iterations) and never called '" + verb + "'";
    return result;
}
