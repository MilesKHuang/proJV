// AGENTS.md loading: the workspace root file becomes one fixed system message,
// wrapped in [AGENTS.MD] ... [END AGENTS.MD]. Only the root file is read, it is
// capped at 16 KiB, and a missing or empty file injects nothing at all.
#include "doctest.h"

#include "core/context/project_context.h"

#include <filesystem>
#include <fstream>
#include <string>

namespace fs = std::filesystem;

namespace {

fs::path makeTempWorkspace(const std::string& tag) {
    std::error_code ec;
    fs::path root = fs::temp_directory_path(ec) / ("projv_agentsmd_" + tag);
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    return root;
}

void writeFile(const fs::path& file, const std::string& content) {
    std::error_code ec;
    if (file.has_parent_path()) fs::create_directories(file.parent_path(), ec);
    std::ofstream out(file, std::ios::binary);
    out << content;
}

} // namespace

TEST_CASE("AGENTS.md: missing file injects nothing") {
    const fs::path ws = makeTempWorkspace("missing");
    CHECK(buildAgentsMdContext(ws.string()).empty());
    std::error_code ec;
    fs::remove_all(ws, ec);
}

TEST_CASE("AGENTS.md: empty file injects nothing") {
    const fs::path ws = makeTempWorkspace("empty");
    writeFile(ws / "AGENTS.md", "\n\n   \n");
    CHECK(buildAgentsMdContext(ws.string()).empty());
    std::error_code ec;
    fs::remove_all(ws, ec);
}

TEST_CASE("AGENTS.md: content is wrapped and kept verbatim") {
    const fs::path ws = makeTempWorkspace("normal");
    writeFile(ws / "AGENTS.md", "# Rules\n\nRun ctest. Do not touch external/.\n");
    const std::string ctx = buildAgentsMdContext(ws.string());

    CHECK(ctx.find("[AGENTS.MD]") == 0); // wrapper is first
    CHECK(ctx.find("[END AGENTS.MD]") != std::string::npos);
    CHECK(ctx.find("Run ctest. Do not touch external/.") != std::string::npos);
    CHECK(ctx.find("truncated") == std::string::npos);
    // The wrapper text tells the model how to treat the block.
    CHECK(ctx.find("Project instructions from the repository owner") != std::string::npos);
    std::error_code ec;
    fs::remove_all(ws, ec);
}

TEST_CASE("AGENTS.md: UTF-8 BOM and leading blank lines are dropped") {
    const fs::path ws = makeTempWorkspace("bom");
    writeFile(ws / "AGENTS.md", "\xef\xbb\xbf\n\n# \xe8\xa7\x84\xe5\x88\x99\n"
                                "\xe7\x94\xa8\xe4\xb8\xad\xe6\x96\x87\xe5\x86\x99\xe6\x8f\x90"
                                "\xe4\xba\xa4\xe8\xaf\xb4\xe6\x98\x8e\xe3\x80\x82\n");
    const std::string ctx = buildAgentsMdContext(ws.string());

    CHECK(ctx.find("otherwise.\n# ") != std::string::npos); // BOM gone, heading first
    CHECK(ctx.find("\xef\xbb\xbf") == std::string::npos);
    // "yong zhong wen" (use Chinese) in UTF-8
    CHECK(ctx.find("\xe7\x94\xa8\xe4\xb8\xad\xe6\x96\x87") != std::string::npos);
    std::error_code ec;
    fs::remove_all(ws, ec);
}

TEST_CASE("AGENTS.md: files over 8 KiB are truncated, and the cut says so") {
    const fs::path ws = makeTempWorkspace("big");
    // 20 KiB of ASCII, so the cut never lands inside a UTF-8 sequence.
    std::string body(20 * 1024, 'x');
    writeFile(ws / "AGENTS.md", body);

    const std::string ctx = buildAgentsMdContext(ws.string());
    // The marker names both byte counts and where the rest is: without it the
    // model believes it read the whole file and works from a half-document.
    CHECK(ctx.find("AGENTS.md truncated at 8192 of 20480 bytes") != std::string::npos);
    CHECK(ctx.find("read_file") != std::string::npos);
    // Wrapper + 8 KiB cap + tail marker: comfortably below the raw 20 KiB.
    CHECK(ctx.size() < body.size());
    std::error_code ec;
    fs::remove_all(ws, ec);
}

TEST_CASE("project block: one message, and it is never empty") {
    // V7: an empty workspace must not collapse the fixed prefix. The merged
    // message always exists, so the prefix is always exactly three system
    // messages (role, environment, project).
    const fs::path ws = makeTempWorkspace("block_empty");
    const std::string empty = buildProjectBlock(ws.string());
    CHECK(empty.find("[PROJECT]") == 0);
    CHECK(empty.find("[PROJECT CONTEXT]") != std::string::npos);
    CHECK(empty.find("[AGENTS.MD]") != std::string::npos);
    CHECK(empty.find("(none") != std::string::npos); // AGENTS.md placeholder

    writeFile(ws / "AGENTS.md", "# Rules\n");
    writeFile(ws / "main.cpp", "int main() {}\n");
    const std::string full = buildProjectBlock(ws.string());
    CHECK(full.find("# Rules") != std::string::npos);
    CHECK(full.find("main.cpp") != std::string::npos);
    // Both halves are in ONE message: the caller writes exactly one system message.
    CHECK(full.find("[END PROJECT CONTEXT]") != std::string::npos);
    CHECK(full.find("[END AGENTS.MD]") != std::string::npos);
    std::error_code ec;
    fs::remove_all(ws, ec);
}

TEST_CASE("AGENTS.md: a sub-directory AGENTS.md is ignored") {
    const fs::path ws = makeTempWorkspace("subdir");
    writeFile(ws / "sub" / "AGENTS.md", "# nested\n");
    CHECK(buildAgentsMdContext(ws.string()).empty());
    std::error_code ec;
    fs::remove_all(ws, ec);
}

TEST_CASE("project context and AGENTS.md are independent blocks") {
    const fs::path ws = makeTempWorkspace("both");
    writeFile(ws / "AGENTS.md", "# Rules\n");
    writeFile(ws / "main.cpp", "int main() { return 0; }\n");

    const std::string proj = buildProjectContext(ws.string());
    const std::string agents = buildAgentsMdContext(ws.string());
    CHECK(proj.find("[PROJECT CONTEXT]") == 0);
    CHECK(proj.find("AGENTS.MD") == std::string::npos);
    CHECK(agents.find("[AGENTS.MD]") == 0);
    CHECK(agents.find("PROJECT CONTEXT") == std::string::npos);
    std::error_code ec;
    fs::remove_all(ws, ec);
}
