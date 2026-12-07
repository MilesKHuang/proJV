// absorb_report: the one report-removing operation in the binary.
//
// The tool is its own permission: every path must live under the daily reports
// folder, and a child is deleted only after the parent report it names exists and
// is not empty. These cases are the boundary, not the happy path alone -- a
// capability nobody can answer an approval dialog for has to refuse loudly.
#include "doctest.h"

#include "tools/agent/absorb_tool.h"
#include "core/tool/registry.h"
#include "core/tool/tool_paths.h"

#include "json.hpp"

#include <filesystem>
#include <fstream>
#include <string>

namespace fs = std::filesystem;

namespace {

fs::path freshDir(const std::string& tag) {
    std::error_code ec;
    const fs::path dir = fs::temp_directory_path(ec) / ("projv_absorb_" + tag);
    fs::remove_all(dir, ec);
    fs::create_directories(dir / "reports" / "daily", ec);
    fs::create_directories(dir / "reports" / "weekly", ec);
    return dir;
}

void writeAt(const fs::path& p, const std::string& body) {
    std::error_code ec;
    if (p.has_parent_path()) fs::create_directories(p.parent_path(), ec);
    std::ofstream f(p, std::ios::binary);
    f << body;
}

bool isFile(const fs::path& p) {
    std::error_code ec;
    return fs::is_regular_file(p, ec);
}

std::string run(ToolRegistry& reg, const nlohmann::json& args) {
    return reg.execute("absorb_report", args.dump());
}

bool has(const std::string& hay, const std::string& needle) {
    return hay.find(needle) != std::string::npos;
}

} // namespace

TEST_CASE("absorb_report: the children go, the parent and everything else stay") {
    const fs::path root = freshDir("happy");
    const fs::path reports = root / "reports";
    writeAt(reports / "daily" / "2026-12-01.md", "tuesday brief\n");
    writeAt(reports / "daily" / "2026-12-04.md", "friday brief\n");
    writeAt(reports / "weekly" / "2026-W49.md", "# the week\n\nthreads\n");
    writeAt(reports / "daily" / "2026-11-27.md", "last week, already summarised\n");

    ToolRegistry reg;
    registerAbsorbTool(reg, reports.string());

    const std::string out =
        run(reg, {{"parent", (reports / "weekly" / "2026-W49.md").string()},
                  {"children",
                   nlohmann::json::array({(reports / "daily" / "2026-12-01.md").string(),
                                          (reports / "daily" / "2026-12-04.md").string()})}});

    CHECK(has(out, "deleted 2 of 2 child report(s)"));
    CHECK_FALSE(isFile(reports / "daily" / "2026-12-01.md"));
    CHECK_FALSE(isFile(reports / "daily" / "2026-12-04.md"));
    // The parent is the product: it is never one of the files that goes.
    CHECK(isFile(reports / "weekly" / "2026-W49.md"));
    // A child outside the list is not touched, even though it is in the folder.
    CHECK(isFile(reports / "daily" / "2026-11-27.md"));

    std::error_code ec;
    fs::remove_all(root, ec);
}

TEST_CASE("absorb_report: a parent that is missing or empty stops the call") {
    const fs::path root = freshDir("parent");
    const fs::path reports = root / "reports";
    writeAt(reports / "daily" / "2026-12-01.md", "brief\n");
    ToolRegistry reg;
    registerAbsorbTool(reg, reports.string());

    const nlohmann::json children{
        {"children", nlohmann::json::array({(reports / "daily" / "2026-12-01.md").string()})}};

    SUBCASE("missing parent") {
        nlohmann::json args = children;
        args["parent"] = (reports / "weekly" / "2026-W49.md").string();
        const std::string out = run(reg, args);
        CHECK(has(out, "does not exist yet"));
        CHECK(has(out, "Nothing was deleted"));
        CHECK(isFile(reports / "daily" / "2026-12-01.md"));
    }
    SUBCASE("empty parent") {
        writeAt(reports / "weekly" / "2026-W49.md", "");
        nlohmann::json args = children;
        args["parent"] = (reports / "weekly" / "2026-W49.md").string();
        const std::string out = run(reg, args);
        CHECK(has(out, "is empty"));
        CHECK(has(out, "Nothing was deleted"));
        CHECK(isFile(reports / "daily" / "2026-12-01.md"));
    }

    std::error_code ec;
    fs::remove_all(root, ec);
}

