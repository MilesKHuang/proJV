// The orbit around a turn: submit, doWork, and the blocking squad block.
#include "core/runtime/session_runtime.h"
#include "core/store/config.h"
#include "core/context/context_assembler.h"
#include "core/context/image_input.h"
#include "core/context/prompts.h"
#include "core/context/project_context.h"
#include "core/runtime/squad_trigger.h"
#include "core/store/snapshot.h"
#include "platform/app/terminal_status.h"
#include "common/json_utils.h"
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

bool SessionRuntime::submit(const std::string& text) {
    if (!agent_ || text.empty()) return false;

    // Skills are injected only when the user asks for one (/skill <name> [text]).
    // The description match that used to run here decided on its own and injected
    // silently, so the same act had two behaviours and one of them was invisible.
    // A turn with no match clears the block, so nothing outlives the turn that
    // asked for it.

    // Busy: queue the message instead of dropping it (drained when the turn ends).
    if (busy_.load()) {
        pendingQueue_.push_back(text);
        return false;
    }

    // Idle -- the only safe window to add to or erase from the MCP server vector
    // (the render loop walks it every frame). This is what makes "edit mcp.json,
    // then send a message" work without a restart.
    if (mcpManager_) {
        if (mcpManager_->reloadIfChanged(mcp::configPath()))
            debugLogf("[Runtime] mcp.json reloaded before this turn");
        // Handles removed by the reload are unregistered by syncTools at the turn
        // boundary; only then is it safe to drop them from the pool.
        mcpManager_->reapRemoved();
    }

    // Ensure the session DB exists so quick commands (/help etc.) persist.
    if (agent_->ensureStorage) agent_->ensureStorage();

    std::string trimmed = text;
    auto s = trimmed.find_first_not_of(" \t\r\n");
    auto e = trimmed.find_last_not_of(" \t\r\n");
    trimmed = (s == std::string::npos) ? std::string() : trimmed.substr(s, e - s + 1);
    if (trimmed.empty()) return false;

    // /workspace: display only, no turn.
    if (trimmed == "/workspace") {
        notice("[Workspace] " + workspace_);
        return false;
    }

    if (trimmed == "/compress") {
        agent_->addPersistedMessage(Message::User("/compress"));
        agent_->requestCompact();
        return true; // run() sees compactRequested_ and compresses
    }

    // /<squad> <topic>: direct squad trigger (rules live in core/squad_trigger,
    // unit-tested). An unknown token resolves to Kind::None and falls through as
    // an ordinary message, so /usr/bin paths, "//" comments and natural language
    // are never intercepted. "/skill list" stays the safe listing entry point.
    // This branch runs BEFORE the vision "@path" parsing below, so
    // "/monica D:\dir @C:\a.png" hands the whole line to the squad engine.
    {
        const auto installed = SquadRunner::listSquads(squadsDir_);
        const auto trig = squad_trigger::parse(trimmed, installed);

        if (trig.kind == squad_trigger::Result::Kind::List) {
            std::string msg = "[squad] installed:";
            for (const auto& n : installed)
                msg += "\n- " + n;
            if (installed.empty())
                msg += "\n(none)";
            else
                msg += "\n\nUsage: /<name> <topic>";
            notice(msg);
            return false;
        }

        if (trig.kind == squad_trigger::Result::Kind::SkillList) {
            // One line per skill: a real description can run to several hundred
            // characters (EasyEDA's is), and a chat notice is one message, not a
            // document. Cut on a word boundary so the line stays readable.
            auto brief = [](std::string s, size_t maxChars) {
                if (s.size() <= maxChars) return s;
                s.resize(maxChars);
                const size_t space = s.find_last_of(' ');
                if (space != std::string::npos && space > maxChars / 2) s.resize(space);
                return s + "...";
            };
            std::string msg = "[skill] installed:";
            for (const auto& d : skillDocs_)
                msg += "\n- " + d.name + " -- " + brief(d.description, 110);
            if (skillDocs_.empty())
                msg += "\n(none -- drop a SKILL.md into projv_files/skills/)";
            else
                msg += "\n\nUsage: /skill <name> [text]";
            notice(msg);
            return false;
        }

        if (trig.kind == squad_trigger::Result::Kind::SkillTrigger) {
            const skill_index::Doc* chosen = nullptr;
            for (const auto& d : skillDocs_)
                if (d.name == trig.name) chosen = &d;
            if (!chosen) {
                notice("[skill] no such skill: " + trig.name + " (try /skill)");
                return false;
            }
            // One path, one behaviour: the body is injected for the coming turn and
            // the name is recorded, whatever the user typed. With text the turn
            // carries it; without text the turn carries a line saying so, because
            // "injected" and "did nothing" must never be the same answer.
            // Record it once, then inject. The note is a string, not the body, so a
            // long session carries a line, not a document.
            const std::string note = chosen->name + " (" + chosen->path + ")";
            bool known = false;
            for (const auto& s : usedSkills_)
                if (s == note) known = true;
            if (!known) {
                usedSkills_.push_back(note);
                // The state row is the truth (design 02, 3.2/3.4): a session that comes
                // back must still know which skills were injected. Agent writes the
                // compaction/TODO/wish columns, this writes used_skills.
                nlohmann::json arr = nlohmann::json::array();
                for (const auto& s : usedSkills_)
                    arr.push_back(s);
                if (storage_.isOpen()) storage_.setUsedSkills(arr.dump());
            }

            std::string block = "[Skills] active:";
            for (const auto& s : usedSkills_)
                block += "\n- " + s;
            block += "\nRe-read that file before relying on its details.";
            block += "\n\n" + skill_index::blockForDocs({*chosen});

            agent_->setTurnSkillBlock(block);
            std::string rest = trig.topic;
            if (rest.empty())
                rest = "(no message: the user loaded this skill and typed nothing. Say in one "
                       "line what it is for, then ask what they want done.)";
            notice("[skill] active: " + chosen->name);
            pendingQueue_.push_back(rest);
            return false;
        }

        if (trig.kind == squad_trigger::Result::Kind::Trigger) {
            if (trig.topic.empty()) {
                notice("[squad] usage: /" + trig.name + " <topic>");
                return false;
            }
            // Squads carry no image input yet: say so instead of silently
            // dropping the attachments.
            if (trimmed.find('@') != std::string::npos)
                notice("[image] images ignored: squads do not carry image input yet.");
            pendingSquadRun_ = PendingSquadRun{trig.name, trig.topic, trimmed};
            return true;
        }
    }

    // Other quick commands handled by the backend (/help /undo /restore).
    if (agent_->handleQuickCommand(trimmed)) return false;

    // /wish: start, inspect or cancel the wish mode. Starting it also starts a
    // turn -- a wish that only sets a flag would sit there doing nothing.
    if (trimmed == "/wish" || trimmed.rfind("/wish ", 0) == 0) {
        std::string arg = trimmed.size() > 6 ? trimmed.substr(6) : std::string();
        const size_t b = arg.find_first_not_of(" \t");
        arg = (b == std::string::npos) ? std::string() : arg.substr(b);

        if (arg.empty()) {
            const Wish w = agent_->wishSnapshot();
            std::string msg;
            if (!w.active) {
                msg = "[wish] not active. Usage: /wish <what you want built>";
            } else {
                msg = "[wish] active: " + w.objective + "\n" + std::to_string(w.passes) +
                      " pass(es), " + std::to_string(w.decisions) + " decision(s), " +
                      (agent_->hasUnfinishedTodo() ? "TODO still open" : "TODO clear") +
                      ".\n/wish cancel stops it; the TODO list is kept.";
            }
            notice(msg);
            return false;
        }
        if (arg == "cancel") {
            agent_->cancelWish();
            notice("[wish] cancelled. The TODO list and the recorded decisions are kept.");
            return false;
        }
        agent_->startWish(arg);
        notice("[wish] started: " + arg +
               "\nThe model decides the open questions itself and keeps working until its "
               "TODO list is empty. /wish cancel stops it.");
        pendingTurn_ = PendingTurn{arg, {}};
        return true;
    }

    // /end_task <id> | all: stop a background task. Killing is deliberate: ESC only
    // detaches from a wait, it never kills a build the user started on purpose.
    if (trimmed == "/end_task" || trimmed.rfind("/end_task ", 0) == 0) {
        std::string arg = trimmed.size() > 9 ? trimmed.substr(9) : std::string();
        const size_t b = arg.find_first_not_of(" \t");
        arg = (b == std::string::npos) ? std::string() : arg.substr(b);
        std::string msg;
        if (arg.empty()) {
            const auto snaps = taskRegistry_.snapshots();
            if (snaps.empty()) {
                msg = "[bg] no background tasks in this session.";
            } else {
                msg = "[bg] tasks:";
                for (const auto& t : snaps)
                    msg += "\n- bg#" + std::to_string(t.id) + " " + bg_task::stateLabel(t.state) +
                           (t.exitCode >= 0 ? " (exit " + std::to_string(t.exitCode) + ")" : "") +
                           " -- " + t.command;
                msg += "\nUsage: /end_task <id> or /end_task all";
            }
        } else if (arg == "all") {
            const size_t n = taskRegistry_.endAll();
            msg = "[bg] stopped " + std::to_string(n) + " task(s).";
        } else {
            std::string err;
            const int id = std::atoi(arg.c_str());
            if (id <= 0)
                msg = "[bg] '" + arg + "' is not a task id.";
            else if (taskRegistry_.end(id, err))
                msg = "[bg] bg#" + std::to_string(id) + " stopped.";
            else
                msg = "[bg] " + err + ".";
        }
        notice(msg);
        return false;
    }

    // /approval: what the policy is and what has been remembered. Without this the
    // persisted grants are invisible, and an invisible allow-list is a bad one.
    if (trimmed == "/approval" || trimmed.rfind("/approval ", 0) == 0) {
        std::string arg = trimmed.size() > 9 ? trimmed.substr(9) : std::string();
        const size_t b = arg.find_first_not_of(" \t");
        arg = (b == std::string::npos) ? std::string() : arg.substr(b);
        std::string msg;
        if (arg == "clear") {
            agent_->clearGrants();
            config_.approvalGrants.clear();
            saveConfig(config_);
            msg = "[approval] remembered commands cleared.";
        } else if (!arg.empty() && arg != "list") {
            msg = "[approval] usage: /approval, /approval clear";
        } else {
            msg = "[approval] mode: " + approvalModeName(agent_->approvalMode()) +
                  "\n  strict   -- every delete/overwrite asks, no ALWAYS\n"
                  "  balanced -- destructive asks, build output runs (default)\n"
                  "  loose    -- only format/partition is refused\n";
            const auto grants = agent_->grants();
            if (grants.empty()) {
                msg += "remembered: (none)";
            } else {
                msg += "remembered (" + std::to_string(grants.size()) + "):";
                for (const auto& g : grants)
                    msg += "\n- " + g;
                msg += "\n/approval clear forgets them all.";
            }
        }
        notice(msg);
        return false;
    }

    // "@<path>" image markers (vision). Runs after the squad branch, so a
    // "/monica ... @C:\a.png" line was already handed to the squad engine.
    std::string turnText = trimmed;
    std::vector<ImageAttachment> images;
    {
        auto parsed = image_input::parseMarkers(trimmed, workspace_);
        if (!parsed.ok()) {
            notice(parsed.error + "\n(message not sent)");
            return false;
        }
        if (!parsed.images.empty()) {
            if (!modelSupportsVision(config_.model)) {
                notice("[image] model '" + config_.model +
                       "' does not accept image input. Switch to a Flash model (F10).\n"
                       "(message not sent)");
                return false;
            }
            images = std::move(parsed.images);
            turnText = parsed.text;
            // Markers-only message: give the turn something to answer.
            if (turnText.empty()) turnText = "Describe the attached image(s).";
        }
    }

    pendingTurn_ = PendingTurn{turnText, std::move(images)};
    return true;
}

