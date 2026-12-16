#include "core/runtime/daily_routine.h"

#include "core/store/config.h"
#include "core/context/prompts.h"
#include "common/debug_log.h"
#include "json.hpp"

#include <algorithm>
#include <ctime>
#include "platform/fs_compat.h"
#include <fstream>
#include <sstream>


namespace daily {

namespace {

// Civil-date arithmetic (Howard Hinnant's algorithms). std::chrono's calendar is
// not available on every supported MSVC, and a scheduler that only works on the
// newest compiler is worse than 20 lines of integer math.
long long daysFromCivil(int y, unsigned m, unsigned d) {
    y -= m <= 2;
    const long long era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = static_cast<unsigned>(y - era * 400);
    const unsigned doy = (153u * (m + (m > 2 ? -3u : 9u)) + 2u) / 5u + d - 1u;
    const unsigned doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
    return era * 146097LL + static_cast<long long>(doe) - 719468LL;
}

void civilFromDays(long long z, int& y, unsigned& m, unsigned& d) {
    z += 719468;
    const long long era = (z >= 0 ? z : z - 146096) / 146097;
    const unsigned doe = static_cast<unsigned>(z - era * 146097);
    const unsigned yoe = (doe - doe / 1460u + doe / 36524u - doe / 146096u) / 365u;
    y = static_cast<int>(yoe) + static_cast<int>(era) * 400;
    const unsigned doy = doe - (365u * yoe + yoe / 4u - yoe / 100u);
    const unsigned mp = (5u * doy + 2u) / 153u;
    d = doy - (153u * mp + 2u) / 5u + 1u;
    m = mp + (mp < 10 ? 3u : -9u);
    y += (m <= 2);
}

// 0 = Sunday, matching routine.json's "weekday".
int weekdayFromDays(long long z) {
    const int w = static_cast<int>((z + 4) % 7); // 1970-01-01 was a Thursday
    return (w + 7) % 7;
}

int daysInMonth(int y, int m) {
    static const int kDays[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (m == 2) {
        const bool leap = (y % 4 == 0 && y % 100 != 0) || (y % 400 == 0);
        return leap ? 29 : 28;
    }
    if (m < 1 || m > 12) return 30;
    return kDays[m - 1];
}

std::string two(int v) {
    std::string s = std::to_string(v);
    return s.size() < 2 ? "0" + s : s;
}

std::string dateOf(const Now& now) {
    return std::to_string(now.year) + "-" + two(now.month) + "-" + two(now.day);
}

bool parseAt(const std::string& at, int& hour, int& minute) {
    if (at.size() != 5 || at[2] != ':') return false;
    try {
        hour = std::stoi(at.substr(0, 2));
        minute = std::stoi(at.substr(3));
    } catch (...) {
        return false;
    }
    return hour >= 0 && hour < 24 && minute >= 0 && minute < 60;
}

int minutesOf(const Now& now) {
    return now.hour * 60 + now.minute;
}

std::string readAll(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in) return std::string();
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

void writeAll(const fs::path& p, const std::string& text) {
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    if (out) out << text;
}

// Cheap change detector: size plus write time, as one string.
std::string stampOf(const fs::path& p) {
    std::error_code ec;
    if (!fs::is_regular_file(p, ec)) return std::string();
    const auto written = fs::last_write_time(p, ec);
    if (ec) return std::string();
    return std::to_string(static_cast<long long>(written.time_since_epoch().count())) + ":" +
           std::to_string(static_cast<long long>(fs::file_size(p, ec)));
}

// The moment a report with covers=previous is ABOUT: one period earlier, with the
// day clamped to what that period has (31 January -> 28 February, 29 February ->
// 28 February of the year before). A monthly task at "day 1, 09:00" means the month
// that just ended; without this its window and its {month} both point at a month
// that is hours old.
Now shiftBack(const Now& now, const std::string& period) {
    long long day =
        daysFromCivil(now.year, static_cast<unsigned>(now.month), static_cast<unsigned>(now.day));
    if (period == "daily") {
        day -= 1;
    } else if (period == "weekly") {
        day -= 7;
    } else if (period == "monthly") {
        int y = now.year;
        int m = now.month - 1;
        if (m < 1) {
            m = 12;
            --y;
        }
        const int d = std::min(now.day, daysInMonth(y, m));
        day = daysFromCivil(y, static_cast<unsigned>(m), static_cast<unsigned>(d));
    } else if (period == "yearly") {
        const int y = now.year - 1;
        const int d = std::min(now.day, daysInMonth(y, now.month));
        day = daysFromCivil(y, static_cast<unsigned>(now.month), static_cast<unsigned>(d));
    } else {
        return now; // no period to subtract: the moment stands
    }
    Now out = now;
    int y = 0;
    unsigned m = 1, d = 1;
    civilFromDays(day, y, m, d);
    out.year = y;
    out.month = static_cast<int>(m);
    out.day = static_cast<int>(d);
    out.weekday = weekdayFromDays(day);
    return out;
}

// The one place that answers "which period does this run report on". Both the
// absorb window and the {date}/{week}/{month}/{year} expansion go through it, so
// the list handed to the model and the file name it writes cannot disagree.
Now coveredNow(const Task& task, const Now& now) {
    return task.covers == "previous" ? shiftBack(now, task.period) : now;
}

} // namespace

Now clockNow() {
    Now n;
    const std::time_t t = std::time(nullptr);
    std::tm tm{};
#ifdef _MSC_VER
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    n.year = tm.tm_year + 1900;
    n.month = tm.tm_mon + 1;
    n.day = tm.tm_mday;
    n.weekday = tm.tm_wday;
    n.hour = tm.tm_hour;
    n.minute = tm.tm_min;
    return n;
}

std::string stampAt(const Now& now, int hour, int minute) {
    return std::to_string(now.year) + "-" + two(now.month) + "-" + two(now.day) + " " + two(hour) +
           ":" + two(minute);
}

bool parseRoutineJson(const std::string& json, Routine& out, std::string& error) {
    error.clear();
    out = Routine{};
    if (json.empty()) {
        error = "routine.json is empty or missing";
        return false;
    }
    nlohmann::json j;
    try {
        j = nlohmann::json::parse(json);
    } catch (const std::exception& e) {
        error = std::string("routine.json: ") + e.what();
        return false;
    }
    if (j.contains("pane") && j["pane"].is_object()) {
        const auto& pane = j["pane"];
        if (pane.contains("title") && pane["title"].is_string())
            out.paneTitle = pane["title"].get<std::string>();
    }
    if (j.contains("retention") && j["retention"].is_object()) {
        const auto& r = j["retention"];
        if (r.contains("dbDays") && r["dbDays"].is_number_integer())
            out.dbDays = r["dbDays"].get<int>();
    }
    if (out.dbDays < 0) out.dbDays = 7;

    if (!j.contains("tasks") || !j["tasks"].is_array()) {
        error = "routine.json: no \"tasks\" array";
        return false;
    }
    for (const auto& item : j["tasks"]) {
        if (!item.is_object()) continue;
        Task t;
        const auto str = [&item](const char* key) {
            return item.contains(key) && item[key].is_string() ? item[key].get<std::string>()
                                                               : std::string();
        };
        const auto num = [&item](const char* key) {
            return item.contains(key) && item[key].is_number_integer() ? item[key].get<int>() : -1;
        };
        t.id = str("id");
        t.period = str("period");
        t.at = str("at");
        t.prompt = str("prompt");
        t.instructions = str("instructions");
        t.output = str("output");
        t.format = str("format");
        t.absorb = str("absorb");
        // Absent -> the new behaviour. An old routine.json therefore stops the
        // driver from deleting anything and starts handing the list to the model.
        t.cleanup = str("cleanup").empty() ? std::string("llm") : str("cleanup");
        t.covers = str("covers").empty() ? std::string("current") : str("covers");
        t.weekday = num("weekday");
        t.day = num("day");
        t.month = num("month");

        int h = 0, m = 0;
        if (t.id.empty()) {
            error = "routine.json: a task has no id";
            return false;
        }
        if (t.period != "daily" && t.period != "weekly" && t.period != "monthly" &&
            t.period != "yearly") {
            debugLogWarnf("[daily] task '%s': unknown period '%s', skipped", t.id.c_str(),
                          t.period.c_str());
            continue;
        }
        if (!parseAt(t.at, h, m)) {
            debugLogWarnf("[daily] task '%s': bad \"at\" value '%s', skipped", t.id.c_str(),
                          t.at.c_str());
            continue;
        }
        if (t.prompt.empty()) {
            debugLogWarnf("[daily] task '%s': no prompt, skipped", t.id.c_str());
            continue;
        }
        if (t.cleanup != "llm" && t.cleanup != "keep") {
            debugLogWarnf("[daily] task '%s': unknown cleanup '%s', using 'llm'", t.id.c_str(),
                          t.cleanup.c_str());
            t.cleanup = "llm";
        }
        if (t.covers != "current" && t.covers != "previous") {
            debugLogWarnf("[daily] task '%s': unknown covers '%s', using 'current'", t.id.c_str(),
                          t.covers.c_str());
            t.covers = "current";
        }
        out.tasks.push_back(std::move(t));
    }
    if (out.tasks.empty()) error = "routine.json: no usable task";
    return out.tasks.size() > 0;
}

std::string stateJson(const std::map<std::string, std::string>& lastRun) {
    nlohmann::json j;
    j["version"] = 1;
    nlohmann::json tasks = nlohmann::json::object();
    for (const auto& kv : lastRun)
        tasks[kv.first] = kv.second;
    j["last_run"] = tasks;
    return j.dump(2) + "\n";
}

bool parseStateJson(const std::string& json, std::map<std::string, std::string>& out) {
    out.clear();
    if (json.empty()) return true; // a first run: nothing submitted yet
    try {
        const auto j = nlohmann::json::parse(json);
        if (!j.contains("last_run") || !j["last_run"].is_object()) return false;
        for (auto it = j["last_run"].begin(); it != j["last_run"].end(); ++it) {
            if (it.value().is_string()) out[it.key()] = it.value().get<std::string>();
        }
        return true;
    } catch (...) {
        return false;
    }
}

bool isDue(const Task& task, const Now& now, const std::string& lastStamp, std::string& slot,
           std::string& error) {
    error.clear();
    slot.clear();
    int hour = 0, minute = 0;
    if (!parseAt(task.at, hour, minute)) {
        error = "bad \"at\" value '" + task.at + "'";
        return false;
    }
    const long long today =
        daysFromCivil(now.year, static_cast<unsigned>(now.month), static_cast<unsigned>(now.day));

    long long day = today;
    if (task.period == "weekly") {
        if (task.weekday < 0 || task.weekday > 6) {
            error = "weekly task needs \"weekday\" 0..6";
            return false;
        }
        day = today - (now.weekday - task.weekday + 7) % 7;
    } else if (task.period == "monthly") {
        if (task.day < 1 || task.day > 31) {
            error = "monthly task needs \"day\" 1..31";
            return false;
        }
        const int dom = std::min(task.day, daysInMonth(now.year, now.month));
        day = daysFromCivil(now.year, static_cast<unsigned>(now.month), static_cast<unsigned>(dom));
    } else if (task.period == "yearly") {
        if (task.month < 1 || task.month > 12 || task.day < 1 || task.day > 31) {
            error = "yearly task needs \"month\" 1..12 and \"day\" 1..31";
            return false;
        }
        const int dom = std::min(task.day, daysInMonth(now.year, task.month));
        day =
            daysFromCivil(now.year, static_cast<unsigned>(task.month), static_cast<unsigned>(dom));
    }

    int y = 0;
    unsigned m = 1, d = 1;
    civilFromDays(day, y, m, d);
    Now slotDay;
    slotDay.year = y;
    slotDay.month = static_cast<int>(m);
    slotDay.day = static_cast<int>(d);
    slot = stampAt(slotDay, hour, minute);

    // ONE rule for every period: the slot the CURRENT period owns, due when that
    // moment has already arrived and the stored stamp is not it. No catch-up from
    // the previous period -- a brief missed while the machine was off is history,
    // and running yesterday's list today is noise.
    const bool arrived = (day < today) || (day == today && minutesOf(now) >= hour * 60 + minute);
    return arrived && slot != lastStamp;
}

std::string expandOutput(const std::string& pattern, const Now& now) {
    std::string out = pattern;
    const auto replaceAll = [&out](const std::string& key, const std::string& value) {
        size_t pos = 0;
        while ((pos = out.find(key, pos)) != std::string::npos) {
            out.replace(pos, key.size(), value);
            pos += value.size();
        }
    };
    replaceAll("{date}", dateOf(now));
    replaceAll("{month}", std::to_string(now.year) + "-" + two(now.month));
    replaceAll("{year}", std::to_string(now.year));
    // ISO week: the number of the week the THURSDAY of this week falls in, counted
    // from that Thursday's own 1 January. Anchoring on the Thursday is what makes
    // the first and last days of a year land in the right week (ISO-8601), and the
    // weekly report's file name has to match what next week's run would call it.
    const long long today =
        daysFromCivil(now.year, static_cast<unsigned>(now.month), static_cast<unsigned>(now.day));
    const long long dow = weekdayFromDays(today);    // 0 = Sunday
    const long long isoDow = dow == 0 ? 7 : dow;     // 1 = Monday .. 7 = Sunday
    const long long thursday = today + (4 - isoDow); // the Thursday of this week
    int thursdayYear = now.year;
    unsigned tmpMonth = 1, tmpDay = 1;
    civilFromDays(thursday, thursdayYear, tmpMonth, tmpDay);
    const long long jan1 = daysFromCivil(thursdayYear, 1, 1);
    const int week = static_cast<int>((thursday - jan1) / 7) + 1;
    replaceAll("{week}", std::to_string(thursdayYear) + "-W" + two(week));
    return out;
}

std::string buildSubmission(const Task& task, const std::string& instructionsText, const Now& now,
                            const std::string& dailyRoot) {
    std::ostringstream out;
    // The children are listed HERE, by the same function that used to hand them to
    // the driver's deletion. The model no longer has to go looking for them, and it
    // cannot absorb a different set than the one this run covers.
    const std::vector<std::string> children =
        task.absorb.empty() ? std::vector<std::string>() : reportsToAbsorb(task, now, dailyRoot);
    out << "[" << task.id << " . " << task.period << "]\n";
    out << task.prompt << "\n";
    if (!instructionsText.empty()) {
        out << "\n" << instructionsText << "\n";
    }
    if (!task.absorb.empty()) {
        out << "\nAbsorb: this report covers the " << task.absorb << " reports below";
        out << (task.cleanup == "keep" ? " (read them, keep them).\n" : ".\n");
        if (children.empty())
            out << "- none yet: no " << task.absorb
                << " report for this period. Write the parent without them, and do not go "
                   "looking for older ones.\n";
        for (const auto& child : children)
            out << "- " << child << "\n";
    }
    if (!task.output.empty()) {
        const fs::path target =
            fs::path(dailyRoot) / expandOutput(task.output, coveredNow(task, now));
        out << "\nOutput: " << target.lexically_normal().string() << "\n";
    }
    if (!task.format.empty()) out << "Format: " << task.format << "\n";
    out << "\nWrite the report with md_file/write_file to the path above. Do not print the whole "
           "report in the chat: a short summary of what changed is enough.\n";
    if (!task.absorb.empty()) {
        if (task.cleanup == "keep")
            out << "Leave those " << task.absorb
                << " reports in place when you are done: this task keeps its children.\n";
        else if (!children.empty())
            out << "When the parent report is written and not empty, call absorb_report once "
                   "with parent = the Output path and children = the list above. It deletes a "
                   "child only after checking the parent exists, so call it AFTER the write. "
                   "Never delete anything yourself, and never call it when you did not write the "
                   "report. If absorb_report is not in your tool list, leave the files and say "
                   "so in one line.\n";
    }
    return out.str();
}

namespace {

// Which ISO week a day belongs to, identified by its Thursday (the day that owns
// the week in ISO-8601). Two days are in the same week exactly when these match,
// including across a year boundary -- comparing week NUMBERS would not.
long long thursdayOf(long long day) {
    const long long dow = weekdayFromDays(day);  // 0 = Sunday
    const long long isoDow = dow == 0 ? 7 : dow; // 1 = Monday .. 7 = Sunday
    return day + (4 - isoDow);
}

bool parseDigits(const std::string& s, size_t at, size_t n, int& out) {
    if (at + n > s.size()) return false;
    int v = 0;
    for (size_t i = 0; i < n; ++i) {
        const char c = s[at + i];
        if (c < '0' || c > '9') return false;
        v = v * 10 + (c - '0');
    }
    out = v;
    return true;
}

// "YYYY-MM-DD" -> day number, or -1 when the stem is not a daily report name.
long long dayOfDateStem(const std::string& stem) {
    int y = 0, m = 0, d = 0;
    if (stem.size() != 10 || stem[4] != '-' || stem[7] != '-') return -1;
    if (!parseDigits(stem, 0, 4, y) || !parseDigits(stem, 5, 2, m) || !parseDigits(stem, 8, 2, d))
        return -1;
    if (m < 1 || m > 12 || d < 1 || d > 31) return -1;
    return daysFromCivil(y, static_cast<unsigned>(m), static_cast<unsigned>(d));
}

// "YYYY-Www" -> the Thursday of that ISO week, or -1.
long long thursdayOfWeekStem(const std::string& stem) {
    int y = 0, w = 0;
    if (stem.size() != 8 || stem[4] != '-' || stem[5] != 'W') return -1;
    if (!parseDigits(stem, 0, 4, y) || !parseDigits(stem, 6, 2, w)) return -1;
    if (w < 1 || w > 53) return -1;
    // 4 January is always in ISO week 1; walk to that week's Monday, then forward.
    const long long jan4 = daysFromCivil(y, 1, 4);
    const long long dow = weekdayFromDays(jan4);
    const long long isoDow = dow == 0 ? 7 : dow;
    const long long week1Monday = jan4 - (isoDow - 1);
    return week1Monday + static_cast<long long>(w - 1) * 7 + 3;
}

} // namespace

std::vector<std::string> reportsToAbsorb(const Task& task, const Now& now,
                                         const std::string& dailyRoot) {
    std::vector<std::string> out;
    if (task.absorb.empty()) return out;
    // covers=previous is applied HERE, once, for every caller: the list the model
    // receives and the driver's own notion of "this period" are the same thing.
    const Now at = coveredNow(task, now);
    const fs::path dir = fs::path(dailyRoot) / "reports" / task.absorb;
    const long long today =
        daysFromCivil(at.year, static_cast<unsigned>(at.month), static_cast<unsigned>(at.day));
    const long long thisThursday = thursdayOf(today);

    std::error_code ec;
    for (const auto& e : fs::directory_iterator(dir, ec)) {
        if (ec) break;
        if (!e.is_regular_file(ec)) continue;
        if (e.path().extension() != ".md") continue;
        const std::string stem = e.path().stem().string();

        // Only the reports of the period THIS report covers. A weekly brief eats
        // its own week's dailies, not every daily ever written: the others are
        // either history (already summarised) or a week nobody has summarised yet.
        bool inWindow = false;
        if (task.absorb == "daily") {
            const long long day = dayOfDateStem(stem);
            inWindow = day >= 0 && thursdayOf(day) == thisThursday;
        } else if (task.absorb == "weekly") {
            // The week belongs to the month that owns its Thursday.
            const long long day = thursdayOfWeekStem(stem);
            if (day >= 0) {
                int y = 0;
                unsigned m = 1, d = 1;
                civilFromDays(day, y, m, d);
                inWindow = (y == at.year && static_cast<int>(m) == at.month);
            }
        } else if (task.absorb == "monthly") {
            const std::string prefix = std::to_string(at.year) + "-";
            inWindow = stem.size() == 7 && stem.rfind(prefix, 0) == 0;
        }
        // A name this code does not understand is left alone: losing a report is
        // worse than keeping one.
        if (inWindow) out.push_back(e.path().string());
    }
    std::sort(out.begin(), out.end());
    return out;
}

// -- Driver --------------------------------------------------------------

Driver::Driver(std::string dailyRoot) : root_(std::move(dailyRoot)) {
    // First run: a working prompt and routine, so the pane is useful before the
    // user has edited anything. Existing files are never touched.
    ensureFiles(root_);
}

std::string Driver::dbPathFor(const Now& now) const {
    // One database for the whole history when dbDays == 0 (design 8.3): the day
    // never becomes part of the name, so nothing can roll.
    if (routine_.dbDays <= 0) return (fs::path(root_) / "db" / "daily.db").string();
    return (fs::path(root_) / "db" / (dateOf(now) + ".db")).string();
}

void Driver::setRoutine(Routine r) {
    routine_ = std::move(r);
    pinned_ = true;
    loaded_ = true;
}

void Driver::setClock(std::function<Now()> clock) {
    clock_ = std::move(clock);
}

void Driver::reloadIfChanged(bool force) {
    const fs::path routinePath = fs::path(root_) / "routine.json";
    const fs::path statePath = fs::path(root_) / "state.json";
    const std::string routineStamp = stampOf(routinePath);
    const std::string stateStamp = stampOf(statePath);

    if (!pinned_ && (force || !loaded_ || routineStamp != routineMtime_)) {
        routineMtime_ = routineStamp;
        Routine parsed;
        std::string error;
        if (parseRoutineJson(readAll(routinePath), parsed, error)) {
            const std::string keepTitle = routine_.paneTitle;
            routine_ = std::move(parsed);
            (void)keepTitle;
            debugLogf("[daily] routine: %zu task(s), db %d day(s)", routine_.tasks.size(),
                      routine_.dbDays);
        } else {
            // A broken file must not take the pane down: keep the tasks that were
            // working and say what happened once.
            debugLogWarnf("[daily] %s", error.c_str());
            if (routine_.tasks.empty()) routine_.tasks.clear();
        }
    }
    if (force || !loaded_ || stateStamp != stateMtime_) {
        stateMtime_ = stateStamp;
        std::map<std::string, std::string> parsed;
        // An EMPTY read is not "nothing submitted yet": state.json is rewritten with
        // trunc while another driver may be reading it, and parseStateJson("") answers
        // "true, empty" -- that cleared lastRun_ and made every poll due again (the
        // daily fired every 60 s on the phone, 2026-12-16 23:17-23:21).
        const std::string stateText = readAll(statePath);
        if (!stateText.empty() && parseStateJson(stateText, parsed)) lastRun_ = std::move(parsed);
    }
    loaded_ = true;
}

void Driver::saveState() {
    // Written to a temp file and renamed: a concurrent reader (another driver's poll)
    // must never see a half-written or truncated state.json.
    const fs::path p = fs::path(root_) / "state.json";
    const fs::path tmp = fs::path(root_) / "state.json.tmp";
    writeAll(tmp, stateJson(lastRun_));
    std::error_code ec;
    fs::rename(tmp, p, ec);
    if (ec) writeAll(p, stateJson(lastRun_));
    stateMtime_ = stampOf(p);
}

void Driver::poll(const Host& host, long long nowMs) {
    // One poll per minute: reading two small JSON files and walking two
    // directories per frame would be 60 times the work for no gain, and the
    // earliest granularity a routine.json can ask for is a minute anyway.
    constexpr long long kPollMs = 60 * 1000;
    if (lastPollMs_ >= 0 && nowMs - lastPollMs_ < kPollMs && nowMs >= lastPollMs_) return;
    lastPollMs_ = nowMs;

    reloadIfChanged(false);

    std::error_code ec;
    fs::create_directories(fs::path(root_) / "db", ec);
    fs::create_directories(fs::path(root_) / "reports", ec);

    const Now now = clock_ ? clock_() : clockNow();
    // dbDays == 0 is ONE database (design 8.3): the day never changes, so the day
    // roll below happens exactly once and the database is never switched again.
    const std::string today = routine_.dbDays > 0 ? dateOf(now) : std::string("single");
    if (day_ != today) {
        // First poll, or a new day: switch the runtime to the day's database BEFORE
        // anything is submitted. newDay() refuses while a turn runs -- then this
        // whole poll is skipped and the next one tries again, because submitting
        // into yesterday's database is exactly what the rule forbids.
        if (!host.newDay || !host.newDay(dbPathFor(now))) {
            debugLogf("[daily] day roll deferred: the runtime is busy");
            return;
        }
        debugLogf("[daily] day database: %s", dbPathFor(now).c_str());
        day_ = today;
    }

    runDue(host, now);
    // No absorb step: removing the children is the model's call, made in the same
    // turn that wrote the parent (absorb_report). See routine.h for why.
    pruneDatabases(now);
}

void Driver::runDue(const Host& host, const Now& now) {
    for (const auto& task : routine_.tasks) {
        std::string slot, error;
        const auto it = lastRun_.find(task.id);
        const std::string last = it == lastRun_.end() ? std::string() : it->second;
        if (!isDue(task, now, last, slot, error)) {
            if (!error.empty())
                debugLogWarnf("[daily] task '%s': %s", task.id.c_str(), error.c_str());
            continue;
        }
        std::string instructions;
        if (!task.instructions.empty()) {
            instructions = readAll(fs::path(root_) / task.instructions);
            if (instructions.empty())
                debugLogWarnf("[daily] task '%s': instructions '%s' is missing or empty",
                              task.id.c_str(), task.instructions.c_str());
        }
        const std::string text = buildSubmission(task, instructions, now, root_);
        // The task and the line it produced, before anybody submits. A controller that
        // drives a different runtime than the app's pane reads them here (design 8).
        if (host.onTask) host.onTask(task, text);
        const bool started = host.submit && host.submit(text);
        // Recorded either way: the rule is "submitted", not "succeeded". A busy
        // runtime queues the line and runs it when the current turn ends; retrying
        // a minute later would queue it twice.
        lastRun_[task.id] = slot;
        saveState();
        debugLogf("[daily] %s: submitted for %s (started=%d)", task.id.c_str(), slot.c_str(),
                  started ? 1 : 0);
        if (host.notice)
            host.notice("[daily] " + task.id + " submitted (" + slot +
                        (started ? ")" : ", queued)"));
    }
}

void Driver::pruneDatabases(const Now& now) {
    // dbDays == 0 keeps one database and prunes nothing: there is nothing to rotate,
    // and deleting rows the user asked to keep forever is not a retention policy.
    if (routine_.dbDays <= 0) return;
    const int keep = routine_.dbDays;
    const long long today =
        daysFromCivil(now.year, static_cast<unsigned>(now.month), static_cast<unsigned>(now.day));
    const fs::path dir = fs::path(root_) / "db";
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(dir, ec)) {
        if (ec) break;
        if (!e.is_regular_file(ec)) continue;
        if (e.path().extension() != ".db") continue;
        const std::string stem = e.path().stem().string(); // YYYY-MM-DD
        if (stem.size() != 10) continue;
        try {
            const int y = std::stoi(stem.substr(0, 4));
            const int m = std::stoi(stem.substr(5, 2));
            const int d = std::stoi(stem.substr(8, 2));
            const long long day =
                daysFromCivil(y, static_cast<unsigned>(m), static_cast<unsigned>(d));
            if (today - day <= keep) continue;
        } catch (...) {
            continue; // not one of ours: leave it alone
        }
        std::error_code rec;
        if (fs::remove(e.path(), rec)) debugLogf("[daily] pruned %s", e.path().string().c_str());
    }
}

namespace {

// The daily role. A role FILE, not a prompts/ entry: everything in prompts/ is a
// user-selectable role, and this one carries a deliberately narrow tool list.
// The "tools available:" line is what parseAvailableTools() reads -- no exec_shell
// means the pane can never raise a shell approval nobody is there to answer.
const char* const kPromptSeed =
    "You are proJV's daily assistant: a resident pane that runs on a schedule.\n"
    "\n"
    "## What one run is\n"
    "- The user message you receive is generated by the driver from\n"
    "  projv_files/daily/routine.json: a task id, a period, an intent, an output path\n"
    "  and a format requirement.\n"
    "- Do the task with the tools you have. You are unattended: nobody will answer a\n"
    "  question, so decide and continue.\n"
    "\n"
    "## Reports\n"
    "- Write the report with md_file (or write_file) to the exact path named in the\n"
    "  message. Create the folder if it is missing.\n"
    "- Keep the chat answer short: what you collected, what you skipped and why. The\n"
    "  report is the product, not the transcript.\n"
    "- A weekly/monthly/yearly task absorbs its children: read every report the\n"
    "  message lists under Absorb, then write the parent report. Once it is written\n"
    "  and not empty, call absorb_report once with parent = your output path and\n"
    "  children = that list; it removes files only under reports/, and only after\n"
    "  checking the parent. cleanup: keep means leave the children alone.\n"
    "\n"
    "## Research\n"
    "- When a task needs several independent lookups, hand them to dispatch_agents\n"
    "  as ONE batch: a list of {id, prompt} tasks, up to subagent_max_parallel at a\n"
    "  time. The helpers are read-only and cannot dispatch further, and the answers\n"
    "  come back keyed by id. One question is a batch of one task -- it is not a\n"
    "  separate tool and there is nothing to look for.\n"
    "\n"
    "## Memory\n"
    "- The memory file is the main agent's, not yours: a brief you wrote is a\n"
    "  report, not something the user told you about themselves. You have no\n"
    "  update_memory on purpose (see the tools line below).\n"
    "\n"
    "tools available: read_file, list_dir, grep_files, file_search, web_search, "
    "fetch_url, md_file, write_file, edit_file, absorb_report, dispatch_agents, "
    "update_todo\n";

// A working default: one morning brief and one weekly digest. It is written only
// when routine.json is missing, so a user's own file is never touched.
const char* const kRoutineSeed = R"JSON({
  "version": 2,
  "pane": { "title": "Daily" },
  "retention": { "dbDays": 7 },
  "tasks": [
    {
      "id": "news-daily",
      "period": "daily",
      "at": "08:30",
      "prompt": "Collect today's significant developments from authoritative media and technology communities, de-duplicate them and organise them by theme.",
      "instructions": "routine/daily.md",
      "output": "reports/daily/{date}.md",
      "format": "Markdown. One section per theme; each item: headline + one-line summary + source + time. Keep only what is new or materially progressed today.",
      "absorb": null
    },
    {
      "id": "news-weekly",
      "period": "weekly",
      "weekday": 5,
      "at": "18:30",
      "prompt": "Summarise this week's daily briefs: the main threads, the topics that kept coming back, and what is worth following next.",
      "instructions": "routine/weekly.md",
      "output": "reports/weekly/{week}.md",
      "format": "Markdown. Sections: main threads (3-5) / rising topics / to follow. Every item carries its source.",
      "absorb": "daily",
      "cleanup": "llm"
    }
  ]
}
)JSON";

