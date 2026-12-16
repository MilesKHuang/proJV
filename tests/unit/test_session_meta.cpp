// P1: the conversation title, stored in the session database.
//
// Two rules are locked here: (a) the title lives in its own `session_meta` table
// and survives a close/reopen, and (b) a database written before titles existed
// still opens, still lists, and shows its FILE NAME instead of a title.
#include "doctest.h"

#include "client/models.h"
#include "core/store/session_info.h"
#include "core/store/storage.h"
#include "view/view_model.h"

#include <SQLiteCpp/Database.h>

#include <filesystem>
#include <string>
#include <system_error>
#include <vector>
#include "core/context/session.h"

namespace fs = std::filesystem;

namespace {

fs::path freshDbPath(const std::string& tag) {
    std::error_code ec;
    const fs::path dir = fs::temp_directory_path(ec) / ("projv_meta_" + tag);
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    return dir / "session_20261204_083000.db";
}

// A database from before session_meta existed: the same messages table, no
// metadata table. Built with the real storage code and then dropped, because the
// point is what a missing table does, not how the old schema was spelled.
void createLegacyDb(const fs::path& path) {
    {
        Storage st;
        REQUIRE(st.createDatabase(path.string()));
        st.insertMessage(Message::User("hello"));
    }
    SQLite::Database db(path.string(), SQLite::OPEN_READWRITE);
    db.exec("DROP TABLE session_meta");
}

} // namespace

TEST_CASE("session_meta: a title survives close and reopen") {
    const fs::path path = freshDbPath("roundtrip");
    {
        Storage st;
        REQUIRE(st.createDatabase(path.string()));
        CHECK(st.title().empty()); // a fresh database has none
        CHECK(st.setTitle("refactor the auth flow"));
        CHECK(st.title() == "refactor the auth flow");
    }
    {
        Storage st;
        REQUIRE(st.openDatabase(path.string()));
        CHECK(st.title() == "refactor the auth flow");
        // Setting it again must not create a second row (the table has id = 1).
        CHECK(st.setTitle("auth refactor"));
        CHECK(st.title() == "auth refactor");
    }
    CHECK(std::string(readSessionTitle(path.string())) == "auth refactor");
}

TEST_CASE("session_meta: a pre-title database opens, and has no title") {
    const fs::path path = freshDbPath("legacy");
    createLegacyDb(path);

    // The picker reads it without creating or migrating anything.
    CHECK(readSessionTitle(path.string()).empty());
    {
        SQLite::Database db(path.string(), SQLite::OPEN_READONLY);
        SQLite::Statement st(
            db, "SELECT name FROM sqlite_master WHERE type = 'table' AND name = 'session_meta'");
        CHECK_FALSE(st.executeStep()); // still absent: listing never writes
    }

    // Writing a title adds the table to that old file, and nothing else breaks.
    {
        Storage st;
        REQUIRE(st.openDatabase(path.string()));
        CHECK(st.title().empty());
        CHECK(st.setTitle("continued today"));
        CHECK(st.title() == "continued today");
        CHECK(st.queryMessages().size() == 1);
    }
}

TEST_CASE("session_meta: the FILE name never changes") {
    const fs::path path = freshDbPath("name");
    Storage st;
    REQUIRE(st.createDatabase(path.string()));
    CHECK(st.setTitle("anything at all"));
    // The identity is the timestamp name: a title is a label, never a rename.
    CHECK(path.filename().string() == "session_20261204_083000.db");
    CHECK(st.sessionId() == "session_20261204_083000");
}

