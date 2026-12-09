// Storage: the display-only `diff` column on `messages`.
//
// The diff a file-writing tool produces is persisted with its tool row so that
// reopening a session still shows the patch. It is display-only, so the two
// things worth locking are (a) it survives an insert/query round trip and (b) a
// database written before the column existed still opens and still reads.
#include "doctest.h"

#include "client/models.h"
#include "core/store/storage.h"

#include <SQLiteCpp/Database.h>

#include <filesystem>
#include <string>
#include <system_error>

namespace fs = std::filesystem;

namespace {

fs::path freshDbPath(const std::string& tag) {
    std::error_code ec;
    const fs::path dir = fs::temp_directory_path(ec) / ("projv_storage_" + tag);
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    return dir / "session.pjv.db";
}

// The schema as it stood before `diff` was added. Spelled out by hand on
// purpose: copying CREATE TABLE from storage.cpp would silently stop testing the
// migration the day the two drift apart.
void createLegacyDb(const fs::path& path) {
    SQLite::Database db(path.string(), SQLite::OPEN_READWRITE | SQLite::OPEN_CREATE);
    db.exec("CREATE TABLE messages ("
            "id INTEGER PRIMARY KEY AUTOINCREMENT, "
            "role TEXT NOT NULL, "
            "content TEXT, "
            "reasoning_content TEXT DEFAULT '', "
            "tool_call_id TEXT DEFAULT '', "
            "name TEXT DEFAULT '', "
            "token_count INTEGER DEFAULT 0, "
            "image_paths TEXT DEFAULT '', "
            "synthetic INTEGER DEFAULT 0, "
            "created_at TEXT NOT NULL DEFAULT (datetime('now')))");
    db.exec("CREATE TABLE tool_calls ("
            "id INTEGER PRIMARY KEY AUTOINCREMENT, "
            "message_id INTEGER NOT NULL, "
            "call_index INTEGER DEFAULT 0, "
            "tool_call_id TEXT NOT NULL, "
            "name TEXT NOT NULL, "
            "arguments TEXT, "
            "FOREIGN KEY (message_id) REFERENCES messages(id) ON DELETE CASCADE)");
    db.exec("INSERT INTO messages (role, content) VALUES ('user', 'written before the column')");
}

const char* kPatch = "--- a/a.txt\n+++ b/a.txt\n@@ -0,0 +1,1 @@\n+hello\n";

// A database from before the squad_run_id rename: the column was called
// skill_run_id and already held squad run ids. Written by hand for the same
// reason as createLegacyDb -- copying storage.cpp's schema tests nothing.
void createSkillRunIdDb(const fs::path& path) {
    SQLite::Database db(path.string(), SQLite::OPEN_READWRITE | SQLite::OPEN_CREATE);
    db.exec("CREATE TABLE messages ("
            "id INTEGER PRIMARY KEY AUTOINCREMENT, "
            "role TEXT NOT NULL, "
            "content TEXT, "
            "reasoning_content TEXT DEFAULT '', "
            "tool_call_id TEXT DEFAULT '', "
            "name TEXT DEFAULT '', "
            "token_count INTEGER DEFAULT 0, "
            "image_paths TEXT DEFAULT '', "
            "synthetic INTEGER DEFAULT 0, "
            "diff TEXT DEFAULT '', "
            "duration_ms INTEGER DEFAULT 0, "
            "skill_run_id TEXT DEFAULT '', "
            "created_at TEXT NOT NULL DEFAULT (datetime('now')))");
    db.exec("CREATE TABLE tool_calls ("
            "id INTEGER PRIMARY KEY AUTOINCREMENT, "
            "message_id INTEGER NOT NULL, "
            "call_index INTEGER DEFAULT 0, "
            "tool_call_id TEXT NOT NULL, "
            "name TEXT NOT NULL, "
            "arguments TEXT, "
            "FOREIGN KEY (message_id) REFERENCES messages(id) ON DELETE CASCADE)");
    db.exec("INSERT INTO messages (role, content, skill_run_id) "
            "VALUES ('assistant', 'a role message', 'squad-1700000000000')");
}

} // namespace

