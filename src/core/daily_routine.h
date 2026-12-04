#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

// proJV's resident daily assistant: projv_files/daily/routine.json decides
// WHAT runs and WHEN, this file decides that it runs at all.
//
// Only the studio has this: the TUI and the headless paths own no scheduler, and
// nothing here is linked into projv_lib's action surface. The pane itself is an
// ordinary SessionRuntime; the driver only submits lines to it and tidies the
// files afterwards, so no new turn machinery exists.
namespace daily {

struct Task {
    std::string id;
    std::string period; // daily | weekly | monthly | yearly
    std::string at;     // "HH:MM", local time
    int weekday = -1;   // weekly: 0 = Sunday .. 6 = Saturday
    int day = -1;       // monthly: 1..31, yearly: 1..31
    int month = -1;     // yearly: 1..12
    std::string prompt;
    std::string instructions; // optional, relative to projv_files/daily
    std::string output;       // template, relative to projv_files/daily
    std::string format;
    std::string absorb; // daily | weekly | monthly, or empty
};

struct Routine {
    std::string paneTitle = "Daily";
    int dbDays = 7;
    std::vector<Task> tasks;
};

// Local wall clock, filled by clockNow(). A struct rather than std::tm so a test
// can hand in any moment, including the last minute of a month.
struct Now {
    int year = 1970;
    int month = 1;
    int day = 1;
    int weekday = 4; // 0 = Sunday
    int hour = 0;
    int minute = 0;
};
Now clockNow();

// -- pure core (all tested) ---------------------------------------------
bool parseRoutineJson(const std::string& json, Routine& out, std::string& error);
std::string stateJson(const std::map<std::string, std::string>& lastRun);
bool parseStateJson(const std::string& json, std::map<std::string, std::string>& out);

// "YYYY-MM-DD HH:MM" -- the stamp stored per task, so a restart inside the same
// minute does not run the same task twice.
std::string stampAt(const Now& now, int hour, int minute);
// Is `task` due at `now`, given the stamp of its previous submission ("" = never)?
// Fills `slot` with the stamp of the slot being triggered.
bool isDue(const Task& task, const Now& now, const std::string& lastStamp, std::string& slot,
           std::string& error);

// {date} 2026-12-04, {week} 2026-W49, {month} 2026-12, {year} 2026.
std::string expandOutput(const std::string& pattern, const Now& now);
// The line handed to SessionRuntime::submit(): task header, prompt, the optional
// instruction file, the absolute output path and the format requirement.
std::string buildSubmission(const Task& task, const std::string& instructionsText,
                            const Now& now, const std::string& dailyRoot);

// Files a parent report absorbs (absolute paths), newest-first order irrelevant.
std::vector<std::string> reportsToAbsorb(const Task& task, const Now& now,
                                         const std::string& dailyRoot);

// Create projv_files/daily/{prompt.md,routine.json,routine/*.md,db,reports} when
// missing. Never overwrites: a routine the user edited is the user's.
void ensureFiles(const std::string& dailyRoot);
// -- the part that touches the disk -------------------------------------
// Every frame, throttled to one poll per minute. Reads routine.json and
// state.json only when their mtime changed, submits due tasks, prunes old day
// databases and removes the reports a successful parent report absorbed.
struct Host {
    // Submit one line to the daily runtime; true when a turn started (a queued
    // line returns false and is drained by the runtime's own queue).
    std::function<bool(const std::string&)> submit;
    // Switch the daily runtime to a day database (newChat + useSessionFile).
    // False = the runtime is busy; the driver retries on the next poll.
    std::function<bool(const std::string& dbPath)> newDay;
    // Start the day over in `dbPath` (used when the transcript has run away).
    // False = busy, try next poll.
    std::function<bool(const std::string& dbPath)> resetDay;
    // Messages in the conversation on screen, -1 when unknown. Cheap: it reads the
    // runtime's in-memory session, not the file.
    std::function<int()> dayMessageCount;
    // A one-line note for the pane's transcript (a parse error, a pruned report).
    std::function<void(const std::string&)> notice;
};

// A day conversation past this many messages is not the record of a day's work any
// more, it is a loop that got away. Loading one of those on the UI thread is what
// made the window sit at "not responding" for tens of seconds, so the day starts
// over instead of being loaded. The reports on disk are the record.
constexpr int kMaxDayMessages = 400;

class Driver {
  public:
    // `dailyRoot` is projv_files/daily (created when missing).
    explicit Driver(std::string dailyRoot);
    const std::string& root() const { return root_; }
    const std::string& title() const { return routine_.paneTitle; }
    // The day database currently in use ("YYYY-MM-DD.db"), "" until the first poll.
    const std::string& currentDay() const { return day_; }

    // Called every frame; does its own throttling. `nowMs` is a monotonic
    // millisecond clock (App::monotonicMs), so a test can drive it.
    void poll(const Host& host, long long nowMs);

  private:
    void reloadIfChanged(bool force);
    void rollDay(const Host& host, const Now& now);
    void runDue(const Host& host, const Now& now);
    // A parent report is "written" only when its file exists and is non-empty; only
    // then are the reports it absorbed deleted. Runs on every poll, so a failed run
    // keeps its sources and the next successful one consumes them.
    void finishAbsorb(const Host& host, const Now& now);
    void pruneDatabases(const Now& now);
    void saveState();
    std::string dbPathFor(const Now& now) const;
    std::string root_;
    Routine routine_;
    std::map<std::string, std::string> lastRun_;
    std::string routineMtime_;
    std::string stateMtime_;
    std::string day_; // "YYYY-MM-DD"
    long long lastPollMs_ = -1;
    bool loaded_ = false;
};

} // namespace daily
