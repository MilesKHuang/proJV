#include "core/store/config.h"
#include "platform/app/paths.h"
#include "toml.hpp"
#include "common/debug_log.h"
#include <fstream>
#include <sstream>
#include <filesystem>
#include <cstdlib>
#include <algorithm>
#include <cstdio>

namespace fs = std::filesystem;

bool loadTomlConfig(AppConfig& cfg, const std::string& path) {
    std::string configPath = path.empty() ? getConfigPath() : path;
    cfg.configPath = configPath;

    debugLogf("[Config] Loading config from: %s", configPath.c_str());

    // Ensure directory exists
    try {
        fs::create_directories(fs::path(configPath).parent_path());
    } catch (const std::exception& e) {
        debugLogErrf("[Config] Failed to create config dir: %s", e.what());
    }

    try {
        auto tbl = toml::parse_file(configPath);

        if (tbl.contains("workspace_path"))
            debugLog("[Config] workspace_path is retired (the workspace is the launch dir)");
        // Retired without a replacement: nothing in the tree reads either key any
        // more. Say so once instead of letting the file suggest a switch that
        // does nothing; saveConfig() erases both.
        if (tbl.contains("tool_strict"))
            debugLog(
                "[Config] tool_strict is retired (no code reads it); removed on the next save");
        if (tbl.contains("web_tools"))
            debugLog("[Config] web_tools is retired (no code reads it); removed on the next save");

        cfg.apiKey = tbl["api_key"].value_or<std::string>("");
        cfg.model = tbl["model"].value_or<std::string>("deepseek-flash");
        cfg.baseUrl = tbl["base_url"].value_or<std::string>("https://api.deepseek.com");
        cfg.maxTokens = tbl["max_tokens"].value_or<int>(static_cast<int>(kMaxOutputTokens));
        if (cfg.maxTokens == 16384) {
            // Legacy default was too small for long reasoning streams.
            cfg.maxTokens = kMaxOutputTokens;
            debugLog("[Config] Migrated legacy max_tokens 16384 -> 65536");
        }
        // Clamp here, not in the UI: config.toml is the only input, and a value the
        // API rejects is never what the user meant. The UI spinner keeps its range.
        if (cfg.maxTokens < kMinOutputTokens || cfg.maxTokens > kMaxOutputTokens) {
            const int wanted = cfg.maxTokens;
            cfg.maxTokens = std::clamp(cfg.maxTokens, kMinOutputTokens, kMaxOutputTokens);
            debugLogWarnf("[Config] max_tokens %d is outside [%d, %d]; using %d", wanted,
                          kMinOutputTokens, kMaxOutputTokens, cfg.maxTokens);
            fprintf(stderr, "[config] max_tokens %d is outside [%d, %d]; using %d\n", wanted,
                    kMinOutputTokens, kMaxOutputTokens, cfg.maxTokens);
        }
        cfg.temperature = tbl["temperature"].value_or<double>(0.0);
        cfg.cppCompilerPath = tbl["cpp_compiler_path"].value_or<std::string>("");
        cfg.pythonPath = tbl["python_path"].value_or<std::string>("");
        cfg.clangFormatPath = tbl["clang_format_path"].value_or<std::string>("");
        cfg.contextWindow = tbl["context_window"].value_or<size_t>(0);
        cfg.themeName = tbl["theme"].value_or<std::string>("");
        // OSC 7501 status reporting: on by default, off via osc_status = false
        // or the PROJV_NO_OSC=1 environment variable (checked in terminal_status).
        cfg.oscStatus = tbl["osc_status"].value_or<bool>(true);
        // The fan-out dial. The retired `readonly_dispatch` boolean is read once as a
        // fallback so an existing file keeps its meaning (its single question is now
        // one task of a batch), and saveConfig() erases the old key.
        cfg.subagentFanout =
            tbl["subagent_fanout"].value_or<bool>(tbl["readonly_dispatch"].value_or<bool>(true));
        if (tbl.contains("readonly_dispatch"))
            debugLog("[Config] readonly_dispatch is retired; mapped to subagent_fanout");
        cfg.subagentMaxParallel = tbl["subagent_max_parallel"].value_or<int>(16);
        if (cfg.subagentMaxParallel < 1) {
            debugLogWarnf("[Config] subagent_max_parallel %d is below 1; using 1",
                          cfg.subagentMaxParallel);
            cfg.subagentMaxParallel = 1;
        }
        // Desktop switches (studio only; the terminal front-end ignores them).
        cfg.desktopNotify = tbl["desktop_notify"].value_or<bool>(true);
        cfg.desktopAutostart = tbl["desktop_autostart"].value_or<bool>(true);
        // Snapshots (/undo): 7 days retention, 2 GB workspace gate.
        cfg.snapshotsMaxWorkspaceGb = tbl["snapshots_max_workspace_gb"].value_or<int>(2);
        cfg.snapshotsKeepDays = tbl["snapshots_keep_days"].value_or<int>(7);
        // approval_mode: strict / balanced (default) / loose. The retired
        // boolean auto_approve is still read as a fallback so an existing file
        // keeps its meaning: true -> balanced, false -> strict.
        if (tbl.contains("approval_mode")) {
            cfg.approvalMode = parseApprovalMode(tbl["approval_mode"].value_or<std::string>(""));
        } else if (tbl.contains("auto_approve")) {
            cfg.approvalMode = tbl["auto_approve"].value_or<bool>(true) ? ApprovalMode::Balanced
                                                                        : ApprovalMode::Strict;
            debugLog("[Config] auto_approve is retired; mapped to approval_mode");
        }
        // Grants: exact command texts the user allowed forever. An array of strings
        // in the file, one per line -- readable and hand-editable on purpose.
        if (auto grants = tbl["approval_grants"].as_array()) {
            cfg.approvalGrants.clear();
            for (const auto& g : *grants)
                if (auto s = g.value<std::string>()) cfg.approvalGrants.push_back(*s);
        }
        // Reasoning effort: official values none/low/high/max (aliases are
        // normalized). Anything else falls back to the official default "high"
        // instead of being sent to the API.
        {
            const std::string raw = tbl["reasoning_effort"].value_or<std::string>("max");
            cfg.reasoningEffort = normalizeReasoningEffort(raw);
            if (cfg.reasoningEffort.empty()) {
                debugLogf("[Config] reasoning_effort '%s' is not one of "
                          "none/low/high/max -- using official default 'high'",
                          raw.c_str());
                cfg.reasoningEffort = kReasoningEffortOfficialDefault();
            }
        }

        // Parse [model_prices] section (optional)
        // Cleared first: a second load into the same AppConfig must not append the
        // same table twice (the tests reload, and so does a reload-in-place).
        cfg.modelPrices.clear();
        if (auto* pricesTbl = tbl["model_prices"].as_table()) {
            for (auto& [key, val] : *pricesTbl) {
                if (val.is_table()) {
                    ModelPriceEntry entry;
                    entry.prefix = key;
                    auto& priceTbl = *val.as_table();
                    entry.inputPrice = priceTbl["input"].value_or(0.5);
                    entry.outputPrice = priceTbl["output"].value_or(2.0);
                    cfg.modelPrices.push_back(entry);
                }
            }
            debugLogf("[Config] Loaded %zu model price entries", cfg.modelPrices.size());
        }

        debugLogf("[Config] Loaded: apiKey=%s model=%s baseUrl=%s maxTokens=%d temperature=%.1f "
                  "cpp=%s python=%s",
                  cfg.apiKey.empty() ? "(empty)" : "***", cfg.model.c_str(), cfg.baseUrl.c_str(),
                  cfg.maxTokens, cfg.temperature,
                  cfg.cppCompilerPath.empty() ? "(not set)" : cfg.cppCompilerPath.c_str(),
                  cfg.pythonPath.empty() ? "(not set)" : cfg.pythonPath.c_str());
    } catch (const toml::parse_error& e) {
        debugLogErrf("[Config] parse_error: %s", e.what());
        cfg.loadError =
            "No config file found at " + configPath + ". Set API key in the Settings dialog.";
        return false;
    } catch (const std::exception& e) {
        debugLogErrf("[Config] Unexpected exception loading config: %s", e.what());
        cfg.loadError = std::string("Error loading config: ") + e.what();
        return false;
    }

    // Also try DEEPSEEK_API_KEY env var (but config file takes priority)
    if (cfg.apiKey.empty()) {
        const char* envKey = std::getenv("DEEPSEEK_API_KEY");
        if (envKey && *envKey) {
            cfg.apiKey = envKey;
            debugLog("[Config] Using DEEPSEEK_API_KEY env var");
        }
    }

    cfg.loaded = !cfg.apiKey.empty();

    if (cfg.apiKey.empty()) {
        cfg.loadError = "No API key configured. Set it in Settings -> Configuration.";
        debugLog("[Config] No API key found");
    } else {
        debugLog("[Config] Config loaded successfully");
    }

    return cfg.loaded;
}

