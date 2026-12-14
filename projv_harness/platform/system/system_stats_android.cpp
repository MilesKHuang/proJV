// proJV -- ISystemStats, Android half (see isystem_stats.h).
//
// Android is a sandbox: since Android 8 an app can read only its own
// /proc/self entries, and the per-session numbers this interface reports are
// about CHILD processes (background tasks, MCP servers, tool children) that an
// app on Android does not have -- there is no process runner at all (see
// platform/process/system_util_android.cpp).
//
// So every sample is honestly unknown: valid == false, with the reason attached.
// The contract in isystem_stats.h is explicit that what cannot be measured stays
// unknown and prints "-" -- never a fabricated 0. This file keeps that contract
// rather than inventing numbers from a counter it cannot trust.
#include "platform/system/isystem_stats.h"

#if defined(__ANDROID__)

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

namespace {

long long monotonicMs() {
    using namespace std::chrono;
    return static_cast<long long>(
        duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

} // namespace

class SystemStatsAndroid final : public ISystemStats {
  public:
    ~SystemStatsAndroid() override { stop(); }

    void start(int procIntervalMs, int gpuIntervalMs) override {
        std::lock_guard<std::mutex> lk(mutex_);
        if (running_) return;
        procMs_ = procIntervalMs > 100 ? procIntervalMs : 100;
        gpuMs_ = gpuIntervalMs > 200 ? gpuIntervalMs : 200;
        running_ = true;
        thread_ = std::thread([this] { loop(); });
    }

    void stop() override {
        {
            std::lock_guard<std::mutex> lk(mutex_);
            if (!running_) return;
            running_ = false;
        }
        wake_.notify_all();
        if (thread_.joinable()) thread_.join(); // joined, never detached
    }

    void setTracked(const std::vector<TrackedGroup>& groups) override {
        std::lock_guard<std::mutex> lk(mutex_);
        tracked_ = groups;
    }

    StatsSnapshot snapshot() const override {
        std::lock_guard<std::mutex> lk(mutex_);
        StatsSnapshot out;
        out.atMonotonicMs = atMs_;
        for (const auto& group : tracked_) {
            out.keys.push_back(group.key);
            GroupSample sample;
            sample.cpuValid = false;
            sample.memValid = false;
            sample.gpu.valid = false;
            sample.gpu.reason = reason_;
            out.groups.push_back(std::move(sample));
        }
        return out;
    }

  private:
    void loop() {
        while (true) {
            std::unique_lock<std::mutex> lk(mutex_);
            if (wake_.wait_for(lk, std::chrono::milliseconds(200), [this] { return !running_; }))
                return;
            const long long now = monotonicMs();
            const bool doProc =
                procMs_ <= 0 || (now - atMs_ >= procMs_) || atMs_ == 0;
            if (doProc) atMs_ = now;
        }
    }

    mutable std::mutex mutex_;
    std::condition_variable wake_;
    std::thread thread_;
    bool running_ = false;
    int procMs_ = 1000;
    int gpuMs_ = 3000;
    long long atMs_ = 0;
    std::vector<TrackedGroup> tracked_;
    std::string reason_ = "process sampling is not available to an app sandbox on Android";
};

ISystemStats* CreateSystemStats() {
    return new SystemStatsAndroid();
}

#endif // __ANDROID__
