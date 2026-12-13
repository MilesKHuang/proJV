// studio/design/toolbar.h -- a row of fixed squares and one growing field.
//
// This exists because the Files toolbar was wrong three times, and each time the fault
// was arithmetic written at the draw call: a controlH box for the field next to
// iconSize+padding boxes for the icons (two centre lines), an inset applied to one end
// only (unequal margins), a gap that counted the glyph's own inset twice. None of that
// is complicated -- it is four rects -- which is exactly why it should be computed once,
// in a function a test can hold.
//
// The rule, as stated: one row, `n` fixed squares, the field in the middle takes
// whatever is left, everything on the same centre line, one gap between neighbours and
// the same margin at both ends.
#pragma once

#include "studio/design/layout.h"

#include <vector>

namespace studio::design {

// `parent` is the ROW's own band: one cell tall, already inset by the caller's margin.
// Passing a taller box is the caller's bug -- the cells are centred on the parent's
// middle, so a whole panel body puts the row in the middle of the panel (that happened,
// and the empty band above the toolbar is what a reader sees). `squares`
// is how many fixed cells there are; the growing field sits between the first and the
// rest, so `squares >= 1` and the field is cell index 1 when squares >= 2.
struct ToolbarRow {
    std::vector<layout::Rect> cells; // squares[0], field, squares[1..]
    int fieldIndex = 0;              // which entry grows
};

// Split `parent` into squares + one field. `squareSide` is the fixed cell height and
// width; `gap` is used between neighbours AND at both ends. If the row is too narrow for
// the squares and gaps, the field is clamped to 1 px and the squares keep their size --
// a control never shrinks below its token.
ToolbarRow splitToolbarRow(const layout::Rect& parent, int squareCount, float squareSide,
                           float gap);

} // namespace studio::design
