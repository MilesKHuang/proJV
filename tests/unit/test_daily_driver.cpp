// P2: the daily driver's pure logic. No pane, no network, no wall clock: the
// moment is handed in, so "does 08:30 fire once and only once" is a real assertion
// instead of a sleep.
#include "doctest.h"

#include "core/runtime/daily_routine.h"

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

daily::Now at(int y, int mo, int d, int wd, int h, int mi) {
    daily::Now n;
    n.year = y;
    n.month = mo;
    n.day = d;
    n.weekday = wd;
    n.hour = h;
    n.minute = mi;
    return n;
}

daily::Task task(const std::string& period, const std::string& atTime) {
    daily::Task t;
    t.id = "news-" + period;
    t.period = period;
    t.at = atTime;
    t.prompt = "collect the news";
    t.output = "reports/" + period + "/{date}.md";
    t.format = "Markdown";
    return t;
}

bool has(const std::string& hay, const std::string& needle) {
    return hay.find(needle) != std::string::npos;
}

} // namespace

TEST_CASE("daily: a daily task fires once, at or after its time") {
    const daily::Task t = task("daily", "08:30");
    std::string slot, err;

    // 08:29 -- today's slot has not arrived yet, and yesterday's is NOT caught up:
    // a brief missed while the machine was off is history.
    CHECK_FALSE(daily::isDue(t, at(2026, 12, 4, 5, 8, 29), "", slot, err));
    CHECK(slot == "2026-12-04 08:30");

    // 08:30 -- due, and the slot is today's.
    CHECK(daily::isDue(t, at(2026, 12, 4, 5, 8, 30), "", slot, err));
    CHECK(slot == "2026-12-04 08:30");

    // Same slot already recorded: not due again, whatever the minute.
    CHECK_FALSE(daily::isDue(t, at(2026, 12, 4, 5, 9, 15), slot, slot, err));
    // The next day's slot is due again.
    CHECK(daily::isDue(t, at(2026, 12, 5, 6, 8, 30), "2026-12-04 08:30", slot, err));
    CHECK(slot == "2026-12-05 08:30");
}

TEST_CASE("daily: a weekly task waits for its weekday") {
    daily::Task t = task("weekly", "18:30");
    t.weekday = 5; // Friday
    std::string slot, err;

    // 2026-12-04 is a Friday (weekday 5). Before 18:30: this week's slot has not
    // arrived, and last Friday's is not caught up.
    CHECK_FALSE(daily::isDue(t, at(2026, 12, 4, 5, 18, 0), "2026-11-27 18:30", slot, err));
    CHECK(slot == "2026-12-04 18:30");
    // At 18:30: due.
    CHECK(daily::isDue(t, at(2026, 12, 4, 5, 18, 30), "2026-11-27 18:30", slot, err));
    CHECK(slot == "2026-12-04 18:30");
    // Saturday and Sunday belong to the same (already-run) slot: not due.
    CHECK_FALSE(daily::isDue(t, at(2026, 12, 5, 6, 10, 0), "2026-12-04 18:30", slot, err));
    CHECK_FALSE(daily::isDue(t, at(2026, 12, 6, 0, 23, 0), "2026-12-04 18:30", slot, err));
}

TEST_CASE("daily: a monthly task clamps to a short month and never comes early") {
    daily::Task t = task("monthly", "09:00");
    t.day = 31;
    std::string slot, err;

    // 1 March: March's slot is the 31st, so nothing is due yet.
    CHECK_FALSE(daily::isDue(t, at(2026, 3, 1, 0, 10, 0), "2026-02-28 09:00", slot, err));
    CHECK(slot == "2026-03-31 09:00");

    // On the 31st at 09:00: due, and the slot is that day.
    CHECK(daily::isDue(t, at(2026, 3, 31, 2, 9, 0), "2026-02-28 09:00", slot, err));
    CHECK(slot == "2026-03-31 09:00");

    // February has no 31st: the slot clamps to the 28th (2026 is not a leap year).
    daily::Task feb = t;
    CHECK(daily::isDue(feb, at(2026, 2, 28, 6, 9, 0), "2026-01-31 09:00", slot, err));
    CHECK(slot == "2026-02-28 09:00");
    CHECK_FALSE(daily::isDue(feb, at(2026, 2, 28, 6, 8, 59), "2026-01-31 09:00", slot, err));
}

