// proJV studio -- the ImGui front-end's state and actions (design 08.5).
//
// Same split as the TUI: the shell owns the work, this class owns what is on
// screen. It never calls Agent or SquadRunner internals; it submits lines, drives
// the runtime's actions, and projects the result through view_model.
//
// The one rule that keeps the two front-ends honest: nothing here invents text.
// Every label, colour reference and derived string about a conversation comes back
// from view_model::build(), which is the same derivation the TUI is pinned to.
//
// Since the left column landed, a window can own SEVERAL panes. A pane is one
// shell plus the state that belongs to it alone (its chat, its prompt
// line, its derived Screen); the chrome (header, footer, modals, the file tree, the
// resource gauges) is shared and reads the ACTIVE pane. `runtime_` is a cached
// pointer to the active pane's runtime, which is why the turn-driving code still
// reads like the single-pane version it grew out of.
#pragma once

#include <array>
#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "core/store/config.h"
#include "core/runtime/session_runtime.h"
#include "view/view_model.h"
#include "core/runtime/daily_routine.h"
#include "studio/design/file_tree.h"
#include "studio/design/work_clock.h"
#include "studio/squad_ui.h"
#include "studio/studio_state.h"
#include "studio/studio_voice.h"
#include "client/models.h"
#include "platform/process/iprocess_runner.h"
#include "view/slash_menu.h"

class ISystemStats;
struct StatsSnapshot;
struct GroupSample;

namespace studio {

// Keys the app itself owns. Everything else (text, Enter, mouse) belongs to the
// widget under the cursor, so the platform layer maps only these and hands them
// over before any widget sees them -- the same order the TUI uses, where the
// input component's CatchEvent runs before the Input widget.
enum class GKey {
    None,
    F1,
    F2,
    F3,
    F4,
    F5,
    F6,
    F7,
    F8,
    F9,
    F10,
    Tab,
    Escape,
    Up,
    Down,
    PageUp,
    PageDown,
};

// The config dialog edits a COPY, exactly like tui/config_view.cpp: nothing is
// written until Save, so a half-typed number can never reach config.toml.
struct ConfigForm {
    AppConfig cfg;
    std::string apiKey;
    std::string baseUrl;
    std::string model;
    std::string maxTokens;
    std::string temperature;
    std::string contextWindow;
    std::string cppCompiler;
    std::string python;
    std::string clangFormat;
    std::string snapGb;
    std::string snapDays;
    std::string theme;
    int effortIndex = 2;
    int modeIndex = 1;
    bool osc = true;
    // design 12, 3c: the main agent may hand a question to a read-only helper.
    // Off by default, and the only place to turn it on is here or config.toml.
    bool subagentFanout = true;
    int subagentMaxParallel = 16;
    // The number's text buffer, like every other numeric row: the user types, and
    // the save path clamps on the way into AppConfig.
    std::string subagentMax;
    // Desktop switches (design 09, P3). Both default on: the window is meant to
    // keep working while you look elsewhere.
    bool notify = true;
    bool autostart = true;
};

// One owned session: its runtime, and everything about it that is not shared.
//
// A pane lives in one slot of the window's fixed kMaxPanes table, and the slot index
// IS its identity (`id`), which is what the card shows as "#<id + 1>" and what the
// manifest keeps across restarts. The slot has three states, and Studio owns all
// three: Empty (no pane here), Sleeping (identity, drafts and the transcript are
// kept, but NO runtime) and Awake (a runner + SessionRuntime). Only Awake slots hold
// an instance; Pane::State stays what it always was and only says how far an AWAKE
// instance got with its start-up.
enum class SlotState { Empty, Sleeping, Awake };

// The two pages of the left column. Front-end state only: every start shows
// Sessions, nothing is persisted.
enum class LeftTab { Sessions, Files };

struct Pane {
    int id = 0;                        // slot index 0..kMaxPanes-1
    SlotState slot = SlotState::Awake; // Empty never has a Pane object
    std::string sessionPath;           // absolute .db path of the current session, "" = none yet
    std::string sessionTitle;          // session_meta.title, "" = shown as "New session"
    // The last squad run THIS pane saw. Per pane on purpose: with one window-wide
    // lastRunId the zero-bubble fallback card (buildSquadCards) was built into
    // whichever pane became active next -- monica's cancelled card surfaced in the
    // esp32_pet pane after a pane switch.
    std::string lastSquadRunId;
    std::string lastSquadRunName;
    // This pane's child-process runner, created with the pane and destroyed with it.
    // ONE PER PANE, on purpose, and it does NOT weaken the runner's own invariant:
    // a runner still runs exactly one child at a time and holds its lock for the
    // whole of Run(). What changes is only who is hit by Cancel(): the ESC of pane A
    // used to cancel pane B's shell, because both panes shared one runner and
    // Cancel() targets "the current process" of that shared object.
    //
    // Declared BEFORE rt so it is destroyed AFTER it: ~SessionRuntime() cancels a
    // running turn through the runner, and that pointer must still be alive.
    std::unique_ptr<IProcessRunner> runner;
    std::unique_ptr<SessionRuntime> rt;
    std::vector<bubble_model::Bubble> chat;
    // One fold key per bubble, appended and trimmed with it. Bubble is the TUI's
    // type and has no room for an id, so the identity a click needs lives here:
    // "<msgId>:<k>", the k-th bubble of that message.
    std::vector<std::string> chatKeys;
    int keySeq = 0; // keys of messages that are not persisted yet (notices)
    int64_t lastMessageId = 0;
    std::set<std::string> knownSpeakers;
    std::string input;
    std::string title;     // the card's identity line: "#3 proJV : New session"
    std::string workspace; // the directory its tools resolve against
    view_model::Source source;
    view_model::Screen screen;
    bool followBottom = true;
    int scrollRequest = 0;
    // A pane is initialised on the UI thread (see App::newPane); there is no
    // startup thread, so there is nothing to join and no hand-off to order.
    enum class State { Starting, Ready, Failed };
    std::atomic<State> state{State::Starting};
    bool adopted = false; // tick() has seen this pane become ready
    std::string error;
    work_clock::Clock clock;
    int tokensMark = 0; // prompt+completion when the current turn started
    // What this turn has emitted so far, as a MONOTONIC count (see fillSource). The
    // clock's window divides emitted tokens over a span, so it must be fed a count
    // that never falls: feeding it the buffer length made the rate collapse to 0
    // every time the provider emptied the buffer for a new round.
    int emittedTokens = 0;
    int lastBufferEstimate = 0; // the buffer length the count above was updated from
    // How much room the transcript gave the floating team band last frame. The band's
    // height follows the number of role cards, so it changes WHILE a squad runs; its delta
    // is taken out of the scroll so a squad starting cannot move what the reader sees.
    float chatBandReserve = 0.0f;
    // The last rate the clock actually measured. A quiet window reports 0 by design
    // (work_clock.h), so the bar keeps the last real figure until the next turn --
    // otherwise "0 tok/s" would blink on between two tool calls.
    double heldRate = 0.0;
    // Last frame's busy flag: a turn's END is the falling edge, which is what the
    // TUI beeps on. Per pane, because every pane can finish a turn.
    bool wasBusy = false;
    // What the last click on THIS pane did. It used to be one string for the whole
    // window, so a click on another pane's card showed up in this pane's bar.
    std::string receipt;
    long long receiptUntil = 0;
    long long lastScrollMs = 0; // the reader last turned the wheel over this pane

