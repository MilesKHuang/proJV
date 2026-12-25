// proJV studio -- the main screen's geometry and one frame of it.
//
// The window is five bands, and they are computed BEFORE the first draw call:
//
//   window
//   |- header    title, phase pill, model chip, actions
//   |- body      [ chat column | dock ]        (dock optional, F9)
//   |- composer  the prompt card, shared left edge with the chat column
//   |- footer    status line, queued line, service bar, keycap bar
//   \- slash     the floating "/" menu, anchored above the composer
//
// Nothing here reads a height recorded last frame: every band is derived from the
// live window size, the design tokens and the measured height of what it holds,
// so a resize lands correctly on the same frame it happens.
#pragma once

#include <vector>

#include "studio/design/actions.h"
#include "studio/design/layout.h"
#include "studio/design/tokens.h"

namespace studio {

class App;
struct Frame;

// Draw the whole window: header, body, composer, footer, then the modal layer.
void drawFrame(App& app);

// The live state the action table's labels, tooltips and toggle states read. ONE
// builder: the header, the rail and the composer all draw from it, so a chip cannot
// claim a state the icon beside it disagrees with.
actions::State actionState(const App& app);

// Draw only the modal layer (called by drawFrame; exposed for screenshots).
void drawModals(App& app);

// One markdown block drawn by the chat's own text surface (the "bubble area" renderer).
// The block id must be STABLE across frames (the surface caches the layout by id): the
// Squad window's bubbles use the 500000+ id space, apart from the chat rows' ids.
void drawChatMarkdown(int blockId, const std::string& text, float width);

// Drop the per-row file-reference cache (design 06, 2.1): the viewed session changed
// (pane switch, new chat, session switch) or the app is shutting down.
void clearBubbleRefsCache();

// The bands of the main window for one frame, plus the metrics they were
// resolved at. Published so the composer and the modals can align to the same
// grid the shell used.
struct Frame {
    layout::Rect window;
    layout::Rect header;
    layout::Rect body;
    layout::Rect left; // the whole left column (empty when it is collapsed)
    // The left column's three bands: the Daily card, the Sessions/Files tab strip, and
    // the content card that fills the rest. There is no splitter between Sessions and
    // Files any more: they are two pages of the one content card.
    layout::Rect leftDaily;
    layout::Rect leftTabs;
    layout::Rect leftContent;
    layout::Rect leftRail;  // collapsed column: the narrow rail with the expand chevron
    layout::Rect leftEdge;  // drag handle: left column <-> chat (the gutter)
    layout::Rect dockEdge;  // drag handle: chat <-> dock (the gutter)
    // One pane's row in the Sessions page: a title line plus three thin metric
    // bars. Published so the band's height and the rows it draws agree.
    float sessionsRowH = 0.0f;
    float sessionsBarH = 0.0f;
    bool leftOpen = false;
    layout::Rect chat;
    layout::Rect dock;
    layout::Rect footer;
    // Empty since the state moved into the composer's strip: kept so the callers that
    // still ask "is there a status column" get a definite no rather than a stale rect.
    layout::Rect statusLine;
    // Where the turn's figures (elapsed, tok/s) are drawn: the right end of the
    // service bar, so the prompt can be the full footer width.
    layout::Rect statusFigures;
    layout::Rect queued;
    layout::Rect composer;
    layout::Rect statusBar;
    layout::Rect slash;
    layout::Rect chatColumn; // centred reading column inside `chat`
    bool dockOpen = false;
    tokens::Metrics metrics;
    // The width the drags divide by, published so a handle converts a pixel delta
    // into a fraction with the same number computeFrame used.
    float contentWidth = 1.0f;

    // Visual rows the prompt field needs for the text it holds (wrap + explicit
    // newlines, clamped). The composer is multi-line, so its band is sized from
    // the text before anything is drawn; the field itself reads this to know how
    // much of the box it may scroll inside.
    int composerRows = 1;

    // The agent cards float above the transcript (design 03, section 4.1): they are
    // pure display, so the band exists only while a squad is running and carries no
    // hit area at all.
    layout::Rect agentStrip;
    // Cards beyond the cap are summarised as "+K" instead of growing the panel without
    // limit: a twenty-role squad must not push the transcript off screen. The badge is
    // a cell of the same grid.
    int agentMore = 0;
    // The grid's geometry, decided once by the frame: one column count and one cell
    // width for EVERY row (the rows had different widths when the badge was an extra
    // column invented at draw time).
    int agentPerRow = 1;
    float agentCellW = 0.0f;

    // The static button rail inside the chat card's right edge (New / Sessions /
    // Reasoning / Dock). The scroll region stops at `chatRail.x`, so no bubble and
    // no selection highlight can ever be painted under these buttons.
    layout::Rect chatRail;
    // The circle's side inside the rail. Computed once by the frame and read by the
    // drawing: two formulas for it meant the stack overflowed its own rect and the
    // last circle was clipped (reported as "the bottom button is cut").
    float railSide = 0.0f;

    // The composer's two rects (design 03, section 5.4): the control strip and the
    // text field. They never overlap -- chrome::composerSplit is the only thing
    // that places them, and a unit test asserts it.
    layout::Rect composerBar;
    // The attachment capsules row (design 06, part 2), between the strip and the
    // text field. Empty while there are no attachments -- the composer keeps its
    // old height and layout then.
    layout::Rect composerAttach;
    layout::Rect composerText;
    // The strip reserves this much of its right end for the state (spinner + word), so
    // the capsules and chips can never be drawn under it.
    float composerStatusW = 0.0f;
};

} // namespace studio
