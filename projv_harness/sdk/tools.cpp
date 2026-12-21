// The assembly point: every tool is registered here, and this is the only core file that includes
// tools/.
#include "core/runtime/engine.h"
#include "core/agent/agent_archetypes.h"
#include "core/agent/readonly_tools.h"
#include "core/store/config.h"
#include "core/context/context_assembler.h"
#include "core/context/image_input.h"
#include "core/context/prompts.h"
#include "core/context/project_context.h"
#include "core/runtime/squad_trigger.h"
#include "core/store/snapshot.h"
#include "platform/app/terminal_status.h"
#include "tools/agent/absorb_tool.h"
#include "tools/file/file_tool.h"
#include "tools/file/format_tool.h"
#include "common/json_utils.h"
#include "tools/file/md_file_tool.h"
#include "tools/agent/memory_tool.h"
#include "tools/shell/shell_tool.h"
#include "tools/web/web_tools.h"
#include "tools/shell/python_tool_manager.h"
#include "common/debug_log.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include "platform/fs_compat.h"
#include <set>
#include <utility>
#include "platform/app/paths.h"

namespace {

// The live helpers of one dispatch_agents batch. A helper is a private Agent -- its
// own client, its own table -- built inside the tool call and gone when the lane
// returns, so Agent::cancel() on the session agent cannot reach it. This is the
// missing link: the batch hangs a cancel hook on the session's registry, and when
// cancelAll() fires the hook calls Agent::cancel() on every helper still running
// (the way SquadRunner::cancel() does for its workers). The helper's stream aborts
// on its client's flag and its loop sees its own, so it stops where it stands
// instead of running to its last round while the window says "Stopping...".
struct HelperCancel {
    std::mutex mutex;
    std::vector<Agent*> live;
    bool cancelled = false;

    void add(Agent* a) {
        std::lock_guard<std::mutex> lk(mutex);
        live.push_back(a);
        // The cancel landed between the lane's own check and this line.
        if (cancelled) a->cancel();
    }
    void remove(Agent* a) {
        std::lock_guard<std::mutex> lk(mutex);
        live.erase(std::remove(live.begin(), live.end(), a), live.end());
    }
    void cancelAll() {
        std::lock_guard<std::mutex> lk(mutex);
        cancelled = true;
        // Held across the calls the way SquadRunner::cancel() holds its lock:
        // Agent::cancel() only raises flags and never waits on the network.
        for (Agent* a : live)
            a->cancel();
    }
};

// One task of a fan-out batch (design "Agent 工厂化", §4: `readonly_agent` is gone).
// What the deleted wrapper did is three lines of factory call plus the forwarding
// builder: the helper gets its OWN table and boundary, its tools are the session's
// implementations, and it is read-only by spec, not by convention.
std::string askReadOnly(DeepSeekClient& client, ToolRegistry& session, const ToolPaths& roots,
                        const std::string& question, int maxIters = 4,
                        HelperCancel* cancel = nullptr,
                        const std::function<void(Agent&)>& onAgent = {}) {
    agent_archetype::Spec spec = agent_archetype::readonlyWorkerSpec(roots, maxIters);
    const agent_archetype::ToolBuilders builders =
        [&session](ToolRegistry& own, const agent_archetype::Spec&, IProcessRunner*) {
            for (const ToolDefinition& d : session.getToolDefinitions()) {
                if (!readonly_tools::has(d.name)) continue;
                const std::string name = d.name;
                own.registerTool(d, [&session, name](const std::string& args) {
                    return session.execute(name, args);
                });
            }
        };
    agent_archetype::AgentHandle helper = agent_archetype::create(client, spec, builders);
    // In the batch's live list while the helper runs, out of it before the handle
    // dies (reverse declaration order), so a cancel on another thread can never
    // reach a destroyed Agent.
    if (cancel) cancel->add(helper.agent.get());
    struct Leave {
        HelperCancel* c;
        Agent* a;
        ~Leave() {
            if (c) c->remove(a);
        }
    } leave{cancel, helper.agent.get()};
    if (onAgent) onAgent(*helper.agent);
    TurnParams params;
    params.maxToolIters = maxIters;
    params.depth = 1;        // a dispatched helper may not dispatch further
    params.mayWrite = false; // and it may not write: the boundary enforces it
    return helper.agent->runRoleTurn(question, params).text;
}

} // namespace