    // Notices arrive on the TURN thread of this pane: queued here, drained by the
    // UI thread on its next tick. One queue per pane, so a message from a pane the
    // user is not looking at cannot land in another pane's chat.
    std::mutex noticeMutex;
    std::vector<std::string> notices;

    // Session facts, also from the turn thread (see wireRuntime): the TurnStart
    // event names the session database, and a finished turn is when the title the
    // model wrote has landed. The callbacks only set these; tick() on the UI thread
    // absorbs them into sessionPath / sessionTitle and writes the manifest.
    std::mutex factMutex;
    std::string seenSession; // TurnStart.session: the .db file name without extension
    bool sessionFactSeen = false;
    std::atomic<bool> titleDirty{false};

    // Milliseconds (monotonic) of the last moment this slot was busy or lost focus.
    // The 15-minute sleep rule counts from here; nothing of it goes to disk.
    long long idleSinceMs = 0;
};

class App {
  public:
    App();
    ~App();

    // No runner argument any more: every pane creates its own (see Pane::runner).
    // The window owns panes, the panes own runners, and one pane's ESC can no
    // longer stop another pane's child.
    bool initialize();
    void shutdown();
    bool hasApiKey() const;

    // --- per frame --------------------------------------------------------
    // Pull new messages / notices from every runtime and rebuild the snapshot of
    // the active pane.
    void tick();
    // Global keys (F1-F10, Tab, Esc, PgUp/PgDn, arrows). Returns true when the
    // key was consumed by the app, false to let ImGui have it.
    bool handleKey(GKey key);
    void scrollChat(int rows);
    // Rows requested by the keyboard since the last call (consumed on read).
    int takeScrollRequest();
    // Does the reader want the transcript to track its end? A LATCH, and only the
    // reader sets it: the wheel, a scrollbar drag or a scroll key turns it off, and
    // wheeling back to the bottom turns it on again. Content arriving never touches
    // it -- that was the bug, in three different disguises: every "arm on new
    // bubble" rule had to ask "is the reader far away", and ImGui reports the
    // content height one frame late, so a view that was merely catching up looked
    // far away and gave up.
    bool followEnabled() const;
    void setFollowBottom(bool on);

