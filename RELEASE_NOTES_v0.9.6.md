# proJV 0.9.6

0.9.6 ships the Studio composer's attachments and voice input (the 0.9.5 features)
with the rough edges from its review fixed, plus the four leftover design-05
fixes.

## Composer attachments (design 06, part 2)

- **Drop files onto the main window** (Win32 `WM_DROPFILES`, SDL `SDL_DROPFILE`): an
  image (sniffed JPEG / PNG / GIF / WebP header, not the extension) becomes an image
  capsule, anything else (directories too) a file capsule. Duplicates are ignored,
  and the 8 images / 30 MiB per file / 32 MiB encoded limits come from the engine's
  own constants.
- **The attachment row** sits between the control strip and the text field: thumbnail
  or file icon, name, a remove cross, `+N` when the row overflows. No attachments, no
  extra height. Clicking an image opens the preview; a command chip (`/wish`, squad,
  skill) refuses attachments and picking a command clears them, with a receipt either
  way.
- **Sending stays plain text**: images serialize as `@"<absolute path>"`, other files
  as the bare path, before the typed text (`InputView.attachments`). The engine parses
  the markers exactly as before; the TUI never sees attachments.
- **Image preview**: a full-window modal (`modal == "preview"`) with the picture fitted
  to the window, its file name and original `W x H`; closed by the cross, a click on
  the mask or Esc. WebP or an undecodable file shows the placeholder and "cannot
  preview". Images are bounded before decoding (file <= 64 MiB, edge <= 16384,
  <= 64 MP), so a decompression-bomb picture stays a placeholder instead of asking
  for gigabytes.
- **Sent bubbles**: `Bubble.imagePaths` / `ChatRow.imagePaths` carry the attached
  paths; the Studio drops the trailing `[Image] <name>` lines from what it draws and
  shows thumbnails under the text (click to preview).
- **File-reference capsules**: file paths in a user or assistant text bubble become a
  row of capsules under the text (file icon + name, full path on hover, click opens
  the file with the system default program). Absolute, relative, quoted and
  space-containing paths are recognised; only existing files count; inline code, code
  blocks, links and `http(s)` URLs are skipped; bracketed/full-width punctuation after
  a path ends it. A row builds its extras once it reaches the viewport (or is above
  it) and keeps them while scrolling up -- no row changes height under the reader.
- `--demo-attachments` and `--demo-attachments preview` for acceptance pictures.

## Voice input (design 06, part 3)

- The mic button at the end of the field row records 16 kHz mono 16-bit PCM
  (miniaudio; Windows WASAPI, Linux ALSA/PulseAudio, macOS not available), uploads the
  WAV as `multipart/form-data` (`file`) to `POST {baseUrl}v1/tools/asr` and appends the
  returned text to the prompt (one space between, editable, not sent).
- No overlay and no lock: the same mic button is the whole control. While recording it
  is a stop square with the elapsed time (`0:07`) beside it -- press again to stop and
  transcribe; while transcribing a press cancels; Esc cancels too. The text goes back
  to the pane the recording started in (the Daily view counts as one); if that pane
  was closed meanwhile, the text goes to the current pane and the receipt says so.
- Cancelling aborts the request itself (curl's progress callback), and a finished
  request is joined on a later poll: the window never waits on the network -- not
  when a cancelled request is still finishing, and not when the window closes.
- The capture callback takes no lock and allocates nothing (the buffer is allocated
  for the whole recording, the length is atomic), so the UI thread cannot stall the
  microphone.
- Only an idle pane with an API key can start; no mic, no key, busy, 120 s ceiling
  (samples truncated to exactly 120.0 s, ~3.84 MB), empty transcript and the HTTP
  errors (400/408/413/429/503/504) all come back as readable receipts.
- `--demo-voice recording|transcribing` for acceptance pictures.

## Fixes

- **A retried request no longer corrupts its response**: the response body is cleared
  before every attempt, so a 429/5xx (with a body) followed by a 200 parses the 200
  answer instead of two glued bodies (ASR, search/fetch, non-streaming chat).
- **Cancelled voice requests stop promptly**: `transcribeAudio` takes a cancel flag
  wired to curl's progress callback, and retries stop when cancelled.
- **`/wish` idle stop waits for a clear checklist**: two passes without a successful
  work tool now end the wish only when no TODO item is open (as the idle nudge always
  told the model); a live checklist keeps the wish going up to the 50-pass ceiling.
- **Design-05 leftovers**: a squad run card with no terminal line (or `stopped after`)
  is `stopped`, not `done`; the run id -> name map is remembered per session (older
  and background runs keep their names) with a one-time transcript fallback
  (`/<squad>` line or `[squad] '<name>' started`); the wish glow keeps its own clock
  (dimming halves the speed without a phase jump; the delta is clamped and the clock
  is a double) and its shader is down to 3 octaves, frequency 2.8, 1.5 stretch and a
  2-texel normal stencil.
- Bubble extras (thumbnails, reference capsules) were skipped for every row while the
  visibility test used an empty AutoResizeY clip rect -- the scroll bottom decides
  now, and no row below the fold parses paths or probes the disk (the startup
  freeze). The reference cache is dropped on pane switch / new chat / session switch.
- A full-window invisible mask in the preview modal took the click before its close
  cross (`SetNextItemAllowOverlap`).
- Composer controls (mic, attachment row, strip) no longer count as an unclaimed click,
  which made them need two presses.
- When an attachment capsule's remove cross is clicked, the rest of the row is redrawn
  next frame instead of walking a shifted vector.
- An image path followed by a full-width punctuation mark without a space is now
  recognised as a file reference (`...txt（说明）`).
- The composer's row count measures the field the text really gets (the mic button
  and its time label take room on the right), so a long wrapped prompt no longer
  loses its last line.
- `previewPath_` is cleared whenever another modal takes over (`closeModal()`, the
  approval paths, `openModal()`), never left stale.

## Compatibility

- `config.toml`, session databases and `studio_state.json` from 0.8.x / 0.9.x load
  unchanged. The view-model baseline version moves to 0.9.6.
- New vendored headers: `stb_image.h` (image decode) and `miniaudio.h` (microphone).
- Windows links `ole32` for WASAPI; Linux links `dl`, `pthread`, `m` for miniaudio.
