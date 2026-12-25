// Chat anchoring: the arithmetic behind the studio's waterfall, with no ImGui in it.
//
// The studio's chat used to scroll with ImGui's own child scroll. That cannot work for a
// waterfall: BeginChild fixes the clip rect and the scroll offset at the START of the frame,
// so content inserted ABOVE lands one frame late and the view jumps (or blinks when the
// offset is corrected after the fact).
//
// The chat area is therefore drawn with our own offset: every row has a content-space Y and
// height, we draw the rows that intersect the viewport, and a wheel turn moves the offset.
// Loading an older page is then pure arithmetic:
//
//   anchor  = the row at the top of the viewport, and how far into it the viewport starts
//   prepend = insert rows above, keeping the SAME anchor on screen
//
// `anchorAt` reads the anchor before the insert, `scrollFor` answers the offset after it, and
// the two together are the invariant this file exists to prove: the anchor does not move.
#pragma once

#include <vector>

namespace chat_anchor {

// One row in content space, as the chat will draw it. `y` is the top of the row measured
// from the first row ever loaded; `h` is its height at the width it was measured at.
struct Row {
    float y = 0.0f;
    float h = 0.0f;
};

// What the reader is looking at: which row starts the viewport, and the pixel inside it.
struct Anchor {
    int index = 0;       // -1 = the list was empty
    float within = 0.0f; // 0 .. row.h
};

// The row at `scrollY`, clamped into the list. Empty list -> index -1.
Anchor anchorAt(const std::vector<Row>& rows, float scrollY);

// The offset that puts `anchor` back where it was, in a list that may have grown above it.
// `prepended` is how many rows were inserted in front; the anchor's index shifts by that.
float scrollFor(const std::vector<Row>& rows, const Anchor& anchor, int prepended);

} // namespace chat_anchor