    const view_model::Source& source() const { return active().source; }
    const view_model::Screen& screen() const { return active().screen; }
    std::string dumpJson() const { return view_model::toJson(active().screen); }

    // The pane table is fixed (kMaxPanes slots). An index handed to the pane_*
    // accessors IS a slot index, 0..kMaxPanes-1; an empty slot answers the neutral
    // value ("" / false / an empty Screen) and never dereferences anything.
    int paneCount() const; // occupied slots
    bool slotFilled(int slot) const;
    // True when the slot holds a pane but no runtime instance ("Sleeping zzZ").
    bool paneSleeping(int slot) const;
    // The focused slot, or -1 when the chat area shows the Daily view.
    int focusedSlot() const { return showingDaily_ ? -1 : active_; }
    int activePane() const { return active_; }
    // How much room the transcript gave the floating team band on the previous frame.
    // drawChat reads it, compares with this frame's, and moves the scroll by the delta, so
    // a band whose height changes (a squad starting, a role joining, a run ending) cannot
    // move the transcript under the reader.
    float chatBandReserve() const { return active().chatBandReserve; }
    void setChatBandReserve(float v) { active().chatBandReserve = v; }
    // The wish background glow (design 05, P3-2): 0 = off, 1 = fully on. wishGlowDim is
    // true after the first idle wish pass (dim, and slower in the shader).
    float wishGlow() const { return wishGlow_; }
    bool wishGlowDim() const { return wishGlowDim_; }

    // ---- the squad window + run cards (design 05, P2) ---------------------------
    SquadUiState& squadUi() { return squadUi_; }
    const SquadUiState& squadUi() const { return squadUi_; }
    void toggleSquadWindow() { squadUi_.open = !squadUi_.open; }
    // Is the fold with this key open? (The same expandedKeys_ the chat rows use.)
    bool isRowExpanded(const std::string& key) const { return expandedKeys_.count(key) != 0; }
    // --demo-squad <name>: open the Squad window on one squad (Edit mode) for a
    // screenshot run. Display only.
    void openSquadDemo(const std::string& name);
    // --demo-squad-live: the Run view (working/idle state) without a real run.
    void demoSquadLive();
    // The squad run in flight on the active pane's runtime (running/named empty otherwise).
    SquadRunView squadRun() const;
    std::vector<std::string> installedSquads() const;
    std::string squadsDir() const;
    const std::vector<SquadCardData>& squadCards() const { return squadCards_; }
    // The live squad status line and the role rows of the active pane's run.
    std::string squadStatusText() const;
    std::vector<AgentStatus> squadAgentStatuses() const;
    bool paneBusy(int index) const;
    // The card's identity line, "#<id+1> <leaf> : <title>" (see studio_state.h).
    const std::string& paneTitle(int index) const;
    // What the hover says: the whole "workspace : title", not the leaf.
    std::string paneTooltip(int index) const;
    const std::string& paneWorkspace(int index) const;
    const view_model::Screen& screenOf(int index) const;
    // ready / starting... / failed -- one word for the card's state column.
    const std::string& paneStateName(int index) const;
    bool paneReady(int index) const;
    // Focus slot `index`: wakes it if it is asleep, rebinds the tree and the prompt.
    void activatePane(int index);
    // False when the pane is running a turn: closing it would orphan the worker.
    bool closePane(int index);
    // Create a pane whose tools resolve against `workspace` ("" = launch dir).
    // `syncNow` = do the (3-5 s) initialize right here: used for the first pane,
    // before the window exists. Later panes queue it for the next tick, so the card
    // is visible first. Takes the smallest free slot; refuses at kMaxPanes.
    bool newPane(const std::string& workspace, std::string* why, bool syncNow = false);
    // One-shot runs (--dump-view-model, --screenshot, --demo-*) must not read or
    // write projv_files/studio_state.json: a user's real desk would otherwise decide
    // the bytes of an acceptance artifact, and the run would overwrite that desk.
    // Same switch shape as setDailyScheduleEnabled: default on.
    void setStatePersistenceEnabled(bool on) { persistState_ = on; }
    bool statePersistenceEnabled() const { return persistState_; }
    // Where the manifest lives: <exe dir>/projv_files/studio_state.json.
    static std::string statePath();

    // --- input line -------------------------------------------------------
    const std::string& inputText() const { return active().input; }
    // Visual rows the composer holds this frame (set by the prompt widget).
    void setPromptRows(int rows) { promptRows_ = rows > 0 ? rows : 1; }
    int promptRows() const { return promptRows_; }
    void commitInput(const char* text);
    void onInputEdited();
    bool slashOpen() const { return slashOpen_; }
    int slashSelected() const { return slashSelected_; }
    void slashMove(int delta);
    void slashSelect(int index);
    void slashFill();
    void slashClose();

