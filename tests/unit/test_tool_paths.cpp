// The permission matrix: which roots a session may touch, and which of them are
// writable. This is the behaviour behind "add a skill" (projv_files is writable)
// and "never touch my history" (sessions/ and logs/ are read-only).
//
// The cases are written against the real tools, not just ToolPaths::resolve, so a
// tool that forgets to pass `forWrite` fails here instead of on a user machine.
#include "doctest.h"

#include "json.hpp"
#include "core/tool/registry.h"
#include "tools/file/file_tool.h"
#include "tools/file/md_file_tool.h"
#include "tools/shell/shell_tool.h" // registerEditFileTool
#include "core/tool/tool_paths.h"

#include <filesystem>
#include <fstream>
#include <string>

namespace fs = std::filesystem;

namespace {

bool has(const std::string& hay, const std::string& needle) {
    return hay.find(needle) != std::string::npos;
}

// A session with two roots, exactly like TuiApp::setupTools() builds them.
struct Sandbox {
    fs::path workspace;
    fs::path projv;
    explicit Sandbox(const std::string& tag) {
        std::error_code ec;
        const fs::path base = fs::temp_directory_path(ec) / ("projv_paths_" + tag);
        fs::remove_all(base, ec);
        workspace = base / "ws";
        projv = base / "projv_files";
        fs::create_directories(workspace, ec);
        fs::create_directories(projv / "skills", ec);
        fs::create_directories(projv / "sessions", ec);
        fs::create_directories(projv / "logs", ec);
    }
    ToolPaths paths() const { return ToolPaths::forSession(workspace.string(), projv.string()); }
};

std::string run(ToolRegistry& reg, const char* tool, const nlohmann::json& args) {
    return reg.execute(tool, args.dump());
}

} // namespace

TEST_CASE("tool paths: the matrix is workspace + projv_files, minus history") {
    const Sandbox sb("matrix");
    const ToolPaths p = sb.paths();

    // workspace, projv_files, sessions (read-only), logs (read-only), daily (hidden)
    REQUIRE(p.roots().size() == 5);
    CHECK(p.workspace() == fs::absolute(sb.workspace).lexically_normal().string());
    // projv_files as a whole is writable ...
    std::string out;
    CHECK(p.resolve((sb.projv / "prompts" / "me.md").string(), true, out).empty());
}

TEST_CASE("tool paths: projv_files/daily is a hidden root, unless the session is the daily pane") {
    const Sandbox sb("hidden");
    const ToolPaths plain = sb.paths();
    std::string out;
    // Refused both ways ...
    CHECK(has(plain.resolve((sb.projv / "daily" / "routine.json").string(), false, out),
              "__WORKSPACE_VIOLATION__:"));
    CHECK(has(plain.resolve((sb.projv / "daily" / "routine.json").string(), true, out),
              "__WORKSPACE_VIOLATION__:"));
    // ... and never named in the text the model reads: a hidden root must not leak
    // its path through describe(), which lands in [ENVIRONMENT] and in every
    // violation message. (Compare the absolute path, not the word "daily": the
    // sandbox's own name may contain it.)
    const std::string dailyAbs = fs::absolute(sb.projv / "daily").lexically_normal().string();
    CHECK_FALSE(has(plain.describe(), dailyAbs));

    // The resident daily pane owns that folder and sees it normally.
    const ToolPaths resident =
        ToolPaths::forSession(sb.workspace.string(), sb.projv.string(), true);
    CHECK(resident.resolve((sb.projv / "daily" / "routine.json").string(), true, out).empty());
    CHECK(resident.resolve((sb.projv / "daily" / "reports" / "a.md").string(), true, out).empty());
    // It is still bounded: outside every root stays outside.
    CHECK(has(resident.resolve("../../escape.txt", true, out), "__WORKSPACE_VIOLATION__:"));
}

TEST_CASE("tool paths: projv_files is writable, sessions and logs are not") {
    const Sandbox sb("split");
    const ToolPaths p = sb.paths();

    std::string out;
    // A skill folder under projv_files: the exact case the old single-root guard
    // refused, which made "add a skill" impossible for the agent.
    CHECK(p.resolve((sb.projv / "skills" / "demo" / "config.json").string(), true, out).empty());
    CHECK(p.resolve((sb.projv / "mcp.json").string(), true, out).empty());

    // History: readable, never writable. The deepest matching root wins.
    CHECK(p.resolve((sb.projv / "sessions" / "abc.db").string(), false, out).empty());
    const std::string w = p.resolve((sb.projv / "sessions" / "abc.db").string(), true, out);
    CHECK(has(w, "read-only"));
    CHECK(has(w, "__WORKSPACE_VIOLATION__:"));
    CHECK(has(w, "sessions"));
    CHECK(has(p.resolve((sb.projv / "logs" / "app.log").string(), true, out), "read-only"));
}

TEST_CASE("tool paths: outside every root is refused and the message lists them") {
    const Sandbox sb("escape");
    const ToolPaths p = sb.paths();
    std::string out;

    const std::string err = p.resolve("../outside.txt", true, out);
    CHECK(has(err, "__WORKSPACE_VIOLATION__:"));
    CHECK(has(err, "outside the workspace"));
    // The roots are named, so a retry goes somewhere legal instead of the same
    // wrong path over and over.
    CHECK(has(err, fs::absolute(sb.workspace).lexically_normal().string()));
    CHECK(has(err, fs::absolute(sb.projv).lexically_normal().string()));
    CHECK(out.empty());
}

