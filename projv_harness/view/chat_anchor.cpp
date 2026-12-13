// Chat anchoring -- see chat_anchor.h for why this is arithmetic and not ImGui.
#include "view/chat_anchor.h"

#include <algorithm>

namespace chat_anchor {

Anchor anchorAt(const std::vector<Row>& rows, float scrollY) {
    if (rows.empty()) return Anchor{-1, 0.0f};
    // The top of the viewport is inside the LAST row whose top is <= scrollY. A binary
    // search, not a scan: the list can be thousands of rows long and this runs per frame.
    const auto it = std::upper_bound(rows.begin(), rows.end(), scrollY,
                                     [](float y, const Row& r) { return y < r.y; });
    int index = static_cast<int>(it - rows.begin()) - 1;
    index = std::clamp(index, 0, static_cast<int>(rows.size()) - 1);
    const float within = std::max(0.0f, scrollY - rows[static_cast<size_t>(index)].y);
    return Anchor{index, within};
}

float scrollFor(const std::vector<Row>& rows, const Anchor& anchor, int prepended) {
    if (rows.empty() || anchor.index < 0) return 0.0f;
    const int index = std::clamp(anchor.index + prepended, 0, static_cast<int>(rows.size()) - 1);
    return rows[static_cast<size_t>(index)].y + anchor.within;
}

} // namespace chat_anchor
