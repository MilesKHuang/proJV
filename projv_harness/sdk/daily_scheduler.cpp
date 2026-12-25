// projv::DailyScheduler -- a controller that drives a plain Harness (E5).
//
// The split this file is built on (design 8): daily is not a second runtime and not a
// config field. It is a CONTROLLER. It owns the daily root (routine, state, reports,
// day databases), decides when a task is due, and hands the line to a Harness that
// does not know daily exists. The engine's own "when to start a turn" is the app's
// frame loop; here it is pollOnce(), called by the host.
//
// One thread, the host's: pollOnce() runs on the caller's thread and the scheduler
// starts none of its own (the background loop was removed 2026-12-20 -- on Android it
// switched the day database from its own thread while the harness worker was lazily
// creating a session file, and the two raced on Storage).
//
// Two layers, deliberately not mixed (design 7.0): DailyScheduler is the OUTER driver
// (when does a turn start), the engine's turn chain is the INNER one (does this turn
// continue). `onDue` + `activate(Func::Wish, ...)` is exactly the composition the
// design describes: a scheduled task that starts a wish, which keeps its own turns
// going until its TODO list is empty.
#include "sdk/harness_impl.h"

#include "core/runtime/daily_routine.h"

#include <ctime>
#include "platform/fs_compat.h"
#include <fstream>
#include <iterator>