TEST_CASE("tool paths: an empty ToolPaths keeps the old unrestricted behaviour") {
    ToolPaths none;
    CHECK(none.empty());
    std::string out;
    CHECK(none.resolve("anything/at/all.txt", true, out).empty());
    CHECK(!out.empty());
}

TEST_CASE("write_file: a skill lands in projv_files, a session db does not") {
    const Sandbox sb("tools");
    ToolRegistry reg;
    registerFileTools(reg, sb.paths());

    const std::string ok = run(reg, "write_file",
                               {{"path", (sb.projv / "skills" / "demo" / "config.json").string()},
                                {"content", "{\"name\":\"demo\"}"}});
    CHECK(has(ok, "Written"));
    std::ifstream in(sb.projv / "skills" / "demo" / "config.json", std::ios::binary);
    const std::string body((std::istreambuf_iterator<char>(in)), {});
    CHECK(body == "{\"name\":\"demo\"}");

    // Writing the history is refused before a byte is touched.
    const std::string bad =
        run(reg, "write_file",
            {{"path", (sb.projv / "sessions" / "abc.db").string()}, {"content", "x"}});
    CHECK(has(bad, "read-only"));
    CHECK(has(bad, "__WORKSPACE_VIOLATION__:"));
    CHECK_FALSE(fs::exists(sb.projv / "sessions" / "abc.db"));

    // Reading it is still allowed: the agent may answer questions about history.
    const std::string rd =
        run(reg, "read_file", {{"path", (sb.projv / "sessions" / "abc.db").string()}});
    CHECK_FALSE(has(rd, "read-only"));
}

TEST_CASE("edit_file and md_file also refuse a read-only root") {
    const Sandbox sb("tools2");
    ToolRegistry reg;
    registerFileTools(reg, sb.paths());
    registerEditFileTool(reg, sb.paths());
    registerMdFileTool(reg, sb.paths());

    const fs::path target = sb.projv / "logs" / "notes.md";
    {
        std::ofstream f(target, std::ios::binary);
        f << "# log\n";
    }

    CHECK(has(run(reg, "edit_file",
                  {{"path", target.string()}, {"search", "# log"}, {"replace", "# changed"}}),
              "read-only"));
    CHECK(
        has(run(reg, "md_file", {{"action", "write"}, {"path", target.string()}, {"content", "x"}}),
            "read-only"));
    std::ifstream in(target, std::ios::binary);
    const std::string body((std::istreambuf_iterator<char>(in)), {});
    CHECK(body == "# log\n"); // untouched
}

TEST_CASE("write scope: off by default, so nothing changes for a session") {
    // Design 12, 4.3: the mechanism is off unless a role installs it. This is the
    // case that keeps the four baselines honest.
    clearWriteScope();
    CHECK_FALSE(writeScopeActive());
    CHECK(writeScopeAllows("/anywhere/at/all"));

    ToolPaths p("/tmp/ws-scope");
    std::string out;
    CHECK(p.resolve("/tmp/ws-scope/a.txt", true, out).empty());
}

TEST_CASE("write scope: inside passes, outside is refused with the marker and the list") {
    ToolPaths p("/tmp/ws-scope");
    std::string out;

    setWriteScope({"/tmp/ws-scope/given.cpp"});
    CHECK(writeScopeActive());
    CHECK(p.resolve("/tmp/ws-scope/given.cpp", true, out).empty());

    const std::string refused = p.resolve("/tmp/ws-scope/other.cpp", true, out);
    CHECK(refused.rfind(kWorkspaceViolationPrefix, 0) == 0);
    CHECK(refused.find("given.cpp") != std::string::npos);   // names what is allowed
    CHECK(refused.find("write scope") != std::string::npos); // and why
    clearWriteScope();
}

TEST_CASE("write scope: reads are never restricted") {
    ToolPaths p("/tmp/ws-scope");
    std::string out;
    setWriteScope({"/tmp/ws-scope/given.cpp"});
    // A write scope never narrows reading: only the write flag is filtered.
    CHECK(p.resolve("/tmp/ws-scope/other.cpp", false, out).empty());
    clearWriteScope();
}

TEST_CASE("write scope: a directory in the scope allows its children") {
    ToolPaths p("/tmp/ws-scope");
    std::string out;
    setWriteScope({"/tmp/ws-scope/src"});
    CHECK(p.resolve("/tmp/ws-scope/src/a.cpp", true, out).empty());
    CHECK(p.resolve("/tmp/ws-scope/src/deep/b.cpp", true, out).empty());
    CHECK_FALSE(p.resolve("/tmp/ws-scope/other/a.cpp", true, out).empty());
    clearWriteScope();
}

TEST_CASE("pathIsUnder: a path contains itself, root-relative or not") {
    // Regression: `base` was made absolute and `target` was not, so on Windows
    // "/tmp/x" (which fs::absolute turns into "D:\tmp\x") never contained itself.
    // The write scope (design 12, 4.3) compares resolved file paths, so it hit this
    // on the first turn that used it.
    CHECK(pathIsUnder("/tmp/batch/a.cpp", "/tmp/batch/a.cpp"));
    CHECK(pathIsUnder("C:/ws/projv/src/a.cpp", "C:/ws/projv/src/a.cpp"));
    CHECK(pathIsUnder("/tmp/batch/deep/b.cpp", "/tmp/batch"));
    CHECK_FALSE(pathIsUnder("/tmp/batch2/a.cpp", "/tmp/batch"));
}