TEST_CASE("storage: the diff column survives an insert/query round trip") {
    const fs::path path = freshDbPath("roundtrip");

    Storage s;
    REQUIRE(s.createDatabase(path.string()));
    REQUIRE(s.isOpen());

    Message t = Message::Tool("call_1", "write_file", "Written 6 bytes to a.txt");
    t.diff = kPatch;
    const int64_t id = s.insertMessage(t);
    CHECK(id > 0);

    // A message without a diff keeps an empty column, not NULL.
    const int64_t plainId = s.insertMessage(Message::User("no diff here"));
    CHECK(plainId > id);

    const std::vector<Message> rows = s.queryMessages(0);
    REQUIRE(rows.size() == 2);
    CHECK(rows[0].role == "tool");
    CHECK(rows[0].name == "write_file");
    CHECK(rows[0].diff == kPatch);
    CHECK(rows[1].role == "user");
    CHECK(rows[1].diff.empty());

    // Reading back only the new rows works too.
    const std::vector<Message> newer = s.queryMessages(id);
    REQUIRE(newer.size() == 1);
    CHECK(newer[0].diff.empty());

    s.closeDatabase();
}

TEST_CASE("storage: the tool clock and the skill run id survive a round trip") {
    const fs::path path = freshDbPath("timing");

    Storage s;
    REQUIRE(s.createDatabase(path.string()));
    REQUIRE(s.isOpen());

    Message t = Message::Tool("call_1", "exec_shell", "done");
    t.durationMs = 12400;
    t.squadRunId = "squad-1761226800000";
    CHECK(s.insertMessage(t) > 0);
    // A message without either keeps defaults, not NULL.
    CHECK(s.insertMessage(Message::User("plain")) > 0);

    const std::vector<Message> rows = s.queryMessages(0);
    REQUIRE(rows.size() == 2);
    CHECK(rows[0].durationMs == 12400);
    CHECK(rows[0].squadRunId == "squad-1761226800000");
    CHECK(rows[1].durationMs == 0);
    CHECK(rows[1].squadRunId.empty());
    s.closeDatabase();
}

TEST_CASE("storage: a database without the timing columns is migrated on open") {
    const fs::path path = freshDbPath("migrate_timing");
    createLegacyDb(path); // no diff, no duration_ms, no squad_run_id

    Storage s;
    REQUIRE(s.openDatabase(path.string()));
    REQUIRE(s.isOpen());

    const std::vector<Message> rows = s.queryMessages(0);
    REQUIRE(rows.size() == 1);
    CHECK(rows[0].durationMs == 0); // an older row says "unknown", not "instant"
    CHECK(rows[0].squadRunId.empty());

    Message t = Message::Assistant("**[Analyst]** hello");
    t.squadRunId = "squad-1";
    t.durationMs = 42;
    CHECK(s.insertMessage(t) > 0);

    const std::vector<Message> after = s.queryMessages(rows[0].id);
    REQUIRE(after.size() == 1);
    CHECK(after[0].squadRunId == "squad-1");
    CHECK(after[0].durationMs == 42);
    s.closeDatabase();
}

TEST_CASE("storage: a database with the old skill_run_id column keeps its run ids") {
    // The column was renamed to squad_run_id (it always held a squad run id). An
    // existing database must not lose the ids: without them a replayed session
    // stops folding a squad's role messages into one block.
    const fs::path path = freshDbPath("migrate_skill_run_id");
    createSkillRunIdDb(path);

    Storage s;
    REQUIRE(s.openDatabase(path.string()));
    REQUIRE(s.isOpen());

    const std::vector<Message> rows = s.queryMessages(0);
    REQUIRE(rows.size() == 1);
    CHECK(rows[0].squadRunId == "squad-1700000000000");

    s.closeDatabase();
}

TEST_CASE("storage: a database without the diff column is migrated on open") {
    const fs::path path = freshDbPath("migrate");
    createLegacyDb(path);

    Storage s;
    REQUIRE(s.openDatabase(path.string()));
    REQUIRE(s.isOpen());

    // The pre-existing row is readable, with an empty diff.
    const std::vector<Message> rows = s.queryMessages(0);
    REQUIRE(rows.size() == 1);
    CHECK(rows[0].role == "user");
    CHECK(rows[0].content == "written before the column");
    CHECK(rows[0].diff.empty());

    // And the migrated column really accepts a write.
    Message t = Message::Tool("call_9", "edit_file", "Edited a.txt");
    t.diff = kPatch;
    CHECK(s.insertMessage(t) > 0);

    const std::vector<Message> after = s.queryMessages(rows[0].id);
    REQUIRE(after.size() == 1);
    CHECK(after[0].diff == kPatch);

    s.closeDatabase();
}

