// proJV studio -- the wish background glow (design 05, P3-2).
//
// A small Studio-side OpenGL component: while a /wish is active the chat card's
// background carries a slow pastel gradient, rendered by one fragment shader into a
// low-resolution off-screen target and stretched over the card with one ImGui image.
//
// Nothing else changes: the window, the GL context (WGL 3.3 core / SDL GL) and the
// ImGui backend stay as they are. The pass saves and restores the framebuffer binding,
// the viewport and the depth-test state, and a driver that cannot compile the program
// leaves the card plain (draw() simply does nothing). No wish, no work: draw() is a
// no-op while App::wishGlow() is 0 and the GL objects are created lazily on first use.
#pragma once

#include "studio/design/layout.h"

namespace studio {

class App;

namespace wish_glow {

// Draw the glow over `chat` (behind the transcript rows) for this frame. Call it right
// after the chat card's background is painted, before the scroll child is opened.
void draw(App& app, const layout::Rect& chat);

// Release the GL program, FBO, texture and VAO. Called before the GL context goes away
// (App::shutdown and the App destructor); idempotent.
void shutdown();

} // namespace wish_glow
} // namespace studio
