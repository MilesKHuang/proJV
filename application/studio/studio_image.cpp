#include "studio/studio_image.h"

#include <climits>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <unordered_map>
#include <vector>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_ONLY_GIF
#include "stb_image.h"

// Not in GL 1.1's headers (Windows gl.h); the value is GL_CLAMP_TO_EDGE's.
#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <GL/gl.h>
#else
#if defined(__APPLE__)
#define GL_SILENCE_DEPRECATION
#include <OpenGL/gl3.h>
#else
#include <GL/gl.h>
#endif
#endif

namespace studio {
namespace images {
namespace {

struct Entry {
    ImageInfo info;
    ImTextureID tex = 0;
};

std::unordered_map<std::string, Entry>& cache() {
    static std::unordered_map<std::string, Entry> g;
    return g;
}

// Halve the image (box average) until both edges fit kMaxEdge.
std::vector<unsigned char> downscale(std::vector<unsigned char> px, int& w, int& h) {
    while (w > kMaxEdge || h > kMaxEdge) {
        const int nw = (w + 1) / 2, nh = (h + 1) / 2;
        std::vector<unsigned char> out(static_cast<size_t>(nw) * static_cast<size_t>(nh) * 4u);
        for (int y = 0; y < nh; ++y)
            for (int x = 0; x < nw; ++x) {
                int sum[4] = {0, 0, 0, 0}, n = 0;
                for (int dy = 0; dy < 2; ++dy)
                    for (int dx = 0; dx < 2; ++dx) {
                        const int sx = x * 2 + dx, sy = y * 2 + dy;
                        if (sx >= w || sy >= h) continue;
                        const unsigned char* p =
                            &px[(static_cast<size_t>(sy) * static_cast<size_t>(w) +
                                 static_cast<size_t>(sx)) *
                                4u];
                        for (int c = 0; c < 4; ++c)
                            sum[c] += p[c];
                        ++n;
                    }
                unsigned char* o = &out[(static_cast<size_t>(y) * static_cast<size_t>(nw) +
                                         static_cast<size_t>(x)) *
                                        4u];
                for (int c = 0; c < 4; ++c)
                    o[c] = static_cast<unsigned char>(sum[c] / (n ? n : 1));
            }
        px.swap(out);
        w = nw;
        h = nh;
    }
    return px;
}

} // namespace

ImageInfo info(const std::string& path) {
    auto it = cache().find(path);
    if (it != cache().end()) return it->second.info;
    Entry e;
    // Bounds first, decode second: the file size is checked before it is read, and
    // stb_image's header read gives the dimensions before the w*h*4 allocation.
    std::error_code ec;
    const auto fsize = std::filesystem::file_size(std::filesystem::u8path(path), ec);
    std::vector<unsigned char> bytes;
    if (!ec && fsize > 0 && fsize <= kMaxFileBytes) {
        std::ifstream f(path, std::ios::binary);
        if (f) bytes.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    }
    int w = 0, h = 0, comp = 0;
    const bool headerOk =
        !bytes.empty() && bytes.size() <= static_cast<size_t>(INT_MAX) &&
        stbi_info_from_memory(bytes.data(), static_cast<int>(bytes.size()), &w, &h, &comp) != 0 &&
        w > 0 && h > 0 && w <= kMaxDim && h <= kMaxDim &&
        static_cast<long long>(w) * h <= kMaxPixels;
    unsigned char* px =
        headerOk
            ? stbi_load_from_memory(bytes.data(), static_cast<int>(bytes.size()), &w, &h, &comp, 4)
            : nullptr;
    if (px && w > 0 && h > 0) {
        std::vector<unsigned char> buf(px,
                                       px + static_cast<size_t>(w) * static_cast<size_t>(h) * 4u);
        stbi_image_free(px);
        const int ow = w, oh = h;
        if (w > kMaxEdge || h > kMaxEdge) buf = downscale(std::move(buf), w, h);
        GLuint tex = 0;
        glGenTextures(1, &tex);
        glBindTexture(GL_TEXTURE_2D, tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, buf.data());
        glBindTexture(GL_TEXTURE_2D, 0);
        if (tex != 0) {
            e.tex = static_cast<ImTextureID>(tex);
            e.info.ok = true;
            e.info.w = w;
            e.info.h = h;
            e.info.origW = ow;
            e.info.origH = oh;
        }
    }
    cache().emplace(path, e);
    return e.info;
}

bool drawFit(const std::string& path, const layout::Rect& box, ImU32 tint) {
    const ImageInfo im = info(path);
    if (!im.ok || im.w <= 0 || im.h <= 0 || box.w <= 0.0f || box.h <= 0.0f) return false;
    const auto it = cache().find(path);
    if (it == cache().end() || it->second.tex == 0) return false;
    const float s = std::min(box.w / static_cast<float>(im.w), box.h / static_cast<float>(im.h));
    const float w = static_cast<float>(im.w) * s, h = static_cast<float>(im.h) * s;
    const ImVec2 a(box.x + (box.w - w) * 0.5f, box.y + (box.h - h) * 0.5f);
    ImGui::GetWindowDrawList()->AddImage(it->second.tex, a, ImVec2(a.x + w, a.y + h),
                                         ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f), tint);
    return true;
}

void clear() {
    if (cache().empty()) return; // also the startup path, before any GL context exists
    for (auto& kv : cache())
        if (kv.second.tex != 0) {
            const GLuint t = static_cast<GLuint>(kv.second.tex);
            glDeleteTextures(1, &t);
        }
    cache().clear();
}

} // namespace images
} // namespace studio
