// studio/design/toolbar.h -- see the header for why this is a function and not a draw call.
#include "studio/design/toolbar.h"

#include <algorithm>

namespace studio::design {

ToolbarRow splitToolbarRow(const layout::Rect& parent, int squareCount, float squareSide,
                           float gap) {
    ToolbarRow out;
    if (squareCount < 1 || parent.w <= 0.0f) return out;
    const int n = squareCount;
    // Everything except the field's share: n-1 squares, n+1 gaps (the ends count, and
    // the field takes one of the n slots).
    const float squares = static_cast<float>(n - 1);
    const float fixed = squares * squareSide + static_cast<float>(n + 1) * gap;
    const float fieldW = std::max(1.0f, parent.w - fixed);
    // The field sits after the first square, so the trailing squares keep their order.
    const float side = std::max(1.0f, std::min(squareSide, parent.h));
    const float y = parent.y + (parent.h - side) * 0.5f; // one centre line, always
    out.fieldIndex = n >= 2 ? 1 : n;
    float x = parent.x + gap;
    for (int i = 0; i < n; ++i) {
        if (i == out.fieldIndex) {
            out.cells.push_back(layout::Rect{x, y, fieldW, side});
            x += fieldW + gap;
            continue;
        }
        out.cells.push_back(layout::Rect{x, y, side, side});
        x += side + gap;
    }
    return out;
}

} // namespace studio::design
