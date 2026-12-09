// proJV -- config.toml round-trip for the keys the F2 panel edits.
//
// The bug class this pins down: a key exists in AppConfig, the panel does not show
// it, and the file quietly disagrees with the UI. Every key the panel writes must
// load back to the same value.
#include "doctest/doctest.h"
#include "core/store/config.h"
#include "client/models.h"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace fs = std::filesystem;

namespace {

fs::path writeToml(const std::string& leaf, const std::string& body) {
    const fs::path p = fs::temp_directory_path() / ("projv_cfg_" + leaf + ".toml");
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    out << body;
    out.close();
    return p;
}

} // namespace

TEST_CASE("config: approval_mode defaults to balanced when the key is absent") {
    const fs::path p =
        writeToml("auto_default", "api_key = \"k\"\nmodel = \"deepseek-flash\"\n");
    AppConfig cfg;
    CHECK(loadTomlConfig(cfg, p.string()));
    CHECK(cfg.approvalMode == ApprovalMode::Balanced);
    std::error_code ec;
    fs::remove(p, ec);
}

TEST_CASE("config: approval_mode reads all three stops") {
    {
        const fs::path p = writeToml("am_strict", "api_key = \"k\"\napproval_mode = \"strict\"\n");
        AppConfig cfg;
        CHECK(loadTomlConfig(cfg, p.string()));
        CHECK(cfg.approvalMode == ApprovalMode::Strict);
        std::error_code ec;
        fs::remove(p, ec);
    }
    {
        const fs::path p = writeToml("am_loose", "api_key = \"k\"\napproval_mode = \"loose\"\n");
        AppConfig cfg;
        CHECK(loadTomlConfig(cfg, p.string()));
        CHECK(cfg.approvalMode == ApprovalMode::Loose);
        std::error_code ec;
        fs::remove(p, ec);
    }
    {
        // Nonsense must not silently become the most permissive stop.
        const fs::path p = writeToml("am_bogus", "api_key = \"k\"\napproval_mode = \"yolo\"\n");
        AppConfig cfg;
        CHECK(loadTomlConfig(cfg, p.string()));
        CHECK(cfg.approvalMode == ApprovalMode::Balanced);
        std::error_code ec;
        fs::remove(p, ec);
    }
}

TEST_CASE("config: the retired auto_approve boolean still maps") {
    {
        const fs::path p = writeToml("aa_off", "api_key = \"k\"\nauto_approve = false\n");
        AppConfig cfg;
        CHECK(loadTomlConfig(cfg, p.string()));
        CHECK(cfg.approvalMode == ApprovalMode::Strict);
        std::error_code ec;
        fs::remove(p, ec);
    }
    {
        const fs::path p = writeToml("aa_on", "api_key = \"k\"\nauto_approve = true\n");
        AppConfig cfg;
        CHECK(loadTomlConfig(cfg, p.string()));
        CHECK(cfg.approvalMode == ApprovalMode::Balanced);
        std::error_code ec;
        fs::remove(p, ec);
    }
    {
        // approval_mode wins when both are present.
        const fs::path p =
            writeToml("aa_both", "api_key = \"k\"\nauto_approve = true\napproval_mode = "
                                 "\"loose\"\n");
        AppConfig cfg;
        CHECK(loadTomlConfig(cfg, p.string()));
        CHECK(cfg.approvalMode == ApprovalMode::Loose);
        std::error_code ec;
        fs::remove(p, ec);
    }
}

TEST_CASE("config: remembered commands load as exact text") {
    const fs::path p = writeToml("grants", R"(api_key = "k"
approval_grants = ["rm -rf build", "git push"]
)");
    AppConfig cfg;
    CHECK(loadTomlConfig(cfg, p.string()));
    REQUIRE(cfg.approvalGrants.size() == 2);
    CHECK(cfg.approvalGrants[0] == "rm -rf build");
    CHECK(cfg.approvalGrants[1] == "git push");
    std::error_code ec;
    fs::remove(p, ec);
}

