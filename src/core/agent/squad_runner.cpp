// SQUAD ENGINE -- SquadRunner implementation (see SQUAD_ENGINE.md v1.1).
#include "core/agent/squad_runner.h"
#include "core/agent/agent.h"
#include "core/agent/agent_archetypes.h"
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
#include "core/agent/squad_runner_internal.h"

namespace fs = std::filesystem;

// ---- squad metrics -------------------------------------------------------
// One tab-separated line per turn, appended to projv_files/logs/squad_metrics.log.
// This exists because a squad's own tool calls live in the role sessions and
// never reach the database or the (release-stripped) loguru output -- which made
// it impossible to answer "how many calls did worker_3 actually spend?" after a
// run. Cheap, always on, thread-safe; parse it with awk or pandas.
void appendSquadMetric(const std::string& agent, const std::string& verb, int iters,
                       size_t resultLen, bool wasReport) {
    static std::mutex mtx;
    std::lock_guard<std::mutex> lk(mtx);
    std::error_code ec;
    const std::string dir = getProjvDir() + "/logs";
    fs::create_directories(dir, ec);
    const std::string path = dir + "/squad_metrics.log";
    std::error_code sizeEc;
    const bool fresh = !fs::exists(path, sizeEc) || fs::file_size(path, sizeEc) == 0;
    std::ofstream f(path, std::ios::app);
    if (!f) return;
    if (fresh) f << "# agent\tverb\titerations\tresult_bytes\tstate\n";
    f << agent << '\t' << verb << '\t' << iters << '\t' << resultLen << '\t'
      << (wasReport ? "report" : "NO_REPORT") << '\n';
}

