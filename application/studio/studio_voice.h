// proJV studio -- the voice button's rules without the UI (design 06, part 3).
//
// Pure: what may start a recording, what the lock covers, the 120 s ceiling. The
// App and the unit tests read the same functions.
#pragma once

#include "studio/studio_audio.h"

#include <string>

namespace studio {
namespace voice {

enum class State { Idle, Recording, Transcribing };

// Recording / transcribing locks the window: clicks are eaten by the overlay, keys
// by App::handleKey, text selection by the same flag.
inline bool locked(State s) { return s != State::Idle; }

struct Preconditions {
    bool haveRuntime = false;
    bool busy = false;
    bool modalOpen = false;
    bool hasKey = false;
    bool available = true;
};

// "" when a recording may start; otherwise the receipt line to show.
inline std::string startRefusal(const Preconditions& p) {
    if (!p.haveRuntime) return "voice: no pane to record into";
    if (p.busy) return "voice: busy -- finish the current turn first";
    if (p.modalOpen) return "voice: close the dialog first";
    if (!p.hasKey) return "voice: set the API key first (config)";
    if (!p.available) return "voice: voice input is not available on this platform";
    return std::string();
}

// The 120 s ceiling: the poll stops and transcribes when the captured time reaches it.
inline bool autoStop(float seconds) {
    return seconds >= static_cast<float>(audio::kMaxSeconds);
}

// The transcription is appended to the prompt text with one space between (no
// overwrite, no auto-send).
inline std::string joinInput(const std::string& existing, const std::string& text) {
    if (text.empty()) return existing;
    std::string out = existing;
    if (!out.empty() && out.back() != ' ' && out.back() != '\n') out += ' ';
    out += text;
    return out;
}

// A result tagged `resultGen` is applied only while the flow is still Transcribing
// and the generation did not move on (Cancel bumps it: the in-flight answer is
// dropped).
inline bool acceptsResult(State s, unsigned resultGen, unsigned currentGen) {
    return s == State::Transcribing && resultGen == currentGen;
}

} // namespace voice
} // namespace studio