// The capability tools -- the ones that touch files, processes and the web. One
// implementation, two callers: the session's own table (with the session's paths and
// runner), and each squad worker's private table (with that worker's paths and ITS
// runner, design "Agent 工厂化" §5.2.2). Registering them twice from two places is how
// the two tables would drift.
void Engine::registerCapabilityTools(ToolRegistry& reg, const ToolPaths& paths,
                                             IProcessRunner* runner) {
    // BuiltinTools::NoShell keeps every tool that works in-process and drops the
    // ones that need a child process: exec_shell and task_output (a background
    // task IS a shell), and format_file (it runs clang-format). This is the dial
    // for a platform with no shell at all (Android) and for a host that wants a
    // pure file+web agent -- the model never sees a tool it cannot run.
    const bool processTools = builtin_ != BuiltinTools::NoShell;
    if (processTools) {
        registerShellTool(reg, paths, runner, &taskRegistry_);
        registerTaskOutputTool(reg, &taskRegistry_);
    }
    registerFileTools(reg, paths);
    if (processTools) registerFormatTool(reg, paths, runner, config_.clangFormatPath);
    registerMdFileTool(reg, paths);
    registerEditFileTool(reg, paths);
    registerFileSearchTool(reg, paths);
    // absorb_report: the daily pane's one report-removing operation. Registered
    // only for the resident pane -- that pane owns projv_files/daily and is the
    // only session that writes reports, and it is the one place where nobody can
    // answer an approval dialog. Every other session keeps its destructive work on
    // exec_shell, where delete_guard asks first.
    if (capabilities_.absorbReport)
        registerAbsorbTool(reg, (fs::path(installRoot()) / "daily" / "reports").string());
    // update_memory: the one cross-session memory file. Registered here (not in
    // the TUI) so every front-end and every call site of this function sees the
    // same tool table. No memory file (an SDK session with an empty `memory_file`)
    // means no tool: a model that cannot see the file must not be offered a writer
    // for somebody else's.
    const std::string memoryFile = memoryFilePath();
    if (!memoryFile.empty()) memory::registerMemoryTool(reg, paths, memoryFile);
}

void Engine::addCustomTool(const CustomTool& tool) {
    if (!tool.run || tool.def.name.empty()) return;
    // The vector is the record (setupTools registers from it, and a re-register after a
    // config save would otherwise drop the tool); the registry is what the next turn
    // actually carries.
    customTools_.push_back(tool);
    tools_.registerTool(tool.def, tool.run);
}

