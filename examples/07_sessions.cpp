// demo: the session database -- one call in, a list of sessions out.
//
// persistToDisk is what makes a conversation outlive the process; sessions() is the
// list a "open recent" panel draws; openSession() is what clicking one does. The
// directory is the host's choice, the naming and loading are the SDK's.
//
//   build/examples/Release/sessions
#include <projv/sdk.h>

#include <cstdio>

int main() {
    projv::HarnessConfig cfg = projv::demoConfig("."); // no key: canned answer
    cfg.persistToDisk = true;
    cfg.dirs.sessions_dir = ".projv/sessions"; // this is the whole host decision
    projv::Harness h(cfg);

    h.ask("hello");
    h.newChat();
    h.ask("a second conversation");

    for (const projv::SessionEntry& s : h.sessions())
        std::printf("   %s  (%s)\n", s.title.empty() ? "(untitled)" : s.title.c_str(),
                    s.path.c_str());
    if (!h.sessions().empty()) h.openSession(h.sessions().front().path);
    std::printf("   open again: %s, undo: %s\n", h.turnFailed() ? "failed" : "ok",
                h.canUndo() ? "yes" : "no");
}
