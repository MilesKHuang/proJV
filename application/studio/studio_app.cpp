// proJV studio -- the front-end's state and actions (see studio_app.h).
#include "studio/studio_app.h"

#include "core/runtime/help_text.h"
#include "core/store/snapshot.h"
#include "core/store/storage.h"
#include "core/context/token_estimate.h"
#include "core/context/image_input.h"
#include "common/debug_log.h"
#include "studio/design/agents.h"
#include "studio/png_writer.h"
#include "studio/studio_audio.h"
#include "studio/studio_image.h"
#include "studio/studio_paths.h"
#include "studio/studio_ui.h"
#include "client/deepseek.h"
#include "studio/design/path_text.h"
#include "studio/wish_glow.h"
#include "platform/process/iprocess_runner.h"
#include "platform/desktop/idesktop.h"
#include "platform/system/isystem_stats.h"
#include "platform/process/isystem_util.h"
#include "view/approval_logic.h"
#include "view/paste_flatten.h"
#include "view/theme_manager.h"

#include <algorithm>
#include <chrono>
#include <map>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include "platform/app/paths.h"

namespace studio {
namespace {

// How much history a pane keeps, measured rather than guessed (design 02, 10.5). The
// largest real session here is 3362 messages, about 6700 bubbles, so the window has to
// cover that or the first turns stay out of reach. A bubble costs ~3.3 us of frame time:
// 7000 is ~22 ms against a 33 ms budget (the old 200 was never measured, and is why a long
// conversation looked like it had no history at all).
constexpr size_t kMaxBubbles = 7000;

std::string stripMd(const std::string& name) {
    if (name.size() > 3 && name.substr(name.size() - 3) == ".md")
        return name.substr(0, name.size() - 3);
    return name;
}

int intOr(const std::string& s, int fallback) {
    try {
        return std::stoi(s);
    } catch (...) {
        return fallback;
    }
}

double doubleOr(const std::string& s, double fallback) {
    try {
        return std::stod(s);
    } catch (...) {
        return fallback;
    }
}

long long monotonicMs() {
    using namespace std::chrono;
    return static_cast<long long>(
        duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

// The engine's phase as the enum the view model already speaks. One mapping, in the host
// that needs it -- the shell hands out the snapshot, not a second vocabulary.
AgentPhase phaseOf(const SessionRuntime* rt) {
    if (!rt) return AgentPhase::Idle;
    const std::string p = rt->state().phase;
    if (p == "error") return AgentPhase::Error;
    if (p == "await_approval") return AgentPhase::AwaitApproval;
    if (p == "executing_tools") return AgentPhase::ExecutingTools;
    if (p == "streaming") return AgentPhase::Streaming;
    return AgentPhase::Idle;
}

// The card's identity line used to be "proJV @ <leaf>" and the workspace's leaf had to
// be unique for two panes to be told apart; the manifest's slot number does that now
// (paneIdentityLine, studio_state.h).

} // namespace

App::App() = default;

App::~App() {
    stopSampling();
    voiceCancel();
    voiceJoin();
    pendingInit_.clear(); // raw pointers: drop them before their owners
    for (auto& slot : panes_)
        slot.reset();
}

// Answers for "there is no pane". Closing the last pane leaves the window with an
// empty shell, and the prompt, the header and F4 keep running: without this, every
// one of those paths dereferences panes_[0] on an empty vector -- that is the crash
// F4 caused once the last card was gone. Writes land here and are dropped on
// purpose: there is no session to write to.
static Pane& noPane() {
    static Pane pane;
    return pane;
}

Pane& App::active() {
    // The daily assistant is not in the slot table, but it IS what the chat area
    // shows at start-up. Everything downstream (chat rows, status line, dock, clock)
    // reads `active()`, so the view of it lives in a Pane of its own; the runtime it
    // talks to comes from bindActive().
    if (showingDaily_) return dailyView_;
    if (active_ < 0 || active_ >= kMaxPanes || !panes_[static_cast<size_t>(active_)])
        return noPane();
    return *panes_[static_cast<size_t>(active_)];
}

const Pane& App::active() const {
    if (showingDaily_) return dailyView_;
    if (active_ < 0 || active_ >= kMaxPanes || !panes_[static_cast<size_t>(active_)])
        return noPane();
    return *panes_[static_cast<size_t>(active_)];
}

void App::bindActive() {
    if (showingDaily_) {
        runtime_ = (dailyRt_ && dailyReady_) ? dailyRt_.get() : nullptr;
        return;
    }
    if (active_ < 0 || active_ >= kMaxPanes || !panes_[static_cast<size_t>(active_)]) {
        runtime_ = nullptr;
        return;
    }
    // A sleeping slot has no runtime at all (that is the invariant), and a pane that
    // is still starting has a runtime whose agent and database do not exist yet: the
    // turn-driving code must see "no runtime" rather than a half-built one. That read
    // was the access violation reported on + New.
    Pane& pane = *panes_[static_cast<size_t>(active_)];
    runtime_ = (pane.slot == SlotState::Awake && pane.state.load() == Pane::State::Ready)
                   ? pane.rt.get()
                   : nullptr;
}

// The callbacks below run on that pane's TURN thread. None of them touches a
// widget: they queue a string or set a flag, and tick() reads it on this thread.
void App::wireRuntime(Pane& pane) {
    Pane* p = &pane;
    App* self = this;
    pane.rt->onNotice = [p](const std::string& text) {
        std::lock_guard<std::mutex> lk(p->noticeMutex);
        p->notices.push_back(text);
    };
    pane.rt->onSessionReset = [p, self] {
        p->chat.clear();
        p->chatKeys.clear();
        p->lastMessageId = 0;
        p->followBottom = true;
        if (self->runtime_ && self->runtime_ == p->rt.get()) self->promptReload_ = false;
    };
    // Session facts, also from the TURN thread: TurnStart names the database this turn
    // writes to, and a finished turn is when the title the model wrote has landed.
    // Only the fact crosses the boundary; tick() absorbs it on the UI thread and writes
    // the manifest from there (a callback must not touch panes_ or a file).
    pane.rt->onEvent = [p](const events::Event& ev) {
        if (ev.kind != events::Kind::TurnStart || ev.session.empty()) return;
        std::lock_guard<std::mutex> lk(p->factMutex);
        p->seenSession = ev.session;
        p->sessionFactSeen = true;
    };
    pane.rt->onTurnComplete = [p] { p->titleDirty.store(true); };
    // OSC 7501 is a terminal feature. A window has no host terminal to report to,
    // so the studio leaves the phase channel unset on purpose.
}

bool App::initialize() {
    // The theme comes up before any pane exists: the window draws the daily view on
    // its first frame, and every colour comes from here.
    AppConfig boot;
    loadTomlConfig(boot, "");
    ThemeManager::instance().init(getThemeDir(), boot.themeName);
    ThemeManager::instance().onThemeChanged = [this](const std::string& name) {
        AppConfig cfg;
        loadTomlConfig(cfg, "");
        cfg.themeName = name;
        saveConfig(cfg);
        themeStatus_ = "theme: " + name;
    };

    // Frame one is the DAILY pane, not a session. Sessions start at zero, so the
    // first thing on screen is the assistant that is always there; `+ New` or a
    // session card is how a conversation begins.
    ensureDaily();
    showingDaily_ = true;
    dailyView_.title = dailyTitle();
    dailyView_.workspace = (std::filesystem::path(getProjvDir()) / "daily").string();
    dailyView_.state.store(dailyReady_ ? Pane::State::Ready : Pane::State::Failed);
    bindActive();
    debugLogf("[boot] key=%zu daily=%d", boot.apiKey.size(), dailyReady_ ? 1 : 0);
    // No session, so nothing has set a tree root yet: the file column would read
    // "no workspace" on the very first frame. Point it at the launch directory,
    // which is where + New will start a session.
    {
        std::string err;
        tree_.setRoot(getWorkspaceDir(), &err);
    }

    // The manifest: the desk the last run left behind. Cards first (no engine work),
    // then the awake rows are queued for their initialize(). One-shot runs never read
    // it: a user's real desk must not decide an acceptance artifact's bytes.
    if (persistState_) {
        StudioState saved;
        std::vector<std::string> notes;
        const std::string path = statePath();
        if (readStudioState(path, &saved, &notes)) {
            for (const std::string& n : notes)
                debugLogWarnf("[state] %s", n.c_str());
            if (!saved.panes.empty()) restoreStudioState(saved);
        } else {
            // Missing is the normal first run; a file that IS there but cannot be used
            // (broken JSON, a version this build does not know) starts an empty desk
            // and says so in the log, which is the only trace there is.
            std::error_code ec;
            if (std::filesystem::exists(path, ec))
                debugLogWarnf("[state] ignored %s: not JSON, wrong shape, or an unknown version",
                              path.c_str());
        }
    }

    if (paneCount() == 0 && (boot.apiKey.empty() || !dailyReady_)) {
        // No key yet: the welcome dialog saves into a runtime, so the old "one
        // session behind the dialog" start stays. The same fallback when the daily
        // pane could not start -- an empty window must never be the result. With a
        // manifest on disk this whole branch is skipped: the restored table stands.
        std::string why;
        if (!newPane(std::string(), &why, true)) return false;
        if (!runtime_) return false;
        if (boot.apiKey.empty()) openWelcomeModal();
        firstPaneReady_ = true;
        finishStartup_ = true;
        return true;
    }

    // Squads and models for the menus that exist before the first session does.
    // With a restored table and no key the welcome dialog opens from
    // adoptFinishedPanes() instead, once the first restored pane is ready.
    if (dailyReady_ && dailyRt_)
        slashAll_ = slash_menu::all(dailyRt_->installedSquads(), dailyRt_->squadsDir());
    refreshModels();
    finishStartup_ = true;
    return true;
}

void App::decorateWishCards(view_model::Screen& scr) {
    // Studio-only: the engine's wish notices arrive as ordinary system rows; a row
    // whose text parses as a wish notice becomes a card (drawWishCard in studio_ui).
    static const char* const kStatus[] = {"start", "complete", "needs", "stopped", "cancelled"};
    for (auto& row : scr.chat) {
        if (row.kind != "system") continue;
        WishCard card;
        if (!parseWishNotice(row.text, &card)) continue;
        row.kind = "wishcard";
        row.status = kStatus[static_cast<int>(card.kind)];
        row.label.clear();
        row.markdown = false;
        row.text = card.main;
        row.summary = card.hint;
        row.extra = card.reason; // the raw reason, for the hover
        row.children.clear();
        auto addList = [&](const char* label, const std::vector<std::string>& items, bool dash,
                           const char* suffix) {
            if (items.empty()) return;
            view_model::ChatRow child;
            child.kind = "wishlist";
            child.label = label;
            std::string body;
            for (const std::string& item : items) {
                if (!body.empty()) body += "\n";
                body += dash ? ("- " + item) : item;
            }
            child.text = body;
            child.key = row.key + suffix;
            child.collapsible = true;
            child.collapsed = expandedKeys_.count(child.key) == 0; // folded until opened
            row.children.push_back(std::move(child));
        };
        addList("Decisions", card.decisions, true, ":dec");
        addList("Still open", card.stillOpen, false, ":open");
    }
}

// ---- the squad window and the run cards (design 05, P2) -------------------

SquadRunView App::squadRun() const {
    return runtime_ ? runtime_->squadRun() : SquadRunView{};
}

std::vector<std::string> App::installedSquads() const {
    return runtime_ ? runtime_->installedSquads() : std::vector<std::string>{};
}

std::string App::squadsDir() const {
    return runtime_ ? runtime_->squadsDir() : std::string();
}

std::string App::squadStatusText() const {
    if (squadUi_.demoLive) return "Round 2/8 - proposals (Sheldon + Penny)";
    return runtime_ ? runtime_->squadStatus() : std::string();
}

std::vector<AgentStatus> App::squadAgentStatuses() const {
    if (squadUi_.demoLive) {
        // --demo-squad-live: a fixed live state for an acceptance picture (the same
        // two-working-one-idle reading a mid-run window shows).
        std::vector<AgentStatus> out;
        const std::vector<SquadAgent>& agents = squadUi_.snapCfg.agents;
        for (size_t i = 0; i < agents.size(); ++i) {
            AgentStatus s;
            s.id = agents[i].id;
            s.displayName = agents[i].displayName;
            if (i < 2) {
                s.activity = AgentActivity::Working;
                s.msgCount = static_cast<int>(2 - i);
                s.statusMessage = i == 0 ? "drafting the proposal" : "reading the draft";
            } else {
                s.activity = AgentActivity::Idle;
            }
            out.push_back(std::move(s));
        }
        return out;
    }
    return runtime_ ? runtime_->squadAgentStatuses() : std::vector<AgentStatus>{};
}

void App::demoSquadLive() {
    // Acceptance only: show the Run view against the definition Edit already loaded.
    SquadUiState& ui = squadUi_;
    if (!ui.haveCfg) return;
    ui.demoLive = true;
    ui.snapCfg = ui.cfg;
    ui.snapValid = true;
    ui.snapRunId.clear();
    ui.snapSignature = ui.signature;
}

void App::openSquadDemo(const std::string& name) {
    if (!name.empty()) squadUi_.selected = name;
    squadUi_.open = true;
    squadUi_.haveCfg = false;
    squadUi_.lastPollMs = 0;
    tickSquadUi(monotonicMs());
}

void App::tickSquadUi(long long nowMs) {
    SquadUiState& ui = squadUi_;
    const SquadRunView run = squadRun();
    if (run.running) {
        if (run.runId != ui.lastRunId) {
            ui.lastRunId = run.runId;
            ui.lastRunName = run.name;
            ui.selected = run.name; // when it ends, Edit shows the squad that just ran
        }
        // runId -> name for every run this session sees (design 06, fix 2): emplace,
        // so a name recorded once is never overwritten by a later run.
        if (!run.runId.empty() && !run.name.empty()) squadRunNames_.emplace(run.runId, run.name);
        // The pane's own record of its last run: the fallback card and the card's
        // name lookup read this, so the card never shows up in another pane.
        if (active_ >= 0 && active_ < kMaxPanes && panes_[static_cast<size_t>(active_)]) {
            Pane& ap = *panes_[static_cast<size_t>(active_)];
            if (ap.lastSquadRunId != run.runId) {
                ap.lastSquadRunId = run.runId;
                ap.lastSquadRunName = run.name;
            }
        }
        // Freeze the definition when the run is first seen (a window opened later in
        // the same run would take the then-current file; we take it at the first frame
        // the run is observed, which is as close as the host can get).
        if (ui.snapRunId != run.runId) {
            ui.snapRunId = run.runId;
            ui.snapValid = false;
            const std::filesystem::path dir = std::filesystem::path(squadsDir()) / run.name;
            SquadConfig cfg;
            std::string err;
            if (SquadConfig::loadFromJson((dir / "config.json").string(), cfg, err)) {
                ui.snapCfg = std::move(cfg);
                ui.snapValid = true;
            }
            ui.snapSignature = squadDefinitionSignature(dir.string());
        }
        // Narration stack per agent: the statusMessage history of this run (Studio
        // side, no SDK change). One entry per change; a growing prefix (streaming)
        // updates the last entry instead of adding one.
        if (ui.narrRunId != run.runId) {
            ui.narrRunId = run.runId;
            ui.narr.assign(ui.snapCfg.agents.size(), std::vector<std::string>{});
        }
        if (ui.narr.size() != ui.snapCfg.agents.size()) ui.narr.resize(ui.snapCfg.agents.size());
        for (const AgentStatus& s : squadAgentStatuses()) {
            int ai = -1;
            for (size_t i = 0; i < ui.snapCfg.agents.size(); ++i)
                if (ui.snapCfg.agents[i].id == s.id) {
                    ai = static_cast<int>(i);
                    break;
                }
            if (ai < 0 || s.statusMessage.empty()) continue;
            std::vector<std::string>& st = ui.narr[static_cast<size_t>(ai)];
            if (!st.empty()) {
                if (st.back() == s.statusMessage) continue;
                if (s.statusMessage.rfind(st.back(), 0) == 0) {
                    st.back() = s.statusMessage;
                    continue;
                }
            }
            st.push_back(s.statusMessage);
            if (st.size() > 200) st.erase(st.begin());
        }
        return; // Run mode: the definition is the frozen snapshot, no polling
    }
    if (!ui.open) return; // Edit view: nothing to poll while the window is closed
    if (ui.haveCfg && nowMs - ui.lastPollMs < 1000) return;
    ui.lastPollMs = nowMs;
    const std::vector<std::string> names = installedSquads();
    if (ui.selected.empty()) {
        if (names.empty()) return;
        std::string pick = names.front();
        if (!ui.lastRunName.empty() &&
            std::find(names.begin(), names.end(), ui.lastRunName) != names.end())
            pick = ui.lastRunName; // after a run: back to that squad
        ui.selected = pick;
    }
    const std::filesystem::path dir = std::filesystem::path(squadsDir()) / ui.selected;
    const std::string sig = squadDefinitionSignature(dir.string());
    if (ui.haveCfg && sig == ui.signature) return;
    ui.signature = sig;
    SquadConfig cfg;
    std::string err;
    if (!SquadConfig::loadFromJson((dir / "config.json").string(), cfg, err)) {
        ui.cfgError = err.empty() ? "cannot read config.json" : err; // keep the last good picture
        return;
    }
    ui.cfg = std::move(cfg);
    ui.haveCfg = true;
    ui.cfgError.clear();
}

namespace {

// The squad a finished run card can still be named by from the transcript before it
// (design 06, fix 2): the nearest preceding user line "/<installed squad> ..." or the
// "[squad] '<folder>' started" result of a run_squad tool call. "" when neither exists
// (then the card stays "Squad run").
std::string squadNameFromHistory(const std::vector<bubble_model::Bubble>& bubbles, size_t before,
                                 const std::vector<std::string>& installed) {
    for (size_t k = before; k-- > 0;) {
        const bubble_model::Bubble& b = bubbles[k];
        if (b.role == "user" && b.content.size() > 1 && b.content[0] == '/') {
            const size_t sp = b.content.find_first_of(" \t\r\n");
            const std::string word =
                b.content.substr(1, sp == std::string::npos ? std::string::npos : sp - 1);
            if (std::find(installed.begin(), installed.end(), word) != installed.end()) return word;
        }
        const std::string& text = b.body.empty() ? b.content : b.body;
        const std::string mark = "[squad] '";
        const size_t at = text.find(mark);
        if (at != std::string::npos) {
            const size_t from = at + mark.size();
            const size_t end = text.find('\'', from);
            if (end != std::string::npos && end > from) return text.substr(from, end - from);
        }
    }
    return std::string();
}

} // namespace

void App::buildSquadCards(view_model::Source& s) {
    squadCards_.clear();
    Pane& pane = active();
    const std::vector<bubble_model::Bubble>& bubbles = pane.chat;
    auto keyAt = [&pane](size_t i) {
        return i < pane.chatKeys.size() ? pane.chatKeys[i] : std::string();
    };
    const SquadRunView run = squadRun();
    size_t i = 0;
    while (i < bubbles.size()) {
        const bubble_model::Bubble& b = bubbles[i];
        if (b.squadRunId.empty()) {
            s.bubbles.push_back(b);
            s.bubbleKeys.push_back(keyAt(i));
            ++i;
            continue;
        }
        SquadCardData card;
        card.runId = b.squadRunId;
        const size_t groupStart = i;
        std::string sysAll;
        while (i < bubbles.size() && bubbles[i].squadRunId == card.runId) {
            const bubble_model::Bubble& m = bubbles[i];
            SquadCardLine line = squadCardLineFrom(m.speaker, m.content, m.isVote);
            if (line.isSystem) sysAll += line.text + "\n";
            card.lines.push_back(std::move(line));
            ++i;
        }
        const bool live = run.running && run.runId == card.runId;
        if (live) {
            card.running = true;
            card.status = "running";
            card.progress = runtime_ ? runtime_->squadStatus() : std::string();
            card.name = run.name;
            if (!run.runId.empty() && !run.name.empty())
                squadRunNames_.emplace(run.runId, run.name);
        } else {
            if (sysAll.find("finished after") != std::string::npos)
                card.status = "done";
            else if (sysAll.find("cancelled") != std::string::npos ||
                     sysAll.find("Cancelled") != std::string::npos)
                card.status = "cancelled";
            else
                card.status = "stopped"; // stopped after ..., crashed ..., or no terminal line at all
            // The name: the session's runId -> name map first, then this pane's last
            // run, then the transcript just before the card (design 06, fix 2). The
            // fallback scan -- a directory listing plus a walk back through the
            // bubbles -- runs once per run: the answer, found or not, is remembered
            // in the same map ("" = looked, nothing found).
            auto named = squadRunNames_.find(card.runId);
            if (named != squadRunNames_.end())
                card.name = named->second;
            else if (pane.lastSquadRunId == card.runId && !pane.lastSquadRunName.empty())
                card.name = pane.lastSquadRunName;
            else {
                std::string found = squadNameFromHistory(bubbles, groupStart, installedSquads());
                squadRunNames_.emplace(card.runId, found);
                card.name = std::move(found);
            }
        }
        // The deliverable: live, the on_converge output from the frozen definition
        // (and a document when there is none); from the database, the last document.
        int del = -1;
        std::string want;
        if (live && squadUi_.snapRunId == card.runId && squadUi_.snapValid)
            want = squadDeliverableAgent(squadUi_.snapCfg);
        if (!want.empty()) {
            for (int k = static_cast<int>(card.lines.size()) - 1; k >= 0; --k)
                if (card.lines[static_cast<size_t>(k)].speaker == want &&
                    !card.lines[static_cast<size_t>(k)].isSystem) {
                    del = k;
                    break;
                }
        }
        if (del < 0) {
            for (int k = static_cast<int>(card.lines.size()) - 1; k >= 0; --k)
                if (card.lines[static_cast<size_t>(k)].document) {
                    del = k;
                    break;
                }
        }
        card.deliverable = del;
        // The marker bubble keeps the run's place in the transcript; decorateSquadCards
        // swaps the row view_model makes of it for the card.
        bubble_model::Bubble marker;
        marker.role = "system";
        marker.content = std::string("\x01squadcard:") + card.runId;
        s.bubbles.push_back(std::move(marker));
        s.bubbleKeys.push_back("sq:" + card.runId);
        squadCards_.push_back(std::move(card));
    }
    // A run that left no bubble to group (crash, zero events, or the first frames of a
    // run before its first message) still gets its card: keyed by the run id THIS pane
    // last saw (Pane::lastSquadRunId, not a window-wide one: with that, monica's
    // cancelled card appeared in the esp32_pet pane right after a pane switch),
    // running while it runs, otherwise stopped with 0 items.
    if (!pane.lastSquadRunId.empty()) {
        bool seen = false;
        for (const SquadCardData& c : squadCards_)
            if (c.runId == pane.lastSquadRunId) seen = true;
        if (!seen) {
            SquadCardData card;
            card.runId = pane.lastSquadRunId;
            auto named = squadRunNames_.find(card.runId);
            card.name = named != squadRunNames_.end() && !named->second.empty()
                            ? named->second
                            : pane.lastSquadRunName;
            const SquadRunView live = squadRun();
            if (live.running && live.runId == card.runId) {
                card.running = true;
                card.status = "running";
                card.progress = runtime_ ? runtime_->squadStatus() : std::string();
            } else {
                card.status = "stopped";
            }
            bubble_model::Bubble marker;
            marker.role = "system";
            marker.content = std::string("\x01squadcard:") + card.runId;
            s.bubbles.push_back(std::move(marker));
            s.bubbleKeys.push_back("sq:" + card.runId);
            squadCards_.push_back(std::move(card));
        }
    }
}

void App::decorateSquadCards(view_model::Screen& scr) {
    static const char kMark[] = "\x01squadcard:";
    const size_t markLen = sizeof(kMark) - 1;
    for (auto& row : scr.chat) {
        if (row.kind != "system" || row.text.rfind(kMark, 0) != 0) continue;
        const std::string runId = row.text.substr(markLen);
        const SquadCardData* card = nullptr;
        for (const auto& c : squadCards_)
            if (c.runId == runId) card = &c;
        if (!card) continue;
        row.kind = "squadcard";
        row.label.clear();
        row.markdown = false;
        row.status = card->status; // running | done | stopped | cancelled
        row.speaker = card->name;  // "" = unknown (a run restored from the database)
        row.text = card->progress; // the live progress line (running only)
        row.summary.clear();
        row.children.clear();
        if (card->deliverable >= 0) {
            const SquadCardLine& d = card->lines[static_cast<size_t>(card->deliverable)];
            view_model::ChatRow del;
            del.kind = "squaddeliver";
            del.label = d.document ? "Document" : "Message";
            del.text = d.text;
            del.markdown = d.document;
            del.key = row.key + ":del";
            del.collapsible = true;
            del.collapsed = expandedKeys_.count(del.key) == 0;
            row.children.push_back(std::move(del));
        }
        view_model::ChatRow fold;
        fold.kind = "squadfold";
        fold.label = "Process";
        fold.key = row.key + ":proc";
        fold.collapsible = true;
        fold.collapsed = expandedKeys_.count(fold.key) == 0;
        // "Process (12: Sheldon x4, Penny x4, ...)": per-speaker counts, in first-seen order.
        std::vector<std::pair<std::string, int>> counts;
        int shown = 0;
        for (const SquadCardLine& l : card->lines) {
            if (l.isSystem) continue;
            ++shown;
            const std::string who = l.speaker.empty() ? std::string("document") : l.speaker;
            bool found = false;
            for (auto& kv : counts)
                if (kv.first == who) {
                    ++kv.second;
                    found = true;
                }
            if (!found) counts.emplace_back(who, 1);
        }
        fold.summary = std::to_string(shown) + (shown == 1 ? " item" : " items");
        for (const auto& kv : counts)
            fold.summary += " - " + kv.first + " x" + std::to_string(kv.second);
        for (size_t k = 0; k < card->lines.size(); ++k) {
            const SquadCardLine& l = card->lines[k];
            view_model::ChatRow c;
            c.kind = "squadline";
            c.label = l.document ? std::string("document") : l.speaker;
            c.text = l.text;
            c.vote = l.vote;
            c.key = row.key + ":" + std::to_string(k);
            fold.children.push_back(std::move(c));
        }
        row.children.push_back(std::move(fold));
    }
}

void App::showDaily() {
    if (!dailyReady_) {
        setReceipt("the daily pane is not running (see projv_files/logs)");
        return;
    }
    const int before = focusedSlot();
    showingDaily_ = true;
    active_ = -1;
    bindActive();
    promptReload_ = true;
    if (focusedSlot() != before) {
        // Only the slot that just LOST the focus restarts its 15-minute clock: every
        // other awake slot keeps counting from the moment it lost it. A move that
        // came from the Daily view (before == -1) restarts nobody.
        const int blurred = idleBlurSlot(before, focusedSlot());
        if (blurred >= 0 && slotFilled(blurred) &&
            panes_[static_cast<size_t>(blurred)]->slot == SlotState::Awake)
            panes_[static_cast<size_t>(blurred)]->idleSinceMs = monotonicMs();
        saveManifest();
    }
}

std::string App::dailyStateText() const {
    return dailyStateWord(dailyReady_, dailyRt_ != nullptr, dailyRt_ && dailyRt_->isBusy());
}

int App::paneCount() const {
    int n = 0;
    for (const auto& slot : panes_) {
        if (slot) ++n;
    }
    return n;
}

bool App::slotFilled(int slot) const {
    return slot >= 0 && slot < kMaxPanes && panes_[static_cast<size_t>(slot)] != nullptr;
}

bool App::paneSleeping(int slot) const {
    if (!slotFilled(slot)) return false;
    return panes_[static_cast<size_t>(slot)]->slot == SlotState::Sleeping;
}

int App::freeSlot() const {
    for (int i = 0; i < kMaxPanes; ++i) {
        if (!panes_[static_cast<size_t>(i)]) return i;
    }
    return -1;
}

int App::neighbourSlot(int slot) const {
    // "The next non-empty slot; if there is none, the one before it" -- the reference
    // window's habit, now expressed in slot order. -1 when nothing else is on the desk.
    for (int i = slot + 1; i < kMaxPanes; ++i) {
        if (panes_[static_cast<size_t>(i)]) return i;
    }
    for (int i = slot - 1; i >= 0; --i) {
        if (panes_[static_cast<size_t>(i)]) return i;
    }
    return -1;
}

bool App::newPane(const std::string& workspace, std::string* why, bool syncNow) {
    // kMaxPanes is the slot table's size: every pane carries a runtime, a worker
    // thread and its own MCP servers, so this is a budget, not an opinion. Closing a
    // pane releases its slot and the next pane takes the smallest free one.
    const int slot = freeSlot();
    if (slot < 0) {
        const std::string limit =
            "pane limit reached (" + std::to_string(kMaxPanes) + "): close one first";
        if (why) *why = limit;
        setReceipt(limit);
        return false;
    }
    auto pane = std::make_unique<Pane>();
    pane->id = slot;
    pane->slot = SlotState::Awake; // a new pane is awake and starting
    pane->idleSinceMs = monotonicMs();
    // One runner per pane: created here, destroyed with the Pane. The shell borrows it
    // and hands it to the harness, which keeps one runner per owner.
    pane->runner.reset(CreateProcessRunner());
    SessionRuntime::Options opts;
    opts.workspace = workspace;
    opts.runner = pane->runner.get();
    pane->rt = std::make_unique<SessionRuntime>(opts);
    // A pane whose process cannot be spawned still gets a runtime -- the shell tool
    // reports the missing runner the same way the headless paths do.
    pane->workspace = workspace.empty() ? getWorkspaceDir() : workspace;
    pane->state.store(Pane::State::Starting);
    Pane* raw = pane.get();
    wireRuntime(*pane);
    panes_[static_cast<size_t>(slot)] = std::move(pane);
    refreshPaneTitles();
    activatePane(slot);

    // initialize() builds the runtime: config, tools, agent, prompts, the fixed
    // context blocks and the MCP spawn. Two ways, and both matter:
    //   - the FIRST pane (start-up): here, on this thread, before the window exists;
    //   - every later pane: queued for tick(), which runs it on the next frame -- by
    //     then the new card is already on screen showing "starting...", so "+"
    //     answers immediately instead of looking dead.
    // A worker thread was tried for this and CRASHED inside initialize()
    // (the shell is not thread-safe to build off the UI thread), so the work
    // stays on this thread and only the *feedback* is asynchronous.
    // The measured cost is in docs/en|zh/dev-guide/studio-gui.md; it is NOT the
    // 3-5 s this comment used to claim.
    if (syncNow) {
        const bool ok = raw->rt && raw->rt->initialize();
        if (ok) raw->workspace = raw->rt->workspace();
        raw->state.store(ok ? Pane::State::Ready : Pane::State::Failed);
        if (!ok) raw->error = "initialize failed (see projv_files/logs)";
        bindActive();
        if (ok) adoptFinishedPanes();
    } else {
        // A QUEUE, not one slot: two clicks in the same frame used to overwrite the
        // first index, and that pane stayed Starting for ever -- closePane() refuses
        // to close a Starting pane, so it was stuck with no way out.
        pendingInit_.push_back(raw);
    }
    // `pane` was MOVED into the table above: read through the raw pointer, or this
    // line dereferences a null unique_ptr (the access violation that killed start-up).
    setReceipt("starting " + raw->title + " in " + raw->workspace + " ...");
    saveManifest();
    return true;
}

void App::refreshPaneTitles() {
    // The card's identity line: slot number, workspace leaf, session title. The slot
    // number is what tells two panes in the same folder apart (it used to be a
    // " (2)" suffix on the folder name), so the line is unique by construction.
    for (int i = 0; i < kMaxPanes; ++i) {
        Pane* pane = panes_[static_cast<size_t>(i)].get();
        if (!pane) continue;
        pane->id = i;
        pane->title = paneIdentityLine(i, pane->workspace, pane->sessionTitle);
    }
}

bool App::paneReady(int index) const {
    if (!slotFilled(index)) return false;
    const Pane& pane = *panes_[static_cast<size_t>(index)];
    // A sleeping slot holds no instance: "no runtime" is part of the state, not a
    // surprise to be null-checked elsewhere.
    return pane.slot == SlotState::Awake && pane.state.load() == Pane::State::Ready;
}

void App::adoptFinishedPanes() {
    for (auto& owned : panes_) {
        if (!owned) continue;
        Pane& pane = *owned;
        if (pane.slot != SlotState::Awake) continue;
        if (pane.state.load() != Pane::State::Ready || pane.adopted) continue;
        pane.adopted = true;
        if (pane.workspace.empty()) pane.workspace = pane.rt->workspace();
        refreshPaneTitles();
        if (!firstPaneReady_) {
            firstPaneReady_ = true;
            ThemeManager::instance().init(getThemeDir(), pane.rt->config().themeName);
            ThemeManager::instance().onThemeChanged = [this](const std::string& name) {
                if (!runtime_) return;
                runtime_->config().themeName = name;
                saveConfig(runtime_->config());
                themeStatus_ = "theme: " + name;
            };
            slashAll_ = slash_menu::all(pane.rt->installedSquads(), pane.rt->squadsDir());
            refreshModels();
            if (!hasApiKey()) openWelcomeModal();
        }
        if (&pane == &active()) {
            std::string err;
            tree_.setRoot(pane.workspace, &err);
            promptReload_ = true;
        }
        setReceipt("ready: " + pane.title);
    }
}

void App::activatePane(int index) {
    if (!slotFilled(index)) return;
    const int before = focusedSlot();
    // The image textures belong to the viewed session (design 06, section 5): a
    // pane switch releases them; the next frame decodes what it needs again.
    studio::images::clear();
    clearBubbleRefsCache();
    showingDaily_ = false; // a session card is the way back from the daily view
    active_ = index;
    // Focusing a sleeping slot IS the one wake trigger: the slot gets its instance
    // back before anything reads it. Focusing a slot whose start-up FAILED is the
    // retry the design promises for it ("close it, or click it again to retry").
    Pane& pane = *panes_[static_cast<size_t>(index)];
    if (pane.slot == SlotState::Sleeping)
        wakeSlot(index);
    else if (pane.state.load() == Pane::State::Failed)
        retrySlot(index);
    bindActive();
    // A pane switch rebinds the prompt, the chat and the file tree: the tree follows
    // the directory of the session you are looking at (the reference panel does the
    // same, and it is why the two panels feel like one switchboard).
    std::string err;
    tree_.setRoot(active().workspace, &err);
    treeSelected_ = 0;
    promptReload_ = true;
    if (focusedSlot() != before) {
        // The slot this move took the focus FROM is the only one whose idle clock
        // restarts; the other awake slots keep counting from when they lost it.
        const int blurred = idleBlurSlot(before, focusedSlot());
        if (blurred >= 0 && slotFilled(blurred) &&
            panes_[static_cast<size_t>(blurred)]->slot == SlotState::Awake)
            panes_[static_cast<size_t>(blurred)]->idleSinceMs = monotonicMs();
        saveManifest();
    }
}

void App::shutdown() {
    stopSampling();
    voiceCancel();
    voiceJoin();             // the worker touches App members: join before anything is torn down
    studio::images::clear(); // the GL context is still current here
    clearBubbleRefsCache();
    wish_glow::shutdown(); // the GL context is still current here
    for (auto& pane : panes_) {
        if (pane && pane->rt && pane->slot == SlotState::Awake && pane->state == Pane::State::Ready)
            pane->rt->shutdown();
    }
    if (dailyRt_) dailyRt_->shutdown();
}

std::string App::statePath() {
    return (std::filesystem::path(getProjvDir()) / "studio_state.json").string();
}

// ---- the manifest --------------------------------------------------------

StudioState App::currentState() const {
    StudioState st;
    st.version = kStudioStateVersion;
    st.focused = focusedSlot();
    for (int i = 0; i < kMaxPanes; ++i) {
        const Pane* pane = panes_[static_cast<size_t>(i)].get();
        if (!pane) continue;
        PaneRecord r;
        r.id = i;
        r.workspace = pane->workspace;
        r.session = pane->sessionPath;
        r.title = pane->sessionTitle;
        r.sleeping = pane->slot == SlotState::Sleeping;
        st.panes.push_back(std::move(r));
    }
    return st;
}

void App::saveManifest() {
    if (!persistState_) return;
    // Written at the change points only (new / close / focus / sleep / wake / session
    // or title moved), never per frame. A failure is a debug-log line: losing the
    // desk on the next start is recoverable, a crashed window is not.
    if (!writeStudioState(statePath(), currentState()))
        debugLogWarnf("[state] cannot write %s", statePath().c_str());
}

void App::restoreStudioState(const StudioState& state) {
    // CARDS FIRST, no engine work: every pane the manifest lists is on screen from
    // the first frame, asleep or "starting...", before a single initialize() runs.
    const long long now = monotonicMs();
    for (const PaneRecord& r : state.panes) {
        if (r.id < 0 || r.id >= kMaxPanes || panes_[static_cast<size_t>(r.id)]) continue;
        auto pane = std::make_unique<Pane>();
        pane->id = r.id;
        pane->workspace = r.workspace;
        pane->sessionPath = r.session;
        pane->sessionTitle = r.title;
        pane->idleSinceMs = now;
        if (r.sleeping) {
            // Sleeping: identity, session and title only. No runner, no runtime, no
            // database opened -- the card says "Sleeping zzZ" until it is focused.
            pane->slot = SlotState::Sleeping;
            pane->state.store(Pane::State::Starting);
        } else {
            pane->slot = SlotState::Awake;
            pane->state.store(Pane::State::Starting);
            pane->runner.reset(CreateProcessRunner());
            SessionRuntime::Options opts;
            opts.workspace = pane->workspace;
            opts.runner = pane->runner.get();
            pane->rt = std::make_unique<SessionRuntime>(opts);
            wireRuntime(*pane);
        }
        panes_[static_cast<size_t>(r.id)] = std::move(pane);
    }
    if (state.focused >= 0 && state.focused < kMaxPanes &&
        panes_[static_cast<size_t>(state.focused)]) {
        showingDaily_ = false;
        active_ = state.focused;
    } else {
        showingDaily_ = true;
        active_ = -1;
    }
    // The awake rows go into the existing lazy-init queue, the focused one first: one
    // initialize() per frame, so the focused pane answers first and a restored desk
    // does not stall the first frame for several initialisations at once.
    if (!showingDaily_ && slotFilled(active_)) {
        Pane* focused = panes_[static_cast<size_t>(active_)].get();
        if (focused->slot == SlotState::Awake) pendingInit_.push_back(focused);
    }
    for (int i = 0; i < kMaxPanes; ++i) {
        Pane* pane = panes_[static_cast<size_t>(i)].get();
        if (!pane || pane->slot != SlotState::Awake) continue;
        if (!showingDaily_ && i == active_) continue;
        pendingInit_.push_back(pane);
        // An awake slot that starts life unfocused counts its idle time from now.
        pane->idleSinceMs = now;
    }
    refreshPaneTitles();
    bindActive();
    debugLogf("[state] restored %d pane(s), focused=%d", paneCount(), focusedSlot());
}

void App::absorbFacts(Pane& pane) {
    // UI thread. The turn thread only left facts in the pane (see wireRuntime).
    bool changed = false;
    std::string freshSession;
    {
        std::lock_guard<std::mutex> lk(pane.factMutex);
        if (pane.sessionFactSeen) {
            freshSession = pane.seenSession;
            pane.sessionFactSeen = false;
            pane.seenSession.clear();
        }
    }
    if (!freshSession.empty()) {
        // TurnStart names the session database by its file NAME (Storage::sessionId):
        // the absolute path is <sessions dir>/<name>.db.
        const std::filesystem::path db =
            std::filesystem::path(getSessionsDir()) / (freshSession + ".db");
        const std::string path = db.string();
        if (path != pane.sessionPath) {
            pane.sessionPath = path;
            changed = true;
        }
    }
    if (changed || pane.titleDirty.exchange(false)) {
        // The title is read from the database every time the session moved or a turn
        // ended: the database is the truth, the pane and the manifest keep a snapshot.
        const std::string title =
            pane.sessionPath.empty() ? std::string() : readSessionTitle(pane.sessionPath);
        if (title != pane.sessionTitle) {
            pane.sessionTitle = title;
            changed = true;
        }
    }
    if (changed) {
        refreshPaneTitles();
        saveManifest();
    }
}

void App::sleepSlot(int slot) {
    if (!slotFilled(slot)) return;
    Pane& pane = *panes_[static_cast<size_t>(slot)];
    if (pane.slot != SlotState::Awake) return;
    if (!showingDaily_ && active_ == slot) return; // the focused pane never sleeps
    // A queued initialize() must not run against a released runtime.
    pendingInit_.erase(std::remove(pendingInit_.begin(), pendingInit_.end(), &pane),
                       pendingInit_.end());
    // rt BEFORE runner: ~SessionRuntime cancels a running turn through the runner, so
    // the same order as the member declaration (and its destructor).
    if (pane.rt) pane.rt->shutdown();
    pane.rt.reset();
    pane.runner.reset();
    pane.slot = SlotState::Sleeping;
    pane.state.store(Pane::State::Starting); // no instance: nothing is ready
    pane.adopted = false;
    pane.wasBusy = false;
    pane.titleDirty.store(false);
    // Identity, workspace, session path, title, the unsent draft and the transcript
    // all stay; only the instance went away.
    if (!showingDaily_ && active_ == slot) {
        // (cannot happen: focused slots never sleep -- guarded above)
        showingDaily_ = true;
        active_ = -1;
    }
    bindActive();
    refreshPaneTitles();
    debugLogf("[state] #%d asleep", slot + 1);
    saveManifest();
}

bool App::startSlotInstance(int slot) {
    if (!slotFilled(slot)) return false;
    Pane& pane = *panes_[static_cast<size_t>(slot)];
    // Release whatever instance there was first (a retry after a failed start-up):
    // rt before runner, the same order as the member declaration.
    if (pane.rt) pane.rt->shutdown();
    pane.rt.reset();
    pane.runner.reset();
    pane.slot = SlotState::Awake;
    pane.state.store(Pane::State::Starting);
    pane.adopted = false;
    pane.wasBusy = false;
    pane.error.clear();
    pane.titleDirty.store(false);
    pane.runner.reset(CreateProcessRunner());
    SessionRuntime::Options opts;
    opts.workspace = pane.workspace;
    opts.runner = pane.runner.get();
    pane.rt = std::make_unique<SessionRuntime>(opts);
    wireRuntime(pane);
    // Same lazy-init queue as a new pane, with the session path kept: tick() opens the
    // old session through switchToDialog() once initialize() succeeded.
    pendingInit_.push_back(&pane);
    if (showingDaily_ || active_ != slot) pane.idleSinceMs = monotonicMs();
    return true;
}

bool App::wakeSlot(int slot) {
    if (!slotFilled(slot)) return false;
    if (panes_[static_cast<size_t>(slot)]->slot != SlotState::Sleeping) return false;
    if (!startSlotInstance(slot)) return false;
    debugLogf("[state] #%d awake", slot + 1);
    saveManifest();
    return true;
}

bool App::retrySlot(int slot) {
    if (!slotFilled(slot)) return false;
    const Pane& pane = *panes_[static_cast<size_t>(slot)];
    if (pane.slot != SlotState::Awake || pane.state.load() != Pane::State::Failed) return false;
    if (!startSlotInstance(slot)) return false;
    // The manifest does not change (the slot was awake before and is awake now): a
    // retry is a runtime act, not a desk change.
    debugLogf("[state] #%d retry", slot + 1);
    return true;
}

void App::sweepIdleSleep(long long nowMs) {
    if (nowMs - lastSleepSweepMs_ < kSleepSweepMs) return;
    lastSleepSweepMs_ = nowMs;
    for (int i = 0; i < kMaxPanes; ++i) {
        Pane* pane = panes_[static_cast<size_t>(i)].get();
        if (!pane || pane->slot != SlotState::Awake) continue;
        SleepFacts f;
        f.focused = !showingDaily_ && active_ == i;
        f.ready = pane->state.load() == Pane::State::Ready && pane->rt != nullptr;
        if (f.ready) {
            f.busy = pane->rt->isBusy();
            f.queued = pane->rt->pendingCount() > 0;
            f.awaitApproval = phaseOf(pane->rt.get()) == AgentPhase::AwaitApproval;
            for (const auto& task : pane->rt->taskSnapshots()) {
                if (task.state == bg_task::State::Running) {
                    f.backgroundTasks = true;
                    break;
                }
            }
        }
        f.idleMs = nowMs - pane->idleSinceMs;
        if (!sleepEligible(f)) continue;
        sleepSlot(i);
    }
}

bool App::hasApiKey() const {
    return runtime_ && runtime_->config().loaded && !runtime_->config().apiKey.empty();
}

// ---- the resident daily assistant (design 09, P2) -----------------------

namespace {
std::string readTextFile(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return std::string();
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}
} // namespace

std::string App::dailyPromptPath() const {
    return (std::filesystem::path(getProjvDir()) / "daily" / "prompt.md").string();
}

void App::applyDailyPrompt() {
    if (!dailyRt_) return;
    const std::string text = readTextFile(dailyPromptPath());
    if (text.empty()) {
        debugLogWarn("[daily] projv_files/daily/prompt.md is missing; the default role stands");
        return;
    }
    // Replaces the first system message, which re-parses the "tools available:"
    // line -- so the daily tool set (no exec_shell) comes from the file, not from
    // a special case in code.
    dailyRt_->setRoleText(text);
}

void App::ensureDaily() {
    if (dailyReady_ || dailyStarting_) return;
    dailyStarting_ = true;
    dailyRunner_.reset(CreateProcessRunner());
    const std::filesystem::path root = std::filesystem::path(getProjvDir()) / "daily";
    SessionRuntime::Options dailyOpts;
    dailyOpts.runner = dailyRunner_.get();
    // Its own database directory: a stray lazy-create can never show up in the
    // user's session list.
    dailyOpts.sessionsDir = (root / "db").string();
    // Resident: owns projv_files/daily (writable, not a hidden root) and keeps no
    // /undo snapshot store.
    dailyOpts.resident = true;
    dailyRt_ = std::make_unique<SessionRuntime>(dailyOpts);
    // BEFORE initialize(): the role file decides the tool allowlist, and the first
    // run has no file yet. Seeding after initialize() would run the first turn with
    // the default role -- which has exec_shell, the one thing this pane must not.
    daily::ensureFiles(root.string());
    if (!dailyRt_->initialize()) {
        debugLogWarn("[daily] initialize() failed; the pane stays off");
        dailyRt_.reset();
        dailyRunner_.reset();
        dailyStarting_ = false;
        return;
    }
    applyDailyPrompt();
    // A prompt.md the user edited is never rewritten, so it may not list the tool
    // the absorb step needs (ensureFiles only upgrades an untouched seed). Say it
    // once in the transcript instead of letting every weekly run find out the hard
    // way -- a missing tool means the children stay, which is the safe outcome.
    if (readTextFile(dailyPromptPath()).find("absorb_report") == std::string::npos)
        dailyNotices_.push_back(
            "prompt.md has no absorb_report: child reports are kept after a weekly or "
            "monthly run. Add it to the tool line of projv_files/daily/prompt.md to let "
            "the pane clean up.");
    dailySched_ = std::make_unique<projv::DailyScheduler>(dailyRt_->harness(), root.string());
    // The host's half of the contract the SDK's DailyScheduler exposes (the same one the
    // Android app runs with its defaults):
    dailySched_->onSubmit = [this](const std::string& text) {
        // A snapshot run (--dump-view-model / --screenshot) refuses the submit instead
        // of taking it: the turn would outlive the process, and whether a task happened
        // to be due would otherwise be part of an artifact that must not depend on the
        // wall clock. The driver still rolls the day database below.
        if (!dailyScheduleOn_) return false;
        const bool started = dailyRt_->submit(text);
        if (started) dailyRt_->startAsync();
        return started;
    };
    dailySched_->onNewDay = [this] {
        // Order matters: newChat() closes the database, useSessionFile() (inside the
        // scheduler, right after this hook) opens the new one. Nothing may be submitted
        // in between -- a lazy-create would land in the sessions dir instead of the
        // day's file.
        dailyRt_->newChat(); // through the runtime: its onSessionReset clears the view
        applyDailyPrompt();  // newChat re-seeds the role; this re-reads prompt.md
    };
    dailySched_->onNotice = [this](const std::string& text) { dailyNotices_.push_back(text); };
    dailyReady_ = true;
    dailyStarting_ = false;
    // The view exists before the first message does: its title and workspace are
    // what the left column's Daily card and the service bar read.
    dailyView_.title = dailyTitle();
    dailyView_.workspace = root.string();
    dailyView_.state.store(Pane::State::Ready);
    dailyRt_->onSessionReset = [this] {
        // A day roll closed the old database: the view must not keep yesterday's
        // bubbles beside today's database.
        dailyView_.chat.clear();
        dailyView_.chatKeys.clear();
        dailyView_.lastMessageId = 0;
        dailyView_.followBottom = true;
    };
    debugLogf("[daily] pane ready (%s)", root.string().c_str());
}

void App::tickDaily() {
    ensureDaily();
    if (!dailyReady_ || !dailyRt_ || !dailySched_) return;
    // Same per-frame housekeeping every pane gets: a queued line and a finished
    // background task both need this to become a turn.
    dailyRt_->drainPendingQueue();
    dailyRt_->wakeForFinishedTasks();

    // One poll through the SDK's DailyScheduler: the day roll, the submit and the
    // notices live there (onSubmit / onNewDay / onNotice were set in ensureDaily), the
    // same controller the Android app drives with its defaults.
    dailySched_->pollOnce(monotonicMs());
    // A daily turn ending is the same event as a pane turn ending: the reader who
    // is looking elsewhere deserves to know a scheduled brief is ready.
    const bool busyNow = dailyRt_->isBusy();
    if (dailyWasBusy_ && !busyNow) {
        beepPending_ = true;
        notifyPending_ = true;
    }
    dailyWasBusy_ = busyNow;
    // The transcript is part of the frame: a line the driver submitted, a tool
    // result, the model's answer. Cheap while nothing arrives (one id compare).
    refreshDailyChat();
}

const std::string& App::dailyTitle() const {
    static const std::string fallback = "Daily";
    if (dailySched_) return dailySched_->title();
    return fallback;
}

void App::refreshDailyChat() {
    if (!dailyReady_ || !dailyRt_) return;
    // Driver notices (a task submitted, a report absorbed) belong in the transcript:
    // they are the only trace of what the schedule did while nobody was looking.
    for (const auto& text : dailyNotices_)
        appendDerived(dailyView_, Message::System("[daily] " + text));
    dailyNotices_.clear();

    // Incremental, like a pane: only what arrived since the last frame.
    for (const auto& msg : dailyRt_->messagesSince(dailyView_.lastMessageId))
        appendDerived(dailyView_, msg);
    if (dailyView_.chat.size() > kMaxBubbles) {
        const long drop = static_cast<long>(dailyView_.chat.size() - kMaxBubbles);
        dailyView_.chat.erase(dailyView_.chat.begin(), dailyView_.chat.begin() + drop);
        const size_t n = std::min<size_t>(static_cast<size_t>(drop), dailyView_.chatKeys.size());
        dailyView_.chatKeys.erase(dailyView_.chatKeys.begin(),
                                  dailyView_.chatKeys.begin() + static_cast<long>(n));
    }
}

bool App::paneBusy(int index) const {
    if (!slotFilled(index)) return false;
    const Pane& pane = *panes_[static_cast<size_t>(index)];
    return pane.slot == SlotState::Awake && pane.state.load() == Pane::State::Ready && pane.rt &&
           pane.rt->isBusy();
}

const std::string& App::paneTitle(int index) const {
    static const std::string empty;
    if (!slotFilled(index)) return empty;
    return panes_[static_cast<size_t>(index)]->title;
}

std::string App::paneTooltip(int index) const {
    if (!slotFilled(index)) return std::string();
    const Pane& pane = *panes_[static_cast<size_t>(index)];
    // The whole path, not the leaf the card had to shorten: the hover is where the
    // two panes that read "projV : ..." tell you which folder they are really in.
    return pane.workspace + " : " + sessionTitleOrNew(pane.sessionTitle);
}

const std::string& App::paneWorkspace(int index) const {
    static const std::string empty;
    if (!slotFilled(index)) return empty;
    return panes_[static_cast<size_t>(index)]->workspace;
}

const view_model::Screen& App::screenOf(int index) const {
    static const view_model::Screen empty;
    if (!slotFilled(index)) return empty;
    return panes_[static_cast<size_t>(index)]->screen;
}

const std::string& App::paneStateName(int index) const {
    static const std::string ready = "ready";
    static const std::string starting = "starting...";
    static const std::string failed = "failed";
    static const std::string sleeping = "Sleeping zzZ";
    if (!slotFilled(index)) return ready;
    const Pane& pane = *panes_[static_cast<size_t>(index)];
    if (pane.slot == SlotState::Sleeping) return sleeping;
    switch (pane.state) {
    case Pane::State::Starting:
        return starting;
    case Pane::State::Failed:
        return failed;
    case Pane::State::Ready:
    default:
        return ready;
    }
}

bool App::closePane(int index) {
    if (!slotFilled(index)) return false;
    Pane& pane = *panes_[static_cast<size_t>(index)];
    // One ending, and it may not orphan a worker or a startup thread: a busy pane
    // must be stopped first (Esc), a starting one must finish. A sleeping slot has
    // no instance at all, so there is nothing to refuse and nothing to shut down.
    if (pane.slot == SlotState::Awake) {
        if (pane.state.load() == Pane::State::Starting) {
            setReceipt("pane is still starting: wait a moment");
            return false;
        }
        if (pane.state.load() == Pane::State::Ready && pane.rt && pane.rt->isBusy()) {
            setReceipt("pane is running a turn: Esc stops it first");
            return false;
        }
        if (pane.state.load() == Pane::State::Ready && pane.rt) pane.rt->shutdown();
    }
    // A queued initialize() holds a raw pointer to this pane: drop it before the owner.
    pendingInit_.erase(std::remove(pendingInit_.begin(), pendingInit_.end(), &pane),
                       pendingInit_.end());
    const bool wasFocused = !showingDaily_ && active_ == index;
    panes_[static_cast<size_t>(index)].reset(); // the slot is free again (Empty)
    refreshPaneTitles();
    if (wasFocused) {
        // The focus moves to the next non-empty slot, or the one before it; with
        // nothing left on the desk the chat area falls back to the Daily view.
        const int next = neighbourSlot(index);
        if (next >= 0) {
            showingDaily_ = true; // so activatePane sees a focused-slot change
            active_ = -1;
            activatePane(next); // wakes it if it was asleep, and writes the manifest
        } else {
            showingDaily_ = true;
            active_ = -1;
            showDaily();
            saveManifest();
        }
    } else {
        saveManifest();
    }
    setReceipt("pane closed");
    return true;
}

float App::sourceCost() const {
    if (!runtime_) return 0.0f;
    const AppConfig& cfg = runtime_->config();
    const HarnessState usage = runtime_->state();
    return static_cast<float>(
        usage.promptTokens * lookupModelPrice(cfg.modelPrices, cfg.model, true) * 1e-6 +
        usage.completionTokens * lookupModelPrice(cfg.modelPrices, cfg.model, false) * 1e-6);
}

// ---- chat projection -----------------------------------------------------

void App::harvestSpeakers(Pane& pane) {
    if (!pane.rt || pane.state.load() != Pane::State::Ready) return;
    for (const auto& a : pane.rt->squadAgentStatuses()) {
        if (!a.displayName.empty()) pane.knownSpeakers.insert(a.displayName);
    }
}
void App::fillSource() {
    view_model::Source s;
    s.version = PROJV_VERSION;
    s.modal = modal_;
    s.dock = dock_;
    s.phase = demoBusy_ ? AgentPhase::ExecutingTools : phaseOf(runtime_);
    s.busy = busy() || demoBusy_;
    s.spinnerFrame = spinnerFrame_;
    s.model = runtime_ ? runtime_->config().model : std::string();
    // The pane's own folder, not the launch/configured one: a pane started in
    // another folder showed this window's workspace in its service bar.
    s.workspace = active().workspace.empty() ? getWorkspaceDir() : active().workspace;
    s.promptTokens = runtime_ ? runtime_->state().promptTokens : 0;
    s.completionTokens = runtime_ ? runtime_->state().completionTokens : 0;
    s.cost = sourceCost();

    if (runtime_) {
        const int idx = runtime_->activePromptIndex();
        const auto& files = runtime_->promptFiles();
        s.roleIndex = idx;
        s.promptFiles = static_cast<int>(files.size());
        if (idx >= 0 && idx < static_cast<int>(files.size()))
            s.roleName = stripMd(files[static_cast<size_t>(idx)]);
        s.squadStatus = runtime_->squadStatus();
        s.queued = static_cast<int>(runtime_->pendingCount());
    }
    if (runtime_) {
        // Everything the panel paints comes from the shell: one status value, one state
        // snapshot, and the transcript rows.
        s.status = runtime_->status();
        const HarnessState st = runtime_->state();
        // Throughput has to come from the text ARRIVING: the provider reports usage
        // only when the stream ends, so completionTokens() sits at 0 for the whole
        // answer and a window over it can never produce a rate. Estimate from the
        // streamed text with the same estimator the context budget uses. Only the
        // active pane is measured -- it is the only one whose summary is drawn.
        if (demoBusy_ && !demoStreamText_.empty()) s.status.streamingText = demoStreamText_;
        // A turn's emission is counted MONOTONICALLY, not read off the buffer. The
        // clock's window divides "how many tokens were emitted since the turn began"
        // over a span, so a buffer length is the wrong input twice over: the provider
        // empties it for every new round (each tool call), and it does not move at all
        // while a tool runs. `delta < 0` is exactly "a new round emptied it" (only
        // onText/onThinking ever write streamingText, and only upwards inside a round),
        // so the round restarts the count from what is on screen instead of going
        // backwards. This runs whether or not the buffer is empty this frame: skipping
        // it would leave lastBufferEstimate stale and the next drop would be miscounted.
        Pane& pane = active();
        const int buffer = static_cast<int>(estimateTokensForText(s.status.streamingText) +
                                            estimateTokensForText(s.status.reasoningText));
        int delta = buffer - pane.lastBufferEstimate;
        if (delta < 0) delta = buffer;
        pane.emittedTokens += delta;
        pane.lastBufferEstimate = buffer;
        if (pane.clock.running) {
            const long long now = monotonicMs();
            work_clock::noteTokens(pane.clock, now, pane.emittedTokens);
            // Hold the last real rate: tokensPerSecond() reports 0 once the window is
            // quiet, and a bar that blinks between "34 tok/s" and "0 tok/s" while a
            // tool runs says the model stalled. begin() clears this, never this frame.
            const double rate = work_clock::tokensPerSecond(pane.clock, now);
            if (rate > 0.0) pane.heldRate = rate;
        }

        // Counters, not rows: the panel wants two numbers, and translating the whole
        // transcript per frame to count them is what made a long session crawl.
        s.msgCount = st.messageCount;
        s.toolCount = st.toolMessageCount;
        s.pressure = st.pressure;
        s.estimatedTokens = static_cast<int>(st.estimatedTokens);
        s.windowTokens = static_cast<int>(st.windowTokens);
    }
    // One card per squad run (design 05, P2-7): the run's bubbles leave the view
    // model's input, a marker bubble keeps their place, and decorateSquadCards() swaps
    // the row view_model made for the card after the build. Studio only.
    buildSquadCards(s);
    s.toolsCollapsed = toolsCollapsed_;
    s.squadsCollapsed = squadsCollapsed_;
    // std::set, so the order is sorted: build() must stay deterministic.
    s.expandedKeys.assign(expandedKeys_.begin(), expandedKeys_.end());
    s.reasoningExpanded = reasoningExpanded_;

    // The floating role strip is gone (design 05, P2-7): the roles live in the Squad
    // window and the run card now. --demo-agents still fabricates rows for the shot.
    if (runtime_) {
        for (const auto& row : demoAgentRows_)
            s.agents.push_back(row);
        for (const auto& row : demoTaskRows_)
            s.tasks.push_back(row);
        for (const auto& t : runtime_->taskSnapshots()) {
            if (t.state != bg_task::State::Running) continue;
            view_model::TaskRow row;
            row.tag = "bg#" + std::to_string(t.id);
            row.activity = "working";
            row.detail = t.lastLine.empty() ? t.command : t.lastLine;
            s.tasks.push_back(std::move(row));
        }
        s.todoText = demoTodo_.empty() ? runtime_->copyTodoData().pendingTodo : demoTodo_;
    }

    s.slashRows.clear();
    for (const auto& c : slashRows_)
        s.slashRows.push_back({c.name, c.args, c.desc});
    s.slashOpen = slashOpen_;
    s.slashSelected = slashSelected_;

    s.input.text = active().input;
    s.input.cursor = static_cast<int>(active().input.size());
    // The chip travels in the snapshot so the JSON "composed" line is the string a
    // click would send: the picture and the action cannot disagree.
    s.input.pills = pills_;
    s.input.attachments = attachments_;
    s.input.placeholder =
        showingDaily_ ? "message the daily assistant - Enter sends; its scheduled runs keep going"
                      : "type a message - Enter sends, Shift+Enter starts a new line";

    s.paletteEdit = paletteEdit_;
    fillModalSource(s);
    active().source = std::move(s);
}

// The open modal's rows. Only one is ever filled, so this is a chain, not a block
// of independent checks -- the TUI has the same "one visible modal" rule.
void App::fillModalSource(view_model::Source& s) {
    if (modal_ == "config") {
        s.config.visible = true;
        s.config.title = "Configuration (F2)";
        s.config.hint = "Esc or F2 closes | Save writes the file named above and applies it now | "
                        "max_tokens 1024-65536; effort none/low/high/max; context 0 = auto";
        const auto push = [&](const char* label, const std::string& value, const char* kind) {
            view_model::ConfigField f;
            f.label = label;
            f.value = value;
            f.kind = kind;
            s.config.fields.push_back(std::move(f));
        };
        // Which file this dialog writes, at the top: the dialog and config.toml
        // drifted apart precisely because nothing on screen named the file.
        push("config.toml", form_.cfg.configPath, "note");
        push("API Key", form_.apiKey, "password");
        push("Base URL", form_.baseUrl, "text");
        push("Model", form_.model, "text");
        push("Max Tokens", form_.maxTokens, "number");
        push("Temperature", form_.temperature, "number");
        {
            view_model::ConfigField f;
            f.label = "Effort";
            f.kind = "radio";
            f.options = {"none -- no thinking", "low", "high (official default)", "max"};
            f.index = form_.effortIndex;
            s.config.fields.push_back(std::move(f));
        }
        push("Context Window", form_.contextWindow, "number");
        push("C++ Compiler", form_.cppCompiler, "text");
        push("Python", form_.python, "text");
        push("clang-format", form_.clangFormat, "text");
        push("Snapshot GB", form_.snapGb, "number");
        push("Snapshot days", form_.snapDays, "number");
        push("Theme", form_.theme, "text");
        push("subagent_max_parallel -- global ceiling for fan-out and squads", form_.subagentMax,
             "number");
        {
            view_model::ConfigField f;
            f.label = "osc_status -- report state to the terminal (OSC 7501)";
            f.kind = "check";
            f.checked = form_.osc;
            s.config.fields.push_back(std::move(f));
        }
        {
            view_model::ConfigField f;
            f.label = "subagent_fanout -- let the agent fan out to read-only helpers";
            f.kind = "check";
            f.checked = form_.subagentFanout;
            s.config.fields.push_back(std::move(f));
        }
        {
            view_model::ConfigField f;
            f.label = "desktop_notify -- notify when a turn ends while unfocused";
            f.kind = "check";
            f.checked = form_.notify;
            s.config.fields.push_back(std::move(f));
        }
        {
            view_model::ConfigField f;
            f.label = "desktop_autostart -- start the studio at login";
            f.kind = "check";
            f.checked = form_.autostart;
            s.config.fields.push_back(std::move(f));
        }
        {
            view_model::ConfigField f;
            f.label = "Command approval";
            f.kind = "radio";
            f.options = {"Strict -- everything asks, nothing remembered",
                         "Balanced -- destructive asks, build output runs",
                         "Loose -- only format/partition is refused"};
            f.index = form_.modeIndex;
            s.config.fields.push_back(std::move(f));
        }
        push("remembered", std::to_string(form_.cfg.approvalGrants.size()) + " command(s)", "note");
        push("model_prices",
             std::to_string(form_.cfg.modelPrices.size()) +
                 " entries in [model_prices] -- edit config.toml",
             "note");
        s.config.buttons = {"Save", "Cancel"};
        return;
    }
    if (modal_ == "mcp") {
        s.mcp.visible = true;
        // The rows come from the shell's snapshot: the same six fields the panel paints.
        const std::vector<McpServerState> servers =
            runtime_ ? runtime_->mcpServers() : std::vector<McpServerState>{};
        for (const McpServerState& srv : servers) {
            view_model::McpRow r;
            r.enabled = srv.enabled;
            r.trusted = srv.trusted;
            r.name = srv.name;
            r.protocol = srv.protocol;
            r.state = srv.connState;
            r.tools = static_cast<int>(srv.tools.size());
            s.mcp.rows.push_back(std::move(r));
        }
        if (listSelected_ >= 0 && listSelected_ < static_cast<int>(servers.size())) {
            s.mcp.purpose = servers[static_cast<size_t>(listSelected_)].description;
            s.mcp.error = servers[static_cast<size_t>(listSelected_)].lastError;
        }
        s.mcp.selected = listSelected_;
        s.mcp.hint = busy() ? "busy -- finish the current turn first"
                            : "Enter toggle | R restart | Esc close";
        s.mcp.buttons = {"Restart", "Done"};
        return;
    }
    if (modal_ == "open") {
        s.open.visible = true;
        s.open.title = "Open Session";
        s.open.hint = "Esc close | Up/Down select | Enter open";
        for (const auto& r : listRows_)
            s.open.rows.push_back(r);
        if (s.open.rows.empty()) s.open.rows.push_back("(no sessions)");
        s.open.selected = listSelected_;
        return;
    }
    if (modal_ == "model") {
        s.modelList.visible = true;
        s.modelList.title = "Model";
        s.modelList.hint = "Esc close | Up/Down select | Enter apply";
        s.modelList.rows = modelRows_;
        s.modelList.selected = listSelected_;
        return;
    }
    if (modal_ == "palette") {
        // ONE panel, two layers: the theme cards on top and the colour editor under
        // them. F6 opens it on the cards, F7 opens it on the editor, and neither
        // opens a second dialog (design 03, section 6).
        refreshThemeRows();
        s.themeList.visible = true;
        s.themeList.title = "Visual system";
        s.themeList.hint = "click a card to switch theme";
        s.themeList.rows = themeRows_;
        s.themeList.selected = listSelected_;
        s.themeEditor.visible = true;
        s.themeEditor.title = "Colours";
        for (const auto& f : themeColorFields())
            s.themeEditor.fields.push_back(f.name);
        s.themeEditor.selected = themeField_;
        if (themeField_ >= 0 && themeField_ < static_cast<int>(themeColorFields().size()))
            s.themeEditor.field = themeColorFields()[static_cast<size_t>(themeField_)].name;
        s.themeEditor.hex = themeHex_;
        s.themeEditor.hint = "Esc close | Up/Down field | Enter edit hex";
        s.themeEditor.buttons = {"Apply", "Save", "Close"};
        return;
    }
    if (modal_ == "help") {
        s.help.visible = true;
        s.help.title = "Help (F1)";
        for (const auto& h : help_text::quickHints())
            s.help.rows.push_back({h.key, h.desc});
        s.help.hint = "Enter, Esc or F1 closes";
        s.help.buttons = {"Close"};
        return;
    }
    if (modal_ == "quit") {
        s.quit.visible = true;
        s.quit.title = "Quit proJV?";
        s.quit.body = "The session is saved and the database is closed.";
        s.quit.buttons = {"Cancel", "Quit"};
        return;
    }
    if (modal_ == "welcome") {
        s.welcome.visible = true;
        s.welcome.title = "Welcome to proJV";
        s.welcome.body = "You need a DeepSeek API key to get started.";
        s.welcome.keyLabel = "API Key: ";
        s.welcome.button = "Save & Connect";
        s.welcome.hint = "Commands: /help, /workspace, /compress, /skill";
        return;
    }
    if (modal_ == "approval") {
        s.approval.visible = true;
        s.approval.title = "COMMAND APPROVAL";
        s.approval.intro = "This command deletes or overwrites files:";
        const PendingApproval pending = runtime_ ? runtime_->pendingApproval() : PendingApproval{};
        std::string cmd = pending.command;
        s.approval.command = cmd.empty() ? "(arguments unreadable)" : cmd;
        const auto files = approval_logic::extractDeleteFiles(cmd);
        const size_t shown = std::min<size_t>(files.size(), 10);
        for (size_t i = 0; i < shown; ++i)
            s.approval.targets.push_back(files[i]);
        s.approval.moreTargets = static_cast<int>(files.size() - shown);
        const bool canAlways = approvedAlways();
        s.approval.showAlways = canAlways;
        s.approval.explain =
            canAlways
                ? "ALWAYS remembers this exact command in config.toml; NO drops the whole batch."
                : "strict mode: nothing is remembered; NO drops the whole batch.";
        s.approval.undo =
            (runtime_ && runtime_->snapshotsAvailable())
                ? "[Undo available] the files this turn changes can be restored with /undo"
                : "[Undo unavailable] a deletion here cannot be reverted";
        s.approval.buttons = {"YES -- Execute Once", "ALWAYS -- Allow This Command",
                              "NO -- Cancel"};
    }
}

// ---- input line ----------------------------------------------------------

void App::commitInput(const char* text) {
    if (!text) return;
    // The field is multi-line, so a line break is something the user asked for with
    // Shift+Enter and it stays (the single-line field had to flatten it away). A
    // tab becomes a space -- a tab in a buffer that is sent to a model renders as
    // nothing in the transcript -- a pasted CRLF pair contributes one newline, and
    // an absurd paste is capped, exactly like the TUI's paste_flatten.
    std::string next;
    for (const char* p = text; *p; ++p) {
        if (*p == '\r') continue;
        next.push_back(*p == '\t' ? ' ' : *p);
    }
    if (next.size() > paste_flatten::kMaxFlattenChars) {
        next.resize(paste_flatten::kMaxFlattenChars);
    }
    if (next == active().input) return;
    active().input = std::move(next);
    onInputEdited();
}

void App::onInputEdited() {
    // Only a leading "/" with no separator yet can be a command name. Typing the
    // first character of the arguments ("/wish a...") closes the menu, which is
    // exactly what the user means -- and a newline after the name counts as that
    // separator, or the menu would hang over the composer for good.
    const size_t sp = active().input.find_first_of(" \t\n");
    const bool bare =
        !active().input.empty() && active().input[0] == '/' && sp == std::string::npos;
    if (!bare) {
        slashOpen_ = false;
        return;
    }
    slashRows_ = slash_menu::filter(slashAll_, active().input);
    slashSelected_ = 0;
    slashOpen_ = !slashRows_.empty();
}

void App::slashMove(int delta) {
    const int n = static_cast<int>(slashRows_.size());
    if (n <= 0) return;
    slashSelected_ = (slashSelected_ + delta + n) % n;
}

void App::slashSelect(int index) {
    const int n = static_cast<int>(slashRows_.size());
    if (index < 0 || index >= n) return;
    slashSelected_ = index;
}

void App::slashFill() {
    if (slashSelected_ < 0 || slashSelected_ >= static_cast<int>(slashRows_.size())) return;
    active().input = slash_menu::completion(slashRows_[static_cast<size_t>(slashSelected_)]);
    slashOpen_ = false;
}

void App::slashClose() {
    slashOpen_ = false;
}

// ---- composer chips ------------------------------------------------------

void App::setPill(const std::string& kind, const std::string& target, const std::string& label) {
    pills_.clear();
    if (!label.empty()) {
        // A command chip and attachments are exclusive (design 06, section 4): picking
        // a command empties the attachments and says so instead of dropping them mute.
        if (!attachments_.empty()) {
            attachments_.clear();
            setReceipt(label + "  -  attachments cleared; type the arguments, Enter sends");
        } else {
            setReceipt(label + "  -  type the arguments, Enter sends");
        }
        view_model::Pill p;
        p.kind = kind;
        p.target = target;
        p.label = label;
        pills_.push_back(std::move(p));
    }
}

void App::addDroppedPaths(const std::vector<std::string>& paths) {
    if (paths.empty()) return;
    int added = 0;
    bool visionNote = false;
    std::string problem;
    // The classification/limits live in studio_paths.* (classifyDrop) so the unit
    // tests pin the same rules the drops obey. The context is built once and kept
    // current as paths are added (one pass over N paths, not N passes over N).
    DropContext ctx;
    ctx.hasPill = !pills_.empty();
    ctx.targets.reserve(attachments_.size() + paths.size());
    ctx.isImage.reserve(attachments_.size() + paths.size());
    for (const auto& a : attachments_) {
        ctx.targets.push_back(a.target);
        ctx.isImage.push_back(a.kind == "image");
    }
    for (const std::string& raw : paths) {
        const DropDecision d = classifyDrop(raw, ctx);
        if (d.kind == DropKind::Skip) {
            if (!d.error.empty()) problem = d.error;
            if (ctx.hasPill) break; // the same refusal for every path of the drop
            continue;
        }
        view_model::Pill pill;
        pill.kind = d.kind == DropKind::Image ? "image" : "file";
        pill.target = d.target;
        pill.label = d.label;
        attachments_.push_back(std::move(pill));
        ctx.targets.push_back(d.target);
        ctx.isImage.push_back(d.kind == DropKind::Image);
        ++added;
        // design 06, section 4: a model without vision still takes the capsule --
        // the send is what the engine refuses, and the receipt says so.
        if (d.kind == DropKind::Image && runtime_ && !modelSupportsVision(runtime_->config().model))
            visionNote = true;
    }
    if (!problem.empty())
        setReceipt(problem + (added > 0 ? " (others added)" : ""));
    else if (visionNote)
        setReceipt("note: " + runtime_->config().model +
                   " does not support images -- the engine will reject the send");
    else if (added == 1)
        setReceipt("1 attachment added");
    else if (added > 1)
        setReceipt(std::to_string(added) + " attachments added");
}

void App::removeAttachment(int index) {
    if (index < 0 || index >= static_cast<int>(attachments_.size())) return;
    attachments_.erase(attachments_.begin() + index);
}

void App::openPreview(const std::string& path) {
    if (path.empty()) return;
    previewPath_ = path;
    modal_ = "preview";
}

// ---- voice input (design 06, part 3) -------------------------------------

float App::voiceSeconds() const {
    if (voice_ != VoiceState::Recording) return 0.0f;
    if (voiceStartMs_ < 0) return static_cast<float>(voiceElapsedMs_) / 1000.0f; // demo overlay
    return audio::seconds();
}

void App::voiceJoin() {
    // Window close / shutdown only: ask every in-flight request to stop (curl's
    // progress callback aborts the transfer) and join. Nothing on the normal flow
    // joins a request that is still in flight.
    for (auto& j : voiceJobs_)
        j->cancel.store(true, std::memory_order_release);
    for (auto& j : voiceJobs_)
        if (j->thread.joinable()) j->thread.join();
    voiceJobs_.clear();
}

void App::voiceAppendText(const std::string& text, bool* fellBack) {
    // Append + reload the field, WITHOUT injectPromptText's fixed "sent ... -> prompt"
    // receipt. There is no voice lock, so the user may have switched panes while the
    // request was in flight: the text goes to the pane the recording started in (the
    // Daily view counts as one). Only when that pane is gone does it fall back to the
    // current one -- and then *fellBack tells the caller to say so in the receipt.
    if (text.empty()) return;
    Pane* target = nullptr;
    if (voiceDaily_) {
        target = &dailyView_;
    } else if (voicePane_ >= 0 && voicePane_ < kMaxPanes && slotFilled(voicePane_)) {
        target = panes_[static_cast<size_t>(voicePane_)].get();
    }
    if (!target) {
        target = &active();
        if (fellBack) *fellBack = true;
    }
    target->input = voice::joinInput(target->input, text);
    if (target == &active()) promptReload_ = true;
}

void App::voiceCancel() {
    if (voice_ == VoiceState::Idle) return;
    if (voice_ == VoiceState::Recording) {
        if (voiceStartMs_ >= 0) audio::cancel();
        voice_ = VoiceState::Idle;
        voiceStartMs_ = 0;
        return;
    }
    // Transcribing: the generation moves on and the request is aborted, so the
    // dropped job's result is ignored; voicePoll joins it once it is done.
    voiceGen_.fetch_add(1);
    for (auto& j : voiceJobs_)
        j->cancel.store(true, std::memory_order_release);
    voice_ = VoiceState::Idle;
    setReceipt("voice: cancelled");
}

void App::voiceToggle() {
    // The same mic button is the whole control (no overlay): a second press while
    // recording stops and transcribes; a press while transcribing cancels.
    if (voice_ == VoiceState::Transcribing) {
        voiceCancel();
        return;
    }
    if (voice_ == VoiceState::Recording) {
        std::string wav, err;
        const bool haveWav = voiceStartMs_ < 0 ? false : audio::stop(&wav, &err);
        if (voiceStartMs_ < 0) { // demo recording: go straight to Transcribing
            voice_ = VoiceState::Transcribing;
            return;
        }
        if (!haveWav) {
            voice_ = VoiceState::Idle;
            setReceipt("voice: " + (err.empty() ? std::string("no audio captured") : err));
            return;
        }
        if (wav.size() > audio::kMaxWavBytes) {
            voice_ = VoiceState::Idle;
            setReceipt("voice: the recording is too large (over 8 MiB) -- try a shorter one");
            return;
        }
        const AppConfig cfg = runtime_ ? runtime_->config() : AppConfig{};
        if (cfg.apiKey.empty()) {
            voice_ = VoiceState::Idle;
            setReceipt("voice: set the API key first (config)");
            return;
        }
        // A new job; an older one that is still running (it was cancelled, curl is
        // aborting) finishes on its own and is joined by voicePoll.
        auto job = std::make_shared<VoiceJob>();
        job->gen = voiceGen_.fetch_add(1) + 1;
        auto payload = std::make_shared<std::string>(std::move(wav));
        voice_ = VoiceState::Transcribing;
        job->thread = std::thread([job, cfg, payload]() {
            std::unique_ptr<DeepSeekClient> client(new DeepSeekClient());
            client->setConfig(cfg);
            DeepSeekClient::Transcript tr;
            std::string err;
            const bool ok = client->transcribeAudio(*payload, tr, err, nullptr, &job->cancel);
            job->ok = ok;
            job->text = tr.text;
            job->error = err;
            job->done.store(true, std::memory_order_release);
        });
        voiceJobs_.push_back(std::move(job));
        return;
    }
    // Idle -> Recording: only on an idle pane, with a key, no modal, and a mic.
    // The rule lives in studio_voice.h so the unit test pins the same table.
    voice::Preconditions pre;
    pre.haveRuntime = runtime_ != nullptr;
    pre.busy = runtime_ && runtime_->isBusy();
    pre.modalOpen = modal_ != "none";
    pre.hasKey = runtime_ && !runtime_->config().apiKey.empty();
    pre.available = audio::available();
    const std::string why = voice::startRefusal(pre);
    if (!why.empty()) {
        setReceipt(why);
        return;
    }
    std::string err;
    if (!audio::start(&err)) {
        setReceipt("voice: " + (err.empty() ? std::string("no microphone available") : err));
        return;
    }
    voice_ = VoiceState::Recording;
    voiceDaily_ = showingDaily_; // the transcription goes back to where recording started
    voicePane_ = focusedSlot();  // (Daily is not a slot: voiceDaily_ names it)
    voiceStartMs_ = monotonicMs();
    setReceipt("recording -- press the mic again to stop, or Esc to cancel");
}

void App::voicePoll() {
    if (voice_ == VoiceState::Recording && voiceStartMs_ >= 0 && voice::autoStop(audio::seconds()))
        voiceToggle(); // 120 s ceiling: stop and transcribe
    if (voice_ == VoiceState::Transcribing) {
        const unsigned gen = voiceGen_.load();
        VoiceJob* finished = nullptr;
        for (auto& j : voiceJobs_)
            if (j->gen == gen && j->done.load(std::memory_order_acquire)) {
                finished = j.get();
                break;
            }
        if (finished && voice::acceptsResult(voice_, finished->gen, gen)) {
            const bool ok = finished->ok;
            const std::string text = finished->text;
            const std::string error = finished->error;
            voice_ = VoiceState::Idle;
            if (!ok) {
                setReceipt("voice: " + (error.empty() ? std::string("recognition failed") : error));
            } else if (text.empty()) {
                setReceipt("voice: no speech recognized");
            } else {
                bool fellBack = false;
                voiceAppendText(text, &fellBack);
                setReceipt(fellBack ? "voice: " + std::to_string(text.size()) +
                                          " chars added to the current pane (the pane it started "
                                          "in was closed)"
                                    : "voice: " + std::to_string(text.size()) +
                                          " chars added to the prompt");
            }
        }
    }
    // A job whose result was consumed or dropped (cancelled) is joined here; done
    // jobs are already finished, so the join never blocks the UI on the network.
    for (auto it = voiceJobs_.begin(); it != voiceJobs_.end();) {
        VoiceJob& j = **it;
        if (!j.done.load(std::memory_order_acquire)) {
            ++it;
            continue;
        }
        if (j.thread.joinable()) j.thread.join();
        it = voiceJobs_.erase(it);
    }
}

void App::demoVoice(const std::string& mode) {
    voiceGen_.fetch_add(1);
    if (mode == "transcribing") {
        voice_ = VoiceState::Transcribing;
        voiceStartMs_ = 0;
    } else {
        voice_ = VoiceState::Recording;
        voiceStartMs_ = -1; // demo: frozen timer, no device
        voiceElapsedMs_ = 7000;
    }
}

void App::toggleInsert() {
    if (insertOpen_) {
        insertOpen_ = false;
        return;
    }
    insertRows_.clear();
    // Squads: everything in the "/" table that is not a compiled-in command. The
    // table already read each config.json once at start-up, so this is a filter, not
    // a second scan of the disk.
    const std::vector<help_text::CmdHint> builtin = slash_menu::builtins();
    for (const auto& c : slashAll_) {
        bool isBuiltin = false;
        for (const auto& b : builtin)
            if (b.name == c.name) isBuiltin = true;
        if (isBuiltin) continue;
        std::string name = c.name;
        if (!name.empty() && name[0] == '/') name.erase(0, 1);
        insertRows_.push_back({"squad", name, c.desc});
    }
    // Skills: the market skills this session scanned at start-up.
    if (runtime_) {
        for (const auto& d : runtime_->skillDocs())
            insertRows_.push_back({"skill", d.name, d.description});
    }
    insertOpen_ = true;
}

void App::insertChoose(int index) {
    if (index < 0 || index >= static_cast<int>(insertRows_.size())) return;
    const InsertRow& row = insertRows_[static_cast<size_t>(index)];
    setPill(row.kind, row.name,
            row.kind == "skill" ? "[skill: " + row.name + "]" : "[" + row.name + "]");
    insertOpen_ = false;
}

std::vector<App::WishRow> App::wishRows() const {
    std::vector<WishRow> out;
    if (!runtime_) {
        out.push_back({"state", "no agent yet"});
        return out;
    }
    const WishView w = runtime_->wish();
    out.push_back({"state", w.active ? (w.blocked ? "blocked" : "running") : "idle"});
    out.push_back({"objective", w.objective.empty() ? "(none)" : w.objective});
    out.push_back({"pass", std::to_string(w.passes)});
    out.push_back({"idle rounds", std::to_string(w.idleRounds)});
    out.push_back({"decisions", std::to_string(w.decisions)});
    if (w.blocked && !w.blockReason.empty()) out.push_back({"blocked because", w.blockReason});
    return out;
}

// ---- modals --------------------------------------------------------------

void App::openModal(const std::string& name) {
    previewPath_.clear(); // another modal replaces the image preview (if it was open)
    if (name == "config") {
        openConfigModal();
        return;
    }
    if (name == "welcome") {
        openWelcomeModal();
        return;
    }
    if (name == "approval") {
        openApprovalModal();
        return;
    }
    if (name == "mcp") {
        openMcpModal();
        return;
    }
    if (name == "open") {
        openOpenModal();
        return;
    }
    if (name == "model") {
        openModelModal();
        return;
    }
    if (name == "theme") {
        openThemeModal();
        return;
    }
    if (name == "theme_editor") {
        openThemeEditorModal();
        return;
    }
    if (name == "help") {
        openHelpModal();
        return;
    }
    modal_ = name;
}

void App::openConfigModal() {
    if (!runtime_) return;
    form_.cfg = runtime_->config();
    form_.apiKey = form_.cfg.apiKey;
    form_.baseUrl = form_.cfg.baseUrl;
    form_.model = form_.cfg.model;
    form_.maxTokens = std::to_string(form_.cfg.maxTokens);
    form_.temperature =
        form_.cfg.temperature < 0.0001 ? "0" : std::to_string(form_.cfg.temperature);
    form_.contextWindow = std::to_string(form_.cfg.contextWindow);
    form_.cppCompiler = form_.cfg.cppCompilerPath;
    form_.python = form_.cfg.pythonPath;
    form_.clangFormat = form_.cfg.clangFormatPath;
    form_.snapGb = std::to_string(form_.cfg.snapshotsMaxWorkspaceGb);
    form_.snapDays = std::to_string(form_.cfg.snapshotsKeepDays);
    form_.theme = form_.cfg.themeName;
    form_.modeIndex = static_cast<int>(form_.cfg.approvalMode);
    form_.osc = form_.cfg.oscStatus;
    form_.subagentFanout = form_.cfg.subagentFanout;
    form_.subagentMaxParallel = form_.cfg.subagentMaxParallel;
    form_.subagentMax = std::to_string(form_.cfg.subagentMaxParallel);
    form_.notify = form_.cfg.desktopNotify;
    // The login entry is the truth, not the config file: a user who removed it by
    // hand must see the box go off, and saving then corrects config.toml.
    form_.autostart = autostartEnabled();
    std::string curEffort = normalizeReasoningEffort(form_.cfg.reasoningEffort);
    if (curEffort.empty()) curEffort = kReasoningEffortOfficialDefault();
    const auto& values = kEffortValues();
    int idx = 2;
    for (size_t i = 0; i < values.size(); ++i) {
        if (values[i] == curEffort) idx = static_cast<int>(i);
    }
    form_.effortIndex = idx;
    modal_ = "config";
}

void App::saveConfigFromForm() {
    if (!runtime_) return;
    // Saving rewrites config and the tool table under the worker, so it waits for the
    // turn to end. Unlike the TUI dialog, this closes anyway -- the form is still on
    // screen behind it and can be reopened when the turn ends.
    if (busy()) {
        setReceipt(view_model::busyRefusal());
        return;
    }
    AppConfig next = form_.cfg;
    // Clamp exactly where config.cpp clamps on load: the file and the UI must
    // never disagree about what a legal value is.
    next.apiKey = form_.apiKey;
    next.baseUrl = form_.baseUrl;
    next.model = form_.model;
    next.maxTokens =
        std::clamp(intOr(form_.maxTokens, next.maxTokens), kMinOutputTokens, kMaxOutputTokens);
    next.temperature = std::clamp(doubleOr(form_.temperature, next.temperature), 0.0, 2.0);
    next.reasoningEffort =
        kEffortValues()[static_cast<size_t>(std::clamp(form_.effortIndex, 0, 3))];
    const int cw = intOr(form_.contextWindow, static_cast<int>(next.contextWindow));
    next.contextWindow = cw < 0 ? 0 : static_cast<size_t>(cw);
    next.cppCompilerPath = form_.cppCompiler;
    next.pythonPath = form_.python;
    next.clangFormatPath = form_.clangFormat;
    next.snapshotsMaxWorkspaceGb = std::max(0, intOr(form_.snapGb, next.snapshotsMaxWorkspaceGb));
    next.snapshotsKeepDays = std::max(1, intOr(form_.snapDays, next.snapshotsKeepDays));
    next.themeName = form_.theme;
    next.approvalMode = static_cast<ApprovalMode>(std::clamp(form_.modeIndex, 0, 2));
    next.oscStatus = form_.osc;
    next.subagentFanout = form_.subagentFanout;
    next.subagentMaxParallel = std::max(1, intOr(form_.subagentMax, next.subagentMaxParallel));
    next.desktopNotify = form_.notify;
    const std::string previousTheme = form_.cfg.themeName;
    if (form_.autostart != form_.cfg.desktopAutostart) {
        // Write (or REMOVE) the login entry the moment the user saves, so turning
        // it off never leaves a stale entry behind. A refusal is reported, not
        // fatal: the rest of the config still saves.
        std::string err;
        if (!setAutostart(form_.autostart, &err))
            setReceipt("autostart: " + err);
        else
            next.desktopAutostart = form_.autostart;
    }
    runtime_->saveFullConfig(next);
    // The theme is the one row whose effect is not a runtime field: switch it here,
    // or saving F2 would look like it did nothing until the next launch.
    if (form_.theme != previousTheme && !form_.theme.empty()) applyTheme(form_.theme);
    closeModal();
}

void App::clearGrants() {
    form_.cfg.approvalGrants.clear();
    if (runtime_) runtime_->clearGrants();
}

void App::openWelcomeModal() {
    form_.apiKey.clear();
    modal_ = "welcome";
}

void App::openApprovalModal() {
    modal_ = "approval";
}

void App::openMcpModal() {
    listSelected_ = 0;
    modal_ = "mcp";
}

void App::openOpenModal() {
    listSelected_ = 0;
    // ONE directory scan fills both: the paths Enter needs and the rows the list
    // draws. Doing it per frame would open every database on every repaint.
    listPaths_.clear();
    listRows_.clear();
    for (const auto& info : sessionInfos()) {
        listPaths_.push_back(info.path);
        listRows_.push_back(view_model::formatSessionRow(info));
    }
    modal_ = "open";
}

void App::openModelModal() {
    refreshModels(); // F10 asks the API again, exactly like the TUI does
    refreshModelRows();
    listSelected_ = 0;
    for (size_t i = 0; i < modelRows_.size(); ++i) {
        if (runtime_ && modelRows_[i] == runtime_->config().model)
            listSelected_ = static_cast<int>(i);
    }
    modal_ = "model";
}

void App::openThemeModal() {
    paletteEdit_ = false;
    refreshThemeRows();
    listSelected_ = 0;
    for (size_t i = 0; i < themeRows_.size(); ++i) {
        if (themeRows_[i] == ThemeManager::instance().current().name)
            listSelected_ = static_cast<int>(i);
    }
    modal_ = "palette";
}

void App::openThemeEditorModal() {
    themeField_ = 0;
    themeHex_ = ThemeManager::instance().current().*(themeColorFields()[0].member);
    refreshThemeRows();
    // The same panel, one layer down: "pick a theme, then adjust it" is one idea
    // with two steps, so it is one entry (design 03, section 6).
    modal_ = "palette";
    paletteEdit_ = true;
}

void App::openHelpModal() {
    modal_ = "help";
}

// ---- lists ---------------------------------------------------------------

void App::refreshModelRows() {
    modelRows_.clear();
    if (runtime_) {
        auto models = runtime_->getAvailableModels();
        for (const auto& m : models)
            modelRows_.push_back(m.id);
        if (modelRows_.empty()) {
            if (runtime_->modelsLoading())
                modelRows_.push_back("(loading models...)");
            else {
                modelRows_.push_back("deepseek-flash");
                modelRows_.push_back("deepseek-v4-pro");
            }
        }
    }
}

void App::refreshThemeRows() {
    themeRows_.clear();
    themeRows_.push_back(ThemeManager::builtinName0);
    themeRows_.push_back(ThemeManager::builtinName1);
    for (const auto& n : ThemeManager::instance().installedNames()) {
        if (n != ThemeManager::builtinName0 && n != ThemeManager::builtinName1)
            themeRows_.push_back(n);
    }
}

std::vector<SessionInfo> App::sessionInfos() const {
    return runtime_ ? runtime_->listSessions() : std::vector<SessionInfo>{};
}

void App::listMove(int delta) {
    const int count =
        modal_ == "open"      ? static_cast<int>(listPaths_.size())
        : modal_ == "model"   ? static_cast<int>(modelRows_.size())
        : modal_ == "palette" ? static_cast<int>(themeRows_.size())
        : modal_ == "mcp"
            ? [&] { return runtime_ ? static_cast<int>(runtime_->mcpServers().size()) : 0; }()
            : 0;
    if (modal_ == "palette" && paletteEdit_) {
        const int n = static_cast<int>(themeColorFields().size());
        if (n > 0) themeSelect((themeField_ + delta + n) % n);
        return;
    }
    if (count <= 0) return;
    listSelected_ = (listSelected_ + delta + count) % count;
}

void App::listActivate() {
    if (modal_ == "open") {
        // Opening a session cancels the turn and closes the database: browse the list,
        // but refuse the switch while busy.
        if (busy()) {
            setReceipt(view_model::busyRefusal());
            closeModal();
            return;
        }
        const auto paths = runtime_ ? runtime_->listSessions() : std::vector<SessionInfo>{};
        if (listSelected_ >= 0 && listSelected_ < static_cast<int>(listPaths_.size()))
            switchToDialog(listPaths_[static_cast<size_t>(listSelected_)]);
        closeModal();
        return;
    }
    if (modal_ == "model") {
        if (busy()) {
            setReceipt(view_model::busyRefusal());
            closeModal();
            return;
        }
        if (listSelected_ >= 0 && listSelected_ < static_cast<int>(modelRows_.size()) &&
            modelRows_[static_cast<size_t>(listSelected_)] != "(loading models...)")
            setModel(modelRows_[static_cast<size_t>(listSelected_)]);
        closeModal();
        return;
    }
    if (modal_ == "palette") {
        // Enter on the cards picks the theme; Enter in the editor applies the colour.
        // The two layers share one dialog, so its primary key follows the layer.
        if (paletteEdit_)
            themeApply();
        else if (listSelected_ >= 0 && listSelected_ < static_cast<int>(themeRows_.size()))
            palettePick(listSelected_);
        return;
    }
    if (modal_ == "mcp") {
        if (busy() || !runtime_) return;
        const std::vector<McpServerState> servers = runtime_->mcpServers();
        if (listSelected_ < 0 || listSelected_ >= static_cast<int>(servers.size())) return;
        const McpServerState& row = servers[static_cast<size_t>(listSelected_)];
        setMcpEnabled(row.name, !row.enabled);
    }
}

// ---- theme ---------------------------------------------------------------

void App::themeSelect(int index) {
    if (index < 0 || index >= static_cast<int>(themeColorFields().size())) return;
    // Commit the buffer of the field being left before loading the next one.
    if (themeField_ >= 0 && themeField_ < static_cast<int>(themeColorFields().size()))
        ThemeManager::instance().current();
    themeField_ = index;
    themeHex_ =
        ThemeManager::instance().current().*(themeColorFields()[static_cast<size_t>(index)].member);
}

void App::themeApply() {
    ThemeColors tc = ThemeManager::instance().current();
    if (themeField_ >= 0 && themeField_ < static_cast<int>(themeColorFields().size()))
        tc.*(themeColorFields()[static_cast<size_t>(themeField_)].member) = themeHex_;
    ThemeManager::instance().applyCustom(tc);
    themeStatus_ = "theme: custom";
}

void App::themeSave() {
    themeApply();
    if (ThemeManager::instance().exportToFile(ThemeManager::instance().current().name))
        themeStatus_ = "theme saved: " + ThemeManager::instance().current().name;
    else
        themeStatus_ = "theme save failed";
}

void App::palettePick(int index) {
    if (index < 0 || index >= static_cast<int>(themeRows_.size())) return;
    // The ring around a card is drawn from `listSelected_`, so a click that applies a
    // theme must move the selection too -- otherwise the panel rings the theme you
    // left while showing the colours of the one you chose.
    listSelected_ = index;
    applyTheme(themeRows_[static_cast<size_t>(index)]);
    // Picking a theme is step one of editing it: drop into its colours, with the hex
    // re-read from the theme that is now active.
    paletteEdit_ = true;
    themeSelect(themeField_);
}

void App::applyTheme(const std::string& name) {
    // Animated: a theme is a whole window repaint, and an instant one reads as a
    // flicker (reported). 12 display frames is about 0.4 s at the window's 30 fps --
    // long enough to follow the change, short enough not to feel like a transition.
    if (ThemeManager::instance().animateTo(name, 12)) themeStatus_ = "theme: " + name;
}

// ---- actions -------------------------------------------------------------

void App::send() {
    if (!runtime_) return;
    // The chip, if any, becomes the command prefix and the typed text the argument
    // (design 03, 5.3): "/monica look at this", "/skill pdf-extract page 3". One
    // string leaves here, exactly as before -- the event stream, the command parser
    // and the runtime never learn that a chip existed.
    view_model::InputView in;
    in.text = active().input;
    in.pills = pills_;
    in.attachments = attachments_;
    const std::string text = view_model::composeInput(in);
    if (text.empty()) return;
    active().input.clear();
    pills_.clear();
    attachments_.clear();
    insertOpen_ = false;
    slashOpen_ = false;
    // (the follow latch is the reader's: send/newChat no longer move the view)
    if (runtime_->submit(text)) runtime_->startAsync();
}

void App::cancelTurn() {
    if (runtime_) runtime_->cancel();
}

void App::approveTool(int action) {
    if (runtime_) runtime_->approveTool(action);
    closeModal();
}

bool App::approvedAlways() const {
    return runtime_ && runtime_->canAlways();
}

void App::newChat() {
    if (!runtime_) return;
    runtime_->newChat();
    clearBubbleRefsCache(); // the old transcript's rows are gone
    // A new chat has no database until the first submit creates one lazily, so the
    // manifest row is cleared now and the real path is written on the next TurnStart.
    if (!showingDaily_ && slotFilled(active_)) {
        Pane& pane = *panes_[static_cast<size_t>(active_)];
        pane.sessionPath.clear();
        pane.sessionTitle.clear();
        refreshPaneTitles();
        saveManifest();
    }
    // (the follow latch is the reader's: send/newChat no longer move the view)
}

void App::switchPromptNext() {
    if (!runtime_) return;
    if (busy()) {
        setReceipt(view_model::busyRefusal());
        return;
    }
    const int n = static_cast<int>(runtime_->promptFiles().size());
    if (n > 0) runtime_->switchPrompt((runtime_->activePromptIndex() + 1) % n);
}

void App::switchPrompt(int index) {
    if (runtime_) runtime_->switchPrompt(index);
}

void App::setModel(const std::string& id) {
    if (runtime_) runtime_->setModel(id);
}

void App::switchToDialog(const std::string& dbPath) {
    if (!runtime_) return;
    runtime_->switchToDialog(dbPath);
    clearBubbleRefsCache(); // another session's transcript
    // The caller is holding the path it is opening (the Open dialog, or the manifest
    // restore): record it and its title right away, so the manifest never names a
    // session the pane is not actually on.
    if (!showingDaily_ && slotFilled(active_)) {
        Pane& pane = *panes_[static_cast<size_t>(active_)];
        pane.sessionPath = dbPath;
        pane.sessionTitle = readSessionTitle(dbPath);
        refreshPaneTitles();
        saveManifest();
    }
    // (the follow latch is the reader's: send/newChat no longer move the view)
}

void App::saveApiKey() {
    if (!runtime_ || form_.apiKey.empty()) return;
    runtime_->saveApiKeyAndConnect(form_.apiKey);
    closeModal();
}

void App::setMcpEnabled(const std::string& name, bool on) {
    if (!runtime_) return;
    refuseIfBusy(&themeStatus_);
    if (busy()) return;
    runtime_->setMcpEnabled(name, on);
}

void App::restartMcp(const std::string& name) {
    if (!runtime_) return;
    if (busy()) {
        setReceipt(view_model::busyRefusal());
        return;
    }
    runtime_->restartMcp(name);
}

void App::refreshModels() {
    if (runtime_) runtime_->refreshModels();
}

void App::toggleReasoning() {
    reasoningExpanded_ = !reasoningExpanded_;
}

void App::toggleDock() {
    dock_ = !dock_;
}

void App::scrollChat(int rows) {
    active().scrollRequest += rows;
    active().followBottom = false;
}

int App::takeScrollRequest() {
    const int n = active().scrollRequest;
    active().scrollRequest = 0;
    return n;
}

bool App::followEnabled() const {
    return active().followBottom;
}

void App::refuseIfBusy(std::string* why) const {
    // The shared sentence, not a second wording: a reader who sees a refusal in the
    // terminal and one in the window must not think they are different conditions.
    if (busy() && why) *why = view_model::busyRefusal();
}

// ---- the key map (docs/*/user-guide/08-reference.md, key for key) --------

bool App::handleKey(GKey key) {
    if (key != GKey::None) ++debugKeys_;
    const bool anyModal = modal_ != "none";
    if (anyModal) {
        // The TUI's dialogs catch only their own close keys; everything else stays
        // with the dialog. Esc on the approval dialog decides nothing on purpose:
        // a destructive command needs a real answer, not a stray key.
        if (key == GKey::Escape) {
            if (modal_ == "welcome") {
                requestExit(); // no API key, no app: the only way out is Esc
                return true;
            }
            if (modal_ == "approval") return true;
            closeModal();
            return true;
        }
        if (modal_ == "config" && key == GKey::F2) {
            closeModal();
            return true;
        }
        if (modal_ == "help" && key == GKey::F1) {
            closeModal();
            return true;
        }
        if (key == GKey::Up) {
            listMove(-1);
            return true;
        }
        if (key == GKey::Down) {
            listMove(1);
            return true;
        }
        return false;
    }

    switch (key) {
    // Sessions are the chat area's other inhabitant. While the daily view is on
    // screen, the keys that only make sense for a session (new chat, open a saved
    // one, switch role) say so instead of quietly acting on the daily session: its
    // transcript is a day's scheduled work, not something a stray key should reset.
    case GKey::F3:
    case GKey::F4:
    case GKey::Tab:
        if (showingDaily_) {
            setReceipt(key == GKey::F4
                           ? "+ New starts a session; Daily keeps its own schedule"
                           : "Daily runs on its own schedule -- + New starts a session");
            return true;
        }
        break;
    default:
        break;
    }

    switch (key) {
    case GKey::F1:
        openHelpModal();
        return true;
    case GKey::F2:
        openConfigModal();
        return true;
    case GKey::F3:
        // New chat cancels the turn and closes the database, so it waits for the turn
        // to end. This is the ONE guard point -- the header button calls handleKey too
        // (studio_ui.cpp), so the button and the key cannot disagree.
        if (busy()) {
            setReceipt(view_model::busyRefusal());
            return true;
        }
        newChat();
        return true;
    case GKey::F4:
        openOpenModal();
        return true;
    case GKey::F5:
        openMcpModal();
        return true;
    case GKey::F6:
        openThemeModal();
        return true;
    case GKey::F7:
        openThemeEditorModal();
        return true;
    case GKey::F8:
        toggleReasoning();
        return true;
    case GKey::F9:
        toggleDock();
        return true;
    case GKey::F10:
        openModelModal();
        return true;
    case GKey::Tab:
        switchPromptNext();
        return true;
    case GKey::Escape:
        // A live voice flow cancels first (there is no overlay to click any more).
        if (voice_ != VoiceState::Idle) {
            voiceCancel();
            return true;
        }
        // Three meanings, decided by state rather than by a modifier key: a
        // running turn is cancelled, a typed line is cleared, and an idle empty
        // prompt asks before closing the app.
        if (slashOpen_) {
            slashClose();
        } else if (busy()) {
            cancelTurn();
        } else if (!active().input.empty()) {
            active().input.clear();
            slashOpen_ = false;
        } else {
            openModal("quit");
        }
        return true;
    case GKey::Up:
        if (slashOpen_) {
            slashMove(-1);
            return true;
        }
        // A prompt taller than one row owns its arrow keys: inside a multiline
        // field Up/Down move the caret, and scrolling the chat at the same time
        // would move two things with one key. Single-row prompts keep the TUI's
        // meaning (the arrow scrolls the transcript).
        if (promptRows_ > 1) return false;
        scrollChat(1);
        return true;
    case GKey::Down:
        if (slashOpen_) {
            slashMove(1);
            return true;
        }
        if (promptRows_ > 1) return false;
        scrollChat(-1);
        return true;
    case GKey::PageUp:
        if (promptRows_ > 1) return false;
        scrollChat(10);
        return true;
    case GKey::PageDown:
        if (promptRows_ > 1) return false;
        scrollChat(-10);
        return true;
    case GKey::None:
    default:
        return false;
    }
}

// ---- config form buffers -------------------------------------------------

std::string* App::configBufferFor(const std::string& label) {
    // By label, not by row index: the note row at the top of the dialog shifted every
    // numeric mapping by one, so for a while the "API Key" row edited the base URL.
    // A label is what the user sees and what the row dispatch below keys on.
    static const struct {
        const char* label;
        std::string ConfigForm::*field;
    } kTextRows[] = {
        {"API Key", &ConfigForm::apiKey},
        {"Base URL", &ConfigForm::baseUrl},
        {"Model", &ConfigForm::model},
        {"Max Tokens", &ConfigForm::maxTokens},
        {"Temperature", &ConfigForm::temperature},
        {"Context Window", &ConfigForm::contextWindow},
        {"C++ Compiler", &ConfigForm::cppCompiler},
        {"Python", &ConfigForm::python},
        {"clang-format", &ConfigForm::clangFormat},
        {"Snapshot GB", &ConfigForm::snapGb},
        {"Snapshot days", &ConfigForm::snapDays},
        {"Theme", &ConfigForm::theme},
        {"subagent_max_parallel -- global ceiling for fan-out and squads",
         &ConfigForm::subagentMax},
    };
    for (const auto& row : kTextRows)
        if (label == row.label) return &(form_.*row.field);
    return nullptr;
}

// ---- panes: projection, receipts, injection, sampling --------------------

// One message -> its bubbles, plus the key of each. The key is "<msgId>:<k>",
// msg.id being the database row and k the bubble's position inside THAT message's
// derivation: both survive every streaming append and the oldest-200 trim, which
// a row index does not. A message that is not persisted yet (a notice, id 0) gets
// a per-pane counter instead -- it is appended at the tail and never re-ordered.
void App::appendDerived(Pane& pane, const Message& msg) {
    auto derived = bubble_model::deriveBubbles(msg, pane.knownSpeakers);
    const std::string base =
        msg.id > 0 ? ("m" + std::to_string(msg.id)) : ("n" + std::to_string(++pane.keySeq));
    for (size_t k = 0; k < derived.size(); ++k) {
        pane.chatKeys.push_back(base + ":" + std::to_string(k));
        pane.chat.push_back(std::move(derived[k]));
    }
    if (msg.id > pane.lastMessageId) pane.lastMessageId = msg.id;
    // A bubble was appended: that is the moment to decide whether the view should
    // follow (drawChat checks the distance and whether the reader is moving). Only
    // for the pane on screen -- a background pane's growth must not move this one.
    // Content does NOT touch the follow latch: only the reader does (see App::followEnabled).
}

void App::refreshChat(Pane& pane) {
    if (!pane.rt || pane.state.load() != Pane::State::Ready) return;
    pane.chat.clear();
    pane.chatKeys.clear();
    pane.lastMessageId = 0;
    harvestSpeakers(pane);
    auto msgs = pane.rt->messagesSince(0);
    for (const auto& msg : msgs)
        appendDerived(pane, msg);
}

void App::toggleRowCollapsed(const std::string& key) {
    if (key.empty()) return;
    const auto it = expandedKeys_.find(key);
    if (it == expandedKeys_.end())
        expandedKeys_.insert(key);
    else
        expandedKeys_.erase(it);
}

// A fixed transcript for --demo-chat. It is appended through the SAME path a live
// session uses (appendDerived -> deriveBubbles -> view_model::build), so what a
// screenshot shows is the real derivation, not a mock of it. Five turns, one file
// write with a diff, a long shell result and one failed call.
void App::loadDemoChat() {
    Pane& pane = active();
    demoBusy_ = true; // so the spinner and the running state are on screen
    pane.chat.clear();
    pane.chatKeys.clear();
    pane.lastMessageId = 0;

    int64_t id = 0;
    auto push = [&](Message m) {
        m.id = ++id;
        appendDerived(pane, m);
    };
    auto user = [&](std::string text) { push(Message::User(std::move(text))); };
    auto say = [&](std::string text) { push(Message::Assistant(std::move(text))); };
    auto call = [&](int index, const std::string& name, const std::string& argKey,
                    const std::string& argValue, const std::string& text = std::string()) {
        Message m = Message::Assistant(text);
        ToolCall tc;
        tc.id = "call_" + std::to_string(index);
        tc.name = name;
        tc.arguments = "{\"" + argKey + "\":\"" + argValue + "\"}";
        tc.index = index;
        m.toolCalls.push_back(std::move(tc));
        push(std::move(m));
    };
    auto result = [&](const std::string& name, const std::string& content, const std::string& diff,
                      bool failed) {
        Message m = Message::Tool("call_" + name, name, content, failed);
        m.diff = diff;
        // A real ToolResult carries the wall time the agent measured around the
        // registry call; the demo values are in the same range as the real ones.
        m.durationMs = name == "read_file"    ? 850
                       : name == "grep_files" ? 240
                       : name == "write_file" ? 1400
                       : name == "exec_shell" ? 12400
                                              : 780;
        push(std::move(m));
    };

    user("把 studio 聊天区的工具调用折叠成一行，点开再看完整结果。");
    say("先看合并循环和卡片的绘制位置，确认改动落在哪一层。");
    {
        // A user message with an attached image: the bubble shows the thumbnail and
        // drops the trailing "[Image] name" line (design 06, 2.2). Written under the
        // temp dir like --demo-attachments.
        std::error_code iec;
        std::filesystem::path idir = std::filesystem::temp_directory_path(iec);
        if (iec) idir = std::filesystem::current_path(iec);
        idir /= "projv_studio_demo";
        std::filesystem::create_directories(idir, iec);
        std::vector<unsigned char> rgb(96u * 64u * 3u);
        for (int yy = 0; yy < 64; ++yy)
            for (int xx = 0; xx < 96; ++xx) {
                unsigned char* p =
                    &rgb[(static_cast<size_t>(yy) * 96u + static_cast<size_t>(xx)) * 3u];
                p[0] = static_cast<unsigned char>(30 + xx * 2);
                p[1] = static_cast<unsigned char>(60 + yy * 3);
                p[2] = static_cast<unsigned char>(140 + xx + yy);
            }
        const std::string imgPath = (idir / "demo_bubble.png").generic_string();
        writePng(imgPath, 96, 64, rgb.data());
        Message m = Message::User("这张图里是什么？");
        ImageAttachment att;
        att.path = imgPath;
        m.images.push_back(std::move(att));
        push(std::move(m));
        say("一张由渐变色块拼出的小图：左上是偏红的暖色，右下偏蓝。");
    }
    call(1, "read_file", "path", "src/core/view_model.cpp");
    {
        std::string body;
        for (int i = 0; i < 30; ++i)
            body += "  // line " + std::to_string(i + 250) + "\n";
        result("read_file", body, "", false);
    }
    call(2, "grep_files", "pattern", "tool_result");
    result("grep_files",
           "D:\\ws\\proJV\\src\\core\\view_model.cpp:311: } else if (b.role == \"tool_call\") {\n"
           "D:\\ws\\proJV\\src\\core\\view_model.cpp:318: while (i + 1 < total && ...)\n"
           "D:\\ws\\proJV\\src\\tui\\chat_view.cpp:224: while (i + 1 < total && ...)\n",
           "", false);
    say("合并循环只有一个落点：`view_model.cpp:318`。diff "
        "会让这个循环提前退出，所以同一次回合里第二个结果会掉出来变成独立卡片。"
        "构建脚本在 D:\\ws\\proJV\\CMakeLists.txt（裸路径应出现引用胶囊，反引号里的不出现）。");

    user("把它做出来，然后发我看效果。");
    say("先加结构字段，再把 diff 吸进工具行，最后加点击。");
    call(3, "write_file", "path", "src/core/view_model.cpp");
    result("write_file", "Wrote 421 lines to src/core/view_model.cpp",
           "--- a/src/core/view_model.cpp\n"
           "+++ b/src/core/view_model.cpp\n"
           "@@ -310,5 +318,7 @@\n"
           "     row.kind = \"tool\";\n"
           "-    while (i + 1 < total && bubbles[i + 1].role == \"tool_result\") {\n"
           "-        results += bubbles[i + 1].content;\n"
           "+    while (i + 1 < total) {\n"
           "+        const auto& next = bubbles[i + 1];\n"
           "+        if (next.role == \"tool_result\" || next.role == \"diff\") {\n"
           "+            merge(next);\n"
           "+        } else {\n"
           "+            break;\n"
           "+        }\n",
           false);
    call(4, "exec_shell", "command", "cmake --build build --config Release");
    {
        std::string out;
        for (int i = 0; i < 40; ++i)
            out += "view_model.cpp.obj : warning C4996 deprecated function " + std::to_string(i) +
                   "\n";
        out += "proJV_lib.lib -> build/Release/proJV_lib.lib\n";
        out += "Build succeeded.\n";
        result("exec_shell", out, "", false);
    }
    call(5, "format_file", "path", "src/core/view_model.cpp");
    result("format_file", "path outside the workspace: src/core/view_model.cpp", "", true);
    call(6, "format_file", "path", "find . -name view_model.cpp");
    result("format_file", "formatted src/core/view_model.cpp (3 lines changed)", "", false);
    // One squad run: three roles, two rounds, one dissent. The run id is what a
    // real SquadRunner stamps on every message it writes, and the names have to be
    // in knownSpeakers or the bubble model (rightly) refuses to read "**[X]**" as
    // a role rather than as bold markdown.
    pane.knownSpeakers.insert("Analyst");
    pane.knownSpeakers.insert("Critic");
    pane.knownSpeakers.insert("Writer");
    const std::string run = "squad-1761226800000";
    auto roleMsg = [&](const std::string& role, const std::string& kind, const std::string& text) {
        Message m =
            Message::Assistant("**[" + role + (kind == "vote" ? " vote" : "") + "]** " + text);
        m.squadRunId = run;
        push(std::move(m));
    };
    roleMsg("Analyst", "message",
            "拆成两层：推导负责合并与折叠状态，前端只负责画和收点击。\n\n"
            "- 合并循环顺带吸收 diff\n"
            "- 折叠 key 由 msg.id 派生，不用行号");
    roleMsg("Analyst", "message", "第二轮补充：`extraFull` 必须存正文，否则展开没有内容可看。");
    roleMsg("Critic", "message",
            "反对同批改 TUI：`chat_view.cpp:224` 和 `view_model.cpp` 是两份独立循环，"
            "一次验收覆盖两个呈现层，出问题分不清是谁的。");
    roleMsg("Critic", "vote", "DISSENT: 这一批不要动 TUI。");
    roleMsg("Writer", "message",
            "验收写成可数的：一屏 4 个回合、折叠行看得出 ok/failed 与改动量、展开不缺行。");

    say("链接通过。折叠默认打开：一屏能看到 4-5 个完整回合，点标题行展开完整结果和 diff。");
    // (the follow latch is the reader's)
}

void App::demoTodo() {
    demoTodo_ = "- [x] read docs/archive/03_GUI_IMPROVE.md\n"
                "- [*] port the rail beside the transcript\n"
                "- [ ] measure the composer split at 200% DPI\n"
                "- take a screenshot of the dock\n";
}

void App::demoTask() {
    demoTaskRows_.clear();
    view_model::TaskRow a;
    a.tag = "bg#1";
    a.activity = "working";
    a.detail = "cargo test --release — running 180 tests, 42 done";
    demoTaskRows_.push_back(a);
    view_model::TaskRow b;
    b.tag = "bg#2";
    b.activity = "working";
    b.detail = "npm run build — bundling 1284 modules";
    demoTaskRows_.push_back(b);
}

// --demo-sleep: the slot table with sleeping cards, and NOTHING behind them. No
// runner, no runtime, no database, no manifest -- the cards read "Sleeping zzZ" and
// "-" because that is exactly what a sleeping slot is. Display only.
void App::demoSleep() {
    const struct {
        const char* workspace;
        const char* title;
    } rows[] = {
        {"E:\\WS\\firmware", "5 小时回归"},
        {"E:\\WS\\projV-main", "修 USB 描述符"},
        {"E:\\WS\\notes", ""},
    };
    for (int i = 0; i < kMaxPanes; ++i)
        panes_[static_cast<size_t>(i)].reset();
    pendingInit_.clear();
    int slot = 0;
    for (const auto& r : rows) {
        auto pane = std::make_unique<Pane>();
        pane->id = slot;
        pane->slot = SlotState::Sleeping;
        pane->workspace = r.workspace;
        pane->sessionTitle = r.title;
        pane->state.store(Pane::State::Starting); // no instance: nothing is ready
        panes_[static_cast<size_t>(slot)] = std::move(pane);
        ++slot;
    }
    refreshPaneTitles();
    leftTab_ = LeftTab::Sessions;
    leftOpen_ = true;
    // The sleeping cards are a picture, not a focus target: the chat area stays on the
    // Daily view (and a --demo-chat transcript lands there).
    showingDaily_ = true;
    active_ = -1;
    bindActive();
}

// --demo-wish N: one fixed wish notice in the transcript, so the cards and the glow
// can be photographed without a model. 0 = start, 1 = complete, 2 = needs you,
// 3 = stopped, 4 = cancelled. Display only.
void App::demoWish(int variant) {
    Pane& pane = active();
    std::string notice;
    switch (variant) {
    case 1:
        notice = "**Wish stopped** (todo:done)\n"
                 "\nDecisions taken for you:\n- use the existing ring buffer\n- keep the 5 V "
                 "regulator\n";
        break;
    case 2:
        notice = "**Wish stopped** (blocked: the release signing key is missing)\n"
                 "\nDecisions taken for you:\n- use SQLite -- zero install\n- C++17, not C++20\n"
                 "\nStill open:\n- [ ] sign the build\n- [ ] upload the artefact\n";
        break;
    case 3:
        notice = "**Wish stopped** (idle: two passes without real progress)\n"
                 "\nDecisions taken for you:\n- retry with the smaller buffer\n";
        break;
    case 4:
        notice = "[wish] cancelled. The TODO list and the recorded decisions are kept.";
        break;
    case 0:
    default:
        notice =
            "[wish] started: add a USB CDC console to the firmware\n"
            "The model decides the open questions itself and keeps working until its TODO list is "
            "empty. /wish cancel stops it.";
        demoWishGlow_ = true; // the glow is on while the wish runs
        break;
    }
    bubble_model::Bubble cb;
    cb.role = "system";
    cb.content = notice;
    pane.chatKeys.push_back("n" + std::to_string(++pane.keySeq) + ":0");
    pane.chat.push_back(std::move(cb));
}

void App::demoAttachments(bool preview) {
    // --demo-attachments: two generated PNGs and a text file as composer
    // attachments, written under the temp dir (acceptance only).
    std::error_code ec;
    std::filesystem::path dir = std::filesystem::temp_directory_path(ec);
    if (ec) dir = std::filesystem::current_path(ec);
    dir /= "projv_studio_demo";
    std::filesystem::create_directories(dir, ec);
    auto mkPng = [&dir](const std::string& name, int w, int h, int phase) {
        std::vector<unsigned char> rgb(static_cast<size_t>(w) * static_cast<size_t>(h) * 3u);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                unsigned char* p = &rgb[(static_cast<size_t>(y) * static_cast<size_t>(w) +
                                         static_cast<size_t>(x)) *
                                        3u];
                p[0] = static_cast<unsigned char>(40 + (x * 180) / w + phase);
                p[1] = static_cast<unsigned char>(70 + (y * 150) / h);
                p[2] = static_cast<unsigned char>(150 + ((x + y) * 80) / (w + h));
            }
        const std::string path = (dir / name).generic_string();
        writePng(path, w, h, rgb.data());
        return path;
    };
    const std::string p1 = mkPng("demo_wide.png", 160, 90, 0);
    const std::string p2 = mkPng("demo_tall.png", 72, 96, 30);
    {
        std::ofstream f(dir / "notes.md");
        f << "# demo notes\n";
    }
    addDroppedPaths({p1, p2, (dir / "notes.md").generic_string()});
    if (preview && !attachments_.empty()) openPreview(attachments_.front().target);
}

void App::demoAgents(int count) {
    const struct {
        const char* name;
        const char* activity;
        const char* detail;
        bool supervisor;
        int slot;
    } rows[] = {
        {"Stark", "working", "scouting the field: 9 sources, de-duplicating", true, 0},
        {"Penny", "working", "reading src/core/agent/agent_loop.cpp", false, 1},
        {"Banner", "idle", "", false, 2},
        {"Nova", "error", "cargo test failed: 2 assertions", false, 3},
    };
    demoAgentRows_.clear();
    const int total = count > 0 ? count : 4;
    for (int i = 0; i < total; ++i) {
        const auto& r = rows[static_cast<size_t>(i) % 4];
        view_model::AgentRow a;
        a.name = total > 4 ? std::string(r.name) + "_" + std::to_string(i + 1) : r.name;
        a.tag = "[" + a.name + "]";
        a.activity = r.activity;
        a.idle = std::string(r.activity) == "idle";
        a.detail = r.detail;
        // Only the first card leads, so the crown reads as a fact and not as "the
        // leftmost one always wins".
        a.isSupervisor = r.supervisor && i == 0;
        a.slot = r.slot;
        demoAgentRows_.push_back(a);
    }
}

void App::demoAppendOne() {
    Pane& pane = active();
    static int n = 0;
    ++n;
    // Every call emits a few more characters of "answer", which is what the rate is
    // measured from; every third call also settles a message, so the follow behaviour
    // gets exercised at the same time.
    demoStreamText_ += "折叠、跟随、吞吐各自只看一个信号，这样三件事不会互相拖累。";
    if ((n % 3) != 0) return;
    const bool tool = ((n / 3) % 2) == 1; // alternate: a tool pair, then a reply
    if (tool) {
        Message call = Message::Assistant("再看一处。");
        ToolCall tc;
        tc.id = "call_demo_" + std::to_string(n);
        tc.name = "read_file";
        tc.arguments = "{\"path\":\"src/demo_" + std::to_string(n) + ".cpp\"}";
        call.toolCalls.push_back(tc);
        call.id = 1000 + n;
        appendDerived(pane, call);
        Message r = Message::Tool(
            tc.id, "read_file", "line 1\nline 2\nline 3\nline 4\nline 5\nline 6\nline 7\n", false);
        r.durationMs = 120;
        r.id = 1000 + n + 500;
        appendDerived(pane, r);
        return;
    }
    Message m = Message::Assistant("第二条：`ChatRow` 的 key 来自 msg.id，折叠状态放在 Source 里，"
                                   "所以追加气泡不会打乱任何人的身份。这一条用来观察跟随行为。");
    m.id = 1000 + n;
    appendDerived(pane, m);
}

void App::drainNotices(Pane& pane) {
    std::vector<std::string> notes;
    {
        std::lock_guard<std::mutex> lk(pane.noticeMutex);
        notes.swap(pane.notices);
    }
    if (notes.empty()) return;
    for (auto& n : notes) {
        bubble_model::Bubble cb;
        cb.role = "system";
        cb.content = std::move(n);
        pane.chatKeys.push_back("n" + std::to_string(++pane.keySeq) + ":0");
        pane.chat.push_back(std::move(cb));
    }
    // (the follow latch is the reader's)
}

void App::tick() {
    // The voice flow first: a finished transcription or the 120 s ceiling must be
    // handled even while a modal-less screen is up.
    voicePoll();
    // previewPath_ belongs to the preview modal: when any other modal took the
    // screen over (approval, config, ...) the path is stale and dropped here.
    if (modal_ != "preview") previewPath_.clear();
    // The window is usable with zero sessions: the daily view is on screen instead.
    if (paneCount() == 0 && !showingDaily_) return;
    bindActive();
    adoptFinishedPanes();
    // The daily assistant first: it is not a pane, so nothing below would tick it.
    // It never reads the active pane and never blocks (poll is throttled and only
    // submits lines), so its position in the frame does not matter.
    tickDaily();
    // Panes created last frame get their initialize() HERE, on the UI thread, while
    // their cards are already on screen saying "starting...": the click answered
    // immediately, and then the window is busy while the engine builds. One pane per
    // frame keeps a burst of clicks from stalling a single frame for several
    // initialisations at once. A woken slot and a restored awake row come through
    // the same queue.
    if (!pendingInit_.empty()) {
        Pane* queued = pendingInit_.front();
        pendingInit_.erase(pendingInit_.begin());
        // The pane may have been closed between the click and this frame; the raw
        // pointer is only dereferenced after its owner is found in the table.
        const bool alive = queued != nullptr && queued->id >= 0 && queued->id < kMaxPanes &&
                           panes_[static_cast<size_t>(queued->id)].get() == queued;
        if (alive && queued->slot == SlotState::Awake &&
            queued->state.load() == Pane::State::Starting) {
            Pane& pane = *queued;
            const bool ok = pane.rt && pane.rt->initialize();
            if (ok) pane.workspace = pane.rt->workspace();
            pane.state.store(ok ? Pane::State::Ready : Pane::State::Failed);
            if (!ok) pane.error = "initialize failed (see projv_files/logs)";
            if (ok && !pane.sessionPath.empty()) {
                // A woken or restored pane goes back to the session the manifest named.
                // switchToDialog(), not useSessionFile(): only the former raises
                // onSessionReset, which is what makes the chat rebuild from the database.
                std::error_code ec;
                if (std::filesystem::is_regular_file(pane.sessionPath, ec)) {
                    pane.rt->switchToDialog(pane.sessionPath);
                    pane.sessionTitle = readSessionTitle(pane.sessionPath);
                } else {
                    // The file was deleted while the pane slept: start a new chat and
                    // keep the card, instead of silently opening a recovery database.
                    // The chat is cleared the way onSessionReset does it: the old
                    // transcript belongs to a database that is gone, and its
                    // lastMessageId would hide the new session's messages (ids start
                    // again at 1, and messagesSince(lastMessageId) would skip them).
                    debugLogWarnf("[state] session file is gone: %s", pane.sessionPath.c_str());
                    pane.sessionPath.clear();
                    pane.sessionTitle.clear();
                    pane.chat.clear();
                    pane.chatKeys.clear();
                    pane.lastMessageId = 0;
                    pane.followBottom = true;
                }
                refreshPaneTitles();
                saveManifest();
            }
            bindActive();
        }
    }
    const long long nowMs = monotonicMs();
    // Every AWAKE pane is drained and projected, not only the visible one: a notice or
    // a finished turn must not appear out of order when the user switches back. A
    // sleeping slot has no runtime and is skipped by the slot-state check, so nothing
    // below ever sees a null instance.
    for (auto& owned : panes_) {
        if (!owned) continue;
        Pane& pane = *owned;
        if (pane.slot != SlotState::Awake || pane.state.load() != Pane::State::Ready) continue;
        absorbFacts(pane);
        // A squad running in ANY awake pane records its name (design 06, fix 2): a
        // background pane's card must keep its name after it finishes, when the
        // active pane's squadRun() has long moved on.
        if (pane.rt) {
            const SquadRunView pr = pane.rt->squadRun();
            if (pr.running && !pr.runId.empty() && !pr.name.empty())
                squadRunNames_.emplace(pr.runId, pr.name);
        }
        drainNotices(pane);
        harvestSpeakers(pane);
        for (const Message& msg : pane.rt->messagesSince(pane.lastMessageId))
            appendDerived(pane, msg);
        if (pane.chat.size() > kMaxBubbles) {
            const long drop = static_cast<long>(pane.chat.size() - kMaxBubbles);
            pane.chat.erase(pane.chat.begin(), pane.chat.begin() + drop);
            // The keys are a parallel array: trimming one without the other would
            // hand every remaining row its neighbour's fold key.
            const size_t n = std::min<size_t>(static_cast<size_t>(drop), pane.chatKeys.size());
            pane.chatKeys.erase(pane.chatKeys.begin(),
                                pane.chatKeys.begin() + static_cast<long>(n));
        }
        // The turn clock: started when the pane becomes busy, stopped when it is not.
        // It is fed OUTPUT tokens only, and only while they move: the old figure
        // divided prompt+completion by the turn's length, so the first second of a
        // 30k-token context read as "30000 tok/s".
        const bool busyNow = pane.rt->isBusy() || (demoBusy_ && &pane == &active());
        if (busyNow) {
            // The baseline is "no output yet"; the samples come from fillSource, which
            // is the one place that already holds the streamed text. The emission
            // counters belong to a turn, so they are reset with it -- after begin(),
            // which is the point where the pane really starts a new one (begin() is a
            // no-op while running, so this block cannot fire twice in a turn).
            if (!pane.clock.running) {
                work_clock::begin(pane.clock, nowMs, 0);
                pane.emittedTokens = 0;
                pane.lastBufferEstimate = 0;
                pane.heldRate = 0.0;
            }
        } else if (pane.clock.running) {
            // Freeze the turn's length: the summary keeps showing it until the next
            // turn starts, so a reader who looked away still sees what the turn cost.
            work_clock::end(pane.clock, nowMs);
        }
        // A turn's END is the falling edge, which is exactly what the TUI beeps on
        // (main_tui.cpp: prevBusy && !curBusy). Every pane can end a turn, so any
        // falling edge asks the platform layer for the same sound.
        if (pane.wasBusy && !busyNow) {
            beepPending_ = true;
            // The same edge asks for a desktop notification. Whether it is actually
            // shown is the platform layer's call: a focused window only beeps.
            notifyPending_ = true;
        }
        pane.wasBusy = busyNow;
        // The 15-minute sleep rule counts from the last moment this slot did anything:
        // a running (or just finished) turn, a queued line, an approval it waits on and
        // a running background task all push the clock forward. Focus loss is the
        // other reset (see activatePane / showDaily / wakeSlot).
        if (busyNow || pane.rt->pendingCount() > 0 ||
            phaseOf(pane.rt.get()) == AgentPhase::AwaitApproval)
            pane.idleSinceMs = nowMs;
        for (const auto& task : pane.rt->taskSnapshots()) {
            if (task.state == bg_task::State::Running) {
                pane.idleSinceMs = nowMs;
                break;
            }
        }
    }

    // --demo-chat pretends a turn is running, and the clock it feeds is started INSIDE
    // the per-pane loop above -- which a demo run never enters (the daily view is not a
    // pane). Without this the elapsed / tok-s summary was empty in every screenshot, and
    // the draw-order bug behind "the figures disappeared" could not be reproduced here.
    if (demoBusy_ && paneCount() == 0) {
        // A SYNTHETIC clock, not the wall clock: the view-model baseline is a text
        // comparison, and a real elapsed time made it differ on every run. 100 ms per
        // frame and 7 tokens per frame give stable, plausible figures.
        static int demoFrames = 0;
        const long long nowMs = static_cast<long long>(++demoFrames) * 100;
        if (!dailyView_.clock.running) work_clock::begin(dailyView_.clock, 0, 0);
        work_clock::noteTokens(dailyView_.clock, nowMs, demoFrames * 7);
        const double demoRate = work_clock::tokensPerSecond(dailyView_.clock, nowMs);
        if (demoRate > 0.0) dailyView_.heldRate = demoRate;
    }

    // An approval request appears and disappears on its own: follow the agent's
    // phase, exactly like the TUI's per-frame sync does. A pane waiting in the
    // background pulls itself forward -- a blocked question must never sit invisible
    // behind another pane.
    if (runtime_ && phaseOf(runtime_) == AgentPhase::AwaitApproval) {
        if (modal_ != "approval") openApprovalModal();
    } else if (modal_ == "approval") {
        closeModal();
    } else {
        for (int i = 0; i < kMaxPanes; ++i) {
            Pane* owned = panes_[static_cast<size_t>(i)].get();
            if (!owned) continue;
            Pane& pane = *owned;
            if (pane.slot != SlotState::Awake) continue;
            if (i == active_ || pane.state.load() != Pane::State::Ready || !pane.rt) continue;
            if (phaseOf(pane.rt.get()) == AgentPhase::AwaitApproval) {
                activatePane(i);
                openApprovalModal();
                setReceipt("#" + std::to_string(i + 1) + " is waiting for approval");
                break;
            }
        }
    }

    for (auto& owned : panes_) {
        if (!owned) continue;
        Pane& pane = *owned;
        if (pane.slot != SlotState::Awake || pane.state.load() != Pane::State::Ready || !pane.rt)
            continue;
        // A line the user typed goes first; a background task that ended while the
        // pane was idle reports itself right after. Both are per-frame housekeeping,
        // so every awake pane wakes on its own -- including the ones not on screen.
        pane.rt->drainPendingQueue();
        pane.rt->wakeForFinishedTasks();
    }

    // The 15-minute rule: a sweep every kSleepSweepMs, never a sleep outside it.
    sweepIdleSleep(nowMs);
    // The Squad window's snapshot + file poll (design 05, P2-1 / P2-2).
    tickSquadUi(nowMs);

    // The wish glow (design 05, P3-2): fade in over 0.4 s, out over 0.6 s; after the
    // first idle pass it dims (and slows in the shader); a busy turn brightens it a
    // little (wish_glow.cpp). Driven by the shell's own wish surface.
    {
        long long dt = wishGlowMs_ == 0 ? 0 : nowMs - wishGlowMs_;
        wishGlowMs_ = nowMs;
        if (dt < 0) dt = 0;
        const bool wishing = demoWishGlow_ || (runtime_ && runtime_->wishActive());
        const WishView w =
            (wishing && runtime_ && runtime_->wishActive()) ? runtime_->wish() : WishView{};
        wishGlowDim_ = wishing && w.idleRounds >= 1;
        const float target = wishing ? 1.0f : 0.0f;
        const float step =
            static_cast<float>(std::min<long long>(dt, 1000)) / (wishing ? 400.0f : 600.0f);
        if (wishGlow_ < target)
            wishGlow_ = std::min(target, wishGlow_ + step);
        else if (wishGlow_ > target)
            wishGlow_ = std::max(target, wishGlow_ - step);
    }

    // One sampler group per occupied slot: its background tasks, its MCP servers and --
    // for an awake, ready slot -- the runner's single child, which can only belong to
    // that pane. A sleeping slot contributes no pids, so its card reads "-" and never a
    // stale sample from before it slept.
    if (stats_) {
        std::vector<TrackedGroup> groups;
        groups.reserve(static_cast<size_t>(paneCount()));
        for (int i = 0; i < kMaxPanes; ++i) {
            Pane* owned = panes_[static_cast<size_t>(i)].get();
            if (!owned) continue;
            Pane& pane = *owned;
            TrackedGroup group;
            group.key = i; // the slot index: paneSample(i) looks the group up by it
            if (pane.slot == SlotState::Awake && pane.state.load() == Pane::State::Ready &&
                pane.rt) {
                for (const auto& task : pane.rt->taskSnapshots()) {
                    if (task.state == bg_task::State::Running && task.pid > 0)
                        group.pids.push_back(task.pid);
                }
                for (const McpServerState& srv : pane.rt->mcpServers())
                    if (srv.pid > 0) group.pids.push_back(srv.pid);
                // This pane's own runner holds at most one child, and it is this
                // pane's: no "is exactly one pane busy?" guess any more.
                if (pane.runner) {
                    const int child = pane.runner->CurrentPid();
                    if (child > 0) group.pids.push_back(child);
                }
            }
            groups.push_back(std::move(group));
        }
        stats_->setTracked(groups);
    }

    fillSource();
    if (active().slot == SlotState::Awake && active().state.load() == Pane::State::Ready) {
        active().screen = view_model::build(active().source);
    } else {
        // A pane that is starting or has failed has no agent: show its state and
        // nothing else, instead of the previous pane's rows.
        view_model::Source waiting = active().source;
        waiting.phase = AgentPhase::Idle;
        waiting.busy = false;
        waiting.status.state = AgentState::Idle;
        waiting.bubbles.clear();
        waiting.agents.clear();
        waiting.tasks.clear();
        waiting.todoText.clear();
        view_model::Screen scr = view_model::build(waiting);
        scr.statusText = showingDaily_ ? dailyStateText() : paneStateName(active_);
        scr.statusSpinner = active().state.load() == Pane::State::Starting;
        scr.chat.clear();
        scr.agents.clear();
        scr.agentsEmpty = true;
        scr.tasks.clear();
        scr.tasksEmpty = true;
        scr.todo.clear();
        scr.todoEmpty = true;
        active().screen = std::move(scr);
    }
    decorateWishCards(active().screen);
    decorateSquadCards(active().screen);
    spinnerFrame_ = (spinnerFrame_ + 1) % 4;
}

void App::setTreeRoot(const std::string& dir) {
    std::string err;
    if (tree_.setRoot(dir, &err)) {
        treeSelected_ = 0;
        return;
    }
    setReceipt("cannot open " + dir + ": " + err);
}

void App::setReceipt(const std::string& text) {
    Pane& pane = active();
    pane.receipt = text;
    pane.receiptUntil = monotonicMs() + 6000; // six seconds, then it stops being true
}

const std::string& App::receipt() const {
    static const std::string empty;
    const Pane& pane = active();
    if (pane.receipt.empty()) return empty;
    if (monotonicMs() > pane.receiptUntil) return empty;
    return pane.receipt;
}

std::string App::paneActivity(int index) const {
    if (!slotFilled(index)) return std::string();
    const Pane& pane = *panes_[static_cast<size_t>(index)];
    // A sleeping slot says so instead of a phase: it has no instance to have a phase.
    if (pane.slot == SlotState::Sleeping) return "Sleeping zzZ";
    if (pane.state.load() == Pane::State::Failed) return "failed";
    if (pane.state.load() != Pane::State::Ready || !pane.rt) return "starting...";
    return view_model::phaseName(phaseOf(pane.rt.get()));
}

bool App::takeBeep() {
    const bool pending = beepPending_;
    beepPending_ = false;
    return pending;
}

bool App::takeNotify() {
    // desktop_notify is the user's switch; the pending flag only says a turn ended
    // while the window was not focused. Reading the config here is what makes the
    // checkbox mean something -- it used to be written by F2 and read by nobody.
    const bool pending = notifyPending_;
    notifyPending_ = false;
    return pending && runtime_ && runtime_->config().desktopNotify;
}

void App::injectPromptText(const std::string& text) {
    if (text.empty()) return;
    std::string& line = active().input;
    if (!line.empty()) {
        const char last = line.back();
        if (last != ' ' && last != '\n') line += ' ';
    }
    line += text;
    // The field is ImGui-owned while it has the keyboard: it reloads from this
    // buffer only after its active id is cleared (see studio_input.cpp).
    promptReload_ = true;
    setReceipt("sent " + text + " -> prompt");
}

bool App::takePromptReload() {
    const bool wanted = promptReload_;
    promptReload_ = false;
    return wanted;
}

void App::startSampling() {
    if (!stats_) stats_ = CreateSystemStats();
    if (stats_) stats_->start();
}

void App::stopSampling() {
    if (stats_) stats_->stop();
}

StatsSnapshot App::stats() const {
    if (!stats_) return StatsSnapshot{};
    return stats_->snapshot();
}

GroupSample App::paneSample(int index) const {
    const StatsSnapshot snap = stats();
    for (size_t i = 0; i < snap.keys.size() && i < snap.groups.size(); ++i) {
        if (snap.keys[i] == index) return snap.groups[i];
    }
    return GroupSample{};
}

void App::startPaneHere(const std::string& dir) {
    const std::string target = dir.empty() ? getWorkspaceDir() : dir;
    std::error_code ec;
    if (!std::filesystem::is_directory(std::filesystem::path(target), ec) || ec) {
        setReceipt("not a directory: " + target);
        return;
    }
    std::string why;
    if (!newPane(target, &why)) {
        setReceipt("cannot start a pane: " + why);
        return;
    }
    setTreeRoot(target);
}

const ToolPaths& App::toolPaths() const {
    // A static empty ToolPaths allows everything (the documented legacy behaviour),
    // which is exactly right when there is no runtime yet: the tree marks nothing.
    static const ToolPaths empty;
    if (!runtime_) return empty;
    return runtime_->toolPaths();
}

std::string App::workSummary() const {
    if (!runtime_) return std::string();
    // `active()` is the daily view when no pane is open, and it carries the same clock:
    // guarding on panes_ meant the daily assistant could never show how long it ran.
    const Pane& pane = active();
    // A pane that has never run a turn has nothing to report. Once it has, the two
    // numbers survive the turn's end: the length comes from the frozen finalElapsedMs
    // and the rate from the last figure the window measured, both replaced only when
    // the next turn begins (see the busy edge in tick()).
    if (pane.clock.startedMs == 0) return std::string();
    const double seconds = pane.clock.running
                               ? work_clock::elapsedSeconds(pane.clock, monotonicMs())
                               : static_cast<double>(pane.clock.finalElapsedMs) / 1000.0;
    const double rate = pane.heldRate;
    char buf[96];
    const AgentStatus status = runtime_->status();
    if (status.state == AgentState::ExecutingTool && status.toolProgressTotal > 0) {
        std::snprintf(buf, sizeof buf, "%.1fs  %.0f tok/s  tool %d/%d", seconds, rate,
                      status.toolProgressCurrent, status.toolProgressTotal);
    } else {
        std::snprintf(buf, sizeof buf, "%.1fs  %.0f tok/s", seconds, rate);
    }
    return buf;
}

void App::setFollowBottom(bool on) {
    active().followBottom = on;
}

} // namespace studio
