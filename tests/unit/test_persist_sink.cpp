// proJV tests -- the sink is the only door (design "Agent factory", 5.3 / G5).
//
// Before this, an Agent held a `Storage*` and called it directly: "the runtime is the
// only writer" was true because nobody had written the other version. The sink makes
// the rule structural -- and the two cases here are the ones that matter: a sink bound
// to a real database reports it, and rebinding it moves the writes to the new one; a
// NullSink reports nothing and swallows everything, which is what a dispatched helper
// gets.
#include "doctest.h"

#include "core/agent/persist_sink.h"
#include "core/agent/storage_sink.h"
#include "core/store/storage.h"

#include <filesystem>
#include <string>

namespace fs = std::filesystem;

namespace {

// A scratch session database that cleans itself up.
struct Db {
    fs::path path;
    Storage storage;
    Db() {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        path = fs::temp_directory_path() /
               ("projv_sink_" + std::to_string(static_cast<long long>(stamp)) + ".db");
    }
    ~Db() {
        std::error_code ec;
        fs::remove(path, ec);
    }
};

} // namespace

TEST_CASE("sink: a storage sink reports the database it is bound to, and rebinding moves it") {
    Db first;
    Db second;
    REQUIRE(first.storage.createDatabase(first.path.string()));
    REQUIRE(second.storage.createDatabase(second.path.string()));

    persist::StorageSink sink(&first.storage);
    CHECK(sink.isOpen());
    const bool hasId = !sink.sessionId().empty();
    CHECK(hasId);

    sink.appendMessage(Message::User("hello"));
    CHECK(sink.messagesSince(0).size() == 1);

    // The session file changes: the same sink, the other database. A sink that cached
    // its pointer would keep writing into the file the user just left.
    sink.rebind(&second.storage);
    sink.appendMessage(Message::User("second"));
    CHECK(sink.messagesSince(0).size() == 1);          // the new file has only its own row
    CHECK(first.storage.queryMessages(0).size() == 1); // the old one kept what it had
}

TEST_CASE("sink: an unbound sink and a null sink write nowhere and read nothing") {
    persist::StorageSink unbound;
    CHECK_FALSE(unbound.isOpen());
    unbound.appendMessage(Message::User("dropped"));
    unbound.commitTodo("todo", "[]", "[]", "prompt");
    CHECK(unbound.messagesSince(0).empty());
    const bool noSession = unbound.sessionId().empty();
    CHECK(noSession);

    persist::NullSink none;
    CHECK_FALSE(none.isOpen());
    none.appendMessage(Message::User("dropped"));
    none.commitWish("{}");
    CHECK(none.messagesSince(0).empty());
    const bool noCursor = none.messageIdBeforeTail(3) == 0;
    CHECK(noCursor);
}
