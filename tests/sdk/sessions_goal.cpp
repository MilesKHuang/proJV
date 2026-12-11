// goal: sessions belong to the SDK -- created, listed, reopened, undoable (design 02, 3.5).
//
// Two workspaces must not see each other's databases, a session written by one harness
// must open in another one pointed at the same directory, and canUndo() must be false
// when the host did not ask for snapshots.
#include "support.h"
#include <chrono>
#include <thread>

int main(int argc, char** argv) {
    ex::Checks c;
    const std::filesystem::path root = ex::tmpDir("projv_sessions_goal");
    const std::filesystem::path a = root / "ws_a";
    const std::filesystem::path b = root / "ws_b";
    std::filesystem::create_directories(a);
    std::filesystem::create_directories(b);

    auto cfgFor = [&](const std::filesystem::path& ws) {
        projv::HarnessConfig cfg = ex::config(ws, argc, argv,
                                              [](const auto&) { return projv::TestReply("hi"); });
        cfg.persistToDisk = true;
        return cfg;
    };

    std::string aPath;
    {
        projv::Harness ha(cfgFor(a));
        c.check(ha.ok(), "harness A initialized");
        c.check(ha.persistsToDisk(), "A persists");
        c.check(ha.sessions().empty(), "a fresh workspace has no sessions yet");
        ha.ask("first conversation");

        const auto list = ha.sessions();
        c.check(list.size() == 1, "the turn created exactly one database");
        if (!list.empty()) {
            aPath = list.front().path;
            c.check(!list.front().title.empty(), "the title was written back");
        }
        ha.newChat();
        // A new chat is a new file; the name carries a second-resolution timestamp, so a
        // conversation started in the same second legitimately reuses the file.
        std::this_thread::sleep_for(std::chrono::milliseconds(1100));
        ha.ask("second conversation");
        c.check(ha.sessions().size() >= 2, "a new chat is a new database");
        c.check(ha.canUndo() == false, "snapshots are off by default, so undo is not offered");
    }

    // Another harness, same directory: it sees A's databases and can reopen one.
    {
        projv::HarnessConfig cfg = cfgFor(a);
        projv::Harness hb(cfg);
        c.check(hb.sessions().size() >= 2, "a second harness sees the same sessions");
        bool found = false;
        for (const projv::SessionEntry& s : hb.sessions())
            if (s.path == aPath) found = true;
        c.check(found, "the database written by A is listed for B");
        if (found) c.check(hb.openSession(aPath), "openSession() reopens it");
    }

    // A third workspace: nothing of A's is visible.
    {
        projv::HarnessConfig cfg = cfgFor(b);
        projv::Harness hc(cfg);
        c.check(hc.sessions().empty(), "another workspace cannot see those databases");
    }

    // And a harness without persistToDisk never writes a database at all.
    {
        projv::HarnessConfig cfg = ex::config(a, argc, argv,
                                              [](const auto&) { return projv::TestReply("hi"); });
        projv::Harness hd(cfg);
        hd.ask("no database please");
        c.check(hd.sessions().empty(), "persistToDisk=false writes no session file");
        c.check(!hd.openSession(aPath), "and openSession() refuses with a reason");
        c.check(hd.askError().find("persistToDisk") != std::string::npos,
                "the reason names persistToDisk");
    }
    return c.exitCode("sessions_goal");
}
