// The daily controller's two switches (design "SDK", 8.3), tested on the driver the
// app uses -- no Harness, no thread, no clock of the machine's.
//
//   dbDays > 0 -- a new YYYY-MM-DD.db per day, the newest N kept;
//   dbDays == 0 -- ONE database, never rolled, never pruned.
//
// The second half is the new meaning, and it is the kind of thing that looks right and
// behaves wrong: a retention rule that "falls back to 7" turns "keep one" into "roll
// every day", which is exactly what the old `if (dbDays <= 0) dbDays = 7` did.
#include "doctest.h"

#include "core/runtime/daily_routine.h"

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

fs::path freshRoot(const std::string& tag) {
    std::error_code ec;
    const fs::path root = fs::temp_directory_path(ec) / ("projv_daily_sched_" + tag);
    fs::remove_all(root, ec);
    fs::create_directories(root / "db", ec);
    return root;
}

void touch(const fs::path& p) {
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    std::ofstream(p, std::ios::binary) << "x\n";
}

int dbFiles(const fs::path& root) {
    int n = 0;
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(root / "db", ec))
        if (e.path().extension() == ".db") ++n;
    return n;
}

daily::Task morningTask() {
    daily::Task t;
    t.id = "brief";
    t.period = "daily";
    t.at = "09:00";
    t.prompt = "summarise";
    t.output = "reports/daily/{date}.md";
    return t;
}

daily::Now at(int y, int m, int d, int hh, int mm) {
    daily::Now n;
    n.year = y;
    n.month = m;
    n.day = d;
    n.hour = hh;
    n.minute = mm;
    return n;
}

} // namespace

TEST_CASE("daily: dbDays == 0 keeps one database and never rolls") {
    const fs::path root = freshRoot("single");
    daily::Driver driver(root.string());
    daily::Routine routine;
    routine.dbDays = 0;
    routine.tasks.push_back(morningTask());
    driver.setRoutine(routine);

    int rolls = 0;
    std::string lastDb;
    std::vector<std::string> submitted;
    daily::Host host;
    host.submit = [&submitted](const std::string& line) {
        submitted.push_back(line);
        return true;
    };
    host.newDay = [&rolls, &lastDb](const std::string& p) {
        ++rolls;
        lastDb = p;
        // The runtime creates the file when it switches; the driver only names it.
        touch(p);
        return true;
    };

    daily::Now now = at(2026, 12, 10, 9, 0);
    driver.setClock([now] { return now; });
    driver.poll(host, 1000);
    CHECK(rolls == 1);
    CHECK(lastDb.find("daily.db") != std::string::npos);
    CHECK(submitted.size() == 1);

    // The next day: the task runs again, but the database does not move.
    now = at(2026, 12, 11, 9, 0);
    driver.setClock([now] { return now; });
    driver.poll(host, 62000);
    CHECK(rolls == 1);
    CHECK(submitted.size() == 2);
    CHECK(dbFiles(root) == 1);

    std::error_code ec;
    fs::remove_all(root, ec);
}

TEST_CASE("daily: dbDays > 0 rolls a database per day") {
    const fs::path root = freshRoot("perday");
    daily::Driver driver(root.string());
    daily::Routine routine;
    routine.dbDays = 7;
    routine.tasks.push_back(morningTask());
    driver.setRoutine(routine);

    std::vector<std::string> dbs;
    daily::Host host;
    host.submit = [](const std::string&) { return true; };
    host.newDay = [&dbs](const std::string& p) {
        dbs.push_back(p);
        touch(p); // the runtime creates the file when it switches
        return true;
    };

    daily::Now now = at(2026, 12, 10, 9, 0);
    driver.setClock([now] { return now; });
    driver.poll(host, 1000);
    now = at(2026, 12, 11, 9, 0);
    driver.setClock([now] { return now; });
    driver.poll(host, 62000);

    REQUIRE(dbs.size() == 2);
    CHECK(dbs[0].find("2026-12-10.db") != std::string::npos);
    CHECK(dbs[1].find("2026-12-11.db") != std::string::npos);
    CHECK(dbFiles(root) == 2);

    std::error_code ec;
    fs::remove_all(root, ec);
}

TEST_CASE("daily: dbDays == 0 prunes nothing, dbDays > 0 prunes old days") {
    SUBCASE("one database: an old file stays") {
        const fs::path root = freshRoot("keepdb");
        touch(root / "db" / "2020-01-01.db");
        daily::Driver driver(root.string());
        daily::Routine routine;
        routine.dbDays = 0;
        driver.setRoutine(routine);
        daily::Host host;
        host.submit = [](const std::string&) { return true; };
        host.newDay = [](const std::string&) { return true; };
        daily::Now now = at(2026, 12, 10, 9, 0);
        driver.setClock([now] { return now; });
        driver.poll(host, 1000);
        std::error_code ec;
        CHECK(fs::exists(root / "db" / "2020-01-01.db", ec));
        fs::remove_all(root, ec);
    }
    SUBCASE("per day: the same old file is gone") {
        const fs::path root = freshRoot("prunedb");
        touch(root / "db" / "2020-01-01.db");
        daily::Driver driver(root.string());
        daily::Routine routine;
        routine.dbDays = 7;
        driver.setRoutine(routine);
        daily::Host host;
        host.submit = [](const std::string&) { return true; };
        host.newDay = [](const std::string&) { return true; };
        daily::Now now = at(2026, 12, 10, 9, 0);
        driver.setClock([now] { return now; });
        driver.poll(host, 1000);
        std::error_code ec;
        CHECK_FALSE(fs::exists(root / "db" / "2020-01-01.db", ec));
        fs::remove_all(root, ec);
    }
}

TEST_CASE("daily: a pinned routine is not replaced by routine.json") {
    const fs::path root = freshRoot("pinned");
    // A routine.json that says something else entirely: dbDays 7, one task.
    daily::Driver driver(root.string()); // seeds routine.json
    daily::Routine routine;
    routine.dbDays = 0;
    routine.paneTitle = "From code";
    driver.setRoutine(routine);

    daily::Host host;
    host.submit = [](const std::string&) { return true; };
    host.newDay = [](const std::string&) { return true; };
    daily::Now now = at(2026, 12, 10, 9, 0);
    driver.setClock([now] { return now; });
    driver.poll(host, 1000);
    CHECK(driver.title() == "From code");
    // The seeded routine.json has tasks; the pinned routine has none, so nothing ran.
    CHECK(driver.currentDay() == "single");

    std::error_code ec;
    fs::remove_all(root, ec);
}

TEST_CASE("daily: routine.json's dbDays 0 survives the parser, negative does not") {
    // One valid task, because the parser refuses a routine it can do nothing with.
    const char* const oneTask =
        "\"tasks\":[{\"id\":\"t\",\"period\":\"daily\",\"at\":\"09:00\",\"prompt\":\"p\"}]";
    daily::Routine out;
    std::string error;
    REQUIRE(daily::parseRoutineJson(std::string("{\"retention\":{\"dbDays\":0},") + oneTask + "}",
                                    out, error));
    CHECK(out.dbDays == 0);

    daily::Routine neg;
    REQUIRE(daily::parseRoutineJson(std::string("{\"retention\":{\"dbDays\":-3},") + oneTask + "}",
                                    neg, error));
    CHECK(neg.dbDays == 7);
}
