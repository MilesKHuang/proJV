#include "studio/design/chrome.h"

#include <algorithm>

namespace studio::chrome {
namespace {
float safe(float v, float fallback) {
    return v > 0.0f ? v : fallback;
}

// A panel may never take so much that the reading column disappears: the cap is
// the smallest of "its share", "the window minus room for the chat". A window too
// small for the floor loses the floor, not the chat.
float roomFor(float contentW, float share, float factor) {
    const float reserved = 240.0f * safe(factor, 1.0f);
    return std::min(contentW * share, std::max(0.0f, contentW - reserved));
}
} // namespace

float clampFrac(float value, float lo, float hi) {
    if (hi < lo) hi = lo;
    return std::max(lo, std::min(value, hi));
}

float clampPx(float value, float lo, float hi) {
    if (hi < lo) hi = lo;
    return std::max(lo, std::min(value, hi));
}

float leftWidth(bool open, float contentW, float frac, float factor) {
    if (!open) return 0.0f;
    const float w = safe(contentW, 1.0f);
    const float lo = kLeftMinPx * safe(factor, 1.0f);
    const float hi = roomFor(w, kLeftMaxFrac, factor);
    if (hi < lo) return hi; // the window is smaller than the floor: the chat wins
    return clampPx(clampFrac(frac, 0.0f, 1.0f) * w, lo, hi);
}

float dockWidth(bool open, float px, float contentW, float factor) {
    if (!open) return 0.0f;
    const float w = safe(contentW, 1.0f);
    const float lo = kDockMinPx * safe(factor, 1.0f);
    const float hi = roomFor(w, kDockMaxFrac, factor);
    if (hi < lo) return hi;
    return clampPx(safe(px, lo), lo, hi);
}

float sessionsHeight(float leftH, float frac, float rowH, float factor) {
    const float h = safe(leftH, 0.0f);
    if (h <= 0.0f) return 0.0f;
    const float lo = kSessionsMinRows * safe(rowH, 1.0f);
    const float hi = h * kSessionsMaxFrac;
    if (hi < lo) return hi;
    return clampPx(clampFrac(frac, 0.0f, 1.0f) * h, lo, hi);
}

float dragLeftWidth(float frac, float dxPx, float contentW, float factor) {
    const float w = safe(contentW, 1.0f);
    const float lo = (kLeftMinPx * safe(factor, 1.0f)) / w;
    const float hi = roomFor(w, kLeftMaxFrac, factor) / w;
    return clampFrac(frac + dxPx / w, lo, hi);
}

float dragDockWidth(float px, float dxPx, float contentW, float factor) {
    // The handle is on the dock's LEFT edge: dragging left makes the dock wider.
    const float w = safe(contentW, 1.0f);
    const float lo = kDockMinPx * safe(factor, 1.0f);
    return clampPx(px - dxPx, lo, roomFor(w, kDockMaxFrac, factor));
}

float dragSessionsShare(float frac, float dyPx, float leftH, float rowH, float factor) {
    const float h = safe(leftH, 1.0f);
    const float lo = (kSessionsMinRows * safe(rowH, 1.0f)) / h;
    return clampFrac(frac + dyPx / h, lo, kSessionsMaxFrac);
}

Split composerSplit(const layout::Rect& box, float barH, float pad) {
    const float inner = std::max(1.0f, box.w - 2.0f * pad);
    const float avail = std::max(0.0f, box.h - 2.0f * pad);
    const float gap = pad * 0.5f;
    const float barWanted = std::max(0.0f, barH);
    // The text rect is the element that must not be taken away, so the bar yields
    // first: a band too short for both keeps one typing row and gives the bar the
    // little that is left (a window dragged small must stay typeable).
    float textH = avail - barWanted - gap;
    if (textH < barWanted) textH = std::min(avail, barWanted);
    // The field is never zero-height: a rect of no height is a composer that cannot
    // be clicked into, which is worse than a band that is one pixel too tall.
    textH = std::max(1.0f, textH);
    const float barH_eff = std::max(0.0f, avail - gap - textH);
    Split out;
    out.bar = layout::Rect{box.x + pad, box.y + pad, inner, barH_eff};
    out.text = layout::Rect{box.x + pad, out.bar.bottom() + (barH_eff > 0.0f ? gap : 0.0f), inner,
                            textH};
    return out;
}

} // namespace studio::chrome
