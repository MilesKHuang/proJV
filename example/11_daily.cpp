// daily -- a schedule that drives a normal harness. The routine is data; the scheduler
// is the outer driver (when a turn starts), the turn chain inside the engine is the
// inner one (whether it continues).
//
// pollOnce(nowMs) is the only driver: the host owns the clock and calls it from its
// own frame loop, timer or cron -- the scheduler starts no thread of its own.
#include <projv/sdk.h>

#include <cstdio>
#include <filesystem>

int main(int argc, char** argv) {
    projv::Harness h(projv::demoConfig(".", argc > 1 ? argv[1] : ""));

    // The JSON is routine.json's own shape: dbDays lives under "retention", and 0 means
    // ONE database that is never rolled.
    projv::DailyRoutine routine = projv::parseRoutine(R"({
      "retention": {"dbDays": 0},
      "tasks": [{"id": "brief", "period": "daily", "at": "09:00",
                 "prompt": "Summarise what changed in this project today.",
                 "output": "reports/{date}.md", "format": "markdown"}]
    })");

    // The daily root holds routine.json, state.json (what already ran) and the reports.
    // A demo starts from an empty one, or the second run would say "nothing is due" --
    // which is correct behaviour and a terrible demo.
    const auto root = std::filesystem::temp_directory_path() / "projv_daily_demo";
    std::error_code ec;
    std::filesystem::remove_all(root, ec);

    projv::DailyScheduler daily(h, routine, root.string());
    daily.onDue = [](const projv::DueTask& task) {
        // Leave onDue unset and the scheduler submits task.submission itself.
        std::printf("[daily] due: %s\n  would submit: %.90s...\n", task.id.c_str(),
                    task.submission.c_str());
    };
    daily.setClock(2026, 12, 11, 9, 0);  // a fixed moment, so this runs any hour
    std::printf("%d task(s) due; files under %s\n", daily.pollOnce(0), daily.root().c_str());
}