bool saveApiKey(const std::string& key) {
    std::string configPath = getConfigPath();
    debugLogf("[Config] saveApiKey to: %s", configPath.c_str());

    // Ensure directory exists
    try {
        fs::create_directories(fs::path(configPath).parent_path());
    } catch (const std::exception& e) {
        debugLogErrf("[Config] Failed to create config dir: %s", e.what());
        return false;
    }

    // Try to read existing config first
    toml::table tbl;
    try {
        // parse_result converts to table&, table&& and const table&, which makes
        // `tbl = toml::parse_file(...)` ambiguous under MSVC /permissive- (the
        // VS2022 default). Ask for the rvalue table explicitly.
        tbl = static_cast<toml::table&&>(toml::parse_file(configPath));
        debugLog("[Config] Existing config found, updating");
    } catch (const toml::parse_error&) {
        debugLog("[Config] No existing config, creating new");
    } catch (const std::exception& e) {
        debugLogErrf("[Config] Error reading existing config: %s", e.what());
    }

    // Update values -- default to blanks so existing keys aren't wiped on pure API-key saves
    try {
        tbl.insert_or_assign("api_key", key);
        if (!tbl.contains("model")) tbl.insert_or_assign("model", "deepseek-flash");
        if (!tbl.contains("base_url")) tbl.insert_or_assign("base_url", "https://api.deepseek.com");
        if (!tbl.contains("max_tokens")) tbl.insert_or_assign("max_tokens", 65536);
        if (!tbl.contains("temperature")) tbl.insert_or_assign("temperature", 0.0);
        if (!tbl.contains("cpp_compiler_path")) tbl.insert_or_assign("cpp_compiler_path", "");
        if (!tbl.contains("python_path")) tbl.insert_or_assign("python_path", "");
        if (!tbl.contains("clang_format_path")) tbl.insert_or_assign("clang_format_path", "");
        if (!tbl.contains("context_window")) tbl.insert_or_assign("context_window", 0);
        if (!tbl.contains("reasoning_effort"))
            tbl.insert_or_assign("reasoning_effort", kReasoningEffortDefault());
        if (!tbl.contains("osc_status")) tbl.insert_or_assign("osc_status", true);
        if (!tbl.contains("subagent_fanout")) tbl.insert_or_assign("subagent_fanout", true);
        if (!tbl.contains("subagent_max_parallel"))
            tbl.insert_or_assign("subagent_max_parallel", 16);
        if (!tbl.contains("desktop_notify")) tbl.insert_or_assign("desktop_notify", true);
        if (!tbl.contains("desktop_autostart")) tbl.insert_or_assign("desktop_autostart", true);
        if (!tbl.contains("snapshots_max_workspace_gb"))
            tbl.insert_or_assign("snapshots_max_workspace_gb", 2);
        if (!tbl.contains("snapshots_keep_days")) tbl.insert_or_assign("snapshots_keep_days", 7);
        if (!tbl.contains("approval_mode"))
            tbl.insert_or_assign("approval_mode", approvalModeName(ApprovalMode::Balanced));
    } catch (const std::exception& e) {
        debugLogErrf("[Config] Error updating config table: %s", e.what());
        return false;
    }

    // Write back
    std::ofstream ofs(configPath);
    if (!ofs) {
        debugLogErrf("[Config] Failed to open file for writing: %s", configPath.c_str());
        return false;
    }

    try {
        ofs << "# proJV configuration\n\n";
        ofs << tbl << "\n";
    } catch (const std::exception& e) {
        debugLogErrf("[Config] Error writing config: %s", e.what());
        return false;
    }

    bool ok = ofs.good();
    debugLogf("[Config] Config saved: %s", ok ? "OK" : "FAIL");
    return ok;
}