TEST_CASE("daily: a yearly task covers the whole year it fired in") {
    daily::Task t = task("yearly", "09:00");
    t.month = 1;
    t.day = 1;
    std::string slot, err;

    CHECK(daily::isDue(t, at(2026, 1, 1, 4, 9, 0), "2025-01-01 09:00", slot, err));
    CHECK(slot == "2026-01-01 09:00");
    // Any other day of 2026 is the same slot: it already ran.
    CHECK_FALSE(daily::isDue(t, at(2026, 7, 4, 6, 12, 0), "2026-01-01 09:00", slot, err));
    CHECK(slot == "2026-01-01 09:00");
}

TEST_CASE("daily: a broken task says why instead of guessing") {
    std::string slot, err;
    daily::Task bad = task("weekly", "18:30"); // no weekday
    CHECK_FALSE(daily::isDue(bad, at(2026, 12, 4, 5, 18, 30), "", slot, err));
    CHECK(has(err, "weekday"));

    err.clear();
    daily::Task badAt = task("daily", "25:00");
    CHECK_FALSE(daily::isDue(badAt, at(2026, 12, 4, 5, 9, 0), "", slot, err));
    CHECK(has(err, "at"));
}

TEST_CASE("daily: output placeholders expand to the slot's own identifiers") {
    const daily::Now now = at(2026, 12, 4, 5, 8, 30);
    CHECK(daily::expandOutput("reports/daily/{date}.md", now) == "reports/daily/2026-12-04.md");
    CHECK(daily::expandOutput("reports/monthly/{month}.md", now) == "reports/monthly/2026-12.md");
    CHECK(daily::expandOutput("reports/yearly/{year}.md", now) == "reports/yearly/2026.md");
    // 2026-12-04 is the Friday of ISO week 49.
    CHECK(daily::expandOutput("reports/weekly/{week}.md", now) == "reports/weekly/2026-W49.md");
    // The last days of December that belong to week 53 of the same year, and the
    // first days of January that belong to the previous year's last week: an
    // anchor on the 1st of the month instead of Thursday gets both wrong.
    CHECK(daily::expandOutput("{week}", at(2027, 1, 1, 5, 10, 0)) == "2026-W53");
    CHECK(daily::expandOutput("{week}", at(2026, 1, 1, 4, 10, 0)) == "2026-W01");
}

TEST_CASE("daily: the submitted line carries the task, its output path and the format") {
    daily::Task t = task("daily", "08:30");
    t.instructions = "routine/daily.md";
    t.absorb = "";
    const daily::Now now = at(2026, 12, 4, 5, 8, 30);
    const std::string text = daily::buildSubmission(t, "read primary sources", now, "/root/daily");

    CHECK(has(text, "news-daily"));
    CHECK(has(text, "collect the news"));
    CHECK(has(text, "read primary sources"));
    // The path handed to the model is ABSOLUTE: a relative one would resolve
    // against the workspace, which is not where the reports live.
    const std::string expected =
        (std::filesystem::path("/root/daily") / "reports/daily/2026-12-04.md")
            .lexically_normal()
            .string();
    CHECK(has(text, expected));
    CHECK(has(text, "Format: Markdown"));
    CHECK_FALSE(has(text, "null"));
}

TEST_CASE("daily: routine.json parses, and a bad task is skipped, not fatal") {
    const std::string json = R"({
      "version": 1,
      "pane": { "title": "Briefing" },
      "retention": { "dbDays": 3 },
      "tasks": [
        { "id": "ok", "period": "daily", "at": "08:30", "prompt": "p",
          "output": "reports/daily/{date}.md", "format": "Markdown" },
        { "id": "bad-time", "period": "daily", "at": "8:30", "prompt": "p" },
        { "id": "bad-period", "period": "hourly", "at": "08:30", "prompt": "p" }
      ]
    })";
    daily::Routine r;
    std::string err;
    REQUIRE(daily::parseRoutineJson(json, r, err));
    CHECK(r.paneTitle == "Briefing");
    CHECK(r.dbDays == 3);
    REQUIRE(r.tasks.size() == 1);
    CHECK(r.tasks[0].id == "ok");

    daily::Routine broken;
    err.clear();
    CHECK_FALSE(daily::parseRoutineJson("{not json", broken, err));
    CHECK_FALSE(err.empty());
    // No usable task is an error too: the pane would sit there doing nothing and
    // never say why.
    err.clear();
    CHECK_FALSE(daily::parseRoutineJson("{\"tasks\":[]}", broken, err));
}