void SessionRuntime::doWork() {
    if (!agent_) return;

    // A user-triggered squad is its own phase: no model turn first, exactly like
    // the "/<squad> <topic>" line always meant.
    std::optional<PendingSquadRun> squadRun;
    if (pendingSquadRun_) {
        squadRun = std::move(pendingSquadRun_);
        pendingSquadRun_.reset();
    }
    if (squadRun) {
        // A user-invoked squad starts un-cancelled. Agent::cancel() (ESC, F3, F4,
        // /clear) latches ToolRegistry's cancel flag and only newTurn() ever cleared
        // it -- a squad phase never calls newTurn(), so without this the first cancel
        // probe hit kills the whole run before round 1 with no output at all. The
        // guard lived in TuiApp::startSquad before the move; both trigger paths (the
        // run_squad tool and a typed "/<squad> <topic>") now meet here, so it lives
        // here.
        tools_.resetCancel();
        events::Event start(events::Kind::TurnStart, nextSeq());
        start.turn = "squad:" + squadRun->name;
        start.model = config_.model;
        start.session = storage_.sessionId();
        emit(start);
        const bool ok = runSquadBlocking(squadRun->name, squadRun->topic, squadRun->rawInput);
        events::Event end(events::Kind::TurnEnd, nextSeq());
        // A squad run's end reason, and it says squad: this event is emitted by the
        // squad path, and "skill_done" was the naming bleed design 01, 3.4 (D1) had
        // left over -- a skill is a prompt injection with no run to finish.
        end.reason = ok ? "squad_done" : "squad_cancelled";
        emit(end);
        return;
    }

    bool userTurn = false;
    if (pendingTurn_) {
        PendingTurn t = std::move(*pendingTurn_);
        pendingTurn_.reset();
        agent_->startTurn(t.text, std::move(t.images));
        userTurn = true;
    }
    // A finished background task reports itself even when nothing else is going on:
    // wakeForFinishedTasks() started this turn for exactly that. Injected AFTER
    // startTurn() so the report follows the user's own line when both are present.
    {
        const std::vector<int> done = takeTaskReport();
        if (!done.empty()) {
            reportFinishedTasks(done);
            // With no user line driving the turn, the System message alone reads as
            // an FYI and the model answers "noted". The nudge is what turns it into
            // work: read the output, carry the task on, say what changed.
            if (!userTurn)
                agent_->setTurnNudge(
                    "[background report] A background task you started finished while nothing else "
                    "was running. Read what it printed with task_output, then carry the work on: "
                    "what changed, what it means for the user, the next step. Do not start the "
                    "same "
                    "work again.");
        }
    }
    runTurnLoop();
}

