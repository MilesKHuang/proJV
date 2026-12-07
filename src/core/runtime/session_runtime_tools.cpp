// session_runtime_tools.cpp -- split out of session_runtime (design 11, P4).
// Moved verbatim; the include block is repeated.
#include "core/runtime/session_runtime.h"
#include "core/agent/readonly_agent.h"
#include "core/store/config.h"
#include "core/context/context_assembler.h"
#include "core/context/image_input.h"
#include "core/context/prompts.h"
#include "core/context/project_context.h"
#include "core/agent/squad_trigger.h"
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
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <utility>
#include "platform/app/paths.h"
namespace fs = std::filesystem;

void SessionRuntime::setupTools() {
    // Two roots, not one: the workspace is the launch directory (every file tool,
    // the shell CWD and the pytool sandbox root there), and projv_files sits next
    // to the exe. projv_files is writable -- that is what "add a skill" means --
    // except sessions/ and logs/, which are history and stay read-only.
    if (workspace_.empty()) workspace_ = getWorkspaceDir();
    paths_ = ToolPaths::forSession(workspace_, getProjvDir(), capabilities_.dailyRoot);
    const std::string ws = workspace_;
    if (agent_) agent_->setWorkspacePath(paths_.describe());

    // Snapshots (/undo). Best effort: an oversized workspace or a read-only
    // store turns undo off with a reason, and the rest of the app keeps going.
    // The handle is per workspace: a second pane on the same folder gets the same
    // one (one baseline, one index.db -- that is the sharing the studio needs), a
    // pane on another folder gets its own and cannot see this one's files.
    {
        std::string snapErr;
        if (!capabilities_.snapshots) {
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

    registerShellTool(tools_, paths_, procRunner_, &taskRegistry_);
    registerTaskOutputTool(tools_, &taskRegistry_);
    registerFileTools(tools_, paths_);
    registerFormatTool(tools_, paths_, procRunner_, config_.clangFormatPath);
    registerMdFileTool(tools_, paths_);
    registerEditFileTool(tools_, paths_);
    registerFileSearchTool(tools_, paths_);
    // absorb_report: the daily pane's one report-removing operation. Registered
    // only for the resident pane -- that pane owns projv_files/daily and is the
    // only session that writes reports, and it is the one place where nobody can
    // answer an approval dialog. Every other session keeps its destructive work on
    // exec_shell, where delete_guard asks first.
    if (capabilities_.absorbReport)
        registerAbsorbTool(tools_, (fs::path(getProjvDir()) / "daily" / "reports").string());
    // update_memory: the one cross-session memory file. Registered here (not in
    // the TUI) so every front-end and every skill sub-agent that gets this
    // registry sees the same tool table.
    memory::registerMemoryTool(tools_, paths_);

    // dispatch_readonly (design 12, 3c): the main agent hands a question to a helper
    // that can read and search but never write. Registered only when the config says
    // so, so the tool list is unchanged for every session that does not.
    if (config_.readonlyDispatch) {
        ToolDefinition d;
        d.name = "dispatch_readonly";
        d.description =
            "Hand a self-contained question to a read-only helper that can read files, "
            "list directories, search files and content, and search or fetch the web. "
            "It cannot write, edit or run anything. Use it to look something up without "
            "filling this conversation with what it read.";
        d.parameters = {{"question", "string", "what to find out", true}};
        tools_.registerTool(d, [this](const std::string& args) -> std::string {
            const std::string question = extractStringArg(args, "question");
            if (question.empty()) return "Error: dispatch_readonly needs a 'question'";
            DeepSeekClient helperClient;
            helperClient.setConfig(config_);
            return readonly_agent::ask(helperClient, tools_, question);
        });
    }
    registerSearchTool(tools_, client_);
    registerFetchTool(tools_, client_);

    // run_squad: start an installed skill. The skill does NOT run inside this
    // executor -- it runs as its own phase right after the current turn ends (see
    // runTurnLoop), through the very same function the "/<skill> <topic>" trigger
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
            "Start an installed multi-agent skill (a fixed multi-role workflow). The skill "
            "runs as its own phase AFTER your current turn ends: its role narration and "
            "final document will appear in this conversation, and you will get a follow-up "
            "turn to report the result. EXPENSIVE and SLOW (minutes, many model calls) -- "
            "use it only when the task needs a multi-role workflow the skill is designed "
            "for. Different skills may be chained in one turn (at most 4 per turn); never "
            "re-run the same skill to 'check' its result -- read the produced files instead.";
        def.parameters = {{"name", "string",
                           "Installed skill name (use the exact folder name; see /skill list).",
                           true},
                          {"topic", "string",
                           "What the skill should work on -- the user's task, in full.", true}};
        tools_.registerTool(def, [this](const std::string& args) -> std::string {
            std::string name = extractStringArg(args, "name");
            std::string topic = extractStringArg(args, "topic");
            if (name.empty()) return "Error: Missing 'name' argument";
            if (topic.empty()) return "Error: Missing 'topic' argument";
            if (!modelSupportsTools(config_.model))
                return "Error: model '" + config_.model +
                       "' does not support tool calls; cannot run a skill";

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
                return "Error: unknown skill '" + name +
                       "'. Installed skills:" + (avail.empty() ? "\n(none)" : avail);
            }

            {
                std::lock_guard<std::mutex> lk(skillMutex_);
                turnRequest_.claim(turn_requests::Kind::Skill);
                if (lastSkillThisTurn_ == folder) {
                    turnRequest_.drop(turn_requests::Kind::Skill);
                    return "Error: skill '" + folder +
                           "' already ran in this turn. Its output "
                           "is above -- read the produced files and report it instead of "
                           "re-running the workflow.";
                }
                if (skillCallsThisTurn_ >= 4) {
                    turnRequest_.drop(turn_requests::Kind::Skill);
                    return "Error: at most 4 skills per turn. Ask the user how to continue.";
                }
                pendingSkill_ = PendingSkill{folder, topic};
                lastSkillThisTurn_ = folder;
                ++skillCallsThisTurn_;
                skillStatus_ = "skill " + folder + " queued ...";
            }
            if (onStreamingTick) onStreamingTick();

            // End the turn after this tool round; runTurnLoop picks the skill up
            // and resumes the conversation when it is done.
            tools_.requestTurnEnd();
            return "[skill] '" + folder +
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
                std::lock_guard<std::mutex> lk(skillMutex_);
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

    pytoolMgr_ = std::make_shared<PythonToolManager>(config_.pythonPath, ws);
    pytoolMgr_->scanAndRegister(tools_, procRunner_);

    // Wire the process runner so ToolRegistry::cancelAll() can interrupt a
    // running exec_shell / pytool subprocess (Agent::cancel() -> cancelAll()).
    tools_.setProcessRunner(procRunner_);
}
