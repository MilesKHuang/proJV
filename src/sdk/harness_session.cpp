// The harness instance: its turn queue, its own process runner, its assembly.
//
// One worker thread per harness, one turn at a time, and a queue of items in front of
// it. Why a queue at all: the engine refuses a second concurrent turn by design
// (`run()` guards with one atomic, W2), and a library caller reasonably wants to hand
// over three lines while the first is still running. So the waiting happens here,
// once, instead of in every host. ask() = an item plus a wait on that item's own
// result; submitAsync() = the same item without the wait.
#include "sdk/harness_impl.h"

#include "common/debug_log.h"
#include "platform/app/paths.h"

#include <filesystem>

namespace fs = std::filesystem;

namespace projv {

Harness::Impl::~Impl() {
    {
        std::lock_guard<std::mutex> lk(mutex);
        stopRequested = true;
        queue.clear();
    }
    wake.notify_all();
    if (worker.joinable()) worker.join();
    // rt is still alive here (members die after this destructor body), so the
    // engine's own shutdown() runs afterwards and joins nothing that is gone.
}

void Harness::Impl::enqueue(Item item) {
    {
        std::lock_guard<std::mutex> lk(mutex);
        queue.push_back(std::move(item));
        if (!started) {
            started = true;
            worker = std::thread([this] { loop(); });
        }
    }
    wake.notify_all();
}

void Harness::Impl::loop() {
    for (;;) {
        Item item;
        {
            std::unique_lock<std::mutex> lk(mutex);
            wake.wait(lk, [this] { return stopRequested || !queue.empty(); });
            if (stopRequested && queue.empty()) return;
            item = std::move(queue.front());
            queue.pop_front();
            working = true;
        }
        AskResult result;
        try {
            if (item.answer) {
                result.text = rt.ask(item.text, item.images);
                result.error = rt.askError();
            } else if (rt.submit(item.text)) {
                // submit() said "a turn is pending". A false return is a quick command
                // (/help, "/approval"), which already emitted its notice; running a
                // turn for it would send an empty request.
                rt.run();
            }
        } catch (const std::exception& e) {
            result.error = e.what();
            debugLogErrf("[sdk] turn threw: %s", e.what());
        } catch (...) {
            result.error = "unknown exception";
        }
        {
            std::lock_guard<std::mutex> lk(mutex);
            working = false;
        }
        if (item.done) item.done->set_value(result);
        idle.notify_all();
        if (owner && owner->onTurnComplete && !item.answer) owner->onTurnComplete();
    }
}

Harness::Harness(const HarnessConfig& cfg) : impl_(std::make_unique<Impl>()) {
    impl_->owner = this;
    impl_->cfg = cfg;
    initLogging(cfg.logging);

    // --- config.toml is never read here: the caller decided every value (E1) ----
    AppConfig engine;
    engine.apiKey = cfg.apiKey;
    if (!cfg.model.empty()) engine.model = cfg.model;
    if (!cfg.baseUrl.empty()) engine.baseUrl = cfg.baseUrl;
    if (cfg.maxTokens > 0) engine.maxTokens = cfg.maxTokens;
    engine.temperature = cfg.temperature;
    if (!cfg.reasoningEffort.empty()) engine.reasoningEffort = cfg.reasoningEffort;
    engine.contextWindow = cfg.contextWindow;
    engine.cppCompilerPath = cfg.cppCompilerPath;
    engine.pythonPath = cfg.pythonPath;
    engine.clangFormatPath = cfg.clangFormatPath;
    engine.approvalMode = toEngine(cfg.approvalMode);
    engine.loaded = true;

    impl_->runner.reset(CreateProcessRunner());
    SessionRuntime& rt = impl_->rt;
    rt.setProcessRunner(impl_->runner.get());
    // An embedded session must never paint the host's terminal: OSC 7501 inside a
    // library would land in the middle of whatever the program is printing.
    rt.setTerminalStatusEnabled(false);

    const std::string ws = cfg.workspace.empty() ? getWorkspaceDir() : cfg.workspace;
    rt.setWorkspace(ws);

    SessionRuntime::Directories dirs;
    dirs.configured = true;
    dirs.root = cfg.dirs.root;
    dirs.prompts = cfg.dirs.prompts_dir;
    dirs.squads = cfg.dirs.squads_dir;
    dirs.skills = cfg.dirs.skills_dir;
    dirs.pytool = cfg.dirs.pytool_dir;
    // A persistent harness with no directory named still needs a database somewhere,
    // and putting it inside the workspace keeps two harnesses apart (W8).
    dirs.sessions = cfg.dirs.sessions_dir;
    if (dirs.sessions.empty() && cfg.persistToDisk)
        dirs.sessions = (fs::path(ws) / ".projv_sessions").string();
    dirs.mcpFile = cfg.dirs.mcp_file;
    dirs.memoryFile = cfg.dirs.memory_file;
    rt.setDirectories(dirs);
    rt.setPersistToDisk(cfg.persistToDisk);
    rt.setSnapshotsEnabled(cfg.snapshots);
    rt.setBuiltinTools(toEngine(cfg.builtin));
    rt.setShareToolsWithChildren(cfg.shareCustomToolsWithChildren);

    std::vector<SessionRuntime::CustomTool> custom;
    custom.reserve(cfg.customTools.size());
    for (const CustomTool& t : cfg.customTools) {
        if (!t.run || t.name.empty()) continue;
        SessionRuntime::CustomTool c;
        c.def.name = t.name;
        c.def.description = t.description;
        for (const ToolParam& p : t.parameters)
            c.def.parameters.push_back(toEngine(p));
        c.run = t.run;
        custom.push_back(std::move(c));
    }
    rt.setCustomTools(std::move(custom));

    // A squad's workers answer through the same no-key seam as the main turn: without
    // this, "runs without an API key" would be true of every example except the one
    // that shows the multi-agent chain (E3).
    if (!cfg.squadResponders.empty()) {
        std::vector<std::pair<std::string, SessionRuntime::SquadResponder>> calls;
        std::vector<std::pair<std::string, SessionRuntime::SquadTextResponder>> texts;
        for (const auto& [agentId, fake] : cfg.squadResponders) {
            calls.emplace_back(
                agentId, [fake](const std::string& verb, const std::vector<Message>& msgs) {
                    const TestReply reply = fake(verb, toSdk(msgs));
                    ToolCall call;
                    if (reply.calls.empty()) return call; // prose only
                    const ScriptedCall& c = reply.calls.front();
                    call.id = "sdk_" + c.name;
                    call.name = c.name;
                    call.arguments = c.arguments.empty() ? std::string("{}") : c.arguments;
                    call.valid = true;
                    return call;
                });
            texts.emplace_back(agentId,
                               [fake](const std::string& verb, const std::vector<Message>& msgs) {
                                   return fake(verb, toSdk(msgs)).text;
                               });
        }
        rt.setSquadResponders(std::move(calls), std::move(texts));
    }

    // --- the callbacks, before initialize() so the first turn already has them ---
    rt.onEvent = [this](const events::Event& e) {
        if (!onEvent) return;
        // The deltas are optional: a host that only wants turns and tools should not
        // pay for a callback per token.
        if (!impl_->cfg.stream &&
            (e.kind == events::Kind::TextDelta || e.kind == events::Kind::ThinkingDelta))
            return;
        Event out;
        out.kind = toSdk(e.kind);
        out.text = e.text;
        out.name = e.name;
        out.role = e.role;
        out.sub = e.sub;
        out.id = e.id;
        out.phase = e.phase;
        out.reason = e.reason;
        out.path = e.path;
        out.cmd = e.cmd;
        out.activity = e.activity;
        out.ok = e.ok;
        out.hasDiff = e.hasDiff;
        out.hasExit = e.hasExit;
        out.exitCode = e.exitCode;
        out.prompt = e.prompt;
        out.completion = e.completion;
        onEvent(out);
    };
    rt.onNotice = [this](const std::string& text) {
        if (onNotice) onNotice(text);
    };
    rt.onPhase = [this](AgentPhase phase, const std::string& msg) {
        if (!onPhase) return;
        const char* name = "idle";
        switch (phase) {
        case AgentPhase::Streaming:
            name = "streaming";
            break;
        case AgentPhase::ExecutingTools:
            name = "executing_tools";
            break;
        case AgentPhase::AwaitApproval:
            name = "await_approval";
            break;
        case AgentPhase::Error:
            name = "error";
            break;
        case AgentPhase::Idle:
        default:
            name = "idle";
            break;
        }
        onPhase(name, msg);
    };

    impl_->ok = rt.initializeWithConfig(engine);
    if (!impl_->ok) {
        impl_->error = "initialize() failed";
        return;
    }

    Agent* agent = rt.agent();
    if (agent) {
        // Who answers the approval: the host's callback when there is one, the
        // engine's own policy otherwise (design 3.6/3.7). With no callback the policy
        // already decided to ask and nobody can click, so the answer is yes -- the
        // same answer ApprovalPath::Auto gives.
        agent->onApprovalRequest = [this](const ::ApprovalRequest& req) {
            if (!onApproval) return true;
            // The SDK's own struct: the engine's type must not leak into the header.
            ApprovalRequest sdkReq;
            sdkReq.command = req.command;
            sdkReq.summary = req.summary;
            return onApproval(sdkReq);
        };
        if (cfg.testResponder) {
            const auto responder = cfg.testResponder;
            agent->setTurnResponder([responder](const std::vector<Message>& msgs) {
                return toEngine(responder(toSdk(msgs)));
            });
        }
    }
}

Harness::~Harness() = default;

} // namespace projv
