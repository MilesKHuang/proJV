// Shared by the translation units squad_runner was split into: a definition
// used from more than one of them cannot stay file-local.
#pragma once

#include "core/agent/squad_runner.h"
#include "core/agent/squad_text.h"
#include "core/agent/sub_agent.h"
#include "core/store/config.h"
#include "json.hpp"
#include "common/debug_log.h"
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <thread>
#include "platform/app/paths.h"
namespace fs = std::filesystem;

void appendSkillMetric(const std::string& agent, const std::string& verb, int iters, size_t resultLen, bool wasReport);

// The file-local helpers, verbatim from the single-file version. Each TU gets
// its own copy: `static` is what they were, and the declarations above match.

static std::vector<std::string> strArr(const nlohmann::json& j, const char* key) {
    std::vector<std::string> out;
    if (j.contains(key) && j[key].is_array())
        for (const auto& v : j[key])
            if (v.is_string()) out.push_back(v.get<std::string>());
    return out;
}

static std::string toLower(std::string s) {
    for (auto& c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// True when `v` is one of the allowed literals. Reports the legal set on miss.
static bool checkEnum(const std::string& key, const std::string& v,
               std::initializer_list<const char*> allowed, std::string& err) {
    for (const char* a : allowed)
        if (v == a) return true;
    std::string list;
    for (const char* a : allowed) {
        if (!list.empty()) list += " | ";
        list += std::string("\"") + a + "\"";
    }
    err = "invalid '" + key + "' value \"" + v + "\" (allowed: " + list + ")";
    return false;
}

static size_t editDistance(const std::string& a, const std::string& b) {
    const size_t n = a.size(), m = b.size();
    std::vector<size_t> prev(m + 1), cur(m + 1);
    for (size_t j = 0; j <= m; ++j)
        prev[j] = j;
    for (size_t i = 1; i <= n; ++i) {
        cur[0] = i;
        for (size_t j = 1; j <= m; ++j) {
            const size_t cost = (a[i - 1] == b[j - 1]) ? 0 : 1;
            cur[j] = std::min({prev[j] + 1, cur[j - 1] + 1, prev[j - 1] + cost});
        }
        prev = cur;
    }
    return prev[m];
}

// Unknown keys are noisy bugs, not fatal ones: report them, keep running.
static void warnUnknownKeys(const nlohmann::json& j, const std::vector<std::string>& known,
                     const std::string& prefix, std::vector<std::string>& warnings) {
    if (!j.is_object()) return;
    for (auto it = j.begin(); it != j.end(); ++it) {
        const std::string key = it.key();
        bool ok = false;
        std::string best;
        size_t bestDist = std::string::npos;
        for (const auto& k : known) {
            if (k == key) {
                ok = true;
                break;
            }
            const size_t d = editDistance(toLower(key), toLower(k));
            if (d < bestDist) {
                bestDist = d;
                best = k;
            }
        }
        if (ok) continue;
        std::string msg = "unknown key '" + prefix + key + "'";
        if (bestDist <= 3) msg += " (did you mean '" + prefix + best + "'?)";
        warnings.push_back(msg);
    }
}


// Defined in squad_runner.cpp (they are tiny wrappers over squad_text); external
// linkage, so a declaration is all the runner half needs.
bool isTrivialDeliverableImpl(const std::string& s);
std::string firstLineImpl(const std::string& s);
