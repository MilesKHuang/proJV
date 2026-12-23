// proJV tests -- the studio's pane manifest and the sleep rule.
//
// Everything here is plain data: no ImGui, no window, no runtime. studio_state.json
// (projv_files/studio_state.json) is a file a user may hand-edit, and a crash can
// leave it half true, so what is pinned here is the cleaning: an unknown version, a
// broken file, rows past the limit, duplicate or missing slot numbers, a focused slot
// that is not on the table, a focused slot marked asleep -- and the 15-minute boundary
// with every reason a slot must NOT sleep.
#include "doctest.h"

#include "studio/studio_state.h"

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace studio;

namespace {

std::filesystem::path freshFile(const std::string& name) {
    const std::filesystem::path dir =
        std::filesystem::temp_directory_path() / "projv_studio_state_test";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    const std::filesystem::path p = dir / name;
    std::filesystem::remove(p, ec);
    return p;
}

void writeRaw(const std::filesystem::path& p, const std::string& text) {
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    out << text;
}

PaneRecord row(int id, const std::string& workspace, bool sleeping) {
    PaneRecord r;
    r.id = id;
    r.workspace = workspace;
    r.sleeping = sleeping;
    return r;
}

} // namespace

TEST_CASE("studio state: a manifest survives a write and a read, field for field") {
    StudioState want;
    want.version = kStudioStateVersion;
    want.focused = 1;
    PaneRecord a = row(0, "E:\\WS\\firmware", false);
    a.session = "E:\\projv_files\\sessions\\session_2026-12-21_23-40-00.db";
    a.title = "5 小时回归";
    PaneRecord b = row(1, "E:\\WS\\projV-main", false);
    b.session = "E:\\projv_files\\sessions\\session_2026-12-22_10-15-03.db";
    b.title = "修 USB 描述符";
    PaneRecord c = row(2, "E:\\WS\\notes", true);
    want.panes = {a, b, c};

    const std::filesystem::path file = freshFile("roundtrip.json");
    REQUIRE(writeStudioState(file.string(), want));

    StudioState got;
    REQUIRE(readStudioState(file.string(), &got));
    CHECK(got.version == 1);
    CHECK(got.focused == 1);
    REQUIRE(got.panes.size() == 3);
    CHECK(got.panes[0].id == 0);
    CHECK(got.panes[0].workspace == a.workspace);
    CHECK(got.panes[0].session == a.session);
    CHECK(got.panes[0].title == "5 小时回归");
    CHECK(got.panes[0].sleeping == false);
    CHECK(got.panes[1].id == 1);
    CHECK(got.panes[1].title == "修 USB 描述符");
    CHECK(got.panes[2].id == 2);
    CHECK(got.panes[2].sleeping == true);
    CHECK(got.panes[2].session.empty());

    // The file a user opens by hand: 2-space indent, one object per row, readable keys.
    std::ifstream in(file, std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    CHECK(text.find("\n  \"version\": 1,\n") != std::string::npos);
    // One row per object at 6 spaces: an array element (4) whose keys are one step in.
    CHECK(text.find("\n      \"sleeping\": true\n") != std::string::npos);
    CHECK_FALSE(text.empty());
    CHECK(text.back() == '\n');
}

TEST_CASE("studio state: a missing file, broken JSON, or an unknown version is an empty desk") {
    const std::filesystem::path missing = freshFile("does-not-exist.json");
    StudioState st;
    CHECK_FALSE(readStudioState(missing.string(), &st));

    const std::filesystem::path broken = freshFile("broken.json");
    writeRaw(broken, "{ \"version\": 1, \"panes\": [ ");
    CHECK_FALSE(readStudioState(broken.string(), &st));

    const std::filesystem::path future = freshFile("version9.json");
    writeRaw(future,
             "{\"version\": 9, \"focused\": 0, \"panes\": [{\"id\": 0, \"workspace\": \"E:\\\\x\"}]}");
    CHECK_FALSE(readStudioState(future.string(), &st));

    const std::filesystem::path noVersion = freshFile("noversion.json");
    writeRaw(noVersion, "{\"panes\": []}");
    CHECK_FALSE(readStudioState(noVersion.string(), &st));

    // A file that IS a version this build knows, with no rows: a valid, empty desk.
    const std::filesystem::path empty = freshFile("empty.json");
    writeRaw(empty, "{\"version\": 1, \"focused\": 3, \"panes\": []}");
    REQUIRE(readStudioState(empty.string(), &st));
    CHECK(st.panes.empty());
    CHECK(st.focused == -1); // nothing to point at
}

TEST_CASE("studio state: rows without a workspace are dropped, the rest keep their order") {
    StudioState in;
    in.panes = {row(0, "E:\\WS\\a", false), row(1, "", false), row(2, "E:\\WS\\c", true)};
    std::vector<std::string> notes;
    const StudioState out = sanitizeStudioState(in, &notes);
    REQUIRE(out.panes.size() == 2);
    CHECK(out.panes[0].workspace == "E:\\WS\\a");
    CHECK(out.panes[1].workspace == "E:\\WS\\c");
    CHECK_FALSE(notes.empty());
}

TEST_CASE("studio state: more than fifteen rows keep the first fifteen in file order") {
    StudioState in;
    for (int i = 0; i < 20; ++i)
        in.panes.push_back(row(i, "E:\\WS\\p" + std::to_string(i), i % 2 == 0));
    const StudioState out = sanitizeStudioState(in);
    REQUIRE(out.panes.size() == static_cast<size_t>(kMaxPanes));
    for (int i = 0; i < kMaxPanes; ++i) {
        CHECK(out.panes[static_cast<size_t>(i)].id == i);
        CHECK(out.panes[static_cast<size_t>(i)].workspace == "E:\\WS\\p" + std::to_string(i));
    }
}

TEST_CASE("studio state: duplicate, missing and out-of-range slot numbers take free slots in order") {
    {
        StudioState in;
        in.panes = {row(3, "E:\\WS\\a", false), row(3, "E:\\WS\\b", false),
                    row(7, "E:\\WS\\c", false)};
        const StudioState out = sanitizeStudioState(in);
        REQUIRE(out.panes.size() == 3);
        CHECK(out.panes[0].id == 3); // the first 3 is kept
        CHECK(out.panes[1].id == 0); // the duplicate takes the smallest free slot
        CHECK(out.panes[2].id == 7);
    }
    {
        StudioState in;
        in.panes = {row(20, "E:\\WS\\a", false), row(5, "E:\\WS\\b", false)};
        const StudioState out = sanitizeStudioState(in);
        REQUIRE(out.panes.size() == 2);
        CHECK(out.panes[0].id == 0); // out of range -> smallest free slot
        CHECK(out.panes[1].id == 5);
    }
    {
        StudioState in;
        in.panes = {row(-1, "E:\\WS\\a", false), row(-1, "E:\\WS\\b", false)};
        const StudioState out = sanitizeStudioState(in);
        REQUIRE(out.panes.size() == 2);
        CHECK(out.panes[0].id == 0);
        CHECK(out.panes[1].id == 1);
    }
}

TEST_CASE("studio state: focused must name a row, and a focused row is never asleep") {
    {
        StudioState in;
        in.focused = 4;
        in.panes = {row(0, "E:\\WS\\a", false), row(1, "E:\\WS\\b", false)};
        const StudioState out = sanitizeStudioState(in);
        CHECK(out.focused == -1); // back to the Daily view
    }
    {
        StudioState in;
        in.focused = 1;
        in.panes = {row(0, "E:\\WS\\a", false), row(1, "E:\\WS\\b", true)};
        const StudioState out = sanitizeStudioState(in);
        CHECK(out.focused == 1);
        CHECK(out.panes[1].sleeping == false); // focused => awake
    }
    {
        StudioState in;
        in.focused = -1; // Daily: legal, and nothing is touched
        in.panes = {row(0, "E:\\WS\\a", true)};
        const StudioState out = sanitizeStudioState(in);
        CHECK(out.focused == -1);
        CHECK(out.panes[0].sleeping == true);
    }
}

TEST_CASE("studio state: a row whose id field is missing or not a number still gets a slot") {
    const std::filesystem::path file = freshFile("loose-ids.json");
    writeRaw(file,
             "{\"version\": 1, \"focused\": 0, \"panes\": ["
             "{\"workspace\": \"E:\\\\WS\\\\a\", \"sleeping\": false},"
             "{\"id\": 0, \"workspace\": \"E:\\\\WS\\\\b\", \"sleeping\": false},"
             "{\"id\": \"one\", \"workspace\": \"E:\\\\WS\\\\c\", \"sleeping\": true}]}");
    StudioState st;
    REQUIRE(readStudioState(file.string(), &st));
    REQUIRE(st.panes.size() == 3);
    // Row 0 has no usable id -> the smallest free slot, which is 1 (row 1 owns 0).
    CHECK(st.panes[0].id == 1);
    CHECK(st.panes[1].id == 0);
    CHECK(st.panes[2].id == 2);
    CHECK(st.focused == 0);
}

TEST_CASE("sleep rule: fifteen minutes out of focus, measured in milliseconds") {
    SleepFacts f;
    f.ready = true;
    f.idleMs = 14 * 60 * 1000 + 59 * 1000; // 14:59
    CHECK_FALSE(sleepEligible(f));
    f.idleMs = kIdleSleepMs; // exactly 15:00 counts
    CHECK(sleepEligible(f));
    f.idleMs = 15 * 60 * 1000 + 1000; // 15:01
    CHECK(sleepEligible(f));
    CHECK(kIdleSleepMs == 15LL * 60 * 1000);
}

TEST_CASE("sleep rule: the focused slot, a starting one, or a busy one never sleeps") {
    SleepFacts ok;
    ok.ready = true;
    ok.idleMs = kIdleSleepMs + 60000;
    REQUIRE(sleepEligible(ok));

    SleepFacts focused = ok;
    focused.focused = true;
    CHECK_FALSE(sleepEligible(focused));

    SleepFacts starting = ok;
    starting.ready = false;
    CHECK_FALSE(sleepEligible(starting));

    SleepFacts busy = ok;
    busy.busy = true;
    CHECK_FALSE(sleepEligible(busy));

    SleepFacts queued = ok;
    queued.queued = true;
    CHECK_FALSE(sleepEligible(queued));

    SleepFacts approval = ok;
    approval.awaitApproval = true;
    CHECK_FALSE(sleepEligible(approval));

    SleepFacts tasks = ok;
    tasks.backgroundTasks = true;
    CHECK_FALSE(sleepEligible(tasks));
}

TEST_CASE("identity line: slot number, workspace leaf, session title or its placeholder") {
    // The separators come from the platform: a Windows path is "C:\WS\firmware" and a
    // Linux one is "/home/me/WS/firmware", and path::filename() only splits on the one
    // this platform uses. Hard-coded backslashes passed on Windows and failed on Linux.
    const char sep = static_cast<char>(std::filesystem::path::preferred_separator);
    const std::string dir = std::string("tmp") + sep + "WS";
    const std::string firmware = dir + sep + "firmware";
    const std::string projvMain = dir + sep + "projV-main";
    const std::string trailing = dir + sep + "trailing" + sep;
    const std::string notes = std::string("tmp") + sep + "notes" + sep;

    CHECK(paneIdentityLine(0, firmware, "修 USB 描述符") == "#1 firmware : 修 USB 描述符");
    CHECK(paneIdentityLine(2, projvMain, "") == "#3 projV-main : New session");
    CHECK(paneIdentityLine(14, trailing, "x") == "#15 trailing : x");
    CHECK(paneIdentityLine(1, firmware, "修 USB 描述符") !=
          paneIdentityLine(0, firmware, "修 USB 描述符"));
    CHECK(workspaceLeaf("") == "projV");
    CHECK(workspaceLeaf(notes) == "notes");
    CHECK(sessionTitleOrNew("") == "New session");
    CHECK(sessionTitleOrNew("t") == "t");
}

TEST_CASE("sleep rule: a focus change restarts only the slot that lost the focus") {
    // Three awake slots: A (0) focused, B (1) lost the focus ten minutes ago, C (2).
    const long long now = 1000LL * 60 * 60; // an arbitrary monotonic base
    long long idleSince[kMaxPanes] = {now, now - 10 * 60 * 1000, now};

    // A -> C: only A lost the focus, so only A's clock restarts.
    const int blurred = idleBlurSlot(0, 2);
    CHECK(blurred == 0);
    if (blurred >= 0) idleSince[blurred] = now;
    CHECK(idleSince[1] == now - 10 * 60 * 1000); // B still counts from its own blur
    CHECK(idleSince[2] == now);                  // the slot gaining focus is untouched

    // Five minutes later B is at exactly 15:00 and may sleep. With the old code one
    // focus change pushed every background slot back to 10:00, so B never got there.
    SleepFacts b;
    b.ready = true;
    b.idleMs = (now + 5 * 60 * 1000) - idleSince[1];
    CHECK(b.idleMs == kIdleSleepMs);
    CHECK(sleepEligible(b));

    // C -> B: C is the one that lost the focus and counts from now.
    const int blurred2 = idleBlurSlot(2, 1);
    CHECK(blurred2 == 2);
    idleSince[blurred2] = now + 60000;
    CHECK(idleSince[2] == now + 60000);
    CHECK(idleSince[0] == now); // A is untouched by this second move

    // Coming from the Daily view restarts nobody; re-focusing the same slot is no move;
    // going TO the Daily view blurs the slot that had the focus.
    CHECK(idleBlurSlot(-1, 2) == -1);
    CHECK(idleBlurSlot(2, 2) == -1);
    CHECK(idleBlurSlot(2, -1) == 2);
}

TEST_CASE("daily state word: the Daily view says off when the assistant is not running") {
    // The chat area's state word for the Daily view comes from the assistant's own
    // state. It used to call paneStateName(-1), which answered "ready".
    CHECK(dailyStateWord(false, false, false) == "off");
    CHECK(dailyStateWord(false, true, true) == "off");
    CHECK(dailyStateWord(true, false, false) == "starting...");
    CHECK(dailyStateWord(true, true, false) == "idle");
    CHECK(dailyStateWord(true, true, true) == "working ...");
}

TEST_CASE("wish notice -> card: start, complete, needs you, stopped, cancelled") {
    WishCard c;
    REQUIRE(parseWishNotice(
        "[wish] started: add a USB CDC console to the firmware\n"
        "The model decides the open questions itself and keeps working until its TODO list is "
        "empty. /wish cancel stops it.",
        &c));
    CHECK(c.kind == WishCard::Kind::Start);
    CHECK(c.title == "Wish");
    CHECK(c.main == "add a USB CDC console to the firmware");
    CHECK(c.hint.rfind("The model decides", 0) == 0);

    REQUIRE(parseWishNotice("**Wish stopped** (todo:done)\n", &c));
    CHECK(c.kind == WishCard::Kind::Complete);
    CHECK(c.title == "Wish complete");
    CHECK(c.main == "The list is clear.");
    CHECK(c.reason == "todo:done");

    REQUIRE(parseWishNotice(
        "**Wish stopped** (blocked: the release key is missing)\n"
        "\nDecisions taken for you:\n- use SQLite -- zero install\n- std::filesystem\n"
        "\nStill open:\n- [ ] sign the build\n- [ ] upload\n",
        &c));
    CHECK(c.kind == WishCard::Kind::Needs);
    CHECK(c.main == "the release key is missing");
    CHECK(c.hint == "Add it, then say \"continue\".");
    CHECK(c.decisions.size() == 2);
    CHECK(c.decisions[0] == "use SQLite -- zero install");
    CHECK(c.decisions[1] == "std::filesystem");
    CHECK(c.stillOpen.size() == 2);
    CHECK(c.stillOpen[0] == "- [ ] sign the build");

    REQUIRE(parseWishNotice("**Wish stopped** (idle: two passes without real progress)\n", &c));
    CHECK(c.kind == WishCard::Kind::Stopped);
    CHECK(c.title == "Wish stopped");
    CHECK(c.main == "Two passes without real progress.");
    CHECK(c.reason == "idle: two passes without real progress");

    // The reason carries its own parentheses: the card still reads the whole thing.
    REQUIRE(parseWishNotice("**Wish stopped** (passes: 50 (the ceiling))\n", &c));
    CHECK(c.kind == WishCard::Kind::Stopped);
    CHECK(c.main == "Reached the 50-pass limit.");
    CHECK(c.reason == "passes: 50 (the ceiling)");

    REQUIRE(
        parseWishNotice("[wish] cancelled. The TODO list and the recorded decisions are kept.", &c));
    CHECK(c.kind == WishCard::Kind::Cancelled);
    CHECK(c.title == "Wish cancelled");
    CHECK(c.main == "Checklist and decisions are kept.");

    // Other [wish] notices are not cards; an unknown reason falls back to the text row.
    CHECK_FALSE(parseWishNotice("[wish] active: x\n3 pass(es), 1 decision(s).", &c));
    CHECK_FALSE(parseWishNotice("[wish] not active. Usage: /wish <what you want built>", &c));
    CHECK_FALSE(parseWishNotice("**Wish stopped** (something-new)\n", &c));
    CHECK_FALSE(parseWishNotice("an ordinary system line", &c));
}
