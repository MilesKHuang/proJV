// proJV TUI -- theme manager (ImGui-free ThemeManager).
//
// Rebuilt from legacy ui/theme.cpp. All applyToImGui() calls removed; color
// application now happens in the FTXUI render layer via theme_map::hexToColor.
#pragma once

#include "view/theme_colors.h"

#include <functional>
#include <string>
#include <vector>

class ThemeManager {
  public:
    static ThemeManager& instance();

    void init(const std::string& themeDir, const std::string& preferredName = "");
    const ThemeColors& current() const { return current_; }
    bool switchTo(const std::string& name);
    void applyCustom(const ThemeColors& tc);
    bool exportToFile(const std::string& filename) const;
    const std::vector<std::string>& installedNames() const { return installedNames_; }
    // A theme's colours by name, built-in or from a file. The palette panel's
    // thumbnails need each theme's OWN colours -- painting every card with the active
    // palette would be a picture of one theme repeated N times -- and this is the only
    // way to get them without switching to it first.
    ThemeColors colorsOf(const std::string& name) const;

    // Called whenever the theme changes (by name string).
    std::function<void(const std::string& themeName)> onThemeChanged;

    static const char* builtinName0; // "Obsidian"
    static const char* builtinName1; // "Light"

  private:
    ThemeManager() = default;
    ThemeColors current_;
    std::string themeDir_;
    std::vector<std::string> installedNames_;
    std::vector<ThemeColors> installedThemes_;
    void scanThemeDir();
};