TEST_CASE("config: max_tokens is clamped to the legal range on load") {
    {
        const fs::path p = writeToml("mt_high", "api_key = \"k\"\nmax_tokens = 200000\n");
        AppConfig cfg;
        CHECK(loadTomlConfig(cfg, p.string()));
        CHECK(cfg.maxTokens == kMaxOutputTokens);
        std::error_code ec;
        fs::remove(p, ec);
    }
    {
        const fs::path p = writeToml("mt_low", "api_key = \"k\"\nmax_tokens = 10\n");
        AppConfig cfg;
        CHECK(loadTomlConfig(cfg, p.string()));
        CHECK(cfg.maxTokens == kMinOutputTokens);
        std::error_code ec;
        fs::remove(p, ec);
    }
    {
        // The legacy default is migrated, not clamped to the minimum.
        const fs::path p = writeToml("mt_legacy", "api_key = \"k\"\nmax_tokens = 16384\n");
        AppConfig cfg;
        CHECK(loadTomlConfig(cfg, p.string()));
        CHECK(cfg.maxTokens == kMaxOutputTokens);
        std::error_code ec;
        fs::remove(p, ec);
    }
    {
        const fs::path p = writeToml("mt_ok", "api_key = \"k\"\nmax_tokens = 32000\n");
        AppConfig cfg;
        CHECK(loadTomlConfig(cfg, p.string()));
        CHECK(cfg.maxTokens == 32000); // untouched inside the range
        std::error_code ec;
        fs::remove(p, ec);
    }
}

TEST_CASE("config: every editable field survives save -> load") {
    // The bug class this pins down: a field the dialog edits, saveConfig() writes,
    // and loadTomlConfig() forgets -- or the other way round. One temp file, every
    // field set to something that is NOT the default.
    const fs::path p = fs::temp_directory_path() / "projv_cfg_roundtrip.toml";
    std::error_code ec;
    fs::remove(p, ec);

    AppConfig in;
    in.apiKey = "sk-roundtrip";
    in.model = "deepseek-v4-pro";
    in.baseUrl = "https://roundtrip.test";
    in.maxTokens = 32000;
    in.temperature = 0.6;
    in.reasoningEffort = "low";
    in.contextWindow = 131072;
    in.cppCompilerPath = "C:/cl.exe";
    in.pythonPath = "C:/py.exe";
    in.clangFormatPath = "C:/cf.exe";
    in.themeName = "Morandi";
    in.oscStatus = false;
    in.subagentFanout = false;
    in.subagentMaxParallel = 7;
    in.desktopNotify = false;
    in.desktopAutostart = false;
    in.snapshotsMaxWorkspaceGb = 9;
    in.snapshotsKeepDays = 11;
    in.approvalMode = ApprovalMode::Loose;
    in.approvalGrants = {"rm -rf build", "git push"};
    in.modelPrices = {ModelPriceEntry{"deepseek", 0.14, 0.28}};

    REQUIRE(saveConfig(in, p.string()));
    AppConfig out;
    CHECK(loadTomlConfig(out, p.string()));
    CHECK(out.apiKey == in.apiKey);
    CHECK(out.model == in.model);
    CHECK(out.baseUrl == in.baseUrl);
    CHECK(out.maxTokens == in.maxTokens);
    CHECK(out.temperature == doctest::Approx(in.temperature));
    CHECK(out.reasoningEffort == in.reasoningEffort);
    CHECK(out.contextWindow == in.contextWindow);
    CHECK(out.cppCompilerPath == in.cppCompilerPath);
    CHECK(out.pythonPath == in.pythonPath);
    CHECK(out.clangFormatPath == in.clangFormatPath);
    CHECK(out.themeName == in.themeName);
    CHECK(out.oscStatus == in.oscStatus);
    CHECK(out.subagentFanout == in.subagentFanout);
    CHECK(out.subagentMaxParallel == in.subagentMaxParallel);
    CHECK(out.desktopNotify == in.desktopNotify);
    CHECK(out.desktopAutostart == in.desktopAutostart);
    CHECK(out.snapshotsMaxWorkspaceGb == in.snapshotsMaxWorkspaceGb);
    CHECK(out.snapshotsKeepDays == in.snapshotsKeepDays);
    CHECK(out.approvalMode == in.approvalMode);
    REQUIRE(out.approvalGrants.size() == 2u);
    CHECK(out.approvalGrants[0] == "rm -rf build");
    fs::remove(p, ec);
}

