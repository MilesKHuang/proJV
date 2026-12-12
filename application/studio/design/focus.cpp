// studio/design/focus.cpp -- the composer's keyboard policy (see focus.h).
#include "studio/design/focus.h"

namespace studio::design {

bool askKeyboard(Focus& f, const FocusEvents& ev) {
    // A dialog or the selector just closed: hand the keyboard back. This is the frame
    // the design's acceptance item is about -- Escape out of the selector and type.
    if (f.hadModal && !ev.modalOpen) f.want = true;
    if (f.hadPopup && !ev.popupOpen) f.want = true;
    // Operations that END with the user about to type: a click on any control of the
    // strip (it is a choice, not a place to stay), or text pushed into the line from
    // the file panel or a "/" completion.
    if (ev.controlClicked || ev.textPushed) f.want = true;
    // A click that no item claimed is the caret being placed where it landed.
    if (!ev.modalOpen && !f.want && ev.clickUnclaimed) f.want = true;
    f.hadModal = ev.modalOpen;
    f.hadPopup = ev.popupOpen;
    // While a dialog or the selector is up the keyboard belongs to them; the ask is
    // held for the frame they close (the two "had" flags above are what release it).
    if (ev.modalOpen || ev.selectorOpen) return false;
    return f.want;
}

void fieldActive(Focus& f, bool active) {
    // The field has it: stop asking. Without this the field calls
    // SetKeyboardFocusHere every frame, a click elsewhere is undone on the next
    // frame, and Escape never leaves the box.
    if (active) f.want = false;
}

void lineConsumed(Focus& f) {
    f.want = true;
}

} // namespace studio::design
