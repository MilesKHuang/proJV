// proJV studio -- microphone capture for the voice button (design 06, part 3).
//
// One recording at a time, 16 kHz mono 16-bit PCM in memory (never on disk); stop()
// builds the WAV the ASR endpoint takes and drops the samples. Windows captures via
// WASAPI (miniaudio); Linux ALSA/PulseAudio best effort; macOS is a stub (not
// available in this release).
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>

namespace studio {
namespace audio {

inline constexpr int kSampleRate = 16000;
inline constexpr int kMaxSeconds = 120;
inline constexpr size_t kMaxSamples = static_cast<size_t>(kSampleRate) * kMaxSeconds;
inline constexpr size_t kMaxWavBytes = 8ull * 1024 * 1024;

// Is capture implemented on this platform/build? (macOS: false)
bool available();

// Opens the default capture device at 16 kHz mono s16 and starts collecting.
// False + a readable reason when there is no microphone / it cannot be opened.
bool start(std::string* err);

bool recording();
// Seconds captured so far (0 when not recording).
float seconds();

// Stops, truncates to kMaxSamples (120.0 s) and builds a WAV (44-byte header +
// PCM). False + err when nothing was captured. The buffer is freed either way.
bool stop(std::string* wavOut, std::string* err);

// Stop and drop the samples (cancel).
void cancel();

// Pure: a 16 kHz mono 16-bit PCM WAV from at most kMaxSamples samples. In the header
// so the unit tests pin the bytes without pulling miniaudio into the test binary.
inline std::string buildWav(const int16_t* samples, size_t count) {
    if (count > kMaxSamples) count = kMaxSamples;
    const uint32_t dataBytes = static_cast<uint32_t>(count * 2u);
    const uint32_t riffSize = 36u + dataBytes;
    const uint32_t sampleRate = static_cast<uint32_t>(kSampleRate);
    const uint16_t channels = 1;
    const uint16_t bits = 16;
    const uint32_t byteRate = sampleRate * channels * bits / 8u;
    const uint16_t blockAlign = static_cast<uint16_t>(channels * bits / 8u);
    std::string out;
    out.resize(44u + dataBytes);
    unsigned char* p = reinterpret_cast<unsigned char*>(&out[0]);
    auto put32 = [&p](uint32_t v) {
        p[0] = static_cast<unsigned char>(v & 0xFF);
        p[1] = static_cast<unsigned char>((v >> 8) & 0xFF);
        p[2] = static_cast<unsigned char>((v >> 16) & 0xFF);
        p[3] = static_cast<unsigned char>((v >> 24) & 0xFF);
        p += 4;
    };
    auto put16 = [&p](uint16_t v) {
        p[0] = static_cast<unsigned char>(v & 0xFF);
        p[1] = static_cast<unsigned char>((v >> 8) & 0xFF);
        p += 2;
    };
    std::memcpy(p, "RIFF", 4);
    p += 4;
    put32(riffSize);
    std::memcpy(p, "WAVE", 4);
    p += 4;
    std::memcpy(p, "fmt ", 4);
    p += 4;
    put32(16u); // PCM fmt chunk size
    put16(1u);  // PCM
    put16(channels);
    put32(sampleRate);
    put32(byteRate);
    put16(blockAlign);
    put16(bits);
    std::memcpy(p, "data", 4);
    p += 4;
    put32(dataBytes);
    if (dataBytes > 0) std::memcpy(p, samples, dataBytes);
    return out;
}

} // namespace audio
} // namespace studio
