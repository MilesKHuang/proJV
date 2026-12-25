// E3 (squad chain) -- listSquads -> activate(Squad) -> the squad phase -> a follow-up
// turn, all without an API key (design 6.1, path A: the default).
//
// What it proves: the engine lists what is really installed (with the description a
// caller needs to choose), activate() builds "/<name> <demand>" out of engine truth,
// the phase runs as its own phase, and the session survives it.
#include "support.h"

namespace {

// A squad is a folder: `examples/data/chain/`. The config is data, not code.
void installSquad(const std::filesystem::path& root) {
    std::error_code ec;
    std::filesystem::create_directories(root, ec);
    std::filesystem::copy(PROJV_EXAMPLE_DATA_DIR "/chain", root / "chain",
                          std::filesystem::copy_options::recursive, ec);
}

// A role that closes its turn with the verb the round pins.
std::function<projv::TestReply(const std::string&, const std::vector<projv::TestMessage>&)>
role(const std::string& summary) {
    return [summary](const std::string& verb, const std::vector<projv::TestMessage>&) {
        projv::TestReply r;
        r.calls.push_back({verb, "{\"summary\":" + ex::json(summary) + "}"});
        return r;
    };
}

} // namespace

int main(int argc, char** argv) {
    ex::Checks t;
    const auto ws = ex::tmpDir("projv_e3_chain");
    installSquad(ws / "squads");

    auto fake = [](const std::vector<projv::TestMessage>& msgs) {
        std::string last;
        for (const auto& m : msgs)
            if (m.role == "assistant") last = m.content;
        return projv::TestReply("the squad said: " + (last.empty() ? "(nothing)" : last));
    };
    projv::HarnessConfig cfg = ex::config(ws, argc, argv, fake);
    cfg.dirs.squads_dir = (ws / "squads").string();
    cfg.builtin = projv::BuiltinTools::ReadOnly; // this chain reads; it does not build
    if (argc == 1) {
        cfg.squadResponders.push_back({"w1", role("w1 looked at the repo")});
        cfg.squadResponders.push_back({"boss", role("boss reviewed it")});
    }

    projv::Harness h(cfg);
    if (!h.ok()) return std::printf("FAIL  e3_chain: %s\n", h.error().c_str()), 1;

    const std::vector<projv::SquadInfo> squads = h.listSquads();
    t.check(squads.size() == 1, "listSquads found the one installed squad");
    if (squads.empty()) return 1;
    t.check(squads[0].name == "chain", "its name is the folder name (what '/' takes)");
    t.check(squads[0].description.find("Two roles") != std::string::npos,
            "its description came from config.json");

    int events = 0, squadTurns = 0;
    bool sawW1 = false, sawBoss = false;
    h.onEvent = [&](const projv::Event& e) {
        if (e.kind == projv::EventKind::SquadEvent) {
            ++events;
            sawW1 |= e.role == "W1" && e.sub == "message";
            sawBoss |= e.role == "Boss" && e.sub == "document";
        }
        if (e.kind == projv::EventKind::TurnEnd && e.reason == "squad_done") ++squadTurns;
    };
    t.check(h.activate(projv::Func::Squad, squads[0], "look at the repo"),
            "activate(Squad) queued");
    h.waitIdle();

    t.check(events >= 2, "the squad phase emitted its role narration");
    t.check(sawW1 && sawBoss, "W1's message and Boss's document both arrived");
    t.check(squadTurns == 1, "the phase ended with reason 'squad_done'");

    // A user-triggered squad IS the turn. What follows is an ordinary turn that can
    // read it -- which is what makes the phase a result and not a dead end.
    const std::string after = h.ask("what did the squad say?");
    t.check(!after.empty(), "the harness still answers after a squad phase");
    if (argc == 1)
        t.check(after.find("the squad said") != std::string::npos,
                "the next turn saw the squad's narration");

    std::error_code ec;
    std::filesystem::remove_all(ws, ec);
    return t.exitCode("e3_chain");
}
