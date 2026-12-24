// proJV studio -- microphone capture (design 06, part 3). See studio_audio.h.
#include "studio/studio_audio.h"

#if defined(__APPLE__)
// Not in this release: no CoreAudio, no Info.plist, no signing.
namespace studio {
namespace audio {
bool available() { return false; }
bool start(std::string* err) {
    if (err) *err = "voice input is not available on this platform";
    return false;
}
bool recording() { return false; }
float seconds() { return 0.0f; }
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
#include <mutex>
#include <vector>

namespace studio {
namespace audio {
namespace {

std::mutex g_mutex;
std::vector<int16_t> g_samples;
ma_device g_device;
bool g_inited = false;
bool g_running = false;

void dataCallback(ma_device* dev, void* out, const void* in, ma_uint32 frames) {
    (void)dev;
    (void)out;
    if (!in) return;
    const int16_t* pcm = static_cast<const int16_t*>(in);
    std::lock_guard<std::mutex> lk(g_mutex);
    if (g_samples.size() >= kMaxSamples) return;
    const size_t room = kMaxSamples - g_samples.size();
    const size_t n = std::min<size_t>(room, static_cast<size_t>(frames));
    g_samples.insert(g_samples.end(), pcm, pcm + n);
}

} // namespace

bool available() { return true; }

bool start(std::string* err) {
    if (g_running) return true;
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        g_samples.clear();
    }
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

bool recording() { return g_running; }

float seconds() {
    std::lock_guard<std::mutex> lk(g_mutex);
    return static_cast<float>(g_samples.size()) / static_cast<float>(kSampleRate);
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
    std::vector<int16_t> samples;
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        samples.swap(g_samples);
    }
    if (samples.empty()) {
        if (err) *err = "no audio was captured";
        return false;
    }
    if (samples.size() > kMaxSamples) samples.resize(kMaxSamples);
    if (wavOut) *wavOut = buildWav(samples.data(), samples.size());
    return true;
}

void cancel() {
    if (!g_running && !g_inited) {
        std::lock_guard<std::mutex> lk(g_mutex);
        g_samples.clear();
        return;
    }
    if (g_inited) {
        ma_device_stop(&g_device);
        ma_device_uninit(&g_device);
        g_inited = false;
    }
    g_running = false;
    std::lock_guard<std::mutex> lk(g_mutex);
    g_samples.clear();
}

} // namespace audio
} // namespace studio
#endif
