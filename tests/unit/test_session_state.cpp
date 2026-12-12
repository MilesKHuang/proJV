// The session state row on the load side (design 02, sections 3.2-3.4).
//
// The failure this pins: a session compacted in memory and reopened from the
// database used to come back FULL -- every summarized turn restored, the summary
// gone -- so the first turn after a restart blew the budget and compacted again.
// Now the load point is the compaction cursor, the summary is rebuilt from the state
// row, and the TODO/wish come back with it.
#include "doctest.h"

#include "client/deepseek.h"
#include "core/agent/agent.h"
#include "core/agent/storage_sink.h"
#include "core/store/storage.h"
#include "core/tool/registry.h"

#include <filesystem>
#include <string>
#include <system_error>

namespace fs = std::filesystem;

namespace {

fs::path freshDb(const std::string& tag) {
    std::error_code ec;
    const fs::path dir = fs::temp_directory_path(ec) / ("projv_state_" + tag);
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    return dir / "session.pjv.db";
}

std::string allText(const Session& s) {
    std::string out;
    for (const auto& m : s.getContextMessages())
        out += m.content + "\n---\n";
    return out;
}

} // namespace

TEST_CASE("session state: a reload starts at the compaction cursor and rebuilds the summary") {
    const fs::path path = freshDb("cursor");
    Storage s;
    REQUIRE(s.createDatabase(path.string()));
    // Five turns on disk; the first three are the ones a compaction summarized.
    int64_t cursor = 0;
    for (int i = 1; i <= 5; ++i)
        cursor = s.insertMessage(Message::User("turn " + std::to_string(i)));
    REQUIRE(cursor == 5);
    REQUIRE(s.setCompactState(3, "the first three turns decided X", "2026-12-09T21:00:00"));

    DeepSeekClient client;
    ToolRegistry tools;
    Agent agent(client, tools);
    agent.installStateTools();
    persist::StorageSink sink_agent(&s);
    agent.setSink(&sink_agent);
    agent.loadFromStorage();

    const auto msgs = agent.getSession().getContextMessages();
    // Rows 4 and 5 come back; 1..3 do not (they are before the cursor).
    REQUIRE(msgs.size() == 3);
    CHECK(msgs[0].role == "system");
    CHECK(msgs[0].content.find("the first three turns decided X") != std::string::npos);
    // The wording tells the model there is room and that work continues (design 02, 3.5),
    // and carries no "N messages summarized" count, which is what made long tasks go
    // conservative. The exact sentence may change; the promise may not.
    CHECK(msgs[0].content.find("room to spare") != std::string::npos);
    CHECK(msgs[0].content.find("Keep going") != std::string::npos);
    CHECK(msgs[0].content.find("messages summarized") == std::string::npos);
    CHECK(msgs[1].content == "turn 4");
    CHECK(msgs[2].content == "turn 5");

    // The summarized rows are still in the database: the cursor moved, nothing was
    // deleted (design 02, 3.1).
    CHECK(s.queryMessages(0).size() == 5);
    s.closeDatabase();
}

TEST_CASE("session state: a session that was never compacted loads every row") {
    const fs::path path = freshDb("nocursor");
    Storage s;
    REQUIRE(s.createDatabase(path.string()));
    s.insertMessage(Message::User("one"));
    s.insertMessage(Message::Assistant("two"));

    DeepSeekClient client;
    ToolRegistry tools;
    Agent agent(client, tools);
    agent.installStateTools();
    persist::StorageSink sink_agent(&s);
    agent.setSink(&sink_agent);
    agent.loadFromStorage();

    const auto msgs = agent.getSession().getContextMessages();
    REQUIRE(msgs.size() == 2);
    CHECK(msgs[0].content == "one");
    CHECK(msgs[1].content == "two");
    s.closeDatabase();
}

TEST_CASE("session state: the TODO and the running wish come back with the session") {
    const fs::path path = freshDb("todo");
    Storage s;
    REQUIRE(s.createDatabase(path.string()));
    s.insertMessage(Message::User("do the thing"));
    REQUIRE(s.setTodoState("- first\n- second", "[\"built the base\"]", "[\"chose sqlite\"]",
                           "do the thing"));
    REQUIRE(s.setWishState("{\"active\":true,\"objective\":\"build it\",\"passes\":3,"
                           "\"idleRounds\":0,\"decisions\":1,\"blocked\":false,"
                           "\"blockReason\":\"\",\"sawTodo\":true}"));

    DeepSeekClient client;
    ToolRegistry tools;
    Agent agent(client, tools);
    agent.installStateTools();
    persist::StorageSink sink_agent(&s);
    agent.setSink(&sink_agent);
    agent.loadFromStorage();

    const TodoData todo = agent.copyTodoData();
    CHECK(todo.pendingTodo == "- first\n- second");
    REQUIRE(todo.overviewSummary.size() == 1);
    CHECK(todo.overviewSummary[0] == "built the base");
    REQUIRE(todo.decisions.size() == 1);
    CHECK(todo.decisions[0] == "chose sqlite");
    CHECK(todo.activeUserPrompt == "do the thing");

    const Wish w = agent.wishSnapshot();
    CHECK(w.active);
    CHECK(w.objective == "build it");
    CHECK(w.passes == 3);
    CHECK(w.decisions == 1);
    CHECK(w.sawTodo);
    s.closeDatabase();
}