const char* const kDailyInstructions =
    "Prefer primary and well-known sources. Say nothing you did not actually read "
    "this run: a headline you could not open is a gap, not a fact.\n";

const char* const kWeeklyInstructions =
    "Read the daily reports in reports/daily/ first. A theme that appears in three "
    "days is a thread; one that appears once is noise.\n";

void ensureFile(const fs::path& path, const char* body) {
    std::error_code ec;
    if (fs::is_regular_file(path, ec)) return; // never overwrite the user's file
    writeAll(path, body);
    debugLogf("[daily] seeded %s", path.string().c_str());
}

} // namespace

void ensureFiles(const std::string& root) {
    const fs::path dir(root);
    std::error_code ec;
    fs::create_directories(dir / "db", ec);
    fs::create_directories(dir / "reports", ec);
    fs::create_directories(dir / "routine", ec);
    ensureFile(dir / "prompt.md", kPromptSeed);
    // The v1 role told the model that deleting the children was the driver's job.
    // That is no longer true, and an install that keeps the sentence would never use
    // absorb_report. Anchored + idempotent + a .bak, the same rule every seeded
    // prompt follows (prompts_loader.cpp); a rewritten role is left alone and the
    // pane says so in its transcript.
    upgradePromptFileInPlace("daily.md", (dir / "prompt.md").string());
    ensureFile(dir / "routine.json", kRoutineSeed);
    ensureFile(dir / "routine" / "daily.md", kDailyInstructions);
    ensureFile(dir / "routine" / "weekly.md", kWeeklyInstructions);
}

} // namespace daily