TEST_CASE("daily: state.json round-trips the last submission per task") {
    std::map<std::string, std::string> last{{"news-daily", "2026-12-04 08:30"}};
    const std::string json = daily::stateJson(last);
    std::map<std::string, std::string> back;
    REQUIRE(daily::parseStateJson(json, back));
    REQUIRE(back.size() == 1);
    CHECK(back["news-daily"] == "2026-12-04 08:30");
    // A missing or empty state file is a first run, not an error.
    CHECK(daily::parseStateJson("", back));
    CHECK(back.empty());
    CHECK_FALSE(daily::parseStateJson("{broken", back));
}

TEST_CASE("daily: absorb deletes only the reports of the period being summarised") {
    std::error_code ec;
    const fs::path root = fs::temp_directory_path(ec) / "projv_daily_absorb";
    fs::remove_all(root, ec);
    fs::create_directories(root / "reports" / "daily", ec);
    fs::create_directories(root / "reports" / "weekly", ec);

    const auto touch = [](const fs::path& p) {
        std::ofstream f(p, std::ios::binary);
        f << "report\n";
    };
    touch(root / "reports" / "daily" / "2026-11-27.md"); // last week (Friday)
    touch(root / "reports" / "daily" / "2026-12-01.md"); // this week (Tuesday)
    touch(root / "reports" / "daily" / "2026-12-04.md"); // this week (Friday)
    touch(root / "reports" / "daily" / "notes.md");      // not a report name
    touch(root / "reports" / "weekly" / "2026-W48.md");  // last week
    touch(root / "reports" / "weekly" / "2026-W49.md");  // this week

    // The weekly task runs on Friday 2026-12-04 (ISO week 49).
    daily::Task weekly;
    weekly.id = "news-weekly";
    weekly.period = "weekly";
    weekly.absorb = "daily";
    daily::Now now;
    now.year = 2026;
    now.month = 12;
    now.day = 4;
    now.weekday = 5;
    now.hour = 18;
    now.minute = 30;

    const std::vector<std::string> got = daily::reportsToAbsorb(weekly, now, root.string());
    REQUIRE(got.size() == 2);
    // This week's dailies only. Last week's is history, and a name that is not a
    // report is never deleted.
    CHECK(got[0].find("2026-12-01.md") != std::string::npos);
    CHECK(got[1].find("2026-12-04.md") != std::string::npos);

    // A monthly task absorbing weeklies takes only the weeks its month owns: the
    // week belongs to the month of its Thursday.
    daily::Task monthly;
    monthly.period = "monthly";
    monthly.absorb = "weekly";
    daily::Now dec1;
    dec1.year = 2026;
    dec1.month = 12;
    dec1.day = 1;
    dec1.weekday = 2;
    dec1.hour = 9;
    const std::vector<std::string> weeks = daily::reportsToAbsorb(monthly, dec1, root.string());
    // 2026-W48's Thursday is 2026-11-26, so it belongs to November: kept.
    REQUIRE(weeks.size() == 1);
    CHECK(weeks[0].find("2026-W49.md") != std::string::npos);

    // Nothing to absorb: an empty field means "keep everything".
    daily::Task none;
    none.period = "weekly";
    CHECK(daily::reportsToAbsorb(none, now, root.string()).empty());

    fs::remove_all(root, ec);
}

// -- cleanup and covers: who deletes, and which period the report is about ------

