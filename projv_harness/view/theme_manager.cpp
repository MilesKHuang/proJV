// proJV TUI -- theme manager implementation.
#include "view/theme_manager.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace fs = std::filesystem;

const char* ThemeManager::builtinName0 = "Obsidian";
const char* ThemeManager::builtinName1 = "Light";

namespace {

// "#rrggbb" (or "#rgb"), blended channel by channel. sRGB is fine for a 0.4 s ramp:
// a linear-light blend changes the intermediate hue of a mid-grey and nobody wants
// their theme switch to go through mauve.
std::string blendHex(const std::string& a, const std::string& b, float t) {
    auto nib = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    auto rgb = [&nib](const std::string& s, int out[3]) -> bool {
        const size_t off = (!s.empty() && s[0] == '#') ? 1 : 0;
        const size_t n = s.size() - off;
        const char* p = s.c_str() + off;
        if (n >= 6) {
            for (int i = 0; i < 3; ++i) {
                const int hi = nib(p[i * 2]), lo = nib(p[i * 2 + 1]);
                if (hi < 0 || lo < 0) return false;
                out[i] = hi * 16 + lo;
            }
            return true;
        }
        if (n >= 3) {
            for (int i = 0; i < 3; ++i) {
                const int v = nib(p[i]);
                if (v < 0) return false;
                out[i] = v * 17;
            }
            return true;
        }
        return false;
    };
    int ca[3], cb[3];
    if (!rgb(a, ca) || !rgb(b, cb)) return t < 0.5f ? a : b;
    char buf[16];
    std::snprintf(buf, sizeof buf, "#%02x%02x%02x",
                  static_cast<int>(ca[0] + (cb[0] - ca[0]) * t + 0.5f),
                  static_cast<int>(ca[1] + (cb[1] - ca[1]) * t + 0.5f),
                  static_cast<int>(ca[2] + (cb[2] - ca[2]) * t + 0.5f));
    return std::string(buf);
}

} // namespace

ThemeManager& ThemeManager::instance() {
    static ThemeManager mgr;
    return mgr;
}

void ThemeManager::init(const std::string& themeDir, const std::string& preferredName) {
    current_ = ThemeColors::obsidian();
    displayed_ = current_;
    themeDir_ = themeDir;
    std::error_code ec;
    fs::create_directories(themeDir_, ec);
    if (ec) themeDir_.clear();
    if (!themeDir_.empty()) scanThemeDir();

    // If the user specified a theme in config.toml, try it first.
    if (!preferredName.empty()) {
        if (switchTo(preferredName)) return;

        std::string guessPath = themeDir_ + "/" + preferredName;
        if (preferredName.find(".json") == std::string::npos) guessPath += ".json";
        std::ifstream f(guessPath);
        if (f) {
            std::stringstream ss;
            ss << f.rdbuf();
            auto tc = ThemeColors::fromJson(ss.str());
            current_ = tc;
            installedNames_.push_back(tc.name);
            installedThemes_.push_back(tc);
            return;
        }
    }

    if (!installedThemes_.empty()) current_ = installedThemes_[0];
    displayed_ = current_; // init() is not animated: the window opens on a theme
}

ThemeColors ThemeManager::colorsOf(const std::string& name) const {
    if (name == builtinName0) return ThemeColors::obsidian();
    if (name == builtinName1) return ThemeColors::light();
    for (size_t i = 0; i < installedNames_.size(); ++i) {
        if (installedNames_[i] == name) return installedThemes_[i];
    }
    return current_;
}

bool ThemeManager::animateTo(const std::string& name, int frames) {
    const ThemeColors from = displayed_;
    if (!load(name)) return false;
    // The choice is made and announced now (that is what persists it); only what is
    // DRAWN lags, by `frames` display frames.
    if (onThemeChanged) onThemeChanged(name);
    fadeFrom_ = from;
    fadeFrames_ = frames > 0 ? frames : 1;
    fadeLeft_ = fadeFrames_;
    displayed_ = from; // the blend starts where the window already is
    return true;
}

void ThemeManager::tickFade() {
    if (fadeLeft_ <= 0) {
        displayed_ = current_;
        return;
    }
    --fadeLeft_;
    const float t = 1.0f - static_cast<float>(fadeLeft_) / static_cast<float>(fadeFrames_);
    if (t >= 1.0f) {
        // Land exactly on the target rather than on a re-formatted blend of it: the
        // hex strings a theme file carries are the truth, and "#FFFFFF" != "#ffffff".
        displayed_ = current_;
        return;
    }
    displayed_ = current_;
    for (const ThemeColorField& f : themeColorFields())
        displayed_.*(f.member) = blendHex(fadeFrom_.*(f.member), current_.*(f.member), t);
}

bool ThemeManager::load(const std::string& name) {
    if (name == builtinName0) {
        current_ = ThemeColors::obsidian();
        return true;
    }
    if (name == builtinName1) {
        current_ = ThemeColors::light();
        return true;
    }
    for (size_t i = 0; i < installedNames_.size(); ++i) {
        if (installedNames_[i] == name) {
            current_ = installedThemes_[i];
            return true;
        }
    }
    return false;
}

bool ThemeManager::switchTo(const std::string& name) {
    if (!load(name)) return false;
    // Instant means instant: what is displayed becomes the new theme on this call, so a
    // front-end that never ticks a fade (the TUI draws on demand) is never stale.
    displayed_ = current_;
    fadeLeft_ = 0;
    if (onThemeChanged) onThemeChanged(name);
    return true;
}

void ThemeManager::applyCustom(const ThemeColors& tc) {
    current_ = tc;
    // An edit is applied at once; only a theme SWITCH is animated. A fade left running
    // here would draw the old colours for a dozen frames after the user moved a slider,
    // which reads as "the edit did nothing".
    fadeLeft_ = 0;
    displayed_ = current_;
    if (onThemeChanged) onThemeChanged(current_.name);
}

bool ThemeManager::exportToFile(const std::string& filename) const {
    if (themeDir_.empty()) return false;
    std::string path = themeDir_ + "/" + filename;
    if (filename.find(".json") == std::string::npos) path += ".json";
    std::ofstream ofs(path);
    if (!ofs) return false;
    ofs << current_.toJson();
    return ofs.good();
}

void ThemeManager::scanThemeDir() {
    installedNames_.clear();
    installedThemes_.clear();
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(themeDir_, ec)) {
        if (ec) {
            ec.clear();
            continue;
        }
        if (entry.path().extension() != ".json") continue;
        std::ifstream f(entry.path());
        if (!f) continue;
        std::stringstream ss;
        ss << f.rdbuf();
        std::string json = ss.str();
        if (json.empty()) continue;
        auto tc = ThemeColors::fromJson(json);
        installedNames_.push_back(tc.name);
        installedThemes_.push_back(std::move(tc));
    }
}
