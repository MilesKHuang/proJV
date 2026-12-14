#include "core/store/config.h"
#include "platform/app/paths.h"
#include "toml.hpp"
#include "common/debug_log.h"
#include <fstream>
#include <sstream>
#include "platform/fs_compat.h"
#include <cstdlib>
#include <cstdint>
#include <algorithm>
#include <cstdio>


// The TOML reader and writer is toml11 (header-only, C++11 and later).
//
// Why not the bundled toml++: that release leans on C++20-only library calls
// (contains / what), so the project could not be built as C++17, and the old
// macOS toolchains (10.13 / 10.14) never had C++20. toml11 keeps the same
// header-only shape, so the swap is this file and nothing else.
//
// The one behaviour the swap had to keep: a key that is missing, or present with
// the wrong type, reads as its fallback instead of throwing. A hand-edited
// config.toml with one typo must still load every other key. toml++'s
// value_or<T> did that; the typed readers below do the same for toml11.
namespace {

const toml::value* member(const toml::value& tbl, const char* key) {
    if (!tbl.is_table()) return nullptr;
    const toml::table& t = tbl.as_table();
    const auto it = t.find(key);
    return it == t.end() ? nullptr : &it->second;
}

bool hasKey(const toml::value& tbl, const char* key) {
    return member(tbl, key) != nullptr;
}

// toml11's value has no erase(); its table is a std::map and has one.
void eraseKey(toml::value& tbl, const char* key) {
    if (tbl.is_table()) tbl.as_table().erase(key);
}

std::string stringOr(const toml::value& tbl, const char* key, const std::string& fallback) {
    const toml::value* v = member(tbl, key);
    return (v && v->is_string()) ? v->as_string() : fallback;
}

bool boolOr(const toml::value& tbl, const char* key, bool fallback) {
    const toml::value* v = member(tbl, key);
    return (v && v->is_boolean()) ? v->as_boolean() : fallback;
}

int intOr(const toml::value& tbl, const char* key, int fallback) {
    const toml::value* v = member(tbl, key);
    return (v && v->is_integer()) ? static_cast<int>(v->as_integer()) : fallback;
}

size_t sizeOr(const toml::value& tbl, const char* key, size_t fallback) {
    const toml::value* v = member(tbl, key);
    if (!v || !v->is_integer()) return fallback;
    const auto n = v->as_integer();
    return n < 0 ? fallback : static_cast<size_t>(n);
}

// TOML has integers and floats; `temperature = 0` is a legal way to write 0.0.
double numberOr(const toml::value& tbl, const char* key, double fallback) {
    const toml::value* v = member(tbl, key);
    if (!v) return fallback;
    if (v->is_floating()) return v->as_floating();
    if (v->is_integer()) return static_cast<double>(v->as_integer());
    return fallback;
}

} // namespace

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

    toml::value tbl;
    try {
        tbl = toml::parse(configPath);
    } catch (const toml::exception& e) {
        // syntax_error (bad content) and file_io_error (no such file) both end up
        // here, and both have always produced this one message for the user.
        debugLogErrf("[Config] parse_error: %s", e.what());
        cfg.loadError =
            "No config file found at " + configPath + ". Set API key in the Settings dialog.";
        return false;
    } catch (const std::exception& e) {
        debugLogErrf("[Config] Unexpected exception loading config: %s", e.what());
        cfg.loadError = std::string("Error loading config: ") + e.what();
        return false;
    }

    if (hasKey(tbl, "workspace_path"))
        debugLog("[Config] workspace_path is retired (the workspace is the launch dir)");
    // Retired without a replacement: nothing in the tree reads either key any
    // more. Say so once instead of letting the file suggest a switch that
    // does nothing; saveConfig() erases both.
    if (hasKey(tbl, "tool_strict"))
        debugLog("[Config] tool_strict is retired (no code reads it); removed on the next save");
    if (hasKey(tbl, "web_tools"))
        debugLog("[Config] web_tools is retired (no code reads it); removed on the next save");

    cfg.apiKey = stringOr(tbl, "api_key", "");
    cfg.model = stringOr(tbl, "model", "deepseek-flash");
    cfg.baseUrl = stringOr(tbl, "base_url", "https://api.deepseek.com");
    cfg.maxTokens = intOr(tbl, "max_tokens", static_cast<int>(kMaxOutputTokens));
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
    cfg.temperature = numberOr(tbl, "temperature", 0.0);
    cfg.cppCompilerPath = stringOr(tbl, "cpp_compiler_path", "");
    cfg.pythonPath = stringOr(tbl, "python_path", "");
    cfg.clangFormatPath = stringOr(tbl, "clang_format_path", "");
    cfg.contextWindow = sizeOr(tbl, "context_window", 0);
    cfg.themeName = stringOr(tbl, "theme", "");
    // OSC 7501 status reporting: on by default, off via osc_status = false
    // or the PROJV_NO_OSC=1 environment variable (checked in terminal_status).
    cfg.oscStatus = boolOr(tbl, "osc_status", true);
    // The fan-out dial. The retired `readonly_dispatch` boolean is read once as a
    // fallback so an existing file keeps its meaning (its single question is now
    // one task of a batch), and saveConfig() erases the old key.
    cfg.subagentFanout = boolOr(tbl, "subagent_fanout", boolOr(tbl, "readonly_dispatch", true));
    if (hasKey(tbl, "readonly_dispatch"))
        debugLog("[Config] readonly_dispatch is retired; mapped to subagent_fanout");
    cfg.subagentMaxParallel = intOr(tbl, "subagent_max_parallel", 16);
    if (cfg.subagentMaxParallel < 1) {
        debugLogWarnf("[Config] subagent_max_parallel %d is below 1; using 1",
                      cfg.subagentMaxParallel);
        cfg.subagentMaxParallel = 1;
    }
    // Desktop switches (studio only; the terminal front-end ignores them).
    cfg.desktopNotify = boolOr(tbl, "desktop_notify", true);
    cfg.desktopAutostart = boolOr(tbl, "desktop_autostart", true);
    // Snapshots (/undo): 7 days retention, 2 GB workspace gate.
    cfg.snapshotsMaxWorkspaceGb = intOr(tbl, "snapshots_max_workspace_gb", 2);
    cfg.snapshotsKeepDays = intOr(tbl, "snapshots_keep_days", 7);
    // approval_mode: strict / balanced (default) / loose. The retired
    // boolean auto_approve is still read as a fallback so an existing file
    // keeps its meaning: true -> balanced, false -> strict.
    if (hasKey(tbl, "approval_mode")) {
        cfg.approvalMode = parseApprovalMode(stringOr(tbl, "approval_mode", ""));
    } else if (hasKey(tbl, "auto_approve")) {
        cfg.approvalMode = boolOr(tbl, "auto_approve", true) ? ApprovalMode::Balanced
                                                              : ApprovalMode::Strict;
        debugLog("[Config] auto_approve is retired; mapped to approval_mode");
    }
    // Grants: exact command texts the user allowed forever. An array of strings
    // in the file, one per line -- readable and hand-editable on purpose.
    if (const toml::value* grants = member(tbl, "approval_grants"); grants && grants->is_array()) {
        cfg.approvalGrants.clear();
        for (const auto& g : grants->as_array())
            if (g.is_string()) cfg.approvalGrants.push_back(g.as_string());
    }
    // Reasoning effort: official values none/low/high/max (aliases are
    // normalized). Anything else falls back to the official default "high"
    // instead of being sent to the API.
    {
        const std::string raw = stringOr(tbl, "reasoning_effort", "max");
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
    if (const toml::value* pricesTbl = member(tbl, "model_prices");
        pricesTbl && pricesTbl->is_table()) {
        for (const auto& kv : pricesTbl->as_table()) {
            const toml::value& val = kv.second;
            if (!val.is_table()) continue;
            ModelPriceEntry entry;
            entry.prefix = kv.first;
            entry.inputPrice = numberOr(val, "input", 0.5);
            entry.outputPrice = numberOr(val, "output", 2.0);
            cfg.modelPrices.push_back(entry);
        }
        debugLogf("[Config] Loaded %zu model price entries", cfg.modelPrices.size());
    }

    debugLogf("[Config] Loaded: apiKey=%s model=%s baseUrl=%s maxTokens=%d temperature=%.1f "
              "cpp=%s python=%s",
              cfg.apiKey.empty() ? "(empty)" : "***", cfg.model.c_str(), cfg.baseUrl.c_str(),
              cfg.maxTokens, cfg.temperature,
              cfg.cppCompilerPath.empty() ? "(not set)" : cfg.cppCompilerPath.c_str(),
              cfg.pythonPath.empty() ? "(not set)" : cfg.pythonPath.c_str());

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
    toml::value tbl;
    try {
        tbl = toml::parse(configPath);
        debugLog("[Config] Existing config found, updating");
    } catch (const toml::exception&) {
        debugLog("[Config] No existing config, creating new");
    } catch (const std::exception& e) {
        debugLogErrf("[Config] Error reading existing config: %s", e.what());
    }

    // Update values -- default to blanks so existing keys aren't wiped on pure API-key saves
    try {
        tbl["api_key"] = key;
        if (!hasKey(tbl, "model")) tbl["model"] = std::string("deepseek-flash");
        if (!hasKey(tbl, "base_url")) tbl["base_url"] = std::string("https://api.deepseek.com");
        if (!hasKey(tbl, "max_tokens")) tbl["max_tokens"] = std::int64_t(65536);
        if (!hasKey(tbl, "temperature")) tbl["temperature"] = 0.0;
        if (!hasKey(tbl, "cpp_compiler_path")) tbl["cpp_compiler_path"] = std::string();
        if (!hasKey(tbl, "python_path")) tbl["python_path"] = std::string();
        if (!hasKey(tbl, "clang_format_path")) tbl["clang_format_path"] = std::string();
        if (!hasKey(tbl, "context_window")) tbl["context_window"] = std::int64_t(0);
        if (!hasKey(tbl, "reasoning_effort"))
            tbl["reasoning_effort"] = kReasoningEffortDefault();
        if (!hasKey(tbl, "osc_status")) tbl["osc_status"] = true;
        if (!hasKey(tbl, "subagent_fanout")) tbl["subagent_fanout"] = true;
        if (!hasKey(tbl, "subagent_max_parallel")) tbl["subagent_max_parallel"] = std::int64_t(16);
        if (!hasKey(tbl, "desktop_notify")) tbl["desktop_notify"] = true;
        if (!hasKey(tbl, "desktop_autostart")) tbl["desktop_autostart"] = true;
        if (!hasKey(tbl, "snapshots_max_workspace_gb"))
            tbl["snapshots_max_workspace_gb"] = std::int64_t(2);
        if (!hasKey(tbl, "snapshots_keep_days")) tbl["snapshots_keep_days"] = std::int64_t(7);
        if (!hasKey(tbl, "approval_mode"))
            tbl["approval_mode"] = approvalModeName(ApprovalMode::Balanced);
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
        ofs << toml::format(tbl) << "\n";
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
    toml::value tbl;
    try {
        tbl = toml::parse(configPath);
    } catch (...) {
    }

    // * Always overwrite with current AppConfig values.
    //   Previously used if(!tbl.contains()) -- that silently discarded UI edits.
    tbl["api_key"] = cfg.apiKey;
    tbl["model"] = cfg.model;
    tbl["base_url"] = cfg.baseUrl;
    tbl["max_tokens"] = std::int64_t(cfg.maxTokens);
    tbl["temperature"] = cfg.temperature;
    // Retired key: the workspace is the launch directory (getWorkspaceDir).
    // Erase it so an old file cannot suggest the key still has an effect.
    eraseKey(tbl, "workspace_path");
    tbl["cpp_compiler_path"] = cfg.cppCompilerPath;
    tbl["python_path"] = cfg.pythonPath;
    tbl["clang_format_path"] = cfg.clangFormatPath;
    tbl["context_window"] = static_cast<std::int64_t>(cfg.contextWindow);
    tbl["reasoning_effort"] = cfg.reasoningEffort;
    tbl["osc_status"] = cfg.oscStatus;
    tbl["subagent_fanout"] = cfg.subagentFanout;
    tbl["subagent_max_parallel"] = std::int64_t(cfg.subagentMaxParallel);
    tbl["desktop_notify"] = cfg.desktopNotify;
    tbl["desktop_autostart"] = cfg.desktopAutostart;
    tbl["snapshots_max_workspace_gb"] = std::int64_t(cfg.snapshotsMaxWorkspaceGb);
    tbl["snapshots_keep_days"] = std::int64_t(cfg.snapshotsKeepDays);
    tbl["approval_mode"] = approvalModeName(cfg.approvalMode);
    // Write the grants as a TOML array; an empty list removes the key so a file
    // that never granted anything stays clean.
    if (cfg.approvalGrants.empty()) {
        eraseKey(tbl, "approval_grants");
    } else {
        toml::array arr;
        for (const auto& g : cfg.approvalGrants)
            arr.push_back(toml::value(g));
        tbl["approval_grants"] = toml::value(std::move(arr));
    }
    // Retired keys: leaving them would look like they still do something.
    eraseKey(tbl, "auto_approve");
    eraseKey(tbl, "readonly_dispatch"); // retired: subagent_fanout took over
    eraseKey(tbl, "tool_strict");
    eraseKey(tbl, "web_tools");
    if (!cfg.themeName.empty()) tbl["theme"] = cfg.themeName;

    std::ofstream ofs(configPath);
    if (!ofs) return false;
    ofs << "# proJV configuration\n\n";
    ofs << toml::format(tbl) << "\n";
    return ofs.good();
}
