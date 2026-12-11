// E3 (tools) -- the engine as a library: own directories, own tools, own disks (6).
//
// What it proves: a host function is callable by the model, persistToDisk writes the
// database where the caller said, two harnesses do not share a disk, and BuiltinTools
// really removes proJV's own tools from the table.
#include "support.h"

namespace {

// round 1 asks for the host's tool, round 2 reports what came back.
projv::TestReply askClock(const std::vector<projv::TestMessage>& msgs) {
    if (ex::rounds(msgs) == 0) {
        projv::TestReply r;
        r.calls.push_back({"get_local_time", "{}"});
        return r;
    }
    std::string got;
    for (const auto& m : msgs)
        if (m.role == "tool") got = m.content;
    return projv::TestReply("the time is " + got);
}

std::string newestDb(const std::filesystem::path& dir) {
    std::string newest;
    std::error_code ec;
    for (const auto& e : std::filesystem::directory_iterator(dir, ec))
        if (e.is_regular_file(ec) && e.path().extension() == ".db" &&
            e.path().string() > newest)
            newest = e.path().string();
    return newest;
}

projv::HarnessConfig persisted(const std::filesystem::path& ws) {
    projv::HarnessConfig cfg;
    cfg.workspace = ws.string();
    cfg.dirs.root = (ws / "projv_files").string();
    cfg.dirs.sessions_dir = (ws / "sessions").string();
    cfg.persistToDisk = true;
    return cfg;
}

} // namespace

int main(int argc, char** argv) {
    ex::Checks t;
    const auto base = ex::tmpDir("projv_e3_tools");

    // 1+2: a host tool, and a database under the sessions_dir the caller named.
    int calls = 0;
    projv::HarnessConfig cfg = persisted(base / "a");
    if (argc > 1)
        cfg.apiKey = argv[1];
    else
        cfg.testResponder = askClock;
    cfg.customTools.push_back(
        {"get_local_time", "Return the current local time.", {},
         [&calls](const std::string&) {
             ++calls;
             return std::string("2026-01-01 00:00");
         }});
    projv::Harness a(cfg);
    if (!a.ok()) return std::printf("FAIL  e3: %s\n", a.error().c_str()), 1;
    t.check(!a.ask("what time is it?").empty(), "ask() returned text");
    if (argc == 1) t.check(calls == 1, "the host tool was called exactly once");

    const std::string db = newestDb(base / "a" / "sessions");
    t.check(!db.empty(), "persistToDisk wrote a database under dirs.sessions_dir");

    // 3: a second instance is another world, and its file is not this one's.
    projv::HarnessConfig other = persisted(base / "b");
    other.testResponder = [](const std::vector<projv::TestMessage>&) {
        return projv::TestReply("ok");
    };
    projv::Harness b(other);
    b.ask("hello from b");
    const std::string dbB = newestDb(base / "b" / "sessions");
    t.check(!dbB.empty() && dbB != db, "the two workspaces keep separate databases");
    if (!db.empty()) {
        projv::Harness reopened(cfg);
        t.check(reopened.loadSession(db), "loadSession() opens an existing database");
    }

    // 4: BuiltinTools::None removes proJV's own tools; the host's table is untouched.
    {
        projv::HarnessConfig none;
        none.workspace = (base / "none").string();
        none.builtin = projv::BuiltinTools::None;
        none.testResponder = [](const std::vector<projv::TestMessage>& m) {
            projv::TestReply r;
            if (ex::rounds(m) == 0) r.calls.push_back({"read_file", "{\"path\":\"x.txt\"}"});
            return r;
        };
        bool refused = false;
        projv::Harness h(none);
        h.onEvent = [&refused](const projv::Event& e) {
            if (e.kind == projv::EventKind::ToolResult && !e.ok) refused = true;
        };
        h.ask("read x.txt");
        t.check(refused, "BuiltinTools::None: read_file is not in the table");
        t.check(calls == 1, "and that dial does not touch the host's own tools");
    }

    std::error_code ec;
    std::filesystem::remove_all(base, ec);
    return t.exitCode("e3_tools");
}
