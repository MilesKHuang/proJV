// A squad as a library: a host's own tool table in, a multi-agent run out (E6).
//
// This is path B from the design's 6.3 -- the runner is given a table and the workers
// forward it, instead of having their tools rebuilt at their own boundary (path A,
// what SessionRuntime does for its squads). The point of having both is that the SDK
// can orchestrate several agents without a Harness at all: no session, no database, no
// turn loop of its own. A host that wants "three roles and a summary" gets exactly
// that and pays for nothing else.
#include "sdk/harness_impl.h"

#include "core/agent/squad_runner.h"
#include "core/tool/registry.h"

namespace projv {

struct ToolTable::Impl {
    ::ToolRegistry reg;
};

ToolTable::ToolTable() : impl_(std::make_unique<Impl>()) {}
ToolTable::~ToolTable() = default;

void ToolTable::registerTool(const CustomTool& tool) {
    if (!tool.run || tool.name.empty()) return;
    ToolDefinition def;
    def.name = tool.name;
    def.description = tool.description;
    for (const ToolParam& p : tool.parameters)
        def.parameters.push_back(toEngine(p));
    impl_->reg.registerTool(def, tool.run);
}

std::vector<std::string> ToolTable::names() const {
    std::vector<std::string> out;
    for (const ToolDefinition& d : impl_->reg.getToolDefinitions())
        out.push_back(d.name);
    return out;
}

void* ToolTable::handle() const {
    return &impl_->reg;
}

// ---- the runner ---------------------------------------------------------

namespace {

AppConfig engineConfig(const HarnessConfig& cfg) {
    AppConfig engine;
    engine.apiKey = cfg.apiKey;
    if (!cfg.model.empty()) engine.model = cfg.model;
    if (!cfg.baseUrl.empty()) engine.baseUrl = cfg.baseUrl;
    if (cfg.maxTokens > 0) engine.maxTokens = cfg.maxTokens;
    engine.temperature = cfg.temperature;
    if (!cfg.reasoningEffort.empty()) engine.reasoningEffort = cfg.reasoningEffort;
    engine.contextWindow = cfg.contextWindow;
    engine.loaded = true;
    return engine;
}

} // namespace

struct SquadRunner::Impl {
    SquadRunner* owner = nullptr;
    AppConfig cfg;
    ToolTable* table = nullptr;
    std::string sharedContext;
    std::string squadsDir;
    std::unique_ptr<::SquadRunner> engine;
    bool converged = false;
    int rounds = 0;
    std::string doc;
    std::string reason;
    std::vector<std::pair<
        std::string, std::function<TestReply(const std::string&, const std::vector<TestMessage>&)>>>
        responders;
};

SquadRunner::SquadRunner(const HarnessConfig& cfg, ToolTable* tools,
                         const std::string& sharedContext)
    : impl_(std::make_unique<Impl>()) {
    impl_->owner = this;
    impl_->cfg = engineConfig(cfg);
    impl_->table = tools;
    impl_->sharedContext = sharedContext;
    impl_->squadsDir = cfg.dirs.squads_dir;
    ensurePlatform();
    // A library must not write into the host's stderr: same rule as Harness, and the
    // first SDK object created in a process is the one that applies it.
    initLogging(cfg.logging);
}

SquadRunner::~SquadRunner() = default;

void SquadRunner::setSquadsDir(const std::string& dir) {
    impl_->squadsDir = dir;
}

void SquadRunner::setResponder(
    const std::string& agentId,
    std::function<TestReply(const std::string& verb, const std::vector<TestMessage>&)> fn) {
    impl_->responders.emplace_back(agentId, std::move(fn));
}

void SquadRunner::run(const std::string& squadName, const std::string& topic) {
    if (squadName.empty() || topic.empty()) {
        impl_->reason = "run() needs a squad name and a topic";
        return;
    }
    ::SquadRunner::Callbacks cbs;
    cbs.onEvent = [this](const std::string& role, const std::string& kind,
                         const std::string& text) {
        if (onEvent) onEvent(SquadRoleEvent{role, kind, text});
    };
    cbs.onProgress = [this](const std::string& status) {
        if (onProgress) onProgress(status);
    };

    // No setChildTools(): path B. The worker's builders forward `table` (see
    // squad_runner.cpp), which is the whole point of handing one in.
    impl_->engine = std::make_unique<::SquadRunner>(
        impl_->cfg, impl_->table ? static_cast<::ToolRegistry*>(impl_->table->handle()) : nullptr,
        cbs, impl_->sharedContext, impl_->squadsDir);
    for (const auto& [agentId, fn] : impl_->responders) {
        impl_->engine->setResponderMulti(
            agentId, [fn](const std::string& verb, const std::vector<Message>& msgs) {
                const TestReply reply = fn(verb, toSdk(msgs));
                std::vector<ToolCall> calls;
                for (const ScriptedCall& c : reply.calls) {
                    ToolCall call;
                    call.id = "sdk_" + c.name;
                    call.name = c.name;
                    call.arguments = c.arguments.empty() ? std::string("{}") : c.arguments;
                    call.valid = true;
                    calls.push_back(std::move(call));
                }
                if (calls.empty()) {
                    // Prose only: the engine reads the text through its own responder,
                    // and an empty call list is "no tool this round".
                }
                return calls;
            });
        impl_->engine->setResponderText(
            agentId, [fn](const std::string& verb, const std::vector<Message>& msgs) {
                return fn(verb, toSdk(msgs)).text;
            });
    }

    std::string failure;
    try {
        impl_->engine->run(squadName, topic);
    } catch (const std::exception& e) {
        failure = e.what();
    } catch (...) {
        failure = "unknown exception";
    }
    impl_->converged = failure.empty() && impl_->engine->converged();
    impl_->rounds = impl_->engine->lastRounds();
    impl_->doc = impl_->engine->lastDoc();
    impl_->reason = !failure.empty()   ? failure
                    : impl_->converged ? std::string()
                                       : std::string("the squad stopped before converging");
    if (!failure.empty()) {
        impl_->engine.reset();
        return;
    }
    impl_->engine.reset();
}

void SquadRunner::cancel() {
    if (impl_->engine) impl_->engine->cancel();
}

bool SquadRunner::converged() const {
    return impl_->converged;
}
int SquadRunner::lastRounds() const {
    return impl_->rounds;
}
const std::string& SquadRunner::lastDoc() const {
    return impl_->doc;
}
const std::string& SquadRunner::reason() const {
    return impl_->reason;
}

} // namespace projv