namespace {

fs::path freshDailyRoot(const std::string& tag) {
    std::error_code ec;
    const fs::path root = fs::temp_directory_path(ec) / ("projv_daily_" + tag);
    fs::remove_all(root, ec);
    fs::create_directories(root / "reports" / "daily", ec);
    fs::create_directories(root / "reports" / "weekly", ec);
    fs::create_directories(root / "reports" / "monthly", ec);
    fs::create_directories(root / "reports" / "yearly", ec);
    return root;
}

void touchFile(const fs::path& p) {
    std::ofstream f(p, std::ios::binary);
    f << "report\n";
}

std::string readText(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

// The v1 role's own wording: the exact anchors upgradeDailyText() looks for.
const char* const kPromptV1Bullet =
    "- A weekly/monthly/yearly task absorbs its children: read the reports named in\n"
    "  the message, then write the parent report. Deleting the children is the\n"
    "  driver's job, never yours.";
const char* const kPromptV1Tools =
    "tools available: read_file, list_dir, grep_files, file_search, web_search, "
    "fetch_url, md_file, write_file, edit_file, update_todo\n";

} // namespace

TEST_CASE("daily: the submission names every child and asks for absorb_report") {
    const fs::path root = freshDailyRoot("submit");
    touchFile(root / "reports" / "daily" / "2026-12-01.md"); // this week (Tuesday)
    touchFile(root / "reports" / "daily" / "2026-12-04.md"); // this week (Friday)
    touchFile(root / "reports" / "daily" / "2026-11-27.md"); // last week: history

    daily::Task t = task("weekly", "18:30");
    t.weekday = 5;
    t.absorb = "daily";
    t.output = "reports/weekly/{week}.md";
    const std::string text =
        daily::buildSubmission(t, "", at(2026, 12, 4, 5, 18, 30), root.string());

    // This week's dailies, by absolute path; last week's is none of its business.
    const fs::path first = root / "reports" / "daily" / "2026-12-01.md";
    const fs::path second = root / "reports" / "daily" / "2026-12-04.md";
    CHECK(has(text, first.lexically_normal().string()));
    CHECK(has(text, second.lexically_normal().string()));
    CHECK_FALSE(has(text, "2026-11-27.md"));
    // And the one instruction that replaces the driver's own deletion.
    CHECK(has(text, "absorb_report"));
    CHECK(has(text, "When the parent report is written and not empty"));

    std::error_code ec;
    fs::remove_all(root, ec);
}

TEST_CASE("daily: an empty window is said out loud and asks for nothing") {
    const fs::path root = freshDailyRoot("empty");
    daily::Task t = task("weekly", "18:30");
    t.weekday = 5;
    t.absorb = "daily";
    t.output = "reports/weekly/{week}.md";
    const std::string text =
        daily::buildSubmission(t, "", at(2026, 12, 4, 5, 18, 30), root.string());

    CHECK(has(text, "none yet"));
    CHECK(has(text, "do not go looking for older ones"));
    // Nothing to absorb means nothing to call: a tool that refuses an empty list
    // must not be requested.
    CHECK_FALSE(has(text, "absorb_report"));

    std::error_code ec;
    fs::remove_all(root, ec);
}

TEST_CASE("daily: cleanup=keep reads the children and never names the tool") {
    const fs::path root = freshDailyRoot("keep");
    touchFile(root / "reports" / "daily" / "2026-12-04.md");

    daily::Task t = task("weekly", "18:30");
    t.weekday = 5;
    t.absorb = "daily";
    t.cleanup = "keep";
    t.output = "reports/weekly/{week}.md";
    const std::string text =
        daily::buildSubmission(t, "", at(2026, 12, 4, 5, 18, 30), root.string());

    CHECK(has(text, "2026-12-04.md")); // still listed: it has to be read
    CHECK_FALSE(has(text, "absorb_report"));
    CHECK(has(text, "this task keeps its children"));

    std::error_code ec;
    fs::remove_all(root, ec);
}

TEST_CASE("daily: covers=previous reports on the period that just ended") {
    const fs::path root = freshDailyRoot("previous");
    // The week belongs to the month that owns its Thursday: W09 -> 2026-02-26,
    // W10 -> 2026-03-05.
    touchFile(root / "reports" / "weekly" / "2026-W09.md");
    touchFile(root / "reports" / "weekly" / "2026-W10.md");

    daily::Task monthly = task("monthly", "09:00");
    monthly.day = 1;
    monthly.absorb = "weekly";
    monthly.covers = "previous";
    monthly.output = "reports/monthly/{month}.md";
    const std::string text =
        daily::buildSubmission(monthly, "", at(2026, 3, 1, 0, 9, 0), root.string());

    // The report is about February, and it says so in its own file name.
    CHECK(has(text, (root / "reports" / "monthly" / "2026-02.md").lexically_normal().string()));
    CHECK(has(text, "2026-W09.md"));
    CHECK_FALSE(has(text, "2026-W10.md"));

    // A yearly report written on 1 January is about the year that just ended.
    touchFile(root / "reports" / "monthly" / "2025-12.md");
    touchFile(root / "reports" / "monthly" / "2026-01.md");
    daily::Task yearly = task("yearly", "09:00");
    yearly.month = 1;
    yearly.day = 1;
    yearly.absorb = "monthly";
    yearly.covers = "previous";
    yearly.output = "reports/yearly/{year}.md";
    const std::string ytext =
        daily::buildSubmission(yearly, "", at(2026, 1, 1, 4, 9, 0), root.string());
    CHECK(has(ytext, (root / "reports" / "yearly" / "2025.md").lexically_normal().string()));
    CHECK(has(ytext, "2025-12.md"));
    CHECK_FALSE(has(ytext, "2026-01.md"));

    std::error_code ec;
    fs::remove_all(root, ec);
}

TEST_CASE("daily: covers=previous clamps the day to the month it lands in") {
    const fs::path root = freshDailyRoot("clamp");
    daily::Task t = task("monthly", "09:00");
    t.day = 31;
    t.covers = "previous";
    t.output = "reports/monthly/{date}.md";
    // 31 March minus one month is 28 February 2026: the placeholder shows the clamp,
    // so a wrong one is visible here instead of in a file nobody reads.
    const std::string text = daily::buildSubmission(t, "", at(2026, 3, 31, 2, 9, 0), root.string());
    CHECK(has(text, "2026-02-28.md"));

    std::error_code ec;
    fs::remove_all(root, ec);
}

TEST_CASE("daily: without covers the month is the one the run falls in") {
    const fs::path root = freshDailyRoot("current");
    daily::Task t = task("monthly", "09:00");
    t.day = 1;
    t.covers = "current"; // the default, kept by an old routine.json
    t.output = "reports/monthly/{month}.md";
    const std::string text = daily::buildSubmission(t, "", at(2026, 3, 1, 0, 9, 0), root.string());
    CHECK(has(text, (root / "reports" / "monthly" / "2026-03.md").lexically_normal().string()));

    std::error_code ec;
    fs::remove_all(root, ec);
}

TEST_CASE("daily: routine.json carries cleanup and covers, and a typo falls back") {
    const std::string json = R"({
      "tasks": [
        { "id": "w", "period": "weekly", "weekday": 5, "at": "18:30", "prompt": "p",
          "absorb": "daily", "cleanup": "keep", "covers": "previous" },
        { "id": "bad", "period": "monthly", "day": 1, "at": "09:00", "prompt": "p",
          "cleanup": "driver", "covers": "last" }
      ]
    })";
    daily::Routine r;
    std::string err;
    REQUIRE(daily::parseRoutineJson(json, r, err));
    REQUIRE(r.tasks.size() == 2);
    CHECK(r.tasks[0].cleanup == "keep");
    CHECK(r.tasks[0].covers == "previous");
    // An unknown value is dropped to the safe default instead of being obeyed.
    CHECK(r.tasks[1].cleanup == "llm");
    CHECK(r.tasks[1].covers == "current");
}