TEST_CASE("storage: the session state row round-trips and the two writers never collide") {
    // Design 02, section 3.2: compaction/TODO/wish belong to Agent, used_skills to
    // SessionRuntime, and they share one row. Each setter writes only its own
    // columns, so a TODO update cannot erase the compaction cursor.
    const fs::path path = freshDbPath("state");
    Storage s;
    REQUIRE(s.createDatabase(path.string()));
    REQUIRE(s.isOpen());

    // The defaults are "this session was never compacted", not NULL.
    Storage::State d = s.state();
    CHECK(d.compactUptoId == 0);
    CHECK(d.compactSummary.empty());
    CHECK(d.todoPending.empty());

    REQUIRE(s.setTitle("my title"));
    REQUIRE(s.setCompactState(42, "what happened so far", "2026-12-09T20:00:00"));
    REQUIRE(s.setTodoState("- one\n- two", "{\"items\":1}", "[\"decided\"]", "the ask"));
    REQUIRE(s.setWishState("{\"active\":true}"));
    REQUIRE(s.setUsedSkills("[\"pdf\"]"));

    const Storage::State st = s.state();
    CHECK(st.compactUptoId == 42);
    CHECK(st.compactSummary == "what happened so far");
    CHECK(st.compactAt == "2026-12-09T20:00:00");
    CHECK(st.todoPending == "- one\n- two");
    CHECK(st.todoOverview == "{\"items\":1}");
    CHECK(st.todoDecisions == "[\"decided\"]");
    CHECK(st.todoActivePrompt == "the ask");
    CHECK(st.wishState == "{\"active\":true}");
    CHECK(st.usedSkills == "[\"pdf\"]");

    // Writer A's later update leaves writer B's columns alone.
    REQUIRE(s.setTodoState("x", "", "", ""));
    CHECK(s.state().compactUptoId == 42);
    REQUIRE(s.setUsedSkills("[]"));
    CHECK(s.state().todoPending == "x");

    // A new chat clears the state and keeps the title (it names the file).
    REQUIRE(s.clearState());
    const Storage::State cleared = s.state();
    CHECK(cleared.compactUptoId == 0);
    CHECK(cleared.compactSummary.empty());
    CHECK(cleared.todoPending.empty());
    CHECK(cleared.wishState.empty());
    CHECK(cleared.usedSkills.empty());
    CHECK(s.title() == "my title");
    s.closeDatabase();
}

TEST_CASE("storage: a database with only a title gains the state columns and keeps it") {
    const fs::path path = freshDbPath("state_title_only");
    {
        SQLite::Database db(path.string(), SQLite::OPEN_READWRITE | SQLite::OPEN_CREATE);
        db.exec("CREATE TABLE session_meta ("
                "id INTEGER PRIMARY KEY CHECK (id = 1), title TEXT DEFAULT '')");
        db.exec("INSERT INTO session_meta (id, title) VALUES (1, 'old title')");
    }
    Storage s;
    REQUIRE(s.openDatabase(path.string()));
    REQUIRE(s.isOpen());

    CHECK(s.title() == "old title");
    CHECK(s.state().compactUptoId == 0); // never compacted, which is the truth
    REQUIRE(s.setCompactState(9, "sum", "now"));
    CHECK(s.state().compactUptoId == 9);
    CHECK(s.title() == "old title"); // the migration did not touch it
    s.closeDatabase();
}

TEST_CASE("storage: a database from before session_meta reads as never compacted") {
    const fs::path path = freshDbPath("state_no_meta");
    createLegacyDb(path); // messages only: no session_meta table at all
    Storage s;
    REQUIRE(s.openDatabase(path.string()));

    const Storage::State st = s.state();
    CHECK(st.compactUptoId == 0);
    CHECK(st.compactSummary.empty());

    // And the first write creates the row with every column it needs.
    REQUIRE(s.setCompactState(7, "s", "t"));
    CHECK(s.state().compactUptoId == 7);
    s.closeDatabase();
}