bool SquadConfig::loadFromJson(const std::string& path, SquadConfig& out, std::string& err) {
    std::ifstream ifs(path);
    if (!ifs) {
        err = "cannot open squad config: " + path;
        return false;
    }
    nlohmann::json j;
    try {
        ifs >> j;
    } catch (const std::exception& e) {
        err = std::string("parse error: ") + e.what();
        return false;
    }
    try {
        out.name = j.value("name", std::string(""));
        out.description = j.value("description", std::string(""));
        out.maxRounds = j.value("max_rounds", 8);
        out.converge = j.value("converge", std::string("none"));
        out.loopDetect = j.value("loop_detect", std::string(""));
        out.dynamicDispatch = j.value("dynamic_dispatch", false);
        out.dispatchTool = j.value("dispatch_tool", std::string(""));
        out.maxToolIters = j.value("max_tool_iters", 3);
        out.submitReserve = j.value("submit_reserve", 0);
        out.toolMode = j.value("tool_mode", std::string("verb"));
        out.thinking = j.value("thinking", std::string("on"));
        out.maxParallel = j.value("max_parallel", 16);
        out.maxFanout = j.value("max_fanout", 10);
        out.warnings.clear();

        // Known literals are validated: a typo here used to fall back to the
        // default silently, which is how "toolMode" cost a whole evening.
        if (!checkEnum("tool_mode", out.toolMode, {"verb", "auto"}, err)) return false;
        if (!checkEnum("converge", out.converge, {"none", "all_agree"}, err)) return false;
        if (!checkEnum("thinking", out.thinking, {"on", "off"}, err)) return false;
        if (out.maxRounds < 1) {
            err = "max_rounds must be >= 1";
            return false;
        }
        if (out.maxToolIters < 1) {
            err = "max_tool_iters must be >= 1";
            return false;
        }
        if (out.submitReserve < 0 || out.submitReserve >= out.maxToolIters) {
            err = "submit_reserve must be >= 0 and < max_tool_iters (got " +
                  std::to_string(out.submitReserve) + " with max_tool_iters " +
                  std::to_string(out.maxToolIters) + ")";
            return false;
        }
        if (out.maxParallel < 1 || out.maxParallel > 64) {
            err = "max_parallel must be between 1 and 64 (got " + std::to_string(out.maxParallel) +
                  ")";
            return false;
        }

        if (j.contains("stop_when") && j["stop_when"].is_object()) {
            out.stopWhenSlot = j["stop_when"].value("slot", std::string(""));
            out.stopWhenValue = j["stop_when"].value("equals", std::string(""));
            out.stopWhenFlag = j["stop_when"].value("flag", std::string(""));
        }
        if (j.contains("tools") && j["tools"].is_array())
            for (const auto& t : j["tools"])
                if (t.is_string()) out.tools.push_back(t.get<std::string>());
        if (j.contains("agents") && j["agents"].is_array())
            for (const auto& a : j["agents"]) {
                SquadAgent ag;
                ag.id = a.value("id", std::string(""));
                ag.displayName = a.value("display_name", ag.id);
                ag.promptFile = a.value("prompt", std::string(""));
                ag.thinking = a.value("thinking", std::string(""));
                if (!ag.thinking.empty() &&
                    !checkEnum("agents[].thinking", ag.thinking, {"on", "off"}, err))
                    return false;
                if (ag.id.empty()) {
                    err = "every agent needs an 'id'";
                    return false;
                }
                warnUnknownKeys(a, {"id", "display_name", "prompt", "thinking"},
                                "agents." + ag.id + ".", out.warnings);
                out.agents.push_back(ag);
            }

        auto loadSteps = [&](const nlohmann::json& arr, std::vector<SquadStep>& dst) -> bool {
            if (!arr.is_array()) return true;
            for (const auto& s : arr) {
                SquadStep st;
                st.when = s.value("when", std::string(""));
                st.parallel = s.value("parallel", false);
                st.progress = s.value("progress", std::string(""));
                if (!checkEnum("when", st.when, {"", "round==1", "round>1"}, err)) return false;
                warnUnknownKeys(s, {"when", "parallel", "progress", "actions"}, "", out.warnings);
                if (s.contains("actions") && s["actions"].is_array())
                    for (const auto& a : s["actions"]) {
                        SquadAction ac;
                        ac.agent = a.value("agent", std::string(""));
                        ac.tool = a.value("tool", std::string(""));
                        ac.message = a.value("message", std::string(""));
                        ac.capture = a.value("capture", std::string(""));
                        ac.into = a.value("into", std::string(""));
                        ac.shape = a.value("shape", std::string("text"));
                        ac.emit = a.value("emit", std::string(""));
                        if (a.contains("vars") && a["vars"].is_object())
                            for (auto it = a["vars"].begin(); it != a["vars"].end(); ++it)
                                if (it.value().is_string())
                                    ac.vars[it.key()] = it.value().get<std::string>();
                        if (ac.into.empty()) ac.into = ac.agent;
                        if (!checkEnum("shape", ac.shape, {"text", "vote"}, err)) return false;
                        if (!checkEnum("emit", ac.emit, {"", "message", "vote", "document"}, err))
                            return false;
                        warnUnknownKeys(a,
                                        {"agent", "tool", "message", "capture", "into", "shape",
                                         "emit", "vars"},
                                        "", out.warnings);
                        st.actions.push_back(std::move(ac));
                    }
                dst.push_back(std::move(st));
            }
            return true;
        };
        if (j.contains("round_steps") && !loadSteps(j["round_steps"], out.roundSteps)) return false;
        if (j.contains("on_converge") && !loadSteps(j["on_converge"], out.onConverge)) return false;

        // Every action must point at a declared agent: a typo here silently
        // skips the action and looks like "the agent did nothing".
        for (const auto* steps : {&out.roundSteps, &out.onConverge})
            for (const auto& st : *steps)
                for (const auto& ac : st.actions) {
                    bool known = false;
                    for (const auto& ag : out.agents)
                        if (ag.id == ac.agent) {
                            known = true;
                            break;
                        }
                    if (!known) {
                        err = "action references unknown agent '" + ac.agent + "'";
                        return false;
                    }
                }

        warnUnknownKeys(j,
                        {"name", "description", "tools", "agents", "max_rounds", "converge",
                         "loop_detect", "dynamic_dispatch", "dispatch_tool", "max_tool_iters",
                         "submit_reserve", "tool_mode", "thinking", "max_parallel", "max_fanout",
                         "stop_when", "round_steps", "on_converge"},
                        "", out.warnings);
    } catch (const std::exception& e) {
        err = e.what();
        return false;
    }
    if (out.name.empty()) {
        err = "squad has no name";
        return false;
    }
    return true;
}