    // --- composer chips (design 03, section 5) ---------------------------
    // At most ONE chip is live: the composer names one function at a time (picking
    // a second replaces the first, which is what a person means by picking it). The
    // typed text after the chip is the argument, and view_model::composeInput turns
    // the pair back into the one string the backend has always received.
    const std::vector<view_model::Pill>& pills() const { return pills_; }
    void setPill(const std::string& kind, const std::string& target, const std::string& label);
    void clearPill() { pills_.clear(); }
    // --- composer attachments (design 06, part 2) --------------------------
    // Paths dropped onto the main window. addDroppedPaths classifies each one (kind
    // "image" for a sniffed JPEG/PNG/GIF/WebP header, "file" otherwise -- directories
    // too), target = absolute path, label = file name; refuses while a command pill
    // is up, de-duplicates, enforces the image limits. Temporary input state like
    // pills_: never in the manifest and never in InputView.pills.
    void addDroppedPaths(const std::vector<std::string>& paths);
    const std::vector<view_model::Pill>& attachments() const { return attachments_; }
    void removeAttachment(int index);
    void clearAttachments() { attachments_.clear(); }
    // The full-window image preview: modal_ == "preview" while previewPath_ is set
    // (studio_modals.cpp draws it); closeModal() clears the path.
    void openPreview(const std::string& path);
    const std::string& previewPath() const { return previewPath_; }

    // --- voice input (design 06, part 3) -----------------------------------
    // No overlay and no lock: the mic button in the composer is the whole control
    // (press again to stop, or to cancel a recognition); Esc cancels too.
    using VoiceState = voice::State;
    VoiceState voiceState() const { return voice_; }
    float voiceSeconds() const; // recording time for the timer beside the mic
    // The mic button: Idle -> start recording (idle pane, api key, no modal, a mic);
    // Recording -> stop and send the WAV to the ASR endpoint; ignored otherwise.
    void voiceToggle();
    void voiceCancel();
    // --demo-voice recording|transcribing: the overlay without a microphone.
    void demoVoice(const std::string& mode);
    bool insertOpen() const { return insertOpen_; }
    // --demo-insert: open the selector without a pointer, so its layout can be
    // photographed. Never set outside a --screenshot run.
    bool demoInsert() const { return demoInsert_; }
    void setDemoInsert(bool on) { demoInsert_ = on; }
    void toggleInsert();
    // One row of the insert selector: a squad or a skill, with the one line that
    // tells them apart. Built when the selector opens, never per frame: reading
    // every squad's config.json on each frame is the reason a menu can feel heavy.
    struct InsertRow {
        std::string kind; // "squad" | "skill"
        std::string name;
        std::string desc;
    };
    const std::vector<InsertRow>& insertRows() const { return insertRows_; }
    void insertChoose(int index);
    // /wish: the wand's panel, a read-only projection of Agent::wishSnapshot() --
    // the same rule the modals follow. It leaves by the panel, not by the model.
    struct WishRow {
        std::string label;
        std::string value;
    };
    std::vector<WishRow> wishRows() const;

    // A path or any other text sent from the left column. Goes through the same
    // buffer comparison the slash fill uses: while the field owns the keyboard,
    // only a reload makes it show the new text (see studio_input.cpp).
    void injectPromptText(const std::string& text);
    bool takePromptReload();

