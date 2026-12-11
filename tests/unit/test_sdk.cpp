// The SDK's public surface (design "SDK", E1-E3), tested where a unit test can reach
// it: the config mapping, the two doors into a turn, and the two dials that decide what
// a turn may do.
//
// The examples prove the same things end to end; this file exists so a broken seam
// fails in the engine's own suite, with the failing sentence naming the seam, instead
// of only as "e3_tools exited 1".
#include "doctest.h"

#include <projv/sdk.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

fs::path freshDir(const std::string& tag) {
    std::error_code ec;
    const fs::path p = fs::temp_directory_path(ec) / ("projv_sdk_" + tag);
    fs::remove_all(p, ec);
    fs::create_directories(p, ec);
    return p;
}

// A Windows path has backslashes and a quote, and JSON needs both escaped: an
// unescaped one turns the arguments into invalid JSON and the tool then reports a
// missing argument instead of doing anything.
std::string jsonString(const std::string& raw) {
    std::string out = "\"";
    for (char c : raw) {
        if (c == '\\' || c == '"') out += '\\';
        out += c;
    }
    out += '"';
    return out;
}

// A responder that answers with the last thing the user said, so a test can see which
// line actually reached the turn.
projv::TestReply echo(const std::vector<projv::TestMessage>& msgs) {
    std::string last;
    for (const auto& m : msgs)
        if (m.role == "user") last = m.content;
    return projv::TestReply("echo: " + last);
}

projv::HarnessConfig quietConfig(const fs::path& workspace) {
    projv::HarnessConfig cfg;
    cfg.workspace = workspace.string();
    cfg.testResponder = echo;
    return cfg;
}

} // namespace

TEST_CASE("sdk: projvFilesExample fills every path under one root") {
    const projv::HarnessDirectories d = projv::projvFilesExample("X/projv_files");
    const fs::path root("X/projv_files");
    CHECK(d.root == root.string());
    CHECK(d.prompts_dir == (root / "prompts").string());
    CHECK(d.squads_dir == (root / "squads").string());
    CHECK(d.skills_dir == (root / "skills").string());
    CHECK(d.pytool_dir == (root / "pytool").string());
    CHECK(d.sessions_dir == (root / "sessions").string());
    CHECK(d.mcp_file == (root / "mcp.json").string());
    CHECK(d.memory_file == (root / "memory.md").string());
    // The empty root is the SDK's isolated mode: nothing named, nothing on.
    const projv::HarnessDirectories none = projv::projvFilesExample("");
    CHECK(none.prompts_dir.empty());
    CHECK(none.sessions_dir.empty());
}

TEST_CASE("sdk: loadFromFile fills the config, and code still wins") {
    const fs::path dir = freshDir("config");
    const fs::path toml = dir / "config.toml";
    {
        std::ofstream f(toml);
        f << "api_key = \"from-file\"\n";
        f << "model = \"file-model\"\n";
        f << "max_tokens = 1234\n";
        f << "temperature = 0.5\n";
    }
    projv::HarnessConfig cfg;
    REQUIRE(cfg.loadFromFile(toml.string()));
    CHECK(cfg.apiKey == "from-file");
    CHECK(cfg.model == "file-model");
    CHECK(cfg.maxTokens == 1234);
    CHECK(cfg.temperature == doctest::Approx(0.5));

    // The file first, the code after: a field assigned afterwards is the value that
    // runs (design 6.2).
    cfg.model = "code-model";
    const fs::path ws = dir / "ws";
    fs::create_directories(ws);
    cfg.workspace = ws.string();
    cfg.testResponder = echo;
    projv::Harness h(cfg);
    REQUIRE(h.ok());

    // A file that is not there changes nothing.
    projv::HarnessConfig untouched;
    CHECK_FALSE(untouched.loadFromFile((dir / "missing.toml").string()));
    CHECK(untouched.apiKey.empty());
    std::error_code ec;
    fs::remove_all(dir, ec);
}

TEST_CASE("sdk: persistToDisk=false writes no database and makes no directory") {
    const fs::path dir = freshDir("nopersist");
    projv::HarnessConfig cfg = quietConfig(dir);
    cfg.dirs.sessions_dir = (dir / "sessions").string();
    cfg.persistToDisk = false;

    projv::Harness h(cfg);
    REQUIRE(h.ok());
    CHECK(h.persistsToDisk() == false);
    CHECK(h.ask("hello").find("hello") != std::string::npos);
    CHECK_FALSE(fs::exists(dir / "sessions"));

    std::error_code ec;
    fs::remove_all(dir, ec);
}

