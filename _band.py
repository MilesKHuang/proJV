"""The squad band must not shove the transcript: compensate the scroll by the band's delta.

The band floats over the chat card, so the transcript reserves its height at the top of the
SCROLL CONTENT (a Dummy). The band's height changes with the number of role cards -- one row
appears when a squad starts, a second when the fifth role joins, and it goes back to zero when
the run ends -- so that reserved block grew and shrank under the reader, moving every bubble
by 100+ pixels with no compensation. That is the "scrolling goes wrong during a squad" report.

The fix keeps the reservation (the first line still must not hide under the cards) and cancels
its movement: when the reserved height differs from last frame's, the scroll offset moves by
the same amount, so the viewport keeps showing what it showed. The clip rect of a child window
is the child's own rect, so applying SetScrollY before the rows are submitted is exact -- no
one-frame flicker.
"""
import io

def edit(path, pairs):
    raw = io.open(path, "rb").read()
    text = raw.decode("utf-8", "surrogateescape")
    crlf = "\r\n" in text
    text = text.replace("\r\n", "\n")
    for a, b in pairs:
        if a not in text:
            raise SystemExit(f"not found in {path}:\n{a[:180]}")
        text = text.replace(a, b)
    if crlf:
        text = text.replace("\n", "\r\n")
    io.open(path, "wb").write(text.encode("utf-8", "surrogateescape"))
    print("edited", path)

# --- the per-pane memory of last frame's reservation -----------------------
edit("application/studio/studio_app.h", [
    ("    float lastBufferEstimate = 0.0f;",
     "    float lastBufferEstimate = 0.0f;\n"
     "    // How much room the transcript gave the floating team band on the previous frame.\n"
     "    // The band grows with the number of role cards, so its delta is subtracted from the\n"
     "    // scroll: a squad starting must not move what the reader is looking at.\n"
     "    float chatBandReserve = 0.0f;"),
])

# --- the compensation ------------------------------------------------------
edit("application/studio/studio_ui.cpp", [
    ("""        if (!f.agentStrip.empty()) {
            const float clear = f.agentStrip.bottom() + tokens::spacePx(m, Space::Sm) -
                                ImGui::GetCursorScreenPos().y;
            if (clear > 0.0f) ImGui::Dummy(ImVec2(1.0f, clear));
        }""",
     """        {
            // The reservation is a function of the band's height, and the band's height is a
            // function of how many role cards exist -- so it changes while a squad runs: one
            // row when it starts, another when the fifth role joins, none when it ends. Moving
            // that block moves every bubble under the reader, which is the scroll jump this
            // block cancels: the offset takes the same delta, so the viewport is unchanged.
            const float clear =
                f.agentStrip.empty() ? 0.0f
                                     : std::max(0.0f, f.agentStrip.bottom() +
                                                          tokens::spacePx(m, Space::Sm) -
                                                          ImGui::GetCursorScreenPos().y);
            Pane& pane = app.active();
            if (std::fabs(clear - pane.chatBandReserve) > 0.5f) {
                ImGui::SetScrollY(ImGui::GetScrollY() + (clear - pane.chatBandReserve));
                pane.chatBandReserve = clear;
            }
            if (clear > 0.0f) ImGui::Dummy(ImVec2(1.0f, clear));
        }"""),
])
print("band reserve compensates the scroll")