void SessionRuntime::runTurnLoop() {
    squadCallsThisTurn_ = 0;
    {
        std::lock_guard<std::mutex> lk(squadMutex_);
        lastSquadThisTurn_.clear();
        turnRequest_.release();
    }

    for (;;) {
        // --- Turn boundary (the only writer's window) ----------------------
        // Both calls below mutate state the Agent thread reads while building a
        // request (ToolRegistry's bare unordered_maps, Agent's auto-tool set).
        // Running them here -- on the agent thread, with no turn in flight -- is
        // what lets the registry stay lock-free.
        if (toolsReloadRequested_.exchange(false)) {
            debugLogf("[Runtime] applying deferred tool reload (config saved mid-turn)");
            setupTools();
            applyConfigToAgent();
        }
        if (mcpManager_) {
            const mcp::Manager::SyncResult res = mcpManager_->syncTools(tools_);
            if (!res.added.empty()) agent_->addAutoTools(res.added);
            if (!res.removed.empty()) agent_->removeAutoTools(res.removed);
        }
        // P3 after the registry is settled: the capability map must name exactly
        // the tools the request will carry.
        refreshCapabilitiesBlock();
        // [MEMORY] rides with it: both are per-turn dynamic blocks read from a file
        // the model may have rewritten during the previous turn.
        refreshMemoryBlock();
        // The title is asked for only while this database has none, so a session
        // reopened tomorrow never asks again. With no database open yet, allow it:
        // submit() creates the database before this loop can run.
        agent_->setTitleWanted(!storage_.isOpen() || storage_.title().empty());

        agent_->newTurn();
        {
            events::Event start(events::Kind::TurnStart, nextSeq());
            start.turn = std::to_string(++turnSeq_);
            start.model = config_.model;
            start.session = storage_.sessionId();
            emit(start);
        }
        agent_->run();
        // The title arrives with the last chunk of the stream: persist it the moment
        // the turn is back, on the thread that wrote every other row, while the
        // database is still open.
        if (std::string streamed = agent_->takeTitle(); !streamed.empty() && storage_.isOpen())
            storage_.setTitle(streamed);
        // Nothing came back (the first answer was a tool call, or the server
        // refused to label it): the first user message is the honest fallback, and
        // it also stops the next turn from asking again.
        if (storage_.isOpen() && storage_.title().empty()) {
            const std::string fallback =
                sessionTitleFallback(agent_->getSession().getContextMessages());
            if (!fallback.empty()) storage_.setTitle(fallback);
        }
        {
            // A failed turn must be visible on the stream even when the agent
            // settled on Idle: the HTTP-retry path only leaves a persisted message.
            std::string turnReason = "idle";
            if (agent_->turnFailed()) {
                turnReason = "error";
                events::Event err(events::Kind::Error, nextSeq());
                err.text = agent_->turnError();
                emit(err);
            } else if (tools_.isCancelled()) {
                turnReason = "cancelled";
            }
            events::Event end(events::Kind::TurnEnd, nextSeq());
            end.reason = turnReason;
            emit(end);
        }
        // ESC during the model turn: stop. newTurn() resets the cancel flags,
        // so this check has to happen before the next iteration starts.
        if (tools_.isCancelled()) break;

        // Image first: turn_requests pushes it to the front of the queue.
        std::optional<PendingImages> images;
        {
            std::lock_guard<std::mutex> lk(squadMutex_);
            if (pendingImages_) {
                images = std::move(pendingImages_);
                pendingImages_.reset();
                turnRequest_.drop(turn_requests::Kind::Image);
            }
        }
        if (images) {
            // Synthetic user message: images are only legal in a user message, so
            // the framework speaks on the model's behalf. No turn nudge -- after
            // this round the model should keep working like after any user message.
            Message msg = Message::User("View the attached image(s) and continue the task.");
            msg.images = std::move(images->images);
            msg.synthetic = true;
            agent_->addPersistedMessage(msg);
            if (tools_.isCancelled()) break;
            continue; // next iteration calls newTurn() + run()
        }

        PendingSquad sk;
        {
            std::lock_guard<std::mutex> lk(squadMutex_);
            if (pendingSquad_) {
                sk = std::move(*pendingSquad_);
                pendingSquad_.reset();
                turnRequest_.drop(turn_requests::Kind::Squad);
            }
        }

        if (!sk.name.empty()) {
            const bool squadOk = runSquadBlocking(sk.name, sk.topic, std::string());

            // ESC during the squad run: do not resume the conversation.
            if (tools_.isCancelled()) break;

            // One-shot System message for the follow-up turn. A squad's output is
            // raw material, not a verdict: pipelines like avenger -> steve -> musk
            // need the main agent to review the produced document and say what is
            // weak before moving on, so the wrap-up is NOT capped to a few lines.
            agent_->setTurnNudge(
                squadOk
                    ? "[squad done] '" + sk.name +
                          "' finished -- its narration and final document are the messages above.\n"
                          "- Never call run_squad again for this same squad to 'check' its "
                          "result; read the produced files instead.\n"
                          "- Review what came out against what the user asked: what it decided, "
                          "what is weak or unproven, whether the document is complete.\n"
                          "- Then report normally -- as thorough as the task deserves: result, "
                          "where it is on disk, the real gaps, and the next step. A pipeline "
                          "stage that has not run yet should be named here.\n"
                    : "[squad stopped] '" + sk.name +
                          "' did not finish -- cancelled or failed.\n"
                          "- Do not retry unless the user asks.\n"
                          "- Say what happened, what was already produced, and the next step.\n");
            continue;
        }

        // 1b. Background tasks that finished since the last check. This outranks the
        // wish: the model asked to be told, and the output is only useful while the
        // instruction that started it is still in context. The ids pile up in one
        // slot (registry hook -> taskReport_), so three tasks that ended together are
        // one message and one extra round, not three of each.
        {
            const std::vector<int> done = takeTaskReport();
            if (!done.empty()) {
                reportFinishedTasks(done);
                continue; // let the model react to the result
            }
        }

        // 2. A queued user message outranks the wish. Leaving it until the wish
        // finishes would hide it for hours, so break out here: the caller drains the
        // queue and starts a normal turn, and the wish state survives for it.
        if (pendingCount() > 0) break;
        // 3. Wish: keep working while the checklist is open. Nothing is injected --
        // the [WISH], [TODO] and [USER REQUEST ON-GOING] blocks are rebuilt from
        // state by buildChatRequest() on every pass.
        {
            const Wish w = agent_->endWishPass();
            if (w.active) {
                const std::string stop = agent_->wishStopReason(w);
                if (stop.empty()) {
                    // A pass that called no tool is the signal the user calls "it
                    // silently gave up". Ending the wish on the first one hides why
                    // from the model -- it just sees its own text and a new turn.
                    // Say it out loud once, with the open checklist; the second one
                    // still ends the wish (wish_mode::kMaxIdleRounds).
                    if (w.idleRounds == 1) {
                        std::string nudge = "[wish] That pass called no tool, so nothing advanced.";
                        const std::string todo = agent_->unfinishedTodoText();
                        if (!todo.empty()) nudge += " Still open:\n" + todo;
                        nudge +=
                            "\nA pass with no tool call is not progress. Take the next action "
                            "now: call the tool that moves the checklist. If the work really is "
                            "finished, mark it done with update_todo(action=\"done\"). One more "
                            "pass without a tool call ends the wish.";
                        agent_->setTurnNudge(nudge);
                    }
                    continue;
                }
                std::string msg = "**Wish stopped** (" + stop + ")\n";
                const auto decisions = agent_->wishDecisions();
                if (!decisions.empty()) {
                    msg += "\nDecisions taken for you:\n";
                    for (const auto& d : decisions)
                        msg += "- " + d + "\n";
                }
                const std::string todo = agent_->unfinishedTodoText();
                if (!todo.empty()) msg += "\nStill open:\n" + todo;
                notice(msg);
                agent_->cancelWish();
            }
        }
        break;
    }

    {
        std::lock_guard<std::mutex> lk(squadMutex_);
        pendingSquad_.reset();
        pendingImages_.reset();
        turnRequest_.release();
        lastSquadThisTurn_.clear();
    }
    squadCallsThisTurn_ = 0;
}