    // --- the left column --------------------------------------------------
    ftree::Tree& tree() { return tree_; }
    // The roots the agent may touch: the tree marks rows outside them.
    const ToolPaths& toolPaths() const;
    void setTreeRoot(const std::string& dir);
    int treeSelected() const { return treeSelected_; }
    void setTreeSelected(int index) { treeSelected_ = index; }
    bool leftOpen() const { return leftOpen_; }
    void setLeftOpen(bool open) { leftOpen_ = open; }
    // The two pages of the left column: Daily sits above them, the content area
    // below them. Default Sessions on every start; nothing is persisted.
    LeftTab leftTab() const { return leftTab_; }
    void setLeftTab(LeftTab tab) { leftTab_ = tab; }
    // The three draggable sizes (design 08.7 sec. 4). Read through these, never from
    // the fields: the getters are the only thing computeFrame and the drag handles
    // share, and a default of 0 for the dock means "whatever the tokens say".
    float leftWidthFrac() const { return leftWidthFrac_; }
    void setLeftWidthFrac(float v) { leftWidthFrac_ = v; }
    float dockWidthPx() const { return dockWidthPx_; }
    void setDockWidthPx(float v) { dockWidthPx_ = v; }
    // One line saying what just happened, so a click never has a silent result.
    // Per pane: the service bar it lands in belongs to one session.
    void setReceipt(const std::string& text);
    const std::string& receipt() const;
    // The live phase of ONE pane ("Idle" / "ExecutingTools" / "starting...").
    // The session cards used to read the pane's last Screen, and only the active
    // pane's Screen is rebuilt each frame -- a background pane's card kept a phase
    // from minutes ago.
    std::string paneActivity(int index) const;
    // A pane's turn just ended: true once, so the platform layer can make the same
    // sound the TUI makes (tui::beepIdle).
    bool takeBeep();
    // A turn ended on a pane: true once, so the platform layer can decide between
    // a beep (window focused) and a desktop notification (it is not).
    bool takeNotify();
    // --- the resident daily assistant (design 09, P2) ----------------------
    // Not a member of panes_: it is always there, it cannot be closed, and it must
    // not count against kMaxPanes or be re-titled by refreshPaneTitles(). It owns
    // its own Engine, its own runner and its own database directory, and
    // the driver in core/daily_routine.h only ever submits lines to it.
    //
    // The window opens ON it: no session is created at start-up, so the first thing
    // on screen is the assistant that is always there. Selecting a session card or
    // pressing + New switches the chat area back to a real pane.
    bool dailyReady() const { return dailyReady_; }
    bool dailyBusy() const { return dailyRt_ && dailyRt_->isBusy(); }
    const std::string& dailyTitle() const;
    // A one-frame run (--dump-view-model / --screenshot) must not START a scheduled
    // task: it exits before the turn could finish, and "did the 09:00 brief happen to
    // be due at 20:56" then decides the bytes of an acceptance artifact. Off keeps
    // everything else the driver does (reading the routine, rolling the day's
    // database) and refuses only the submit. Default on: a real window schedules.
    void setDailyScheduleEnabled(bool on) { dailyScheduleOn_ = on; }
    // Is the chat area showing the daily transcript instead of a session pane?
    bool showingDaily() const { return showingDaily_; }
    // Switch the chat area to the daily view (its own card in the left column).
    void showDaily();
    // One word for the Daily card: "working ..." / "idle" / "starting...".
    std::string dailyStateText() const;

    // Resource sampling (started by the window's main loop, never headless). By
    // value: the sampler copies its last snapshot under a lock, and a reference
    // into that would go stale the moment the thread took the next sample.
    void startSampling();
    void stopSampling();
    StatsSnapshot stats() const;

    // Right-click targets. One popup per frame is drawn for these, after the rows:
    // a popup opened and queried once per row is an ImGui id conflict.
    int contextPane() const { return contextPane_; }
    void setContextPane(int index) { contextPane_ = index; }
    const std::string& contextPath() const { return contextPath_; }
    bool contextIsDir() const { return contextIsDir_; }
    void setContextPath(std::string path, bool isDir) {
        contextPath_ = std::move(path);
        contextIsDir_ = isDir;
    }
    void clearContextPath() { contextPath_.clear(); }
    // Start a pane whose tools resolve against `dir`. This is the ONLY way in
    // (the reference panel works the same way): the directory comes from the file
    // tree -- its root or a row you right-clicked -- never from a typed dialog.
    void startPaneHere(const std::string& dir);
    // The last sampled CPU/MEM/GPU of one pane (key = pane index).
    GroupSample paneSample(int index) const;

    // --- modals -----------------------------------------------------------
    const std::string& modal() const { return modal_; }
    int debugKeys() const { return debugKeys_; }
    void openModal(const std::string& name);
    void closeModal() {
        modal_ = "none";
        previewPath_.clear();
    }
    ConfigForm& configForm() { return form_; }
    // The form buffer behind a config row, keyed by the row's LABEL. Numbers shift
    // the day a row is inserted above one of them -- which is exactly how the
    // studio's F2 came to edit the wrong field.
    std::string* configBufferFor(const std::string& label);
    void saveConfigFromForm();
    void clearGrants();
    std::string& themeHex() { return themeHex_; }
    int& themeField() { return themeField_; }
    void themeSelect(int index);
    // The visual-system panel: theme thumbnails on top, the colour editor under
    // them. F6 opens on the thumbnails, F7 opens the same panel on the editor --
    // one entry with two layers, not two buttons for one idea (design 03, sec. 6).
    bool paletteEdit() const { return paletteEdit_; }
    void setPaletteEdit(bool on) { paletteEdit_ = on; }
    void palettePick(int index);
    void themeApply();
    void themeSave();
    int& listSelected() { return listSelected_; }
    void listActivate();

