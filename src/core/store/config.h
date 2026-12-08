#pragma once
#include "client/models.h"
#include <string>

// The configuration file: parse, save the key, save the form. Paths live in
// platform/app/paths.h -- they are not configuration and every tool needs them.
bool loadTomlConfig(AppConfig& cfg, const std::string& path = "");
bool saveApiKey(const std::string& key);
// path: empty = cfg.configPath (set by the last load), empty again = getConfigPath().
bool saveConfig(const AppConfig& cfg, const std::string& path = "");

// Copy every editable field of src onto dst, and nothing else -- the one place
// that knows which fields F2 may change. F2 dialogs edit a copy of AppConfig and
// hand it to SessionRuntime::saveFullConfig(), which calls this; a field that is
// missing here is silently dropped between the dialog and config.toml.
//
// Deliberately not copied: configPath (derived from where the file was loaded),
// loaded / loadError (session state, not configuration). modelPrices IS copied:
// the caller's copy comes from the live config, so the price table survives.
void applyEditableConfig(AppConfig& dst, const AppConfig& src);