bool SquadConfig::thinkingEnabled(const std::string& squadLevel, const std::string& agentLevel) {
    const std::string& v = agentLevel.empty() ? squadLevel : agentLevel;
    return v != "off";
}

// ---- lifecycle -----------------------------------------------------------
SquadRunner::SquadRunner(AppConfig cfg, ToolRegistry* tools, Callbacks cbs,
                         std::string sharedContext, std::string squadsDir)
    : cfg_(std::move(cfg)), tools_(tools), cbs_(std::move(cbs)),
      sharedContext_(std::move(sharedContext)) {
    squadsDir_ = squadsDir.empty() ? (getProjvDir() + "/squads") : squadsDir;
}

SquadRunner::~SquadRunner() = default;

void SquadRunner::cancel() {
    cancelRequested_.store(true);
    // The lock is held on purpose. Agent::cancel() only raises flags (its own
    // atomic plus the HTTP client's, which libcurl's write/progress callback reads),
    // so it never waits on the network: the critical section stays short. Copying the
    // pointers out to cancel them lock-free would instead risk calling into an agent
    // the run had already released.
    std::lock_guard<std::mutex> lk(snapMutex_);
    for (auto& kv : agents_)
        if (kv.second.agent) kv.second.agent->cancel();
}

// Boundary probe: called between actions, steps and rounds. A probe hit is
// promoted to a full cancel() so nested loops and sub-agent HTTP calls stop.
bool SquadRunner::checkCancel() {
    if (!cancelRequested_.load() && cancelProbe_ && cancelProbe_()) {
        debugLog("[Squad] external cancel probe hit -- stopping the run");
        cancel();
    }
    return cancelRequested_.load();
}

// ---- seeding / discovery -------------------------------------------------
void SquadRunner::ensureDefaultSquads(const std::string& squadsDir) {
    // Directory only. Squads are user files: nothing is compiled in and seeded
    // any more (the old built-in skill_maker was never used, and a squad written
    // by an agent is a file the user can read and edit). The authoring guide is
    // shipped as projv_files/squads/_authoring/squad-authoring.md -- it has no
    // config.json, so listSquads() does not treat it as a runnable squad.
    std::error_code ec;
    fs::create_directories(squadsDir, ec);
}

std::vector<std::string> SquadRunner::listSquads(const std::string& squadsDir) {
    std::vector<std::string> out;
    std::error_code ec;
    for (auto& e : fs::directory_iterator(squadsDir, ec)) {
        if (ec) break;
        if (!e.is_directory()) continue;
        if (fs::exists(e.path() / "config.json")) out.push_back(e.path().filename().string());
    }
    std::sort(out.begin(), out.end());
    return out;
}