TEST_CASE("daily: a v1 prompt.md gains absorb_report, a rewritten one is left alone") {
    std::error_code ec;
    const fs::path root = fs::temp_directory_path(ec) / "projv_daily_prompt";
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);

    const std::string v1 =
        std::string("# my daily role\n\n") + kPromptV1Bullet + "\n\n" + kPromptV1Tools;
    {
        std::ofstream f(root / "prompt.md", std::ios::binary);
        f << v1;
    }
    daily::ensureFiles(root.string());
    const std::string up = readText(root / "prompt.md");
    CHECK(up.find("absorb_report") != std::string::npos);
    CHECK(up.find("driver's job") == std::string::npos);
    // The previous text is kept beside it: this rewrite happens unattended.
    CHECK(fs::is_regular_file(root / "prompt.md.bak", ec));

    // A role the user wrote is never touched, even by a second pass.
    const fs::path mine = fs::temp_directory_path(ec) / "projv_daily_prompt_mine";
    fs::remove_all(mine, ec);
    fs::create_directories(mine, ec);
    const std::string custom = "# my own role\n\n- read the news, write the brief\n";
    {
        std::ofstream f(mine / "prompt.md", std::ios::binary);
        f << custom;
    }
    daily::ensureFiles(mine.string());
    CHECK(readText(mine / "prompt.md") == custom);

    // A fresh install is seeded with the v2 role directly.
    const fs::path fresh = fs::temp_directory_path(ec) / "projv_daily_prompt_fresh";
    fs::remove_all(fresh, ec);
    daily::ensureFiles(fresh.string());
    CHECK(readText(fresh / "prompt.md").find("absorb_report") != std::string::npos);
    CHECK(readText(fresh / "routine.json").find("\"cleanup\"") != std::string::npos);

    fs::remove_all(root, ec);
    fs::remove_all(mine, ec);
    fs::remove_all(fresh, ec);
}