TEST_CASE("config: applyEditableConfig copies every dialog field and no session state") {
    // SessionRuntime::saveFullConfig() used to be sixteen hand-written assignments,
    // and the four it forgot were saved to nothing. This is the list now.
    AppConfig src;
    src.apiKey = "k-edited";
    src.model = "m-edited";
    src.baseUrl = "u-edited";
    src.maxTokens = 2048;
    src.temperature = 1.25;
    src.reasoningEffort = "none";
    src.contextWindow = 65536;
    src.cppCompilerPath = "cpp-edited";
    src.pythonPath = "py-edited";
    src.clangFormatPath = "cf-edited";
    src.themeName = "theme-edited";
    src.oscStatus = false;
    src.subagentFanout = false;
    src.subagentMaxParallel = 3;
    src.desktopNotify = false;
    src.desktopAutostart = false;
    src.snapshotsMaxWorkspaceGb = 4;
    src.snapshotsKeepDays = 2;
    src.approvalMode = ApprovalMode::Strict;
    src.approvalGrants = {"g1"};
    src.modelPrices = {ModelPriceEntry{"p", 1.0, 2.0}};

    AppConfig dst;
    dst.configPath = "keep-me.toml";
    dst.loaded = false;
    dst.loadError = "keep-me";
    applyEditableConfig(dst, src);

    CHECK(dst.apiKey == src.apiKey);
    CHECK(dst.model == src.model);
    CHECK(dst.baseUrl == src.baseUrl);
    CHECK(dst.maxTokens == src.maxTokens);
    CHECK(dst.temperature == doctest::Approx(src.temperature));
    CHECK(dst.reasoningEffort == src.reasoningEffort);
    CHECK(dst.contextWindow == src.contextWindow);
    CHECK(dst.cppCompilerPath == src.cppCompilerPath);
    CHECK(dst.pythonPath == src.pythonPath);
    CHECK(dst.clangFormatPath == src.clangFormatPath);
    CHECK(dst.themeName == src.themeName);
    CHECK(dst.oscStatus == src.oscStatus);
    CHECK(dst.subagentFanout == src.subagentFanout);
    CHECK(dst.subagentMaxParallel == src.subagentMaxParallel);
    CHECK(dst.desktopNotify == src.desktopNotify);
    CHECK(dst.desktopAutostart == src.desktopAutostart);
    CHECK(dst.snapshotsMaxWorkspaceGb == src.snapshotsMaxWorkspaceGb);
    CHECK(dst.snapshotsKeepDays == src.snapshotsKeepDays);
    CHECK(dst.approvalMode == src.approvalMode);
    CHECK(dst.approvalGrants == src.approvalGrants);
    REQUIRE(dst.modelPrices.size() == 1u);
    CHECK(dst.modelPrices[0].prefix == "p");

    // Session state is not configuration: a save must not carry an old error over.
    CHECK(dst.configPath == "keep-me.toml");
    CHECK_FALSE(dst.loaded);
    CHECK(dst.loadError == "keep-me");
}