void Engine::setupTools() {
    // Two roots, not one: the workspace is the launch directory (every file tool,
    // the shell CWD and the pytool sandbox root there), and projv_files sits next
    // to the exe. projv_files is writable -- that is what "add a skill" means --
    // except sessions/ and logs/, which are history and stay read-only.
    // installRoot() is that second folder, and for an embedded session it is the one
    // the host named -- "" when it named none, which leaves the workspace as the
    // only root.
    if (workspace_.empty()) workspace_ = getWorkspaceDir();
    paths_ = ToolPaths::forSession(workspace_, installRoot(), capabilities_.dailyRoot);
    const std::string ws = workspace_;
    if (agent_) agent_->setWorkspacePath(paths_.describe());

    // Snapshots (/undo). Best effort: an oversized workspace or a read-only
    // store turns undo off with a reason, and the rest of the app keeps going.
    // The handle is per workspace: a second pane on the same folder gets the same
    // one (one baseline, one index.db -- that is the sharing the studio needs), a
    // pane on another folder gets its own and cannot see this one's files.
    {
        std::string snapErr;
        if (!capabilities_.snapshots || !snapshotsEnabled_) {
            // The daily pane writes reports, not code: nothing to undo, and a
            // snapshot store per day would copy the workspace every midnight.
            snapshotStore_ = snapshot::kNoStore;
        } else {
            snapshotStore_ = snapshot::open(ws, config_.snapshotsKeepDays,
                                            config_.snapshotsMaxWorkspaceGb, snapErr);
            if (!snapshot::isAvailable(snapshotStore_) && !snapErr.empty())
                debugLogWarnf("[Runtime] undo disabled: %s", snapErr.c_str());
        }
    }

    // The built-in half of the table (design 02, 3.4). `None` means proJV's own tools are
    // not there at all -- the dial was a filter over a table that was always assembled
    // first, which is exactly what made "None" untrue.
    if (builtin_ != BuiltinTools::None) registerCapabilityTools(tools_, paths_, procRunner_);

    // Host capabilities first (design "SDK", 6.3): a custom tool is the embedding
    // program's own function, so it is registered whatever the built-in dial says --
    // BuiltinTools is about proJV's tools, not the host's.
    for (const CustomTool& t : customTools_) {
        if (!t.run) continue;
        tools_.registerTool(t.def, t.run);
    }

    // BuiltinTools::None stops here: no fan-out, no web, no squad trigger, no
    // view_image, no python tools. The four blocks below are the "projv's own verbs"
    // half of the table, and skipping them is what makes the dial real rather than a
    // filter applied to a table that already had them.
    if (builtin_ != BuiltinTools::None) {

        // The read-only fan-out (design 01, sections 6 and 7): ONE tool for "look these
        // up without filling this conversation". Each task gets its own read-only helper
        // -- depth 1, no writes, no storage -- and at most `subagent_max_parallel` of them
        // run at once. A single question is a batch of one task, which is why the old
        // single-question `dispatch_readonly` tool no longer exists.
        //
        // Off removes the tool from the registry entirely, so the capability map and the
        // request prefix really lose it (an honest control surface, not a hidden switch).
        if (config_.subagentFanout) {
            ToolDefinition d;
            d.name = "dispatch_agents";
            d.description =
                "Hand a batch of self-contained questions to read-only helpers that can read "
                "files, "
                "list directories, search files and content, and search or fetch the web. They "
                "cannot write, edit or run anything, and they cannot dispatch further. Use it to "
                "look something up without filling this conversation with what it read. One "
                "question = a batch of one task; different tasks run in parallel.";
            d.parameters = {
                {"tasks", "array",
                 "1..N objects, each {\"id\": \"<short handle>\", \"prompt\": \"<the question>\"}. "
                 "The id is required and comes back with its answer.",
                 true}};
            tools_.registerTool(d, [this](const std::string& args) -> std::string {
                nlohmann::json j;
                try {
                    j = nlohmann::json::parse(args);
                } catch (...) {
                    return "Error: dispatch_agents needs a JSON object with 'tasks'";
                }
                if (!j.contains("tasks") || !j["tasks"].is_array() || j["tasks"].empty())
                    return "Error: dispatch_agents needs a non-empty 'tasks' array";
                struct Task {
                    std::string id;
                    std::string prompt;
                };
                std::vector<Task> tasks;
                for (const auto& it : j["tasks"]) {
                    Task t;
                    if (it.is_object()) {
                        t.id = it.value("id", std::string());
                        t.prompt = it.value("prompt", std::string());
                    }
                    if (t.id.empty()) return "Error: every task needs an 'id'";
                    if (t.prompt.empty()) return "Error: task '" + t.id + "' has no 'prompt'";
                    tasks.push_back(std::move(t));
                }
                const int laneCap =
                    config_.subagentMaxParallel > 0 ? config_.subagentMaxParallel : 16;
                const int lanes = std::min<int>(laneCap, static_cast<int>(tasks.size()));
                std::vector<std::string> answers(tasks.size());
                std::atomic<size_t> next{0};
                // ESC reaches the running helpers through this: the session registry's
                // cancelAll() runs the hook, and the hook calls Agent::cancel() on every
                // helper still in flight. Shared, so a hook copy that cancelAll() took
                // just before the batch unregistered it still outlives the executor.
                // The hook is removed only after the lanes are joined, so it can never
                // cancel a helper that is already gone.
                auto cancel = std::make_shared<HelperCancel>();
                struct HookGuard {
                    ToolRegistry& reg;
                    int id;
                    ~HookGuard() { reg.removeCancelHook(id); }
                } hookGuard{tools_, tools_.addCancelHook([cancel] { cancel->cancelAll(); })};
                std::vector<std::thread> workers;
                workers.reserve(static_cast<size_t>(lanes));
                for (int lane = 0; lane < lanes; ++lane) {
                    workers.emplace_back([&] {
                        // One client per lane: the session's client is not shared across
                        // threads, and a helper's conversation dies with its task.
                        DeepSeekClient helperClient;
                        helperClient.setConfig(config_);
                        for (;;) {
                            const size_t i = next.fetch_add(1);
                            if (i >= tasks.size()) return;
                            // Checked between tasks: the batch stops handing out work.
                            // Tasks already running are reached by the cancel hook.
                            if (tools_.isCancelled()) {
                                answers[i] =
                                    "[cancelled] this batch was stopped before this task ran";
                                continue;
                            }
                            answers[i] =
                                askReadOnly(helperClient, tools_, toolPaths(), tasks[i].prompt,
                                            /*maxIters=*/4, cancel.get(), onSubagent);
                        }
                    });
                }
                for (auto& t : workers)
                    if (t.joinable()) t.join();
                // Keyed by id, in the order the caller listed them: the model aligns by id,
                // and one failed task is one field, not a failed batch.
                std::string out;
                for (size_t i = 0; i < tasks.size(); ++i) {
                    out += "[" + tasks[i].id + "]\n";
                    out += answers[i].empty() ? std::string("[error] no answer") : answers[i];
                    out += "\n\n";
                }
                return out;
            });
        }
        registerSearchTool(tools_, client_);
        registerFetchTool(tools_, client_);

        // run_squad: start an installed squad. The squad does NOT run inside this
        // executor -- it runs as its own phase right after the current turn ends (see
        // runTurnLoop), through the very same function the "/<squad> <topic>" trigger
        // uses. Consequences:
        //   - narration/document are normal assistant messages: bubbles, the agent
        //     dock, the DB and session replay all behave like a user-triggered run;
        //   - the tool_call pairing is never broken, because this executor returns a
        //     plain tool result and the turn stops right after it;
        //   - ESC keeps working (cancel cancels the published SquadRunner).
        {
            ToolDefinition def;
            def.name = "run_squad";
            def.description =
                "Start an installed multi-agent squad (a fixed multi-role workflow). The squad "
                "runs as its own phase AFTER your current turn ends: its role narration and "
                "final document will appear in this conversation, and you will get a follow-up "
                "turn to report the result. EXPENSIVE and SLOW (minutes, many model calls) -- "
                "use it only when the task needs a multi-role workflow the squad is designed "
                "for. Different squads may be chained in one turn (at most 4 per turn); never "
                "re-run the same squad to 'check' its result -- read the produced files instead.";
            def.parameters = {{"name", "string",
                               "Installed squad name (use the exact folder name; see /squad list).",
                               true},
                              {"topic", "string",
                               "What the squad should work on -- the user's task, in full.", true}};
            tools_.registerTool(def, [this](const std::string& args) -> std::string {
                std::string name = extractStringArg(args, "name");
                std::string topic = extractStringArg(args, "topic");
                if (name.empty()) return "Error: Missing 'name' argument";
                if (topic.empty()) return "Error: Missing 'topic' argument";
                if (!modelSupportsTools(config_.model))
                    return "Error: model '" + config_.model +
                           "' does not support tool calls; cannot run a squad";

                // Resolve case-insensitively through the same rule set the user
                // trigger uses (tolerate a leading "/" from the model).
                std::string guess = name;
                if (!guess.empty() && guess[0] == '/') guess.erase(0, 1);
                const auto resolved =
                    squad_trigger::parse("/" + guess, SquadRunner::listSquads(squadsDir_));
                const std::string folder = resolved.kind == squad_trigger::Result::Kind::Trigger
                                               ? resolved.name
                                               : std::string();
                if (folder.empty()) {
                    std::string avail;
                    for (const auto& n : SquadRunner::listSquads(squadsDir_))
                        avail += "\n- " + n;
                    return "Error: unknown squad '" + name +
                           "'. Installed squads:" + (avail.empty() ? "\n(none)" : avail);
                }

                {
                    std::lock_guard<std::mutex> lk(squadMutex_);
                    turnRequest_.claim(turn_requests::Kind::Squad);
                    if (lastSquadThisTurn_ == folder) {
                        turnRequest_.drop(turn_requests::Kind::Squad);
                        return "Error: squad '" + folder +
                               "' already ran in this turn. Its output "
                               "is above -- read the produced files and report it instead of "
                               "re-running the workflow.";
                    }
                    if (squadCallsThisTurn_ >= 4) {
                        turnRequest_.drop(turn_requests::Kind::Squad);
                        return "Error: at most 4 squads per turn. Ask the user how to continue.";
                    }
                    pendingSquad_ = PendingSquad{folder, topic};
                    lastSquadThisTurn_ = folder;
                    ++squadCallsThisTurn_;
                    squadStatus_ = "squad " + folder + " queued ...";
                }
                if (onStreamingTick) onStreamingTick();

                // End the turn after this tool round; runTurnLoop picks the squad up
                // and resumes the conversation when it is done.
                tools_.requestTurnEnd();
                return "[squad] '" + folder +
                       "' started. It runs as its own phase now; its "
                       "narration and final document will be above your next turn. Ending this "
                       "turn loses nothing.";
            });
        }

        // view_image: the model asks to look at images on disk. The tool returns no
        // pixels -- it registers an image round and ends the turn, exactly like
        // run_squad. runTurnLoop then appends a synthetic user message carrying the
        // attachments (the API only accepts images in user messages), so the next turn
        // can actually see them.
        {
            ToolDefinition def;
            def.name = "view_image";
            def.description =
                "Look at images stored on disk (screenshots, diagrams, photos). The images "
                "arrive in the NEXT turn as a user message, because this tool ends the current "
                "turn -- so call it alone: do not batch it with file edits, shell commands or "
                "run_squad. Other tools in the same round still execute and their results are "
                "kept, but the round stops afterwards. Requires a vision model (the Flash "
                "line); on other models it returns an error.";
            def.parameters = {
                {"paths", "array",
                 "Image files or directories (top-level images expand). Absolute paths, or "
                 "paths relative to the workspace; must stay inside the workspace.",
                 true}};
            tools_.registerTool(def, [this, ws](const std::string& args) -> std::string {
                if (!modelSupportsVision(config_.model))
                    return "Error: model '" + config_.model +
                           "' cannot read images. Switch to a Flash model (F10) first.";

                const std::vector<std::string> rawPaths = extractStringArrayArg(args, "paths");
                if (rawPaths.empty()) return "Error: missing 'paths' array";

                // Same workspace guard as every other file tool, then the same
                // count / size / total / mime checks the "@path" markers use.
                std::vector<std::string> resolved;
                resolved.reserve(rawPaths.size());
                for (const auto& p : rawPaths) {
                    std::string full;
                    std::string pathErr = validateToolPath(paths_, p, false, full);
                    if (!pathErr.empty()) return pathErr;
                    resolved.push_back(full);
                }
                std::vector<ImageAttachment> images;
                std::string imgErr;
                if (!image_input::loadAttachments(resolved, ws, images, imgErr)) return imgErr;

                const size_t count = images.size();
                {
                    std::lock_guard<std::mutex> lk(squadMutex_);
                    // Image jumps the queue: the model cannot continue without it.
                    turnRequest_.claim(turn_requests::Kind::Image);
                    pendingImages_ = PendingImages{std::move(images)};
                }
                if (onStreamingTick) onStreamingTick();

                tools_.requestTurnEnd();
                return "[image] " + std::to_string(count) +
                       " image(s) queued. They arrive as a user message in the next turn; this "
                       "turn ends here, nothing is lost.";
            });
        }

    } // builtin_ != None

    // Python tools: a folder of scripts the model can run. All-or-nothing with the
    // built-in dial, because a script can do anything exec_shell can.
    if (builtin_ == BuiltinTools::All) {
        if (const std::string pytoolDir = pytoolDirPath(); !pytoolDir.empty()) {
            pytoolMgr_ = std::make_shared<PythonToolManager>(config_.pythonPath, ws, pytoolDir);
            pytoolMgr_->scanAndRegister(tools_, procRunner_);
        }
    }

    // BuiltinTools::ReadOnly is the same registration with the write half taken out.
    // A filter over one assembly, not a second assembly: this way a tool added to
    // registerCapabilityTools() cannot quietly appear in a read-only session.
    if (builtin_ == BuiltinTools::ReadOnly) {
        std::set<std::string> keep;
        for (const auto& n : readonly_tools::names())
            keep.insert(n);
        keep.insert("dispatch_agents");
        for (const ToolDefinition& d : tools_.getToolDefinitions())
            if (!keep.count(d.name)) tools_.unregister(d.name);
    }

    // Wire the process runner so ToolRegistry::cancelAll() can interrupt a
    // running exec_shell / pytool subprocess (Agent::cancel() -> cancelAll()).
    tools_.setProcessRunner(procRunner_);
}