TEST_CASE("absorb_report: one path outside the reports folder refuses the whole call") {
    const fs::path root = freshDir("outside");
    const fs::path reports = root / "reports";
    writeAt(reports / "daily" / "2026-12-01.md", "brief\n");
    writeAt(reports / "weekly" / "2026-W49.md", "# the week\n");
    // A file that exists and is perfectly deletable -- and must survive anyway.
    writeAt(root / "routine.json", "{\"tasks\":[]}\n");

    ToolRegistry reg;
    registerAbsorbTool(reg, reports.string());
    const std::string out =
        run(reg, {{"parent", (reports / "weekly" / "2026-W49.md").string()},
                  {"children",
                   nlohmann::json::array({(reports / "daily" / "2026-12-01.md").string(),
                                          (root / "routine.json").string()})}});

    CHECK(has(out, kWorkspaceViolationPrefix));
    CHECK(has(out, "deleted nothing"));
    // All or nothing: the legal child was NOT removed before the illegal one was seen.
    CHECK(isFile(reports / "daily" / "2026-12-01.md"));
    CHECK(isFile(root / "routine.json"));

    // The parent is held to the same rule.
    const std::string badParent =
        run(reg, {{"parent", (root / "routine.json").string()},
                  {"children",
                   nlohmann::json::array({(reports / "daily" / "2026-12-01.md").string()})}});
    CHECK(has(badParent, kWorkspaceViolationPrefix));
    CHECK(isFile(reports / "daily" / "2026-12-01.md"));

    std::error_code ec;
    fs::remove_all(root, ec);
}

TEST_CASE("absorb_report: a directory, and the parent listed as its own child, are refused") {
    const fs::path root = freshDir("shapes");
    const fs::path reports = root / "reports";
    writeAt(reports / "weekly" / "2026-W49.md", "# the week\n");
    std::error_code ec;
    fs::create_directories(reports / "daily" / "2026-12-01.md", ec); // a DIRECTORY, report name

    ToolRegistry reg;
    registerAbsorbTool(reg, reports.string());

    const std::string asChild = run(
        reg, {{"parent", (reports / "weekly" / "2026-W49.md").string()},
              {"children", nlohmann::json::array({(reports / "daily" / "2026-12-01.md").string()})}});
    CHECK(has(asChild, "is a directory"));
    CHECK(has(asChild, "Nothing was deleted"));
    CHECK(fs::is_directory(reports / "daily" / "2026-12-01.md", ec));

    const std::string self =
        run(reg, {{"parent", (reports / "weekly" / "2026-W49.md").string()},
                  {"children", nlohmann::json::array({(reports / "weekly" / "2026-W49.md").string()})}});
    CHECK(has(self, "one of its own children"));
    CHECK(isFile(reports / "weekly" / "2026-W49.md"));

    fs::remove_all(root, ec);
}

TEST_CASE("absorb_report: a child that is already gone is not a failure") {
    const fs::path root = freshDir("gone");
    const fs::path reports = root / "reports";
    writeAt(reports / "weekly" / "2026-W49.md", "# the week\n");
    writeAt(reports / "daily" / "2026-12-04.md", "friday brief\n");
    ToolRegistry reg;
    registerAbsorbTool(reg, reports.string());

    // A second call after a partial first one: the gone file is reported, not thrown.
    const std::string out =
        run(reg, {{"parent", (reports / "weekly" / "2026-W49.md").string()},
                  {"children",
                   nlohmann::json::array({(reports / "daily" / "2026-12-03.md").string(),
                                          (reports / "daily" / "2026-12-04.md").string()})}});
    CHECK(has(out, "1 already gone"));
    CHECK(has(out, "deleted 1 of 2"));
    CHECK_FALSE(isFile(reports / "daily" / "2026-12-04.md"));

    std::error_code ec;
    fs::remove_all(root, ec);
}

TEST_CASE("absorb_report: no reports folder configured means no deletion") {
    const fs::path root = freshDir("noroot");
    const fs::path reports = root / "reports";
    writeAt(reports / "daily" / "2026-12-01.md", "brief\n");
    writeAt(reports / "weekly" / "2026-W49.md", "# the week\n");

    ToolRegistry reg;
    registerAbsorbTool(reg, std::string()); // never configured
    const std::string out =
        run(reg, {{"parent", (reports / "weekly" / "2026-W49.md").string()},
                  {"children",
                   nlohmann::json::array({(reports / "daily" / "2026-12-01.md").string()})}});
    CHECK(has(out, "no reports folder configured"));
    CHECK(isFile(reports / "daily" / "2026-12-01.md"));

    std::error_code ec;
    fs::remove_all(root, ec);
}

TEST_CASE("absorb_report: missing arguments say what is missing, and delete nothing") {
    const fs::path root = freshDir("args");
    const fs::path reports = root / "reports";
    writeAt(reports / "daily" / "2026-12-01.md", "brief\n");
    ToolRegistry reg;
    registerAbsorbTool(reg, reports.string());

    CHECK(has(run(reg, nlohmann::json::object()), "missing 'parent'"));
    CHECK(
        has(run(reg, {{"parent", (reports / "weekly" / "2026-W49.md").string()}}), "missing 'children'"));
    CHECK(isFile(reports / "daily" / "2026-12-01.md"));

    std::error_code ec;
    fs::remove_all(root, ec);
}