// ---- agent pool ----------------------------------------------------------
void SquadRunner::loadAgents() {
    std::string sdir = squadsDir_ + "/" + config_.name;

    // Verb tool defs from tools/*.json.
    std::map<std::string, ToolDefinition> jsonDefs;
    {
        std::error_code ec;
        for (auto& e : fs::directory_iterator(sdir + "/tools", ec)) {
            if (ec) break;
            if (!e.is_regular_file() || e.path().extension() != ".json") continue;
            std::ifstream f(e.path());
            if (!f) continue;
            try {
                auto j = nlohmann::json::parse(f);
                ToolDefinition d;
                d.name = j.value("name", std::string(""));
                d.description = j.value("description", std::string(""));
                if (j.contains("parameters") && j["parameters"].is_array())
                    for (const auto& p : j["parameters"]) {
                        ToolParameter tp;
                        tp.name = p.value("name", std::string(""));
                        tp.type = p.value("type", std::string("string"));
                        tp.description = p.value("description", std::string(""));
                        tp.required = p.value("required", false);
                        d.parameters.push_back(tp);
                    }
                if (!d.name.empty()) jsonDefs[d.name] = d;
            } catch (...) {
            }
        }
    }

    // Capability tool defs from the registry.
    std::map<std::string, ToolDefinition> regDefs;
    if (tools_)
        for (const auto& d : tools_->getToolDefinitions())
            regDefs[d.name] = d;

    // One layer only: an agent that appears in the program drives the flow and
    // may dispatch; everyone else is a leaf worker and never sees request_agent.
    std::set<std::string> drivers;
    for (const auto* steps : {&config_.roundSteps, &config_.onConverge})
        for (const auto& st : *steps)
            for (const auto& ac : st.actions)
                drivers.insert(ac.agent);
    drivers_ = drivers;

    // MCP tools are main-agent only, and THIS is the gate. A squad spawns its
    // subagents concurrently (max_parallel), so two of them calling one MCP
    // server would write the same stdin at the same time. The name reaches a
    // subagent through two doors -- the schema list and the whitelist passed to
    // configure() -- so it is dropped once here, at the source, rather than in
    // each door separately. (Filtering only the schema list is not enough: the
    // whitelist is what dispatchSide() actually enforces.)
    std::vector<std::string> squadTools;
    squadTools.reserve(config_.tools.size());
    for (const auto& t : config_.tools) {
        if (t.rfind("mcp__", 0) == 0) {
            debugLogWarnf("[SquadRunner] tool '%s' skipped: squads do not use MCP servers",
                          t.c_str());
            continue;
        }
        squadTools.push_back(t);
    }

    for (const auto& ag : config_.agents) {
        std::ifstream f(sdir + "/" + ag.promptFile, std::ios::binary);
        std::string prompt((std::istreambuf_iterator<char>(f)), {});

        // The host owns the client and hands Agent a reference (design 12, 6.1).
        // setConfig is what carries the API key, the model and the base URL into it.
        // Forgetting it here made every role call the API with an empty key (401).
        auto client = std::make_unique<DeepSeekClient>();
        client->setConfig(cfg_);
        // Every role gets its OWN table (design "Agent 工厂化", Phase 1). They used to
        // share the session's, so each worker's constructor re-registered
        // update_todo/wish_decide on it -- the last worker won -- and the same table
        // was written by every lane during construction.
        const bool isDriver = drivers.count(ag.id) != 0;
        const agent_archetype::Kind kind =
            isDriver ? agent_archetype::Kind::Supervisor : agent_archetype::Kind::Worker;

        // The roster's verbs: what the model may see and call. Built before the agent
        // so the factory can put exactly these schemas into the request.
        std::vector<ToolDefinition> defs;
        for (const auto& kv : jsonDefs)
            defs.push_back(kv.second);
        for (const auto& t : squadTools) {
            if (regDefs.count(t)) defs.push_back(regDefs[t]);
        }
        if (config_.dynamicDispatch && isDriver && agent_archetype::decl(kind).mayDispatch) {
            ToolDefinition ra;
            ra.name = "request_agent";
            ra.description =
                "Ask another agent (by id) and get its raw reply. Calls to different "
                "agents in one reply run concurrently; calls to the same agent run in order.";
            ra.parameters = {{"agent_id", "string", "target agent id", true},
                             {"message", "string", "your request to that agent", true},
                             {"files", "array",
                              "optional: the only files this worker may write "
                              "(absolute or workspace-relative). Omit to let it write "
                              "anywhere the workspace allows.",
                              false}};
            defs.push_back(ra);
        }

        agent_archetype::Spec spec;
        spec.kind = kind;
        spec.roleName = ag.displayName;
        spec.toolWhitelist = squadTools;
        spec.toolDefs = defs;
        spec.defaultMaxIters = config_.maxToolIters;
        spec.reportProtocol = true;
        // The worker's boundary is the session's (design "Agent 工厂化", §5.2.1): the
        // spec carries it, so the tools registered below enforce the same roots the
        // session does, and `Agent::setWorkspacePath` names the right folder.
        spec.workspace = childPaths_.workspace();
        for (const ToolRoot& r : childPaths_.roots())
            if (!r.path.empty() && r.path != spec.workspace) spec.extraRoots.push_back(r.path);
        // This worker runs its own child processes (design §5.2.2): one agent's cancel
        // must not reach another agent's shell.
        spec.ownsProcess = childTools_ != nullptr;
        const agent_archetype::ToolBuilders builders =
            [this](ToolRegistry& own, const agent_archetype::Spec& sp, IProcessRunner* runner) {
                if (childTools_) {
                    // The assembly point registers the capability tools against this
                    // worker's own boundary and its own runner.
                    childTools_(own, agent_archetype::boundaryOf(sp), runner);
                    return;
                }
                if (!tools_) return; // no session table: nothing to forward
                ToolRegistry& src = *tools_;
                for (const ToolDefinition& d : src.getToolDefinitions()) {
                    const std::string name = d.name;
                    own.registerTool(d, [&src, name](const std::string& args) {
                        return src.execute(name, args);
                    });
                }
            };
        agent_archetype::AgentHandle handle = agent_archetype::create(*client, spec, builders);
        Agent* sa = handle.agent.get();
        // The two seeds a role turn starts from, in this order.
        sa->setRoleIdentity(ag.id, ag.displayName);
        sa->setRoleSystemPrompt(prompt);
        sa->setRoleSystemPrompt(sharedContext_);
        sa->setModel(cfg_.model);
        sa->setRequestParams(cfg_.maxTokens, cfg_.temperature);
        // Role-level thinking overrides the squad-level setting.
        const bool thinkingOn = SquadConfig::thinkingEnabled(config_.thinking, ag.thinking);
        sa->setRoleThinking(thinkingOn);
        sa->setRoleMaxParallel(config_.maxParallel);
        sa->setRoleSubmitReserve(config_.submitReserve);
        sa->setRoleFinishFlag(config_.stopWhenFlag);
        {
            auto rit = responders_.find(ag.id);
            if (rit != responders_.end()) sa->setRoleResponder(rit->second);
            auto mit = multiResponders_.find(ag.id);
            if (mit != multiResponders_.end()) sa->setRoleResponderMulti(mit->second);
            auto tit = textResponders_.find(ag.id);
            if (tit != textResponders_.end()) sa->setRoleResponderText(tit->second);
        }
        // The interceptor is agent state, not table state: the schema went in above,
        // before the factory built the agent.
        const agent_archetype::Decl& d = agent_archetype::decl(kind);
        if (config_.dynamicDispatch && isDriver && d.mayDispatch) {
            sa->setToolInterceptor(
                "request_agent",
                [this](const std::string&, const std::string& args) -> std::string {
                    std::string id, msg;
                    std::vector<std::string> files;
                    try {
                        auto j = nlohmann::json::parse(args);
                        id = j.value("agent_id", std::string(""));
                        msg = j.value("message", std::string(""));
                        // Structured dispatch (design "Agent 工厂化", §5.5): the
                        // dispatcher may name the files this worker is allowed to
                        // write. Absent means "the whole workspace", as before.
                        if (j.contains("files") && j["files"].is_array())
                            for (const auto& f : j["files"])
                                if (f.is_string()) files.push_back(f.get<std::string>());
                    } catch (...) {
                    }
                    return handleRequestAgent(id, msg, files);
                });
        }

        {
            std::lock_guard<std::mutex> lk(snapMutex_);
            displayNames_[ag.id] = ag.displayName;
            clients_[ag.id] = std::move(client);
            agents_[ag.id] = std::move(handle);
        }
    }
}

// ---- main loop -----------------------------------------------------------
// "DONE", "done.", "OK" -- the model acknowledging the stop instruction instead of
// writing the report. Anything shorter than this cannot be a usable deliverable.
// A stop-word, not a length test: a short but real verdict ("ship it") must never be
// mistaken for an empty deliverable, and every squad that ends with a one-line answer
// would have been retried otherwise.
bool isTrivialDeliverableImpl(const std::string& s) {
    return squad_text::isTrivialDeliverable(s);
}
std::string firstLineImpl(const std::string& s) {
    return squad_text::firstLine(s);
}

// ---- step execution ------------------------------------------------------

// ---- stop rule / when ----------------------------------------------------

// ---- templates -----------------------------------------------------------

// ---- summary helpers (byte-aligned with old roundtable.cpp) --------------
