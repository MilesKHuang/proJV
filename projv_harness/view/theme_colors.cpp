// proJV TUI -- theme color model implementation.
#include "view/theme_colors.h"

#include "json.hpp"

#include <string>
#include <vector>

namespace {

// Assign a hex value to every field via the shared field list.
void setAll(ThemeColors& tc, const std::vector<std::string>& values) {
    const auto& fields = themeColorFields();
    for (size_t i = 0; i < fields.size() && i < values.size(); ++i) {
        tc.*fields[i].member = values[i];
    }
}

} // namespace

const std::vector<ThemeColorField>& themeColorFields() {
    static const std::vector<ThemeColorField> fields = {
#define X(n) {#n, &ThemeColors::n},
        PROJV_THEME_FIELDS(X)
#undef X
    };
    return fields;
}

std::string ThemeColors::toJson() const {
    nlohmann::json j;
    j["name"] = name;
    j["author"] = author;
    j["version"] = version;
    nlohmann::json& c = j["colors"];
    for (const auto& f : themeColorFields()) {
        c[f.name] = this->*f.member;
    }
    return j.dump(2);
}

ThemeColors ThemeColors::fromJson(const std::string& json) {
    ThemeColors tc = obsidian();
    try {
        nlohmann::json j = nlohmann::json::parse(json);
        if (j.contains("name") && j["name"].is_string()) tc.name = j["name"].get<std::string>();
        if (j.contains("author") && j["author"].is_string())
            tc.author = j["author"].get<std::string>();
        if (j.contains("version") && j["version"].is_string())
            tc.version = j["version"].get<std::string>();
        if (j.contains("colors") && j["colors"].is_object()) {
            auto& c = j["colors"];
            for (const auto& f : themeColorFields()) {
                if (c.contains(f.name) && c[f.name].is_string()) {
                    tc.*f.member = c[f.name].get<std::string>();
                }
            }
        }
    } catch (...) {
    }
    return tc;
}

ThemeColors ThemeColors::obsidian() {
    ThemeColors tc; // field order matches PROJV_THEME_FIELDS
    setAll(tc, {
                   "#0E0F14", "#15161D", "#1B1D26", "#E9EAF2", "#8A8EA6", "#1F2130", "#15161D",
                   "#333648", "#1B1D26", "#252838", "#2F3346", "#121319", "#2E3242", "#2E3242",
                   "#181A22", "#1B1D26", "#252838", "#2F3346", "#1E2433", "#14161C", "#111319",
                   "#171922", "#262236", "#B79CFF", "#171922", "#B9BECF", "#171426", "#3A3457",
                   "#A9A0D8", "#1C1A2E", "#B6AFE0", "#8A8EA6", "#8B7BFF", "#4FC7A8", "#D9A441",
                   "#E0576E", "#8A8EA6", "#8B7BFF", "#B9BECF", "#B9BECF", "#D9A441", "#D9A441",
                   "#E0576E", "#C2C24E", "#4FC7A8", "#B9BECF", "#D9A441", "#D9A441", "#E0576E",
                   "#6FA8D8", "#8A8EA6", "#D9A441", "#B9BECF", "#4FC7A8", "#D9A441", "#8A8EA6",
                   "#5A5E70", "#E0576E", "#8A8EA6", "#C3B2FF", "#A28DFF", "#8B7BFF", "#C3B2FF",
                   "#5FD3C0", "#E0B87A", "#6FA8D8", "#4E86B8", "#8B7BFF", "#2E3242", "#171922",
                   "#A6ABC0", "#3A3457", "#1B1D26", "#1B1D26",
               });
    return tc;
}

ThemeColors ThemeColors::light() {
    ThemeColors tc;
    tc.name = "Light";
    // Light statusTokenInfo/ModelName/TokenCount/MsgCount/ToolCount were not
    // recoverable from the deleted source (tool redaction); inferred from the
    // light grayscale palette. Cosmetic only.
    setAll(tc, {
                   "#FAF8F4", "#EDEAE3", "#FFFFFF", "#1A1A1F", "#66666F", "#E4E0D7", "#EDEAE3",
                   "#B8B3A8", "#F2EFE8", "#E7E3DA", "#D8D3C7", "#F6F3EC", "#C9C4B8", "#C9C4B8",
                   "#FFFFFF", "#F2EFE8", "#E7E3DA", "#D8D3C7", "#E4E9F7", "#FFFFFF", "#F1EEE7",
                   "#F8F5EE", "#EFE6F2", "#2F3E9E", "#F4F1EA", "#3A3833", "#EDEDF7", "#B4B0DA",
                   "#3B3A8C", "#F5F5FB", "#454382", "#66666F", "#2F3E9E", "#1B7A5A", "#9A6A12",
                   "#B03028", "#66666F", "#2F3E9E", "#3A3833", "#3A3833", "#8A6410", "#9A6A12",
                   "#B03028", "#6E6A16", "#1B7A5A", "#3A3833", "#9A6A12", "#9A6A12", "#B03028",
                   "#27568C", "#66666F", "#8A6410", "#3A3833", "#1B7A5A", "#9A6A12", "#66666F",
                   "#A6A29A", "#B03028", "#66666F", "#26327E", "#2F3E9E", "#1B7A5A", "#26327E",
                   "#1B7A5A", "#8A4A12", "#27568C", "#1B4270", "#1B7A5A", "#D8D3C7", "#F2EEE4",
                   "#4A4843", "#B8B3A8", "#F2EFE8", "#F2EFE8",
               });
    return tc;
}