void applyEditableConfig(AppConfig& dst, const AppConfig& src) {
    // The list of keys F2 may write, in one place. Everything here also has a row
    // in one of the two F2 dialogs and a key in saveConfig(); test_config.cpp
    // changes every one of them and checks that the value arrives, so adding a
    // field to AppConfig without adding it here fails the suite instead of
    // silently doing nothing in the dialog.
    dst.apiKey = src.apiKey;
    dst.model = src.model;
    dst.baseUrl = src.baseUrl;
    dst.maxTokens = src.maxTokens;
    dst.temperature = src.temperature;
    dst.reasoningEffort = src.reasoningEffort;
    dst.contextWindow = src.contextWindow;
    dst.cppCompilerPath = src.cppCompilerPath;
    dst.pythonPath = src.pythonPath;
    dst.clangFormatPath = src.clangFormatPath;
    dst.themeName = src.themeName;
    dst.oscStatus = src.oscStatus;
    dst.subagentFanout = src.subagentFanout;
    dst.subagentMaxParallel = src.subagentMaxParallel;
    dst.desktopNotify = src.desktopNotify;
    dst.desktopAutostart = src.desktopAutostart;
    dst.snapshotsMaxWorkspaceGb = src.snapshotsMaxWorkspaceGb;
    dst.snapshotsKeepDays = src.snapshotsKeepDays;
    dst.approvalMode = src.approvalMode;
    dst.approvalGrants = src.approvalGrants;
    dst.modelPrices = src.modelPrices;
    // configPath, loaded and loadError stay: they describe this session's view of
    // the file, not a setting the user edits.
}