    // --- actions ----------------------------------------------------------
    void send();
    void cancelTurn();
    void approveTool(int action);
    void newChat();
    void switchPromptNext();
    void switchPrompt(int index);
    void setModel(const std::string& id);
    void switchToDialog(const std::string& dbPath);
    void saveApiKey();
    void setMcpEnabled(const std::string& name, bool on);
    void restartMcp(const std::string& name);
    void refreshModels();
    void applyTheme(const std::string& name);
    void toggleReasoning();
    void toggleDock();
    // Fold/unfold one chat row (a tool block). Keyed by view_model::ChatRow::key,
    // never by row index: streaming appends and the oldest-200 trim both shift
    // an index, and the row the user opened would become a different one.
    void toggleRowCollapsed(const std::string& key);
    // Fill the active pane with a fixed transcript (--demo-chat): the fold needs
    // tool calls to show, and a screenshot must not depend on a live model.
    void loadDemoChat();
    // Append ONE more demo message, as if a turn were producing bubbles. Used by
    // --demo-stream to reproduce the follow behaviour without a model.
    void demoAppendOne();
    // Fake roles for --demo-agents: the card band only exists while a squad runs, and
    // an acceptance image must not depend on a live model. Never set outside a
    // --screenshot run.
    // `count` cards: more than eight exercises the "...+K" fold.
    void demoAgents(int count);
    // A TODO list with all four marks, so the status ICONS (check / arc / ring) can
    // be looked at without running a turn. Display only, never written anywhere.
    void demoTodo();
    // Two running background tasks, so the dock's task rows can be looked at without
    // starting one. Display only.
    void demoTask();
    // --demo-sleep: fill the slot table with sleeping cards (identity + state only,
    // no runtime, no manifest). Display only, never set outside a --screenshot run.
    void demoSleep();
    // --demo-wish N: a fixed wish notice in the chat (0 start, 1 complete, 2 needs you,
    // 3 stopped, 4 cancelled), so the wish cards and the glow can be photographed
    // without a model. Display only.
    void demoWish(int variant);
    // --demo-attachments [preview]: two generated PNGs + a text file as composer
    // attachments (written under the temp dir), optionally the preview modal open.
    void demoAttachments(bool preview);

    void requestExit() { wantExit_ = true; }
    bool wantExit() const { return wantExit_; }
    void refuseIfBusy(std::string* why) const;

    bool busy() const { return runtime_ && runtime_->isBusy(); }
    bool approvedAlways() const;
    const std::string& themeStatus() const { return themeStatus_; }
    float dpiScale() const { return dpiScale_; }
    void setDpiScale(float s) { dpiScale_ = s; }

    // "12.4s - 34 tok/s - tool 2/3" for the active pane, or "" before its first turn.
    // One derivation, so the status line and the System panel cannot disagree. The
    // view model never reads a clock (its snapshots are golden tests), which is why
    // this lives here. A finished turn KEEPS its numbers: the reader who looks away
    // for a minute still sees how long the last answer took and how fast it arrived,
    // and only the next turn's begin() replaces them.
    std::string workSummary() const;

  private:
    Pane& active();
    const Pane& active() const;
    void bindActive();
    void wireRuntime(Pane& pane);
    // Called by tick(): a pane whose startup thread finished becomes usable here,
    // on the UI thread (theme init, command table, welcome dialog on the first one).
    void adoptFinishedPanes();
    // Rebuild every occupied slot's `title`: "#<id+1> <leaf> : <title>". Recomputed
    // whenever a pane appears, closes, or its session / title changes.
    void refreshPaneTitles();
    // ---- the slot table --------------------------------------------------
    // Smallest slot with no pane, or -1 when the table is full.
    int freeSlot() const;
    // The next occupied slot after `slot` (wrapping to the ones before it), or -1.
    int neighbourSlot(int slot) const;
    // Build the table from a cleaned manifest: CARDS FIRST (no engine work), then the
    // awake rows go into pendingInit_, the focused one at the front.
    void restoreStudioState(const StudioState& state);
    // What the manifest would say right now (no I/O).
    StudioState currentState() const;
    // Write it, when persistence is on. Every change point calls this; a failure is
    // only logged (debug log).
    void saveManifest();
    // Move a slot's facts from the turn thread into the UI thread's copy: the session
    // database the TurnStart event named, and the title a finished turn has landed.
    void absorbFacts(Pane& pane);
    // Turn the engine's three wish notices into cards (design 05, P3-2): a row of kind
    // "system" whose text parses as a wish notice becomes a "wishcard" row. Studio-only
    // decoration of the derived screen; the TUI never runs it.
    void decorateWishCards(view_model::Screen& scr);
    // The squad run cards (design 05, P2-7): buildSquadCards() takes the run's bubbles
    // out of the view model's input and leaves one marker bubble per run;
    // decorateSquadCards() swaps each marker row for a "squadcard" row after the build.
    void buildSquadCards(view_model::Source& s);
    void decorateSquadCards(view_model::Screen& scr);
    // Once a frame: track the live run (snapshot its definition), poll the Edit view's
    // files, remember the last run's name.
    void tickSquadUi(long long nowMs);
    // Put one awake slot to sleep: drop its runtime and runner (rt before runner),
    // keep identity, drafts and the transcript, write sleeping=true.
    void sleepSlot(int slot);
    // Bring a sleeping slot back: new runner + runtime, queued for the next tick,
    // write sleeping=false. Returns false when the slot was not sleeping.
    bool wakeSlot(int slot);
    // Click a slot whose start-up failed: drop the failed instance, build a fresh
    // runner + runtime and queue it again (the "retry" of design 1.4).
    bool retrySlot(int slot);
    // (Re)create one slot's runner + SessionRuntime and queue it in pendingInit_;
    // the shared body of wakeSlot and retrySlot.
    bool startSlotInstance(int slot);
    // The 15-minute rule, swept every kSleepSweepMs from tick().
    void sweepIdleSleep(long long nowMs);
    void fillSource();
    void fillModalSource(view_model::Source& s);
    void listMove(int delta);
    // Append one message's bubbles AND their fold keys. The only place that knows
    // which message produced which bubble, which is what a stable key needs.
    void appendDerived(Pane& pane, const Message& msg);
    void refreshChat(Pane& pane);
    void drainNotices(Pane& pane);
    void harvestSpeakers(Pane& pane);
    float sourceCost() const;
    void refreshModelRows();
    void refreshThemeRows();
    void openConfigModal();
    void openWelcomeModal();
    void openApprovalModal();
    void openMcpModal();
    void openOpenModal();
    void openModelModal();
    void openThemeModal();
    void openThemeEditorModal();
    void openHelpModal();
    std::vector<SessionInfo> sessionInfos() const;
    // projv_files/daily/prompt.md: the daily role, loaded by path so it never
    // becomes a user-selectable role (see design 09, section 3.6).
    std::string dailyPromptPath() const;
    void applyDailyPrompt();

