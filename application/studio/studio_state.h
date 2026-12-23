// proJV studio -- the pane manifest (projv_files/studio_state.json) and the sleep rule.
//
// Plain data and arithmetic: no ImGui, no App, no SessionRuntime. The window reads
// the file once at start-up and writes it back whenever the table changes (a new
// pane, a close, a focus switch, a sleep/wake, a session or title that appeared).
// The unit tests pin the cleaning rules -- unknown version, bad rows, more than
// kMaxPanes rows, duplicate or missing ids, a focused id that is not on the table,
// and the 15-minute boundary -- without a window or a GPU.
//
// The manifest answers ONE question: who is on the desk and in which state. There
// are no timestamps and no inference rules in it.
#pragma once

#include <string>
#include <vector>

namespace studio {

// The fixed slot table: slot index 0..14 IS a pane's identity, and it survives a
// restart (the manifest stores it as `id`). The card shows "#<id + 1>".
inline constexpr int kMaxPanes = 15;
inline constexpr int kStudioStateVersion = 1;

// An awake slot that stays quiet and unfocused for this long loses its runtime and
// goes to sleep. Checked by a sweep in tick() every kSleepSweepMs.
inline constexpr long long kIdleSleepMs = 15LL * 60 * 1000;
inline constexpr long long kSleepSweepMs = 5LL * 1000;

// One row of the manifest: what the desk looked like for one pane.
struct PaneRecord {
    int id = 0;            // slot index 0..kMaxPanes-1, unique inside a manifest
    std::string workspace; // absolute directory the pane's tools resolve against
    std::string session;   // absolute .db path, "" while no session file exists
    std::string title;     // snapshot of session_meta.title (for a sleeping card)
    bool sleeping = true;  // true = no runtime instance; the card says "Sleeping zzZ"
};

struct StudioState {
    int version = kStudioStateVersion;
    int focused = -1; // slot index, -1 = the Daily view
    std::vector<PaneRecord> panes;
};

// What tick() knows about one awake slot when the sweep asks whether it may sleep.
struct SleepFacts {
    bool focused = false;         // the focused slot never sleeps
    bool ready = false;           // the instance finished initialising
    bool busy = false;            // the core is running a turn
    bool queued = false;          // a line is waiting in the engine's queue
    bool awaitApproval = false;   // a tool is waiting for an answer
    bool backgroundTasks = false; // a background task is still running
    long long idleMs = 0;         // since it last lost focus or last did something
};

// The one rule for "this slot may sleep now": not focused, instance ready, the core
// is doing nothing (a turn, a queued line, a pending approval and a running
// background task all count as doing something), and quiet for kIdleSleepMs.
bool sleepEligible(const SleepFacts& facts);

// Which slot's idle clock a focus move restarts: ONLY the slot that lost the focus,
// `before` (-1 = the move came from the Daily view, so nothing lost a slot's focus).
// The slot gaining the focus is never touched, and re-focusing the same slot is no
// move at all. Without this, one focus change pushed every background slot's clock
// forward and no background pane could ever reach its 15 minutes.
int idleBlurSlot(int before, int after);

// The chat-area state word while the DAILY view is on screen. The Daily is not a slot,
// and paneStateName(-1) answered "ready" whenever the assistant was not running; the
// word comes from the assistant's own state instead: "off" when it is not ready, the
// live word while it works, "idle" otherwise.
std::string dailyStateWord(bool ready, bool haveRuntime, bool busy);

// ---- the wish cards (design 05, P3-2) ------------------------------------
//
// The three wish notices the engine emits ("[wish] started: …", "**Wish stopped**
// (reason)…", "[wish] cancelled…") are turned into one card each by the Studio. The
// parsing is plain string work so it can be pinned without a window; an unknown
// reason or any other [wish] notice ([wish] active: …) is not a card.
struct WishCard {
    enum class Kind {
        Start,    // "[wish] started: <goal>"
        Complete, // todo:done
        Needs,    // blocked: <why>
        Stopped,  // idle: …  or  passes: N (the ceiling)
        Cancelled // "[wish] cancelled. …"
    };
    Kind kind = Kind::Start;
    std::string
        title; // "Wish" / "Wish complete" / "Wish needs you" / "Wish stopped" / "Wish cancelled"
    std::string main;                   // the objective (start) or the one main sentence (end)
    std::string hint;                   // the dim second line under a start card, "" otherwise
    std::string reason;                 // the raw stop reason (hover), "" when there is none
    std::vector<std::string> decisions; // "- <text>" items, prefix removed
    std::vector<std::string> stillOpen; // remaining checklist lines, as the engine wrote them
};

// Parse one notice text. False when the text is not a wish notice this draws as a
// card (then it stays an ordinary text row).
bool parseWishNotice(const std::string& text, WishCard* out);

// The identity line on a card: "<leaf> : <title>", with "New session" standing in
// while the session database has no title yet. paneIdentityLine prefixes the slot
// number: "#3 projV : New session".
std::string workspaceLeaf(const std::string& workspace);
std::string sessionTitleOrNew(const std::string& title);
std::string paneIdentityLine(int id, const std::string& workspace, const std::string& title);

// Clean up a state that came from the reader, a test or a hand-edited file:
//   - rows without a workspace are dropped;
//   - at most kMaxPanes rows, in file order;
//   - an id that is out of range, missing or already taken is re-assigned to the
//     smallest free slot, in file order;
//   - `focused` naming no row becomes -1 (the Daily view);
//   - the invariant "focused => awake" is enforced (that row's sleeping -> false).
// `notes`, when given, receives one line per repair (the caller logs them).
StudioState sanitizeStudioState(const StudioState& in, std::vector<std::string>* notes = nullptr);

// Pretty JSON the way the design writes it: "version", "focused", then "panes",
// each row "id", "workspace", "session", "title", "sleeping"; 2-space indent, one
// trailing newline. Meant to be read and hand-edited.
std::string studioStateJson(const StudioState& state);

// Read a manifest. False (and *out untouched) when the file is missing, is not
// JSON, or carries a version this build does not know: the caller then starts on
// an empty desk, which is what the Daily view already is. What came back went
// through sanitizeStudioState(); `notes` receives the repairs it made, if given.
bool readStudioState(const std::string& path, StudioState* out,
                     std::vector<std::string>* notes = nullptr);

// Atomic write: a temporary file in the same directory, then a rename over the
// target. False when either step failed; the caller only logs it (debug log).
bool writeStudioState(const std::string& path, const StudioState& state);

} // namespace studio
