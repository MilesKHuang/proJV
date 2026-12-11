// E5 -- daily drives a plain Harness (design 8).
//
// What it proves: a due task reaches onDue with the line the scheduler built (and that
// line names the report path inside the daily root); dbDays > 0 rolls a database per
// day while dbDays == 0 keeps ONE; and the harness does not know daily exists.
//
// The clock is pinned, so this runs the same way at any hour on any day.
#include "support.h"

namespace {

projv::DailyRoutine routine(int dbDays, bool withWeekly = true) {
    projv::DailyRoutine r;
    r.dbDays = dbDays;
    projv::DailyTaskDef brief;
    brief.id = "morning-brief";
    brief.period = "daily";
    brief.at = "09:00";
    brief.prompt = "Summarize what changed in the repo since yesterday.";
    brief.output = "reports/daily/{date}.md";
    brief.format = "markdown";
    r.tasks.push_back(brief);
    if (!withWeekly) return r;
    projv::DailyTaskDef review = brief;
    review.id = "weekly-review";
    review.period = "weekly";
    review.weekday = 4; // Thursday: 2026-12-10 is one
    review.absorb = "daily";
    review.covers = "previous";
    review.output = "reports/weekly/{week}.md";
    r.tasks.push_back(review);
    return r;
}

int dbFiles(const std::filesystem::path& dir, const std::string& prefix = "") {
    int n = 0;
    std::error_code ec;
    for (const auto& e : std::filesystem::directory_iterator(dir, ec))
        if (e.path().extension() == ".db" && e.path().filename().string().rfind(prefix, 0) == 0)
            ++n;
    return n;
}

// A harness whose fake just says ok; `persist` decides whether a database exists.
projv::HarnessConfig config(const std::filesystem::path& ws, bool persist, int argc,
                            char** argv) {
    projv::HarnessConfig cfg = ex::config(ws, argc, argv,
                                          [](const std::vector<projv::TestMessage>&) {
                                              return projv::TestReply("report written");
                                          });
    cfg.persistToDisk = persist;
    return cfg;
}

} // namespace

int main(int argc, char** argv) {
    ex::Checks t;
    const auto base = ex::tmpDir("projv_e5_daily");

    // 1: a due task, its submission, and the stamp that stops a second run.
    {
        const auto ws = base / "one";
        projv::Harness h(config(ws, false, argc, argv));
        t.check(h.ok(), "plain harness initialized (daily is a controller, not config)");
        projv::DailyScheduler daily(h, routine(7), (ws / "daily").string());
        std::vector<projv::DueTask> due;
        daily.onDue = [&due](const projv::DueTask& task) { due.push_back(task); };
        daily.setClock(2026, 12, 10, 9, 0); // Thursday 09:00: both tasks are due
        t.check(daily.pollOnce(1000) == 2, "both tasks came due at their own minute");
        std::error_code ec;
        const std::string want = (ws / "daily" / "reports" / "daily" / "2026-12-10.md").string();
        bool named = false;
        for (const auto& task : due) named |= task.submission.find(want) != std::string::npos;
        t.check(named, "the submission names the report path inside the daily root");
        t.check(daily.pollOnce(62000) == 0, "a task does not run twice for the same slot");
    }

    // 2: dbDays == 0 keeps one database; dbDays > 0 rolls one per day.
    for (int dbDays : {0, 7}) {
        const auto ws = base / (dbDays == 0 ? "single" : "perday");
        projv::Harness h(config(ws, true, argc, argv));
        projv::DailyScheduler daily(h, routine(dbDays, /*withWeekly=*/false),
                                    (ws / "daily").string());
        int runs = 0;
        daily.onDue = [&runs](const projv::DueTask&) { ++runs; };
        daily.setClock(2026, 12, 10, 9, 0);
        daily.pollOnce(1000);
        daily.setClock(2026, 12, 11, 9, 0); // the next day
        daily.pollOnce(62000);
        t.check(runs == 2, dbDays == 0 ? "dbDays=0: the task ran on both days"
                                       : "dbDays=7: the task ran on both days");
        const auto dir = ws / "daily" / "db";
        if (dbDays == 0) {
            t.check(dbFiles(dir) == 1 && dbFiles(dir, "daily") == 1,
                    "dbDays=0: exactly one database, db/daily.db");
        } else {
            t.check(dbFiles(dir, "2026-12-10") == 1 && dbFiles(dir, "2026-12-11") == 1,
                    "dbDays=7: one database per day");
        }
    }

    std::error_code ec;
    std::filesystem::remove_all(base, ec);
    return t.exitCode("e5_daily");
}
