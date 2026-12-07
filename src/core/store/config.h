#pragma once
#include "client/models.h"
#include <string>

// The configuration file: parse, save the key, save the form. Paths live in
// platform/app/paths.h -- they are not configuration and every tool needs them.
bool loadTomlConfig(AppConfig& cfg, const std::string& path = "");
bool saveApiKey(const std::string& key);
bool saveConfig(const AppConfig& cfg);