bool SessionRuntime::runSquadBlocking(const std::string& name, const std::string& topic,
                                      const std::string& rawInput) {
    if (!agent_) return false;
    if (agent_->ensureStorage) agent_->ensureStorage();

    // Persist the exact user line so history replays match what was typed.
    // Empty == agent-triggered (run_squad): the user never typed anything, so do
    // not invent a user bubble -- the "[Role] ..." narration is the evidence.
    if (!rawInput.empty()) agent_->addPersistedMessage(Message::User(rawInput));
    // One id per run, stamped on every message the run writes: that is what lets
    // the chat fold a whole debate into one block, and because it is persisted a
    // replay regroups exactly as the live session did. Wall-clock based rather
    // than an in-process counter -- a counter restarts at zero and would collide
    // with the ids already sitting in the database.
    const std::string squadRunId =
        "squad-" + std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(
                                      std::chrono::system_clock::now().time_since_epoch())
                                      .count());
    {
        std::lock_guard<std::mutex> lk(squadMutex_);
        squadStatus_ = "Preparing squad...";
    }
    // The main loop is Idle during a squad phase, so the state has to be
    // reported from here or the host would show "idle" while a debate runs.
    if (terminalStatusEnabled_) terminal_status::working("squad: " + name);
    if (onStreamingTick) onStreamingTick();

    SquadRunner::Callbacks cbs;
    int events = 0;
    cbs.onEvent = [this, &events, squadRunId](const std::string& role, const std::string& kind,
                                              const std::string& text) {
        ++events;
        std::string content;
        if (kind == "vote")
            content = "**[" + role + " vote]** " + text;
        else if (kind == "document")
            content = text;
        else
            content = "**[" + role + "]** " + text; // message / system
        if (agent_) {
            Message m = Message::Assistant(content);
            m.squadRunId = squadRunId;
            agent_->addPersistedMessage(m);
        }

        events::Event e(events::Kind::SquadEvent, nextSeq());
        e.role = role;
        e.sub = kind;
        e.text = text;
        emit(e);
    };
    cbs.onProgress = [this](const std::string& st) {
        {
            std::lock_guard<std::mutex> lk(squadMutex_);
            squadStatus_ = st;
        }
        if (onStreamingTick) onStreamingTick();
    };

    auto runner =
        std::make_shared<SquadRunner>(config_, &tools_, cbs, buildSharedContext(), squadsDir_);
    runner->setCancelProbe([this]() { return tools_.isCancelled(); });
    // Each role is a real process owner (design "Agent 工厂化", §5.2.2): the runtime is
    // the only layer that may name tools/, so it lends the squad the registrar, and the
    // factory gives every worker its own runner. One lane's cancel can no longer reach
    // another lane's shell.
    runner->setChildTools(
        [this](ToolRegistry& reg, const ToolPaths& paths, IProcessRunner* proc) {
            registerCapabilityTools(reg, paths, proc);
        },
        paths_);

    SquadRunner* r = runner.get();
    {
        // Publish under the lock so the dock (squadAgentStatuses) and ESC (cancel)
        // can reach this runner while it runs.
        std::lock_guard<std::mutex> lk(squadMutex_);
        squadRunner_ = std::move(runner);
    }

    // A squad that dies silently is the worst failure mode there is: the dock shows
    // it for a moment, nothing reaches the chat, and the Release log (WARNING+) has
    // no trace. Both halves are recorded here -- the exception text when it throws,
    // and "produced nothing" when it returns without a single event.
    std::string crash;
    try {
        r->run(name, topic);
    } catch (const std::exception& e) {
        crash = e.what();
    } catch (...) {
        crash = "unknown exception";
    }
    if (!crash.empty()) {
        debugLogErrf("[squad] %s crashed: %s (topic: %.120s)", name.c_str(), crash.c_str(),
                     topic.c_str());
        const std::string msg = "[squad] " + name + " crashed before it could report anything:\n" +
                                crash + "\n(topic: " + topic +
                                ")\nThe session is intact; fix the cause and re-run.";
        if (agent_) agent_->addPersistedMessage(Message::System(msg));
    } else if (events == 0) {
        debugLogWarnf("[squad] %s produced no event (topic: %.120s)", name.c_str(), topic.c_str());
        const std::string msg =
            "[squad] " + name + " finished without producing a single message (topic: " + topic +
            ").\nCommon causes: the topic is not something the squad can act on, the agent "
            "budget ran out before the first round, or the API rejected the first request. "
            "Check projv_files/logs/proJV-<date>.log and try a narrower topic.";
        if (agent_) agent_->addPersistedMessage(Message::System(msg));
    }

    {
        std::lock_guard<std::mutex> lk(squadMutex_);
        squadRunner_.reset();
        squadStatus_.clear();
    }
    if (terminalStatusEnabled_) terminal_status::done("squad: " + name + " finished");
    if (onTurnComplete) onTurnComplete();
    return !tools_.isCancelled();
}

void SessionRuntime::startSquad(const std::string& name, const std::string& topic,
                                const std::string& rawInput) {
    // Identical to the user typing "/<squad> <topic>": one code path, so the
    // history row, the bubbles and the dock behave the same either way.
    const std::string line = rawInput.empty() ? ("/" + name + " " + topic) : rawInput;
    if (submit(line)) startAsync();
}
