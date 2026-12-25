// studio/design/chrome.h -- the three sizes of the window chrome the user can drag.
//
// Split out of computeFrame for one reason: ImGui is not linked into the test
// binary, so geometry that lives inside a draw function cannot be pinned. These
// are pure arithmetic on floats: the read path (computeFrame) and the drag path
// (the invisible handles) call the SAME functions, so the limits a drag stops at
// are the limits a resize respects (design 08.7 section 4).
#pragma once

#include "studio/design/layout.h"

namespace studio::chrome {

// Defaults, one per draggable size.
constexpr float kLeftDefaultFrac = 0.26f;
constexpr float kDockDefaultPx = 0.0f; // 0 means "follow the design tokens"

// Limits. The left column must not eat the reading measure and the dock must not
// thin out into a caption strip.
constexpr float kLeftMinPx = 340.0f;
constexpr float kLeftMaxFrac = 0.40f;
constexpr float kDockMinPx = 220.0f;
constexpr float kDockMaxFrac = 0.50f;

float clampFrac(float value, float lo, float hi);
float clampPx(float value, float lo, float hi);

// The left column: `frac` of the content width, floored at kLeftMinPx (scaled by
// the DPI factor) and capped at kLeftMaxFrac of it.
float leftWidth(bool open, float contentW, float frac, float factor);

// The dock, in pixels: its width, floored at kDockMinPx*factor and capped at
// kDockMaxFrac of the content width.
float dockWidth(bool open, float px, float contentW, float factor);

// The two drag handlers that are left: current value + mouse delta -> next value,
// already clamped. A drag that hits a limit stops exactly where a resize would.
// (Sessions and Files are tabs of one card now, so the vertical splitter -- and the
// sessionsHeight / dragSessionsShare pair that went with it -- is gone.)
float dragLeftWidth(float frac, float dxPx, float contentW, float factor);
float dragDockWidth(float px, float dxPx, float contentW, float factor);

// ---- the composer's two rects (design 03, section 5.4) --------------------
// The composer is a BAR (role capsule, model capsule, insert, wish, the pills) and
// a TEXT field under it. The two rects never overlap, and the bar is never painted
// inside the text: that is the one rule this design calls out as the easiest to get
// wrong, because a capsule drawn over the field looks fine in a screenshot and then
// eats the click that was meant to put the caret between two words.
//
// Pure arithmetic so the unit test can assert it for a range of window sizes,
// rather than a human eyeballing a screenshot.
struct Split {
    layout::Rect bar;
    layout::Rect text;
};

// `box` is the composer band, `barH` the height of one control row, `pad` the
// inset between the band's edge and both rects. A band too short for both keeps a
// one-row text rect and gives the bar whatever is left (a window being dragged
// small must still be typeable).
Split composerSplit(const layout::Rect& box, float barH, float pad);

} // namespace studio::chrome