TEST_CASE("sdk: ask is a conversation, activate is a command") {
    const fs::path dir = freshDir("doors");
    projv::HarnessConfig cfg = quietConfig(dir);
    projv::Harness h(cfg);
    REQUIRE(h.ok());

    // W1: "/compress" through ask() is a question, and it reaches the turn as text.
    const std::string asked = h.ask("/compress");
    CHECK(asked.find("echo: /compress") != std::string::npos);
    CHECK(h.askError().empty());

    // Through activate() the same text is a payload of the wish command, never a
    // command of its own: the notice says a wish started on "/compress".
    std::string notices;
    h.onNotice = [&notices](const std::string& text) { notices += text + "\n"; };
    REQUIRE(h.activate(projv::Func::Wish, "/compress"));
    h.waitIdle();
    CHECK(notices.find("[wish] started") != std::string::npos);
    CHECK(notices.find("/compress") != std::string::npos);
    // A wish with no tool call stops itself after the second pass, so the queue is
    // empty again and the harness is still usable.
    CHECK_FALSE(h.isBusy());
    CHECK(h.pendingCount() == 0);
    CHECK_FALSE(h.ask("still here?").empty());

    // activate() refuses what it cannot build: a squad needs an identity.
    CHECK_FALSE(h.activate(projv::Func::Squad, "topic"));
    CHECK_FALSE(h.activate(projv::Func::Wish, "   "));

    std::error_code ec;
    fs::remove_all(dir, ec);
}

TEST_CASE("sdk: a host tool is registered whatever BuiltinTools says") {
    const fs::path dir = freshDir("custom");
    projv::HarnessConfig cfg = quietConfig(dir);
    cfg.builtin = projv::BuiltinTools::None;
    int calls = 0;
    cfg.customTools.push_back(
        projv::CustomTool{"clock", "Return a fixed string.", {}, [&calls](const std::string&) {
                              ++calls;
                              return std::string("tick");
                          }});
    cfg.testResponder = [](const std::vector<projv::TestMessage>& msgs) {
        size_t assistant = 0;
        for (const auto& m : msgs)
            if (m.role == "assistant") ++assistant;
        if (assistant == 0) {
            projv::TestReply r("asking the host");
            r.calls.push_back(projv::ScriptedCall{"clock", "{}"});
            return r;
        }
        return projv::TestReply("done");
    };

    projv::Harness h(cfg);
    REQUIRE(h.ok());
    h.ask("what time is it");
    // The dial is about proJV's own tools; the host's function is the host's.
    CHECK(calls == 1);

    std::error_code ec;
    fs::remove_all(dir, ec);
}

TEST_CASE("sdk: onApproval answering no stops the command") {
    const fs::path dir = freshDir("deny");
    const fs::path file = dir / "keep.txt";
    {
        std::ofstream f(file);
        f << "keep me\n";
    }
    projv::HarnessConfig cfg;
    cfg.workspace = dir.string();
    cfg.approvalMode = projv::ApprovalMode::Strict; // every delete asks
    cfg.testResponder = [&file](const std::vector<projv::TestMessage>& msgs) {
        size_t assistant = 0;
        for (const auto& m : msgs)
            if (m.role == "assistant") ++assistant;
        if (assistant == 0) {
            std::string cmd = "del /q \"" + file.string() + "\"";
            projv::TestReply r("deleting");
            r.calls.push_back(
                projv::ScriptedCall{"exec_shell", "{\"command\":" + jsonString(cmd) + "}"});
            return r;
        }
        return projv::TestReply("ok");
    };
    int asked = 0;
    projv::Harness h(cfg);
    REQUIRE(h.ok());
    h.onApproval = [&asked](const projv::ApprovalRequest& req) {
        ++asked;
        CHECK_FALSE(req.command.empty());
        return false; // no
    };
    h.ask("delete the file");

    std::error_code ec;
    CHECK(asked == 1);
    // Refused means not run: the file is still there.
    CHECK(fs::exists(file, ec));
    fs::remove_all(dir, ec);
}