TEST_CASE("session state: starting and ending a wish writes the row at once") {
    // "DB is the only truth" (design 02, 3.4): a wish that exists only in memory is a
    // wish a restart forgets.
    const fs::path path = freshDb("wish_write");
    Storage s;
    REQUIRE(s.createDatabase(path.string()));

    DeepSeekClient client;
    ToolRegistry tools;
    Agent agent(client, tools);
    agent.installStateTools();
    persist::StorageSink sink_agent(&s);
    agent.setSink(&sink_agent);
    agent.startWish("tidy the tree");
    CHECK(s.state().wishState.find("tidy the tree") != std::string::npos);

    agent.cancelWish();
    CHECK(s.state().wishState.empty());
    s.closeDatabase();
}

TEST_CASE("session state: the history ceiling is the gate's 95%, on the history alone") {
    // Design 02, section 3.6: compaction decides on what the SESSION holds, not on the
    // request with its derived blocks. The threshold is the same 95% the send gate
    // uses, so the two can never disagree about when the history is too big.
    const size_t avail = 100000;
    CHECK_FALSE(Agent::historyOverSendCeiling(0, avail));
    CHECK_FALSE(Agent::historyOverSendCeiling(90000, avail)); // 90%: the checkpoint line
    CHECK_FALSE(Agent::historyOverSendCeiling(94999, avail));
    CHECK(Agent::historyOverSendCeiling(95000, avail)); // exactly the ceiling
    CHECK(Agent::historyOverSendCeiling(120000, avail));
    // A window we cannot reason about never blocks: same rule as the gate.
    CHECK_FALSE(Agent::historyOverSendCeiling(120000, 0));
}

TEST_CASE("session state: a tool round's TODO reaches the row before the next call") {
    // Design 02, 3.4 ("DB is the only truth"): the tool mutates the in-memory TODO,
    // and the row is written right after the round -- not at the end of the turn, and
    // never only in memory.
    const fs::path path = freshDb("todo_write");
    Storage s;
    REQUIRE(s.createDatabase(path.string()));

    DeepSeekClient client;
    ToolRegistry tools;
    Agent agent(client, tools);
    agent.installStateTools();
    persist::StorageSink sink_agent(&s);
    agent.setSink(&sink_agent);
    // update_todo is registered by the Agent's constructor against its own TodoData.
    const std::string out = tools.execute(
        "update_todo", R"({"action":"init","tasks":"- build the base\n- write the tests"})");
    CHECK(out.find("Error:") != 0);
    agent.persistStateRow();

    const Storage::State st = s.state();
    CHECK(st.todoPending.find("build the base") != std::string::npos);
    CHECK(st.todoPending.find("write the tests") != std::string::npos);

    // And a reload of that row gives the same checklist back.
    Agent other(client, tools);
    other.installStateTools();
    persist::StorageSink sink_other(&s);
    other.setSink(&sink_other);
    other.loadFromStorage();
    CHECK(other.copyTodoData().pendingTodo.find("write the tests") != std::string::npos);
    s.closeDatabase();
}

TEST_CASE("session state: the live-session cursor is found from the database's row order") {
    // A message added by this process keeps id 0 in memory (the insert is queued), so a
    // compaction plan cannot name the last row it covered. The database can: the cursor
    // is the row that has exactly (un-summarized count) rows after it. Without this the
    // cursor was 0 and a reload stacked the whole history on top of the summary -- the
    // exact re-inflation design 02 exists to stop.
    const fs::path path = freshDb("cursor_from_order");
    Storage s;
    REQUIRE(s.createDatabase(path.string()));

    std::vector<int64_t> ids;
    for (int i = 0; i < 10; ++i)
        ids.push_back(s.insertMessage(Message::User("row " + std::to_string(i))));

    // 3 rows kept after the cursor -> the 7th row (index 6).
    CHECK(s.messageIdBeforeTail(3) == ids[6]);
    // Nothing kept: the last row.
    CHECK(s.messageIdBeforeTail(0) == ids[9]);
    // Everything kept: no summarized prefix at all.
    CHECK(s.messageIdBeforeTail(10) == 0);
    CHECK(s.messageIdBeforeTail(11) == 0);
    CHECK(s.messageIdBeforeTail(-4) == ids[9]);

    // And a reload really starts after that row.
    REQUIRE(
        s.setCompactState(s.messageIdBeforeTail(3), "the summary so far", "2026-01-01T00:00:00"));
    const Storage::State st = s.state();
    REQUIRE(st.compactUptoId == ids[6]);
    const std::vector<Message> kept = s.queryMessages(st.compactUptoId);
    REQUIRE(kept.size() == 3);
    CHECK(kept[0].content == "row 7");
    s.closeDatabase();
}
