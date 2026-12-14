// The host-supplied reader for packaged read-only resources (Android assets).
// See asset_reader.h for the contract.
#include "core/context/asset_reader.h"

#include <mutex>
#include <sstream>
#include <utility>

namespace asset_reader {
namespace {

std::mutex g_mutex;
std::function<std::string(const std::string&)> g_reader;

// Copy under the lock, call outside it: the reader is host code (a JNI call on
// Android) and must never run while this module's mutex is held.
std::function<std::string(const std::string&)> snapshot() {
    std::lock_guard<std::mutex> lk(g_mutex);
    return g_reader;
}

} // namespace

void set(std::function<std::string(const std::string&)> reader) {
    std::lock_guard<std::mutex> lk(g_mutex);
    g_reader = std::move(reader);
}

bool active() {
    std::lock_guard<std::mutex> lk(g_mutex);
    return static_cast<bool>(g_reader);
}

std::string read(const std::string& path) {
    auto reader = snapshot();
    if (!reader) return std::string();
    try {
        return reader(path);
    } catch (...) {
        return std::string();
    }
}

std::vector<std::string> list(const std::string& dir) {
    std::string key = dir;
    if (!key.empty() && key.back() != '/') key.push_back('/');
    const std::string text = read(key);
    std::vector<std::string> out;
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!line.empty()) out.push_back(line);
    }
    return out;
}

} // namespace asset_reader
