// proJV studio -- the left column: the Daily card, the Sessions / Files tabs, and the
// folded rail.
//
// One switchboard, one column:
//
//   Daily      always on top of the column, in both tabs: the assistant that is
//              always there, its name and its state.
//   Sessions   the panes THIS window owns, one card per slot. Selecting one shows its
//              page, rebinds the prompt and re-roots the tree. "Running a turn" is
//              visible, a sleeping slot says "Sleeping zzZ", and a busy pane refuses to
//              close instead of orphaning its worker.
//   Files      the workspace tree, with `>`/`@` on every row: send the path, or send
//              `@path` (the image/context form proJV already understands). A double
//              click on a file opens it with the desktop's default program.
//
// This file draws and wires; it owns no state. The tree, the panes, the receipt and the
// sampler all live in App, so a panel cannot disagree with the rest of the window about
// what is true.
#pragma once

namespace studio {

class App;
struct Frame;

// Draw the whole column: the open column inside `frame.left*`, or the folded rail.
void drawLeftBar(App& app, const Frame& f);

} // namespace studio
