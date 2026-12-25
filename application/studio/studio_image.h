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
// What may be decoded at all: a file over the byte cap is not read, and a picture
// over the pixel cap / edge limit is refused before stb_image allocates w*h*4 (the
// engine only limits the encoded file size, so a "decompression bomb" PNG within
// 30 MiB could otherwise ask for gigabytes).
inline constexpr unsigned long long kMaxFileBytes = 64ull * 1024 * 1024;
inline constexpr int kMaxDim = 16384;
inline constexpr long long kMaxPixels = 64ll * 1024 * 1024;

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

// The cache lives for the viewed session: App::activatePane / App::shutdown call
// clear() (the GL context is current there) and the next frame decodes what it needs.
void clear();

} // namespace images
} // namespace studio
