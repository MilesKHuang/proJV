// proJV studio -- microphone capture (design 06, part 3). See studio_audio.h.
#include "studio/studio_audio.h"

#if defined(__APPLE__)
// Not in this release: no CoreAudio, no Info.plist, no signing.
namespace studio {
namespace audio {
bool available() {
    return false;
}
bool start(std::string* err) {
    if (err) *err = "voice input is not available on this platform";
    return false;
}
bool recording() {
    return false;
}
float seconds() {
    return 0.0f;
}
bool stop(std::string*, std::string* err) {
    if (err) *err = "voice input is not available on this platform";
    return false;
}
void cancel() {}
} // namespace audio
} // namespace studio
#else

#define MINIAUDIO_IMPLEMENTATION
#define MA_NO_DECODING
#define MA_NO_ENCODING
#define MA_NO_GENERATION
#define MA_NO_RESOURCE_MANAGER
#define MA_NO_NODE_GRAPH
#define MA_NO_ENGINE
#define MA_NO_JACK
#if defined(_WIN32)
#define MA_NO_DSOUND
#define MA_NO_WINMM
#endif
#include "miniaudio.h"

#include <algorithm>
#include <atomic>
#include <vector>

namespace studio {
namespace audio {
namespace {

// The capture buffer is allocated once per recording (start) at kMaxSamples; the
// audio callback only memcpy's into it and publishes the new length with an atomic
// store. No lock and no allocation run on the device thread: a mutex held by the
// UI thread's seconds() call there would stall the capture and drop samples.
std::vector<int16_t> g_samples;
std::atomic<size_t> g_count{0};
ma_device g_device;
bool g_inited = false;
bool g_running = false;

void dataCallback(ma_device* dev, void* out, const void* in, ma_uint32 frames) {
    (void)dev;
    (void)out;
    if (!in) return;
    const int16_t* pcm = static_cast<const int16_t*>(in);
    const size_t have = g_count.load(std::memory_order_relaxed);
    if (have >= kMaxSamples) return;
    const size_t room = kMaxSamples - have;
    const size_t n = std::min<size_t>(room, static_cast<size_t>(frames));
    std::memcpy(g_samples.data() + have, pcm, n * sizeof(int16_t));
    g_count.store(have + n, std::memory_order_release);
}

} // namespace

bool available() {
    return true;
}

bool start(std::string* err) {
    if (g_running) return true;
    g_count.store(0, std::memory_order_relaxed);
    if (g_samples.size() != kMaxSamples) g_samples.resize(kMaxSamples);
    if (g_inited) {
        ma_device_uninit(&g_device);
        g_inited = false;
    }
    ma_device_config cfg = ma_device_config_init(ma_device_type_capture);
    cfg.capture.format = ma_format_s16;
    cfg.capture.channels = 1;
    cfg.sampleRate = kSampleRate;
    cfg.dataCallback = dataCallback;
    if (ma_device_init(nullptr, &cfg, &g_device) != MA_SUCCESS) {
        if (err) *err = "no microphone available";
        return false;
    }
    g_inited = true;
    if (ma_device_start(&g_device) != MA_SUCCESS) {
        ma_device_uninit(&g_device);
        g_inited = false;
        if (err) *err = "cannot start the microphone";
        return false;
    }
    g_running = true;
    return true;
}

bool recording() {
    return g_running;
}

float seconds() {
    return static_cast<float>(g_count.load(std::memory_order_acquire)) /
           static_cast<float>(kSampleRate);
}

bool stop(std::string* wavOut, std::string* err) {
    if (!g_running) {
        if (err) *err = "not recording";
        return false;
    }
    if (g_inited) {
        ma_device_stop(&g_device);
        ma_device_uninit(&g_device);
        g_inited = false;
    }
    g_running = false;
    // The device is stopped: no callback can run, the count is stable. The WAV
    // copies the samples, then the capture buffer is released.
    const size_t count = std::min<size_t>(g_count.load(std::memory_order_acquire), kMaxSamples);
    if (count > 0 && wavOut) *wavOut = buildWav(g_samples.data(), count);
    std::vector<int16_t>().swap(g_samples);
    g_count.store(0, std::memory_order_relaxed);
    if (count == 0) {
        if (err) *err = "no audio was captured";
        return false;
    }
    return true;
}

void cancel() {
    if (g_inited) {
        ma_device_stop(&g_device);
        ma_device_uninit(&g_device);
        g_inited = false;
    }
    g_running = false;
    std::vector<int16_t>().swap(g_samples);
    g_count.store(0, std::memory_order_relaxed);
}

} // namespace audio
} // namespace studio
#endif
