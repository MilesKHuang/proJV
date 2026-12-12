// Frame bench: count the frames the loop actually delivers, instead of quoting the
// toolkit's 15 ms constant.
//
// Two numbers are worth having and this measures both, in one run, in the real terminal:
//   * busy   -- a frame is requested on every render, which is what the spinner does
//               during a turn (main_tui.cpp SpinnerTicker), so the loop runs flat out;
//   * idle   -- after the busy phase the root is rendered once more with no request, and
//               the count must not move (the TUI draws nothing while nothing happens).
//
//   projv_tui --bench-frames 300 --bench-out bench.txt
//
// Writes three lines (busy frames, busy seconds, busy fps) and exits. A benchmark that
// prints into the terminal would be drawn over by the very frames it is timing.
#pragma once

#include <ftxui/component/animation.hpp>
#include <ftxui/component/component_base.hpp>
#include <ftxui/component/screen_interactive.hpp>

#include <chrono>
#include <cstdio>
#include <functional>
#include <memory>

#ifdef _WIN32
#include <windows.h>
#include <mmsystem.h> // timeBeginPeriod / timeEndPeriod (winmm)
#pragma comment(lib, "winmm.lib")
#endif

namespace tui {

// Raise the system timer to 1 ms for as long as this object lives.
//
// Why this exists: FTXUI asks for the next animation task after 15 ms
// (component/app.cpp:1415), and Windows' default timer resolution is 15.625 ms, so that
// request rounds up to TWO ticks -- 31.25 ms, i.e. 32 fps. Measured with no projv code in
// the loop at all (a probe linking FTXUI alone) and with the TUI itself: both 32 fps. With
// a 1 ms timer the same frames land on one tick: 56.9 fps measured. 66 is FTXUI's
// arithmetic for a 15 ms request with no per-frame overhead; our frame costs 0.5 ms and the
// task queue costs about 1.5 ms, which is the remaining difference.
//
// Not free: a 1 ms timer means the whole system wakes more often. PROJV_NO_HI_RES=1 turns
// it off for a machine on battery, and --bench-low-res measures that case.
class HiResTimer {
  public:
    explicit HiResTimer(bool on) {
#ifdef _WIN32
        if (on) {
            timeBeginPeriod(1);
            on_ = true;
        }
#else
        (void)on;
#endif
    }
    ~HiResTimer() {
#ifdef _WIN32
        if (on_) timeEndPeriod(1);
#endif
    }
    HiResTimer(const HiResTimer&) = delete;
    HiResTimer& operator=(const HiResTimer&) = delete;

  private:
    bool on_ = false;
};

class FrameBench : public ftxui::ComponentBase {
  public:
    FrameBench(ftxui::Component inner, int target, std::string outPath,
               std::function<void()> onDone)
        : inner_(std::move(inner)), target_(target < 2 ? 2 : target),
          outPath_(std::move(outPath)), onDone_(std::move(onDone)) {}

    ftxui::Element OnRender() override {
        if (frames_ == 0) start_ = std::chrono::steady_clock::now();
        ++frames_;
        if (frames_ >= target_) {
            const auto secs = std::chrono::duration<double>(std::chrono::steady_clock::now() -
                                                            start_)
                                  .count();
            if (FILE* f = std::fopen(outPath_.c_str(), "wb")) {
                std::fprintf(f, "frames %d\nseconds %.3f\nfps %.1f\nrender_ms %.3f\n", frames_,
                             secs, secs > 0 ? frames_ / secs : 0.0,
                             frames_ > 0 ? renderMs_ / frames_ : 0.0);
                std::fclose(f);
            }
            if (onDone_) onDone_();
            return inner_->Render();
        }
        // Exactly what a busy turn does: ask for the next animation frame, which FTXUI
        // serves every 15 ms (app.cpp:1415). Without this the loop sleeps after frame 1
        // and the measurement would report the idle rate, not the busy one.
        ftxui::animation::RequestAnimationFrame();
        const auto t0 = std::chrono::steady_clock::now();
        ftxui::Element e = inner_->Render();
        renderMs_ += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() -
                                                             t0)
                         .count();
        return e;
    }

  private:
    ftxui::Component inner_;
    int target_;
    std::string outPath_;
    std::function<void()> onDone_;
    int frames_ = 0;
    double renderMs_ = 0.0;
    std::chrono::steady_clock::time_point start_{};
};

} // namespace tui
