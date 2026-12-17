// proJV tests -- the TODO checklist's soft validation (design 08.7 §5).
//
// The rule under test: update_todo(done) does not archive a checklist that still
// has [*] or [ ] lines, it says which ones and asks for a second call. Only those
// two markers count -- init() writes bare lines plus a "Tasks:" title, and
// refusing those would refuse every honest done.
#include "doctest.h"

#include "core/tool/registry.h"
#include "core/context/todo.h"
#include "json.hpp"

#include <mutex>
#include <string>

namespace {

std::string initArgs(const std::string& tasks) {
    return std::string("{\"action\":\"init\",\"tasks\":\"") + tasks + "\"}";
}

} // namespace

TEST_CASE("todo: only explicit markers count as open") {
    CHECK(countOpenTodoItems("Tasks:\nBuild it\nTest it") == 0u);
    CHECK(countOpenTodoItems("Tasks:\n[x] a\n[*] b\n[ ] c") == 2u);
    CHECK(countOpenTodoItems("") == 0u);
    // The file-structure block sits under the same message and has no markers.
    CHECK(countOpenTodoItems("Tasks:\n[ ] build\nFile structure:\nsrc/a.cpp") == 1u);
}

TEST_CASE("todo: done with an open item needs a second call, then archives") {
    ToolRegistry reg;
    TodoData data;
    std::mutex mtx;
    registerTodoTool(reg, &data, &mtx);

    reg.execute("update_todo", initArgs("1. Build\\n2. Test"));
    reg.execute("update_todo",
                "{\"action\":\"update\",\"task\":\"Build\",\"status\":\"in_progress\","
                "\"brief\":\"half\"}");
    REQUIRE(countOpenTodoItems(data.pendingTodo) == 1u);

    const std::string first = reg.execute("update_todo", "{\"action\":\"done\"}");
    CHECK(first.find("not archived") != std::string::npos);
    CHECK(first.find("1 item(s)") != std::string::npos);
    // Nothing was lost on the refusal.
    CHECK(!data.pendingTodo.empty());
    CHECK(data.overviewSummary.empty());

    const std::string second = reg.execute("update_todo", "{\"action\":\"done\"}");
    CHECK(second.find("TODO completed") != std::string::npos);
    CHECK(data.pendingTodo.empty());
    CHECK(data.overviewSummary.size() == 1u);
}

TEST_CASE("todo: every line marked done archives on the first call") {
    ToolRegistry reg;
    TodoData data;
    std::mutex mtx;
    registerTodoTool(reg, &data, &mtx);

    reg.execute("update_todo", initArgs("1. Build\\n2. Test"));
    reg.execute("update_todo", "{\"action\":\"update\",\"task\":\"Build\",\"status\":\"done\"}");
    reg.execute("update_todo", "{\"action\":\"update\",\"task\":\"Test\",\"status\":\"done\"}");
    REQUIRE(countOpenTodoItems(data.pendingTodo) == 0u);

    const std::string done = reg.execute("update_todo", "{\"action\":\"done\"}");
    CHECK(done.find("TODO completed") != std::string::npos);
    CHECK(data.pendingTodo.empty());
}

TEST_CASE(
    "todo: a long multi-byte brief is cut on a UTF-8 boundary so the overview dumps as JSON") {
    ToolRegistry reg;
    TodoData data;
    std::mutex mtx;
    registerTodoTool(reg, &data, &mtx);

    // 100 x U+6C49 ("han", 3 bytes in UTF-8) = 300 bytes: a cut at 200 bytes
    // lands inside a character (200 = 66 whole + 2 bytes of the 67th).
    std::string brief;
    for (int i = 0; i < 100; ++i)
        brief += "\xE6\xB1\x89";

    reg.execute("update_todo", initArgs("1. Build"));
    reg.execute("update_todo",
                std::string("{\"action\":\"update\",\"task\":\"Build\",\"status\":\"done\","
                            "\"brief\":\"") +
                    brief + "\"}");
    const std::string done = reg.execute("update_todo", "{\"action\":\"done\"}");
    REQUIRE(done.find("TODO completed") != std::string::npos);
    REQUIRE(data.overviewSummary.size() == 1u);

    // persistStateRow() writes overviewSummary with nlohmann::json::dump(), which
    // throws type_error.316 on a string that is not valid UTF-8.
    CHECK_NOTHROW(nlohmann::json(data.overviewSummary).dump());
}

TEST_CASE("todo: a new checklist has to earn its own confirmation") {
    ToolRegistry reg;
    TodoData data;
    std::mutex mtx;
    registerTodoTool(reg, &data, &mtx);

    reg.execute("update_todo", initArgs("1. First"));
    reg.execute("update_todo", "{\"action\":\"update\",\"task\":\"First\",\"status\":\"done\"}");
    CHECK(reg.execute("update_todo", "{\"action\":\"done\"}").find("TODO completed") !=
          std::string::npos);

    // A fresh list with an open item must be questioned again: the confirmation
    // belongs to one checklist, not to the session.
    reg.execute("update_todo", initArgs("1. Second"));
    reg.execute("update_todo", "{\"action\":\"update\",\"task\":\"Second\",\"status\":\"open\"}");
    CHECK(reg.execute("update_todo", "{\"action\":\"done\"}").find("not archived") !=
          std::string::npos);
}