TEST_CASE("config: retired keys are read, then erased on save") {
    // tool_strict and web_tools sat in a real config.toml with nothing reading
    // them. They are retired the same way auto_approve was: still tolerated on
    // load, gone from the file after the next save.
    const fs::path p = writeToml("retired", R"(api_key = "k"
tool_strict = true
web_tools = "client"
auto_approve = false
)");
    AppConfig cfg;
    CHECK(loadTomlConfig(cfg, p.string()));
    CHECK(cfg.approvalMode == ApprovalMode::Strict); // auto_approve still maps
    REQUIRE(saveConfig(cfg, p.string()));

    std::ifstream in(p);
    const std::string body((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    CHECK(body.find("tool_strict") == std::string::npos);
    CHECK(body.find("web_tools") == std::string::npos);
    CHECK(body.find("auto_approve") == std::string::npos);
    CHECK(body.find("approval_mode") != std::string::npos);
    std::error_code ec;
    fs::remove(p, ec);
}

TEST_CASE("config: a [model_prices] table survives a save that does not edit it") {
    // The dialog cannot edit prices, so saveConfig() must not drop the table it
    // never set. It re-parses the file and only overwrites the keys it owns.
    const fs::path p = writeToml("prices_keep", R"(api_key = "k"
[model_prices]
deepseek-flash = { input = 0.14, output = 0.28 }
)");
    AppConfig cfg;
    CHECK(loadTomlConfig(cfg, p.string()));
    REQUIRE(cfg.modelPrices.size() == 1u);
    REQUIRE(saveConfig(cfg, p.string()));

    AppConfig again;
    CHECK(loadTomlConfig(again, p.string()));
    REQUIRE(again.modelPrices.size() == 1u);
    CHECK(again.modelPrices[0].prefix == "deepseek-flash");
    CHECK(again.modelPrices[0].inputPrice == doctest::Approx(0.14));
    CHECK(again.modelPrices[0].outputPrice == doctest::Approx(0.28));
    std::error_code ec;
    fs::remove(p, ec);
}

TEST_CASE("config: the keys the F2 panel edits all load") {
    const fs::path p = writeToml("panel", R"(api_key = "k"
model = "deepseek-v4-pro"
base_url = "https://example.test"
max_tokens = 32000
temperature = 0.7
reasoning_effort = "low"
context_window = 65536
cpp_compiler_path = "C:/cl.exe"
python_path = "C:/py.exe"
clang_format_path = "C:/cf.exe"
snapshots_max_workspace_gb = 5
snapshots_keep_days = 3
osc_status = false
subagent_fanout = false
subagent_max_parallel = 5
desktop_notify = false
desktop_autostart = false
approval_mode = "strict"
approval_grants = ["rm -rf build"]
theme = "nord"
)");
    AppConfig cfg;
    CHECK(loadTomlConfig(cfg, p.string()));
    CHECK(cfg.apiKey == "k");
    CHECK(cfg.model == "deepseek-v4-pro");
    CHECK(cfg.baseUrl == "https://example.test");
    CHECK(cfg.maxTokens == 32000);
    CHECK(cfg.temperature == doctest::Approx(0.7));
    CHECK(cfg.reasoningEffort == "low");
    CHECK(cfg.contextWindow == 65536);
    CHECK(cfg.cppCompilerPath == "C:/cl.exe");
    CHECK(cfg.pythonPath == "C:/py.exe");
    CHECK(cfg.clangFormatPath == "C:/cf.exe");
    CHECK(cfg.snapshotsMaxWorkspaceGb == 5);
    CHECK(cfg.snapshotsKeepDays == 3);
    CHECK_FALSE(cfg.oscStatus);
    CHECK_FALSE(cfg.subagentFanout);
    CHECK(cfg.subagentMaxParallel == 5);
    CHECK_FALSE(cfg.desktopNotify);
    CHECK_FALSE(cfg.desktopAutostart);
    CHECK(cfg.approvalMode == ApprovalMode::Strict);
    CHECK(cfg.themeName == "nord");
    std::error_code ec;
    fs::remove(p, ec);
}

TEST_CASE("config: the retired readonly_dispatch key still means fan out") {
    // Design 01, section 7: one question became a batch, so the old boolean is read
    // once as the fan-out switch -- a user who had it on keeps the capability -- and
    // saveConfig() erases it so the file stops suggesting a key nothing reads.
    const fs::path p = writeToml("legacy_readonly_dispatch",
                                 "api_key = \"k\"\nreadonly_dispatch = true\n");
    AppConfig cfg;
    CHECK(loadTomlConfig(cfg, p.string()));
    CHECK(cfg.subagentFanout);            // carried over
    CHECK(cfg.subagentMaxParallel == 16); // default N

    cfg.apiKey = "k";
    CHECK(saveConfig(cfg, p.string()));
    std::ifstream back(p);
    const std::string saved((std::istreambuf_iterator<char>(back)), {});
    CHECK(saved.find("readonly_dispatch") == std::string::npos);
    CHECK(saved.find("subagent_fanout") != std::string::npos);
    CHECK(saved.find("subagent_max_parallel") != std::string::npos);
    std::error_code ec;
    fs::remove(p, ec);
}
