// studio/design/focus.h -- who owns the keyboard, as arithmetic (design 03, 5.4).
//
// Why this file exists. The one rule the design calls its easiest thing to get wrong
// is short: the text field must always be typeable, and every control, selector or
// dialog that takes the keyboard away has to give it back. In the draw code that is
// five booleans and three "last frame" flags, and its failure mode -- "the selector
// closed and now I cannot type" -- only shows up as a human noticing it.
//
// So the decision lives here instead: the caller feeds one frame of events and asks
// whether to put the keyboard back in the field before submitting it. No ImGui, so a
// unit test can walk the whole acceptance sequence -- click a capsule, open the
// selector, close it, send a line -- without a window, a GPU or a frame.
//
// What is NOT here: ImGui honouring `SetKeyboardFocusHere`. That is ImGui's own
// contract; what this file pins is that the call is made on exactly the frames the
// design asks for, and on no others (a field that re-asks every frame cannot be
// clicked away from, and Escape would never leave it).
#pragma once

namespace studio::design {

// The composer's keyboard state, carried from frame to frame.
struct Focus {
    // Ask for the keyboard on the next item submitted?
    bool want = true;
    // A dialog owned the keyboard last frame (so this frame is the release).
    bool hadModal = false;
    // The insert selector was open last frame.
    bool hadPopup = false;
};

// One frame of events, gathered by the caller.
struct FocusEvents {
    bool modalOpen = false;      // a dialog is open right now
    bool selectorOpen = false;   // the insert selector is open right now
    bool popupOpen = false;      // ImGui still has that popup window up
    bool controlClicked = false; // a strip control (capsule, insert, wand, chip) was clicked
    bool textPushed = false;     // the app replaced the line's text (a path, "@path", a "/" fill)
    bool clickUnclaimed = false; // a left click this frame landed on no item at all
};

// Before submitting the field: update the state, answer "ask for the keyboard?".
bool askKeyboard(Focus& f, const FocusEvents& ev);

// After submitting the field: remember whether it owns the keyboard, so the next
// frame does not ask again.
void fieldActive(Focus& f, bool active);

// After submitting the field: the line was consumed (Enter sent it, Esc cleared it).
// That leaves the user about to type the next one, so the keyboard is handed back --
// a composer that needs a click before the next line is a composer used once.
void lineConsumed(Focus& f);

} // namespace studio::design
