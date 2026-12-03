// studio/design/chrome.h -- the three sizes of the window chrome the user can drag.
//
// Split out of computeFrame for one reason: ImGui is not linked into the test
// binary, so geometry that lives inside a draw function cannot be pinned. These
// are pure arithmetic on floats: the read path (computeFrame) and the drag path
// (the invisible handles) call the SAME functions, so the limits a drag stops at
// are the limits a resize respects (design 08.7 §4).
#pragma once

namespace studio::chrome {

// Defaults, one per draggable size.
constexpr float kLeftDefaultFrac = 0.26f;
constexpr float kDockDefaultPx = 0.0f; // 0 means "follow the design tokens"
// 0 means "as tall as its content": the panel is content-sized until the user
// drags it, and only then does a share take over.
constexpr float kSessionsDefaultFrac = 0.0f;

// Limits. The left column must not eat the reading measure, the dock must not
// thin out into a caption strip, and the sessions list must not push the file
// tree off the screen.
constexpr float kLeftMinPx = 340.0f;
constexpr float kLeftMaxFrac = 0.40f;
constexpr float kDockMinPx = 220.0f;
constexpr float kDockMaxFrac = 0.50f;
constexpr float kSessionsMinRows = 4.0f;
constexpr float kSessionsMaxFrac = 0.45f;

float clampFrac(float value, float lo, float hi);
float clampPx(float value, float lo, float hi);

// The left column: `frac` of the content width, floored at kLeftMinPx (scaled by
// the DPI factor) and capped at kLeftMaxFrac of it.
float leftWidth(bool open, float contentW, float frac, float factor);

// The dock, in pixels: its width, floored at kDockMinPx*factor and capped at
// kDockMaxFrac of the content width.
float dockWidth(bool open, float px, float contentW, float factor);

// Sessions / files: `frac` of the left column's height, floored at a few rows so
// the panel always shows its headline, capped so the tree keeps most of it.
float sessionsHeight(float leftH, float frac, float rowH, float factor);

// The three drag handlers: current value + mouse delta -> next value, already
// clamped. A drag that hits a limit stops exactly where a resize would.
float dragLeftWidth(float frac, float dxPx, float contentW, float factor);
float dragDockWidth(float px, float dxPx, float contentW, float factor);
float dragSessionsShare(float frac, float dyPx, float leftH, float rowH, float factor);

} // namespace studio::chrome