namespace projv {
namespace {

daily::Task toEngine(const DailyTaskDef& d) {
    daily::Task t;
    t.id = d.id;
    t.period = d.period;
    t.at = d.at;
    t.weekday = d.weekday;
    t.day = d.day;
    t.month = d.month;
    t.prompt = d.prompt;
    t.instructions = d.instructions;
    t.output = d.output;
    t.format = d.format;
    t.absorb = d.absorb;
    t.cleanup = d.cleanup.empty() ? std::string("llm") : d.cleanup;
    t.covers = d.covers.empty() ? std::string("current") : d.covers;
    return t;
}

DailyTaskDef toSdk(const daily::Task& t) {
    DailyTaskDef d;
    d.id = t.id;
    d.period = t.period;
    d.at = t.at;
    d.weekday = t.weekday;
    d.day = t.day;
    d.month = t.month;
    d.prompt = t.prompt;
    d.instructions = t.instructions;
    d.output = t.output;
    d.format = t.format;
    d.absorb = t.absorb;
    d.cleanup = t.cleanup;
    d.covers = t.covers;
    return d;
}

daily::Routine toEngine(const DailyRoutine& r) {
    daily::Routine out;
    out.paneTitle = r.paneTitle.empty() ? std::string("Daily") : r.paneTitle;
    out.dbDays = r.dbDays;
    for (const DailyTaskDef& d : r.tasks)
        out.tasks.push_back(toEngine(d));
    return out;
}

DailyRoutine toSdk(const daily::Routine& r) {
    DailyRoutine out;
    out.paneTitle = r.paneTitle;
    out.dbDays = r.dbDays;
    for (const daily::Task& t : r.tasks)
        out.tasks.push_back(toSdk(t));
    return out;
}

daily::Now makeNow(int year, int month, int day, int hour, int minute, int weekday) {
    daily::Now n;
    n.year = year;
    n.month = month;
    n.day = day;
    n.hour = hour;
    n.minute = minute;
    if (weekday >= 0) {
        n.weekday = weekday;
        return n;
    }
    // The weekday a schedule file never states and a task's own rule reads: derive it
    // from the date so a caller can pin "the 1st" without also knowing it was a Friday.
    std::tm tm{};
    tm.tm_year = year - 1900;
    tm.tm_mon = month - 1;
    tm.tm_mday = day;
    tm.tm_hour = hour;
    tm.tm_min = minute;
    tm.tm_isdst = -1;
    std::mktime(&tm);
    n.weekday = tm.tm_wday < 0 ? 0 : tm.tm_wday;
    return n;
}

} // namespace

bool parseRoutine(const std::string& json, DailyRoutine& out, std::string& error) {
    daily::Routine parsed;
    if (!daily::parseRoutineJson(json, parsed, error)) return false;
    out = toSdk(parsed);
    return true;
}

DailyRoutine parseRoutine(const std::string& json) {
    DailyRoutine out;
    std::string error;
    if (!parseRoutine(json, out, error)) throw std::runtime_error(error);
    return out;
}

std::string readFileText(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return std::string();
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

struct DailyScheduler::Impl {
    DailyScheduler* owner = nullptr;
    Harness* harness = nullptr;
    std::unique_ptr<daily::Driver> driver;
    std::string root;
    std::string error;
    int dbDays = 7;
    bool persists = false;

    int poll(long long nowMs) {
        if (!driver || !harness) return 0;
        int fired = 0;
        daily::Host host;
        const auto hook = owner->onDue;
        if (hook) {
            // The host drives the turn itself; the default submit stays silent, or the
            // task would run twice.
            host.onTask = [hook, &fired](const daily::Task& t, const std::string& submission) {
                ++fired;
                DueTask due;
                due.id = t.id;
                due.period = t.period;
                due.prompt = t.prompt;
                due.submission = submission;
                hook(due);
            };
        } else if (owner->onSubmit) {
            // The host's own submit instead of the default one.
            const auto submit = owner->onSubmit;
            host.submit = [submit, &fired](const std::string& line) {
                const bool accepted = submit(line);
                if (accepted) ++fired;
                return accepted;
            };
        } else {
            host.submit = [this, &fired](const std::string& line) {
                harness->submitAsync(line);
                ++fired;
                return true;
            };
        }
        // A day database switch is "new chat + open that file", in the order the Studio
        // daily pane has always used (studio_app.cpp, host.newDay): a running turn keeps
        // the dialog (try again on the next poll -- loadSession() would refuse, and
        // useSessionFile() reports true after a refused switch, which would lose the
        // roll for the day); then a fresh conversation, which carries the harness's
        // current role; then the day's file. A host with its own way of starting that
        // conversation (Studio: SessionRuntime::newChat plus its prompt refresh, which
        // also resets its view) plugs onNewDay. A harness that does not persist has no
        // database to switch, and answering false would skip every poll forever -- so it
        // answers yes and does nothing.
        host.newDay = [this](const std::string& dbPath) {
            if (!persists) return true;
            if (harness->isBusy()) return false;
            if (owner->onNewDay)
                owner->onNewDay();
            else
                harness->newChat();
            return harness->loadSession(dbPath);
        };
        host.notice = [this](const std::string& text) {
            error = text;
            if (owner->onNotice) owner->onNotice(text);
        };
        driver->poll(host, nowMs);
        return fired;
    }
};

DailyScheduler::DailyScheduler(Harness& harness, const DailyRoutine& routine,
                               const std::string& dailyRoot)
    : impl_(std::make_unique<Impl>()) {
    impl_->owner = this;
    impl_->harness = &harness;
    impl_->persists = harness.persistsToDisk();
    impl_->dbDays = routine.dbDays;
    impl_->root = dailyRoot.empty()
                      ? (fs::path(harness.workspace()) / "projv_files" / "daily").string()
                      : dailyRoot;
    // The driver's constructor seeds routine.json / prompt.md / db/ / reports/ when they
    // are missing, and never overwrites one the user edited.
    impl_->driver = std::make_unique<daily::Driver>(impl_->root);
    // The routine the caller wrote is the routine that runs: the file on disk is a
    // starting state for the app, not an override for a program (design 8).
    impl_->driver->setRoutine(toEngine(routine));
}

DailyScheduler::DailyScheduler(Harness& harness, const std::string& dailyRoot)
    : impl_(std::make_unique<Impl>()) {
    impl_->owner = this;
    impl_->harness = &harness;
    impl_->persists = harness.persistsToDisk();
    impl_->root = dailyRoot.empty()
                      ? (fs::path(harness.workspace()) / "projv_files" / "daily").string()
                      : dailyRoot;
    // File-driven: no setRoutine(), so the driver re-reads routine.json whenever it
    // changes -- what the Studio daily pane has always done.
    impl_->driver = std::make_unique<daily::Driver>(impl_->root);
}

DailyScheduler::~DailyScheduler() = default;

const std::string& DailyScheduler::root() const {
    return impl_->root;
}
const std::string& DailyScheduler::error() const {
    return impl_->error;
}
const std::string& DailyScheduler::title() const {
    return impl_->driver->title();
}
int DailyScheduler::dbDays() const {
    return impl_->dbDays;
}
const std::string& DailyScheduler::currentDay() const {
    static const std::string kEmpty;
    return impl_->driver ? impl_->driver->currentDay() : kEmpty;
}

int DailyScheduler::pollOnce(long long nowMs) {
    return impl_->poll(nowMs);
}

void DailyScheduler::setClock(int year, int month, int day, int hour, int minute, int weekday) {
    if (!impl_->driver) return;
    const daily::Now fixed = makeNow(year, month, day, hour, minute, weekday);
    impl_->driver->setClock([fixed] { return fixed; });
}

void DailyScheduler::clearClock() {
    if (impl_->driver) impl_->driver->setClock(nullptr);
}

} // namespace projv
