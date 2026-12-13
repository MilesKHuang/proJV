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
    // The theme as configured: what a save writes, what the editor edits.
    const ThemeColors& current() const { return current_; }
    // What is on screen right now: the same thing, unless a switch is fading. DRAWING
    // reads this one, and only drawing -- reading it to persist a colour is how the
    // editor once saved a mid-blend value.
    const ThemeColors& displayed() const { return displayed_; }
    bool switchTo(const std::string& name);
    // Switch, but blend the colours over `frames` display frames instead of repainting
    // in one. `current()` keeps returning the colours being shown, so every reader --
    // surfaces, text, ImGui style -- moves together; call `tickFade()` once per frame.
    bool animateTo(const std::string& name, int frames);
    // One display frame of the blend. Cheap and idempotent when no fade is running.
    void tickFade();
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
    ThemeColors current_;   // the theme as configured (what a fade heads for)
    ThemeColors displayed_; // what is on screen right now (== current_ unless fading)
    ThemeColors fadeFrom_;
    int fadeLeft_ = 0;
    int fadeFrames_ = 0;
    std::string themeDir_;
    std::vector<std::string> installedNames_;
    std::vector<ThemeColors> installedThemes_;
    void scanThemeDir();
    // Assign current_ from a name, without touching what is displayed and without
    // notifying: the two switch entry points differ only in what they do after it.
    bool load(const std::string& name);
};
