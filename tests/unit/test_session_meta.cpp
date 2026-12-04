// P1: the conversation title, stored in the session database.
//
// Two rules are locked here: (a) the title lives in its own `session_meta` table
// and survives a close/reopen, and (b) a database written before titles existed
// still opens, still lists, and shows its FILE NAME instead of a title.
#include "doctest.h"

#include "client/models.h"
#include "core/session_info.h"
#include "core/storage.h"
#include "core/view_model.h"

#include <SQLiteCpp/Database.h>

#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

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
    CHECK(view_model::sessionTitleFallback(msgs) == "fix the build");

    std::vector<Message> longOne;
    // 30 ASCII characters: cut to 24 plus the ellipsis.
    longOne.push_back(Message::User("abcdefghijklmnopqrstuvwxyz0123"));
    const std::string cut = view_model::sessionTitleFallback(longOne);
    CHECK(cut == "abcdefghijklmnopqrstuvwx...");

    // A Chinese message is 3 bytes per character; the cut must land between
    // characters, never inside one.
    std::string wide;
    for (int i = 0; i < 30; ++i) wide += std::string("\xE4\xB8\xAD");
    std::vector<Message> wideMsg;
    wideMsg.push_back(Message::User(wide));
    const std::string wideCut = view_model::sessionTitleFallback(wideMsg);
    REQUIRE(wideCut.size() > 3);
    CHECK(wideCut.substr(wideCut.size() - 3) == "...");
    CHECK((wideCut.size() - 3) % 3 == 0);       // whole characters only
    CHECK((wideCut.size() - 3) / 3 == 24);      // exactly the cap

    std::vector<Message> empty;
    empty.push_back(Message::System("only a system prompt"));
    CHECK(view_model::sessionTitleFallback(empty).empty());
}

TEST_CASE("session file: the message count is read without opening the write side") {
    const fs::path path = freshDbPath("count");
    {
        Storage st;
        REQUIRE(st.createDatabase(path.string()));
        st.insertMessage(Message::User("one"));
        st.insertMessage(Message::Assistant("two"));
        st.insertMessage(Message::User("three"));
    }
    // Open separately: the count must come from the file, not a live connection.
    CHECK(readSessionMessageCount(path.string()) == 3);
    // A missing file is -1, not 0: "could not tell" and "empty" are different
    // answers, and the caller resets a day only on a real number.
    CHECK(readSessionMessageCount((path.parent_path() / "nope.db").string()) == -1);
}
