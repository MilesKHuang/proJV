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

#include "platform/fs_compat.h"

namespace projv {

void Harness::Impl::stop() {
    {
        std::lock_guard<std::mutex> lk(mutex);
        stopRequested = true;
        queue.clear();
    }
    wake.notify_all();
    // The same request ESC makes (Engine::cancel): a turn in flight -- a stream, a
    // shell command, a dispatched batch -- is cancelled before the worker is joined.
    // Without this a closed window only ever waited: the turn ran to its natural end
    // (a dispatched batch to its helpers' last rounds) while the host was leaving.
    rt.cancel();
    if (worker.joinable()) worker.join();
    // rt is still alive here (members die after this destructor body), so the
    // engine's own shutdown() runs afterwards and joins nothing that is gone.
}

Harness::Impl::~Impl() {
    stop();
}

void Harness::Impl::enqueue(Item item) {
    bool busy = false;
    {
        std::lock_guard<std::mutex> lk(mutex);
        queue.push_back(std::move(item));
        busy = working;
        if (!started) {
            started = true;
            worker = std::thread([this] { loop(); });
        }
    }
    // A line queued while a turn chain is running (the TUI and the studio submit
    // through here): tell the engine, so a wish loop leaves at its next pass boundary
    // and this line -- "/wish cancel", say -- is the next thing to run. Without it the
    // line waited in this queue until the whole wish ended.
    if (busy) rt.noteHostPendingInput();
    wake.notify_all();
}

void Harness::Impl::loop() {
    for (;;) {
        Item item;
        {
            std::unique_lock<std::mutex> lk(mutex);
            // A timeout, not just a predicate: a background task finishing does not wake
            // this thread (the engine's own hook has no callback into the SDK), so the
            // pump looks once every 200 ms. That is the price of not having a frame loop
            // -- and it is the difference between "the report arrives" and "it waits for
            // the next user message" (design 02, 3.7).
            wake.wait_for(lk, std::chrono::milliseconds(200),
                          [this] { return stopRequested || !queue.empty(); });
            if (stopRequested && queue.empty()) return;
            if (queue.empty()) {
                // Nothing queued: is there a finished task waiting to be reported?
                if (!rt.hasTaskReport()) continue;
                working = true;
                lk.unlock();
                try {
                    rt.run();
                } catch (const std::exception& e) {
                    debugLogErrf("[sdk] report turn threw: %s", e.what());
                } catch (...) {
                }
                {
                    std::lock_guard<std::mutex> lk2(mutex);
                    ++turnsDone;
                    working = false;
                }
                pushState();
                idle.notify_all();
                if (owner && owner->onTurnComplete) owner->onTurnComplete();
                continue;
            }
            item = std::move(queue.front());
            queue.pop_front();
            working = true;
        }
        AskResult result;
        bool ranTurn = false;
        try {
            if (item.answer) {
                result.text = rt.ask(item.text, item.images);
                result.error = rt.askError();
                ranTurn = true;
            } else if (rt.submit(item.text)) {
                // submit() said "a turn is pending". A false return is a quick command
                // (/help, "/approval"), which already emitted its notice; running a
                // turn for it would send an empty request.
                rt.run();
                ranTurn = true;
            }
        } catch (const std::exception& e) {
            result.error = e.what();
            debugLogErrf("[sdk] turn threw: %s", e.what());
        } catch (...) {
            result.error = "unknown exception";
        }
        if (ranTurn) {
            std::lock_guard<std::mutex> lk(mutex);
            ++turnsDone;
        }
        pushState();
        {
            std::lock_guard<std::mutex> lk(mutex);
            working = false;
        }
        if (item.done) item.done->set_value(result);
        idle.notify_all();
        if (owner && owner->onTurnComplete && !item.answer) owner->onTurnComplete();

        // A background task that finished while nothing else was going on starts a turn
        // of its own: the report needs a turn to land in, and this pump is the only thing
        // that knows nothing else is going on (the TUI does it from its frame loop). This
        // is the gap 01 left open -- design 02, 3.7.
        for (;;) {
            bool haveReport = false;
            {
                std::lock_guard<std::mutex> lk(mutex);
                if (stopRequested || !queue.empty()) break;
                haveReport = rt.hasTaskReport();
                if (haveReport) working = true;
            }
            if (!haveReport) break;
            try {
                rt.run();
            } catch (const std::exception& e) {
                debugLogErrf("[sdk] report turn threw: %s", e.what());
            } catch (...) {
            }
            {
                std::lock_guard<std::mutex> lk(mutex);
                ++turnsDone;
                working = false;
            }
            pushState();
            idle.notify_all();
            if (owner && owner->onTurnComplete) owner->onTurnComplete();
        }
    }
}

// The state a host paints, pushed wherever it can change from this thread.
void Harness::Impl::pushState() {
    if (owner && owner->onState) owner->onState(owner->state());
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

    impl_->runner.reset(cfg.runner ? nullptr : CreateProcessRunner());
    Engine& rt = impl_->rt;
    // A host that owns the runner keeps owning it (one owner per runner, iprocess_runner.h);
    // a host that does not gets one made here, owned by this harness.
    rt.setProcessRunner(cfg.runner ? cfg.runner : impl_->runner.get());
    // An embedded session must never paint the host's terminal unless it asked to: OSC 7501
    // inside a library would land in the middle of whatever the program is printing.
    rt.setTerminalStatusEnabled(cfg.terminalStatus);

    const std::string ws = cfg.workspace.empty() ? getWorkspaceDir() : cfg.workspace;
    rt.setWorkspace(ws);

    Engine::Directories dirs;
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
    if (cfg.dailyPane) rt.setResident(true);

    // --- context inputs (design 02, 3.8) ---------------------------------
    // The role is text and the blocks are text: an embedded session never scans the
    // install for prompts, and it never writes config.toml -- the host owns both.
    rt.setRoleText(cfg.role);
    for (const Block& b : cfg.blocks)
        rt.addContextBlock(b.name, b.text);
    rt.setDynamicBlocks(cfg.dynamicBlocks);
    rt.setMemoryPrompt(cfg.memoryPrompt);
    rt.setMaxToolIters(cfg.maxToolIters);
    rt.setContextNotices(cfg.contextNotices);
    rt.setHostTurnBlock(cfg.turnBlock);
    // Platform hooks (design 07): the host's own rules. Empty functions are the
    // desktop behaviour -- nothing is installed, and no thread_local is touched.
    if (cfg.platform.canWrite) rt.setHostCanWrite(cfg.platform.canWrite);
    // readAsset is process-wide (asset_reader.h): each harness hands its reader
    // over, and one without a reader clears what an earlier harness installed,
    // so a reader never outlives the configuration that asked for it.
    rt.setAssetReader(cfg.platform.readAsset);
    rt.setConfigWrites(false);
    rt.setShareToolsWithChildren(cfg.shareCustomToolsWithChildren);

    std::vector<Engine::CustomTool> custom;
    custom.reserve(cfg.customTools.size());
    for (const CustomTool& t : cfg.customTools) {
        if (!t.run || t.name.empty()) continue;
        Engine::CustomTool c;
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
        std::vector<std::pair<std::string, Engine::SquadResponder>> calls;
        std::vector<std::pair<std::string, Engine::SquadTextResponder>> texts;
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
        out.seq = e.seq;
        out.turn = e.turn;
        out.session = e.session;
        out.model = e.model;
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

        // A finished background task is a state a dock draws, not a chat line (design 02,
        // 3.7). The event carries everything the snapshot needs, so no polling here.
        if (out.kind == EventKind::Task && onTask) {
            TaskState t;
            t.id = std::atoi(out.id.c_str() + 3); // "bg#12"
            t.state = out.activity;
            t.exitCode = out.exitCode;
            t.hasExit = out.hasExit;
            t.bytes = 0;
            t.command = out.cmd;
            onTask(t);
        }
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
        // --- approval, three states (design 02, 3.3) ----------------------
        // Always is a host answer, and the record belongs to the host: the engine keeps
        // it in memory, and the file named in `rememberGrantsIn` is the only thing this
        // SDK ever writes. No config.toml, ever -- setConfigWrites(false) above made
        // sure the engine does not either.
        std::vector<std::string> grants = cfg.approvalGrants;
        for (const std::string& g : readGrantFile(cfg.rememberGrantsIn))
            grants.push_back(g);
        agent->setPersistentGrants(grants);
        agent->onGrantPersist = [this](const std::string& command) {
            appendGrantFile(impl_->cfg.rememberGrantsIn, command);
        };
        agent->onApprovalAnswer = [this](const ::ApprovalRequest& req) {
            const ApprovalRequest sdkReq{req.command, req.summary};
            if (onApprovalAnswer) return toEngine(onApprovalAnswer(sdkReq));
            if (onApproval)
                return onApproval(sdkReq) ? ::ApprovalAnswer::Once : ::ApprovalAnswer::Deny;
            // No host opinion: the policy already decided to ask and nobody is there to
            // answer, so run it -- the answer ApprovalPath::Auto would have given.
            return ::ApprovalAnswer::Once;
        };
        if (cfg.testResponder) {
            const auto responder = cfg.testResponder;
            agent->setTurnResponder([responder](const std::vector<Message>& msgs) {
                return toEngine(responder(toSdk(msgs)));
            });
        }
        // The debug seam a headless host uses (`run --dump-request`): the body of every
        // model call, before it is sent. Unset in every normal run.
        agent->onRequestBody = [this](const std::string& body) {
            if (onRequestBody) onRequestBody(body);
        };
    }
}

Harness::~Harness() {
    // Stop the worker FIRST. The callbacks (onEvent, onTurnComplete, ...) are declared
    // after impl_ in the header, so the implicit destruction order destroyed them
    // before impl_ joined the worker -- a turn still finishing then called a destroyed
    // std::function. The Android demo hit exactly that (SIGSEGV inside the onEvent
    // lambda) when a harness was closed while a tool call was still running. Joining
    // here is idempotent: ~Impl calls stop() again and finds nothing to join.
    if (impl_) impl_->stop();
}

} // namespace projv
