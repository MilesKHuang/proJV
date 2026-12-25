// E1 -- the core is alive: one blocking turn in, one string out (design 4).
//
//   e1_hello             no key, the in-process fake answers
//   e1_hello sk-...      the same four checks over real HTTP
//
// Four checks: the answer arrives, a line starting with '/' stays a question (the slash
// layer is a separate door), no database is written, and a question is not a command.
#include "support.h"

int main(int argc, char** argv) {
    ex::Checks t;
    const auto ws = ex::tmpDir("projv_e1_hello");

    // The fake echoes the last user line, so a check can see WHICH line reached the turn.
    auto echo = [](const std::vector<projv::TestMessage>& msgs) {
        std::string last;
        for (const auto& m : msgs)
            if (m.role == "user") last = m.content;
        return projv::TestReply("hi from fake: " + last);
    };
    projv::HarnessConfig cfg = ex::config(ws, argc, argv, echo);
    cfg.persistToDisk = false;

    projv::Harness h(cfg);
    if (!h.ok()) return std::printf("FAIL  e1: %s\n", h.error().c_str()), 1;

    const std::string answer = h.ask("Hello proJV");
    t.check(!answer.empty(), "ask() returns text");
    if (argc == 1)
        t.check(answer.find("Hello proJV") != std::string::npos, "the question reached the turn");

    // W1: ask() is not submit(). "/compress" is a command there and a question here.
    const std::string slash = h.ask("/compress");
    t.check(!slash.empty(), "a question starting with '/' is answered, not parsed");

    // W4: persistToDisk == false leaves no database and no sessions directory.
    std::error_code ec;
    t.check(!std::filesystem::exists(ws / "sessions", ec), "no sessions directory was created");
    bool anyDb = false;
    for (const auto& e : std::filesystem::recursive_directory_iterator(ws, ec))
        if (e.path().extension() == ".db") anyDb = true;
    t.check(!anyDb, "no database file was written");

    std::filesystem::remove_all(ws, ec);
    return t.exitCode("e1");
}