bool saveConfig(const AppConfig& cfg, const std::string& path) {
    const std::string configPath =
        !path.empty() ? path : (!cfg.configPath.empty() ? cfg.configPath : getConfigPath());
    toml::table tbl;
    try {
        tbl = static_cast<toml::table&&>(toml::parse_file(configPath)); // see note above
    } catch (...) {
    }

    // * Always overwrite with current AppConfig values.
    //   Previously used if(!tbl.contains()) -- that silently discarded UI edits.
    tbl.insert_or_assign("api_key", cfg.apiKey);
    tbl.insert_or_assign("model", cfg.model);
    tbl.insert_or_assign("base_url", cfg.baseUrl);
    tbl.insert_or_assign("max_tokens", cfg.maxTokens);
    tbl.insert_or_assign("temperature", cfg.temperature);
    // Retired key: the workspace is the launch directory (getWorkspaceDir).
    // Erase it so an old file cannot suggest the key still has an effect.
    tbl.erase("workspace_path");
    tbl.insert_or_assign("cpp_compiler_path", cfg.cppCompilerPath);
    tbl.insert_or_assign("python_path", cfg.pythonPath);
    tbl.insert_or_assign("clang_format_path", cfg.clangFormatPath);
    tbl.insert_or_assign("context_window", static_cast<int64_t>(cfg.contextWindow));
    tbl.insert_or_assign("reasoning_effort", cfg.reasoningEffort);
    tbl.insert_or_assign("osc_status", cfg.oscStatus);
    tbl.insert_or_assign("subagent_fanout", cfg.subagentFanout);
    tbl.insert_or_assign("subagent_max_parallel", cfg.subagentMaxParallel);
    tbl.insert_or_assign("desktop_notify", cfg.desktopNotify);
    tbl.insert_or_assign("desktop_autostart", cfg.desktopAutostart);
    tbl.insert_or_assign("snapshots_max_workspace_gb", cfg.snapshotsMaxWorkspaceGb);
    tbl.insert_or_assign("snapshots_keep_days", cfg.snapshotsKeepDays);
    tbl.insert_or_assign("approval_mode", approvalModeName(cfg.approvalMode));
    // Write the grants as a TOML array; an empty list removes the key so a file
    // that never granted anything stays clean.
    if (cfg.approvalGrants.empty()) {
        tbl.erase("approval_grants");
    } else {
        toml::array arr;
        for (const auto& g : cfg.approvalGrants)
            arr.push_back(g);
        tbl.insert_or_assign("approval_grants", std::move(arr));
    }
    // Retired keys: leaving them would look like they still do something.
    tbl.erase("auto_approve");
    tbl.erase("readonly_dispatch"); // retired: subagent_fanout took over
    tbl.erase("tool_strict");
    tbl.erase("web_tools");
    if (!cfg.themeName.empty()) tbl.insert_or_assign("theme", cfg.themeName);

    std::ofstream ofs(configPath);
    if (!ofs) return false;
    ofs << "# proJV configuration\n\n";
    ofs << tbl << "\n";
    return ofs.good();
}