    // The active pane's runtime, cached by bindActive() so the turn-driving code
    // reads exactly like the single-pane version it grew out of.
    SessionRuntime* runtime_ = nullptr;

    // The daily assistant: its own runner, runtime, controller and view. Declared after
    // the runtime it feeds so the controller is destroyed first and the runner outlives
    // the runtime's destructor (which cancels a running turn through it).
    std::unique_ptr<SessionRuntime> dailyRt_;
    std::unique_ptr<IProcessRunner> dailyRunner_;
    // The SDK's daily controller -- the same one the Android app drives (pollOnce), so
    // the day roll, the submission and the notices are wired once, there.
    std::unique_ptr<projv::DailyScheduler> dailySched_;
    // The view of the daily session. It is a Pane so every renderer (chat rows,
    // status line, dock, fold keys, clock) works unchanged, but nothing ever owns a
    // runtime through it: `rt` stays null and `runtime_` points at dailyRt_ while
    // this one is on screen.
    Pane dailyView_;
    std::vector<std::string> dailyNotices_;
    bool dailyReady_ = false;
    bool dailyStarting_ = false;
    bool dailyWasBusy_ = false;   // last frame's busy flag: its falling edge notifies
    bool dailyScheduleOn_ = true; // false = a snapshot run: no task is submitted
    bool showingDaily_ = true;    // the chat area shows the daily view, not a pane
    void ensureDaily();
    void tickDaily(); // Append the daily session's new messages (and the driver's notices) to
    // dailyView_.chat, the same way the per-pane loop does.
    void refreshDailyChat();
    // The fixed slot table: index == Pane::id. A null entry is an Empty slot.
    std::array<std::unique_ptr<Pane>, kMaxPanes> panes_;
    int active_ = -1; // focused slot; -1 while showingDaily_ (focusedSlot() answers both)
    // The manifest (projv_files/studio_state.json). Off for one-shot runs.
    bool persistState_ = true;
    long long lastSleepSweepMs_ = 0;
    // The wish glow's fade state (design 05, P3-2): 0..1, and whether the last pass was
    // an idle one (the card is dimmer then, and the shader runs slower).
    float wishGlow_ = 0.0f;
    bool wishGlowDim_ = false;
    long long wishGlowMs_ = 0;
    bool demoWishGlow_ = false; // --demo-wish: hold the glow on for the screenshot
    // The Squad window's state and the run cards of this frame (design 05, P2).
    SquadUiState squadUi_;
    std::vector<SquadCardData> squadCards_;
    // Every squad run this session saw, runId -> name (design 06, fix 2). A run id is
    // recorded once and never overwritten: an old card of the same pane and a run
    // that finished in a background pane keep their own name after the pane moved on.
    std::map<std::string, std::string> squadRunNames_;
    // Shared chrome state.
    std::string modal_ = "none";
    bool slashOpen_ = false;
    int slashSelected_ = 0;
    std::vector<help_text::CmdHint> slashAll_;
    std::vector<help_text::CmdHint> slashRows_;
    // The composer's chip and the insert selector's rows. Front-end state only: the
    // pills reach the runtime as text through view_model::composeInput.
    std::vector<view_model::Pill> pills_;
    std::vector<view_model::Pill> attachments_; // composer attachments (design 06, part 2)
    std::string previewPath_;                   // the image the "preview" modal shows
    // Voice (design 06, part 3): one-shot transcription requests. A job owns its
    // result: the worker publishes with a release store on `done`, the UI reads it
    // after an acquire load (no mutex), a cancelled job's result is dropped by
    // generation, and a finished job is joined on a later poll -- the UI thread
    // never joins a request that is still in flight. `cancel` is handed to curl's
    // progress callback, so cancelling aborts the transfer itself.
    struct VoiceJob {
        std::atomic<bool> done{false};
        std::atomic<bool> cancel{false};
        bool ok = false; // written by the worker before `done`
        unsigned gen = 0;
        std::string text;  // written by the worker before `done`
        std::string error; // written by the worker before `done`
        std::thread thread;
    };
    VoiceState voice_ = VoiceState::Idle;
    std::atomic<unsigned> voiceGen_{0};
    std::vector<std::shared_ptr<VoiceJob>> voiceJobs_; // in flight, joined once done
    long long voiceStartMs_ = 0;                       // <0: demo Recording (frozen timer)
    long long voiceElapsedMs_ = 0;                     // the frozen timer of a demo overlay
    int voicePane_ = -1;      // the pane the recording started in (result target)
    bool voiceDaily_ = false; // the recording started in the Daily view
    void voicePoll();
    void voiceJoin();
    void voiceAppendText(const std::string& text, bool* fellBack);
    std::vector<InsertRow> insertRows_;
    bool insertOpen_ = false;
    bool demoInsert_ = false;
    int promptRows_ = 1;
    bool promptReload_ = false;
    int spinnerFrame_ = 0;
    bool reasoningExpanded_ = false;
    // Tool blocks fold to one line by default: they are the bulk of a transcript
    // and their results are read on demand, not while scrolling past.
    // --demo-chat pretends a turn is running, so an acceptance image can show the
    // spinner and the running state without a live model.
    bool demoBusy_ = false;
    // --demo-agents: rows appended to the strip so the card band can be looked at
    // without a squad. Empty in every other run, which is what keeps the band honest.
    std::vector<view_model::AgentRow> demoAgentRows_;
    std::string demoTodo_;
    std::vector<view_model::TaskRow> demoTaskRows_;
    // A growing "streamed answer" for --demo-stream: the only live signal of output
    // while a real turn runs (the provider reports usage only at the end), so the
    // throughput figure can be exercised without a model.
    std::string demoStreamText_;
    bool toolsCollapsed_ = true;
    // Same rule for squad runs: a debate is the noisiest thing in a transcript.
    bool squadsCollapsed_ = true;
    std::set<std::string> expandedKeys_; // rows the user opened by hand
    bool dock_ = true;
    bool wantExit_ = false;
    bool bannerShown_ = false;
    float dpiScale_ = 1.0f;
    int debugKeys_ = 0;
    // One-time startup: the first pane to become ready initialises the theme, the
    // "/" command table and the welcome dialog, because those used to run inside
    // App::initialize() on the UI thread (which is now off it).
    bool finishStartup_ = false;
    bool firstPaneReady_ = false;
    // Panes created this frame, waiting for their initialize() on the next tick.
    // A queue, not a single slot: two clicks in one frame must both be initialised.
    // It holds the Pane*, not its index: closing any pane shifts every index after
    // it, and a queued index would then point at a different session.
    std::vector<Pane*> pendingInit_;

    // The left column.
    ftree::Tree tree_;
    int treeSelected_ = 0;
    bool leftOpen_ = true;
    // Draggable chrome sizes. Not persisted on purpose: a restart is how the
    // defaults come back, and a saved pixel width is wrong on the next monitor.
    float leftWidthFrac_ = 0.26f; // left column as a share of the content width
    float dockWidthPx_ = 0.0f;    // 0 = the design token's dock width
    LeftTab leftTab_ = LeftTab::Sessions;
    bool beepPending_ = false;   // a pane's turn just ended; the platform layer beeps
    bool notifyPending_ = false; // ... and may also want to tell the desktop
    int contextPane_ = -1;
    std::string contextPath_;
    bool contextIsDir_ = false;

    ConfigForm form_;
    std::string themeHex_;
    bool paletteEdit_ = false;
    int themeField_ = 0;
    std::string themeStatus_;
    int listSelected_ = 0;
    std::vector<std::string> listPaths_; // paths, parallel to listRows_
    std::vector<std::string> listRows_;  // what the open dialog draws
    std::vector<std::string> modelRows_;
    std::vector<std::string> themeRows_;

    ISystemStats* stats_ = nullptr;
};

} // namespace studio