TEST_CASE("session picker: the title wins, the file name is the fallback") {
    SessionInfo withTitle;
    withTitle.path = "/x/sessions/session_20261204_083000.db";
    withTitle.title = "refactor the auth flow";
    CHECK(view_model::formatSessionRow(withTitle) == "refactor the auth flow");

    SessionInfo withoutTitle;
    withoutTitle.path = "/x/sessions/session_20261204_083000.db";
    // No title: the stem, because it is the only thing telling two sessions apart.
    CHECK(view_model::formatSessionRow(withoutTitle) == "session_20261204_083000");

    // Windows separators too: the same rule on both platforms.
    SessionInfo win;
    win.path = "D:\\ws\\projv_files\\sessions\\session_20260101_000000.db";
    CHECK(view_model::formatSessionRow(win) == "session_20260101_000000");
}

TEST_CASE("session title fallback: first user line, 24 code points, whitespace folded") {
    std::vector<Message> msgs;
    msgs.push_back(Message::System("system prompt"));
    msgs.push_back(Message::User("  fix   the\n\nbuild  "));
    CHECK(sessionTitleFallback(msgs) == "fix the build");

    std::vector<Message> longOne;
    // 30 ASCII characters: cut to 24 plus the ellipsis.
    longOne.push_back(Message::User("abcdefghijklmnopqrstuvwxyz0123"));
    const std::string cut = sessionTitleFallback(longOne);
    CHECK(cut == "abcdefghijklmnopqrstuvwx...");

    // A Chinese message is 3 bytes per character; the cut must land between
    // characters, never inside one.
    std::string wide;
    for (int i = 0; i < 30; ++i)
        wide += std::string("\xE4\xB8\xAD");
    std::vector<Message> wideMsg;
    wideMsg.push_back(Message::User(wide));
    const std::string wideCut = sessionTitleFallback(wideMsg);
    REQUIRE(wideCut.size() > 3);
    CHECK(wideCut.substr(wideCut.size() - 3) == "...");
    CHECK((wideCut.size() - 3) % 3 == 0);  // whole characters only
    CHECK((wideCut.size() - 3) / 3 == 24); // exactly the cap

    std::vector<Message> empty;
    empty.push_back(Message::System("only a system prompt"));
    CHECK(sessionTitleFallback(empty).empty());
}


TEST_CASE("compaction plan: URLs in search results are not working-set files") {
    // 2026-12-16, the phone: a places conversation of four rounds of web_search was
    // fully pinned (pinned = 23, to summarize = 0) because every URL inside a result
    // was read as a file path -- and then pinned the very message it came from.
    // Compaction was skipped and the send gate refused the turn: "nothing happened".
    Session s;
    s.addMessage(Message::System("role"));
    s.addMessage(Message::System("env"));
    s.addMessage(Message::User("lunch nearby?"));
    {
        Message a = Message::Assistant();
        ToolCall c;
        c.id = "c1";
        c.name = "web_search";
        c.arguments = "{\"query\":\"lunch\"}";
        a.toolCalls.push_back(c);
        s.addMessage(a);
    }
    s.addMessage(Message::Tool("c1", "web_search",
                               "1. [score=1.4][authority=3] Lunch Place\n"
                               "   https://you.ctrip.com/food/shanghai2/130079469.html#1\n"
                               "   site: ctrip\n"));
    {
        Message a = Message::Assistant();
        ToolCall c;
        c.id = "c2";
        c.name = "web_search";
        c.arguments = "{\"query\":\"more\"}";
        a.toolCalls.push_back(c);
        s.addMessage(a);
    }
    s.addMessage(Message::Tool("c2", "web_search",
                               "2. [score=1.0][authority=2] Other\n"
                               "   https://www.jiwu.com/wenda/9328800.html\n"));
    s.addMessage(Message::User("hello"));
    s.addMessage(Message::Assistant("hi"));

    const Session::CompactionPlan plan = s.planCompaction(4);
    auto has = [](const std::vector<size_t>& v, size_t i) {
        for (size_t x : v)
            if (x == i) return true;
        return false;
    };
    CHECK(has(plan.summarizeIndices, 4)); // the URL-carrying search result
    CHECK_FALSE(has(plan.pinnedIndices, 4));
    CHECK(has(plan.summarizeIndices, 3)); // and its tool call travels with it
}
