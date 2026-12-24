// proJV studio -- image decoding + GL texture cache (design 06, part 2.5).
//
// One cache by path, shared by the composer's attachment capsules, the preview
// overlay and the chat's image thumbnails. Decoding is stb_image (JPG / PNG / GIF);
// a WebP or undecodable file stays a placeholder (the capsule still sends its path).
// The largest edge a decoded image is kept at is capped here, once.
#pragma once

#include <string>

#include "imgui.h"
#include "studio/design/layout.h"

namespace studio {
namespace images {

// The longest edge (px) an image is kept at after decoding. Preview draws into a
// window no larger than this; the thumbnail scales the same texture down.
inline constexpr int kMaxEdge = 2048;

// Decoded state of one path. `ok` false means the file cannot be shown (WebP,
// unreadable, not an image): the UI draws its placeholder instead.
struct ImageInfo {
    bool ok = false;
    int w = 0; // display size (after the kMaxEdge cap)
    int h = 0;
    int origW = 0; // the file's own pixel size (the preview's "W x H")
    int origH = 0;
};

// Decode + upload on first call, then answer from the cache.
ImageInfo info(const std::string& path);

// Draw the image fitted inside `box` (aspect kept, centred), tinted `tint`.
// False when the image is not decodable (nothing is drawn).
bool drawFit(const std::string& path, const layout::Rect& box, ImU32 tint);

// Drop one path's texture (a file removed from disk) and everything (pane switch,
// shutdown).
void release(const std::string& path);
void clear();

} // namespace images
} // namespace studio
