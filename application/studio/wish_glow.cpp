#include "studio/wish_glow.h"

#include "common/debug_log.h"
#include "imgui.h"
#include "studio/design/layout.h"
#include "studio/studio_app.h"
#include "studio/studio_theme.h"
#include "studio/ui/ui.h"
#include "view/theme_manager.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <type_traits>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <GL/gl.h>
#else
#include <SDL.h>
#if defined(__APPLE__)
#define GL_SILENCE_DEPRECATION
#include <OpenGL/gl3.h>
#else
#include <GL/gl.h>
#endif
#endif

// Constants GL 1.1 headers do not carry (APPLE's gl3.h defines all of them).
#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif
#ifndef GL_RGBA8
#define GL_RGBA8 0x8058
#endif
#ifndef GL_FRAMEBUFFER
#define GL_FRAMEBUFFER 0x8D40
#endif
#ifndef GL_COLOR_ATTACHMENT0
#define GL_COLOR_ATTACHMENT0 0x8CE0
#endif
#ifndef GL_FRAMEBUFFER_COMPLETE
#define GL_FRAMEBUFFER_COMPLETE 0x8CD5
#endif
#ifndef GL_FRAMEBUFFER_BINDING
#define GL_FRAMEBUFFER_BINDING 0x8CA6
#endif
#ifndef GL_VERTEX_SHADER
#define GL_VERTEX_SHADER 0x8B31
#endif
#ifndef GL_FRAGMENT_SHADER
#define GL_FRAGMENT_SHADER 0x8B30
#endif
#ifndef GL_COMPILE_STATUS
#define GL_COMPILE_STATUS 0x8B81
#endif
#ifndef GL_LINK_STATUS
#define GL_LINK_STATUS 0x8B82
#endif
#ifndef GL_INFO_LOG_LENGTH
#define GL_INFO_LOG_LENGTH 0x8B84
#endif

namespace studio {
namespace wish_glow {
namespace {

// ---- the GL entry points ---------------------------------------------------
// Windows' <GL/gl.h> and Linux's default one declare GL 1.1 only; the 2.0/3.0 entry
// points are fetched (wglGetProcAddress / SDL_GL_GetProcAddress). macOS' gl3.h declares
// them directly, so there the same names forward to the linked functions.
#if defined(__APPLE__)
struct GlApi {
    static bool load() { return true; }
    static GLuint CreateShader(GLenum t) { return glCreateShader(t); }
    static void ShaderSource(GLuint s, GLsizei n, const char* const* src, const GLint* len) {
        glShaderSource(s, n, src, len);
    }
    static void CompileShader(GLuint s) { glCompileShader(s); }
    static void GetShaderiv(GLuint s, GLenum p, GLint* v) { glGetShaderiv(s, p, v); }
    static void GetShaderInfoLog(GLuint s, GLsizei n, GLsizei* l, char* out) {
        glGetShaderInfoLog(s, n, l, out);
    }
    static void DeleteShader(GLuint s) { glDeleteShader(s); }
    static GLuint CreateProgram() { return glCreateProgram(); }
    static void AttachShader(GLuint p, GLuint s) { glAttachShader(p, s); }
    static void LinkProgram(GLuint p) { glLinkProgram(p); }
    static void GetProgramiv(GLuint p, GLenum e, GLint* v) { glGetProgramiv(p, e, v); }
    static void GetProgramInfoLog(GLuint p, GLsizei n, GLsizei* l, char* out) {
        glGetProgramInfoLog(p, n, l, out);
    }
    static void UseProgram(GLuint p) { glUseProgram(p); }
    static void DeleteProgram(GLuint p) { glDeleteProgram(p); }
    static GLint GetUniformLocation(GLuint p, const char* n) { return glGetUniformLocation(p, n); }
    static void Uniform1f(GLint l, GLfloat v) { glUniform1f(l, v); }
    static void Uniform2f(GLint l, GLfloat a, GLfloat b) { glUniform2f(l, a, b); }
    static void Uniform3f(GLint l, GLfloat a, GLfloat b, GLfloat c) { glUniform3f(l, a, b, c); }
    static void GenFramebuffers(GLsizei n, GLuint* v) { glGenFramebuffers(n, v); }
    static void BindFramebuffer(GLenum t, GLuint f) { glBindFramebuffer(t, f); }
    static void FramebufferTexture2D(GLenum t, GLenum a, GLenum tt, GLuint x, GLint lv) {
        glFramebufferTexture2D(t, a, tt, x, lv);
    }
    static GLenum CheckFramebufferStatus(GLenum t) { return glCheckFramebufferStatus(t); }
    static void DeleteFramebuffers(GLsizei n, const GLuint* v) { glDeleteFramebuffers(n, v); }
    static void GenVertexArrays(GLsizei n, GLuint* v) { glGenVertexArrays(n, v); }
    static void BindVertexArray(GLuint v) { glBindVertexArray(v); }
    static void DeleteVertexArrays(GLsizei n, const GLuint* v) { glDeleteVertexArrays(n, v); }
};
#else
using PFN_CreateShader = GLuint (*)(GLenum);
using PFN_ShaderSource = void (*)(GLuint, GLsizei, const char* const*, const GLint*);
using PFN_CompileShader = void (*)(GLuint);
using PFN_GetShaderiv = void (*)(GLuint, GLenum, GLint*);
using PFN_GetShaderInfoLog = void (*)(GLuint, GLsizei, GLsizei*, char*);
using PFN_DeleteShader = void (*)(GLuint);
using PFN_CreateProgram = GLuint (*)();
using PFN_AttachShader = void (*)(GLuint, GLuint);
using PFN_LinkProgram = void (*)(GLuint);
using PFN_GetProgramiv = void (*)(GLuint, GLenum, GLint*);
using PFN_GetProgramInfoLog = void (*)(GLuint, GLsizei, GLsizei*, char*);
using PFN_UseProgram = void (*)(GLuint);
using PFN_DeleteProgram = void (*)(GLuint);
using PFN_GetUniformLocation = GLint (*)(GLuint, const char*);
using PFN_Uniform1f = void (*)(GLint, GLfloat);
using PFN_Uniform2f = void (*)(GLint, GLfloat, GLfloat);
using PFN_Uniform3f = void (*)(GLint, GLfloat, GLfloat, GLfloat);
using PFN_GenFramebuffers = void (*)(GLsizei, GLuint*);
using PFN_BindFramebuffer = void (*)(GLenum, GLuint);
using PFN_FramebufferTexture2D = void (*)(GLenum, GLenum, GLenum, GLuint, GLint);
using PFN_CheckFramebufferStatus = GLenum (*)(GLenum);
using PFN_DeleteFramebuffers = void (*)(GLsizei, const GLuint*);
using PFN_GenVertexArrays = void (*)(GLsizei, GLuint*);
using PFN_BindVertexArray = void (*)(GLuint);
using PFN_DeleteVertexArrays = void (*)(GLsizei, const GLuint*);

void* glProc(const char* name) {
#if defined(_WIN32)
    void* p = reinterpret_cast<void*>(wglGetProcAddress(name));
    const uintptr_t v = reinterpret_cast<uintptr_t>(p);
    // wglGetProcAddress answers small odd values (1, 2, 3, -1) when it does not know
    // the name on some drivers -- those are failures, not addresses.
    if (v == 0 || v == 1 || v == 2 || v == 3 || v == static_cast<uintptr_t>(-1)) return nullptr;
    return p;
#else
    return SDL_GL_GetProcAddress(name);
#endif
}

struct GlApi {
    static inline PFN_CreateShader CreateShader = nullptr;
    static inline PFN_ShaderSource ShaderSource = nullptr;
    static inline PFN_CompileShader CompileShader = nullptr;
    static inline PFN_GetShaderiv GetShaderiv = nullptr;
    static inline PFN_GetShaderInfoLog GetShaderInfoLog = nullptr;
    static inline PFN_DeleteShader DeleteShader = nullptr;
    static inline PFN_CreateProgram CreateProgram = nullptr;
    static inline PFN_AttachShader AttachShader = nullptr;
    static inline PFN_LinkProgram LinkProgram = nullptr;
    static inline PFN_GetProgramiv GetProgramiv = nullptr;
    static inline PFN_GetProgramInfoLog GetProgramInfoLog = nullptr;
    static inline PFN_UseProgram UseProgram = nullptr;
    static inline PFN_DeleteProgram DeleteProgram = nullptr;
    static inline PFN_GetUniformLocation GetUniformLocation = nullptr;
    static inline PFN_Uniform1f Uniform1f = nullptr;
    static inline PFN_Uniform2f Uniform2f = nullptr;
    static inline PFN_Uniform3f Uniform3f = nullptr;
    static inline PFN_GenFramebuffers GenFramebuffers = nullptr;
    static inline PFN_BindFramebuffer BindFramebuffer = nullptr;
    static inline PFN_FramebufferTexture2D FramebufferTexture2D = nullptr;
    static inline PFN_CheckFramebufferStatus CheckFramebufferStatus = nullptr;
    static inline PFN_DeleteFramebuffers DeleteFramebuffers = nullptr;
    static inline PFN_GenVertexArrays GenVertexArrays = nullptr;
    static inline PFN_BindVertexArray BindVertexArray = nullptr;
    static inline PFN_DeleteVertexArrays DeleteVertexArrays = nullptr;

    static bool load() {
        auto get = [](auto& fn, const char* name) {
            fn = reinterpret_cast<std::remove_reference_t<decltype(fn)>>(glProc(name));
            return fn != nullptr;
        };
        bool ok = true;
        ok &= get(CreateShader, "glCreateShader");
        ok &= get(ShaderSource, "glShaderSource");
        ok &= get(CompileShader, "glCompileShader");
        ok &= get(GetShaderiv, "glGetShaderiv");
        ok &= get(GetShaderInfoLog, "glGetShaderInfoLog");
        ok &= get(DeleteShader, "glDeleteShader");
        ok &= get(CreateProgram, "glCreateProgram");
        ok &= get(AttachShader, "glAttachShader");
        ok &= get(LinkProgram, "glLinkProgram");
        ok &= get(GetProgramiv, "glGetProgramiv");
        ok &= get(GetProgramInfoLog, "glGetProgramInfoLog");
        ok &= get(UseProgram, "glUseProgram");
        ok &= get(DeleteProgram, "glDeleteProgram");
        ok &= get(GetUniformLocation, "glGetUniformLocation");
        ok &= get(Uniform1f, "glUniform1f");
        ok &= get(Uniform2f, "glUniform2f");
        ok &= get(Uniform3f, "glUniform3f");
        ok &= get(GenFramebuffers, "glGenFramebuffers");
        ok &= get(BindFramebuffer, "glBindFramebuffer");
        ok &= get(FramebufferTexture2D, "glFramebufferTexture2D");
        ok &= get(CheckFramebufferStatus, "glCheckFramebufferStatus");
        ok &= get(DeleteFramebuffers, "glDeleteFramebuffers");
        ok &= get(GenVertexArrays, "glGenVertexArrays");
        ok &= get(BindVertexArray, "glBindVertexArray");
        ok &= get(DeleteVertexArrays, "glDeleteVertexArrays");
        return ok;
    }
};
#endif

const char* const kVertexShader = R"GLSL(#version 150
out vec2 vScreen;
void main() {
    vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    vScreen = p;
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)GLSL";

// The pastel field: twisted sine noise, two refraction samples summed, sqrt tone map.
// Colours are uniforms mixed from the theme on the C++ side, so a theme switch only
// rewrites uniforms and never recompiles.
const char* const kFragmentShader = R"GLSL(#version 150
in vec2 vScreen;
out vec4 fragColor;
uniform float u_time;
uniform vec2 u_res;
uniform vec3 u_c0;
uniform vec3 u_c1;
uniform vec3 u_c2;

const float kFalloff = 0.62;
const float kFreq = 2.8;
const float kTemporal = 0.125;
const float kDetail = 2.5;

vec3 twisted(vec3 p) {
    vec3 q = p;
    q.xy *= vec2(1.5, 1.0);
    float a = 1.0;
    vec3 sum = vec3(0.0);
    const mat3 M = mat3(-0.737, 0.456, 0.498,
                         0.0, -0.737, 0.675,
                         0.675, 0.498, 0.544);
    for (int i = 0; i < 3; ++i) {
        q = M * q;
        vec3 s = sin(q.zxy / a) * a;
        q += s;
        sum += s;
        a *= kFalloff;
    }
    return sum;
}

vec3 base(vec3 p) {
    vec3 f = twisted(p);
    vec3 b = mix(mix(mix(u_c0 * u_c0, u_c1 * u_c1, f.x), u_c2 * u_c2, f.z), vec3(1.0), 0.5 * f.y);
    return max(b, vec3(0.0));
}

float height(vec2 uv, float t) {
    float k = kFreq * kTemporal / kDetail;
    return twisted(vec3(vec2(7.0) + uv, 7.0 + t * k)).x;
}

void main() {
    vec2 uv = vScreen;
    float t = u_time;
    // 2 texels for the normal's central difference: a wider stencil low-passes the
    // normal, so the bright ridge edges stop crawling / dotting under the linear
    // upscale. The gradient divides by 2*e=4, the offset is e=2 texels.
    vec2 du = vec2(2.0 / u_res.x, 0.0);
    vec2 dv = vec2(0.0, 2.0 / u_res.y);
    float gx = (height(uv + du, t) - height(uv - du, t)) * u_res.x * 0.25;
    float gy = (height(uv + dv, t) - height(uv - dv, t)) * u_res.y * 0.25;
    vec3 n = normalize(vec3(gx, gy, 0.75));
    vec3 rd = normalize(vec3(uv, 3.0));
    vec3 rf = reflect(-rd, n);
    // refract() returns zero past the total-internal-reflection limit, and the sample
    // jumps to base(0 + off) -- a hard seam that aliases under the linear upscale.
    // Blend to the reflected direction over the last bit of k instead.
    float eta = 1.0 / 1.4;
    float cosi = dot(n, -rd);
    float k = 1.0 - eta * eta * (1.0 - cosi * cosi);
    vec3 rfr = refract(-rd, n, eta);
    rfr = mix(rf, rfr, smoothstep(0.0, 0.06, k));
    vec3 off = vec3(uv * kDetail, t * kTemporal);
    vec3 col = base(rf - off) + base(rfr + off);
    col = max(col, vec3(0.0)) * 0.6;
    fragColor = vec4(sqrt(col), 1.0);
}
)GLSL";

struct Glow {
    bool tried = false;
    bool ok = false;
    GLuint prog = 0;
    GLuint fbo = 0;
    GLuint tex = 0;
    GLuint vao = 0;
    GLint uTime = -1;
    GLint uRes = -1;
    GLint uC0 = -1;
    GLint uC1 = -1;
    GLint uC2 = -1;
    int w = 0;
    int h = 0;
};
Glow g;
double gGlowTime = 0.0; // see draw(): accumulated at 0.5x while the idle pass dims

GLuint compile(GLenum type, const char* src) {
    const GLuint s = GlApi::CreateShader(type);
    if (!s) return 0;
    GlApi::ShaderSource(s, 1, &src, nullptr);
    GlApi::CompileShader(s);
    GLint ok = 0;
    GlApi::GetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[512] = {0};
        GlApi::GetShaderInfoLog(s, sizeof(log) - 1, nullptr, log);
        debugLogWarnf("[glow] shader compile failed: %s", log);
        GlApi::DeleteShader(s);
        return 0;
    }
    return s;
}

bool initOnce() {
    if (g.tried) return g.ok;
    g.tried = true;
    if (!GlApi::load()) {
        debugLogWarn("[glow] GL 2.0+ entry points missing; the wish glow stays off");
        return false;
    }
    const GLuint vs = compile(GL_VERTEX_SHADER, kVertexShader);
    const GLuint fs = compile(GL_FRAGMENT_SHADER, kFragmentShader);
    if (!vs || !fs) {
        if (vs) GlApi::DeleteShader(vs);
        if (fs) GlApi::DeleteShader(fs);
        return false;
    }
    g.prog = GlApi::CreateProgram();
    GlApi::AttachShader(g.prog, vs);
    GlApi::AttachShader(g.prog, fs);
    GlApi::LinkProgram(g.prog);
    GlApi::DeleteShader(vs);
    GlApi::DeleteShader(fs);
    GLint linked = 0;
    GlApi::GetProgramiv(g.prog, GL_LINK_STATUS, &linked);
    if (!linked) {
        char log[512] = {0};
        GlApi::GetProgramInfoLog(g.prog, sizeof(log) - 1, nullptr, log);
        debugLogWarnf("[glow] program link failed: %s", log);
        GlApi::DeleteProgram(g.prog);
        g.prog = 0;
        return false;
    }
    g.uTime = GlApi::GetUniformLocation(g.prog, "u_time");
    g.uRes = GlApi::GetUniformLocation(g.prog, "u_res");
    g.uC0 = GlApi::GetUniformLocation(g.prog, "u_c0");
    g.uC1 = GlApi::GetUniformLocation(g.prog, "u_c1");
    g.uC2 = GlApi::GetUniformLocation(g.prog, "u_c2");
    GlApi::GenVertexArrays(1, &g.vao);
    GlApi::GenFramebuffers(1, &g.fbo);
    glGenTextures(1, &g.tex);
    g.ok = g.fbo != 0 && g.tex != 0;
    if (!g.ok) debugLogWarn("[glow] cannot create the off-screen target");
    return g.ok;
}

bool ensureTarget(int w, int h) {
    if (g.w == w && g.h == h) return true;
    glBindTexture(GL_TEXTURE_2D, g.tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    GlApi::BindFramebuffer(GL_FRAMEBUFFER, g.fbo);
    GlApi::FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g.tex, 0);
    const GLenum st = GlApi::CheckFramebufferStatus(GL_FRAMEBUFFER);
    GlApi::BindFramebuffer(GL_FRAMEBUFFER, 0);
    if (st != GL_FRAMEBUFFER_COMPLETE) {
        debugLogWarnf("[glow] framebuffer incomplete (0x%x)", static_cast<unsigned>(st));
        g.ok = false;
        return false;
    }
    g.w = w;
    g.h = h;
    return true;
}

void toRgb(ImU32 c, float out[3]) {
    out[0] = static_cast<float>((c >> IM_COL32_R_SHIFT) & 0xFF) / 255.0f;
    out[1] = static_cast<float>((c >> IM_COL32_G_SHIFT) & 0xFF) / 255.0f;
    out[2] = static_cast<float>((c >> IM_COL32_B_SHIFT) & 0xFF) / 255.0f;
}

} // namespace

void draw(App& app, const layout::Rect& chat) {
    const float glow = app.wishGlow();
    if (glow <= 0.001f || chat.w < 16.0f || chat.h < 16.0f) return;
    if (!initOnce() || !g.ok) return;

    // A quarter of the card's size, the long side capped: the shader is a low
    // frequency field and linear filtering stretches it for free.
    int w = std::max(8, static_cast<int>(chat.w / 4.0f));
    int h = std::max(8, static_cast<int>(chat.h / 4.0f));
    const int cap = 320;
    if (w > cap || h > cap) {
        const float s = static_cast<float>(cap) / static_cast<float>(std::max(w, h));
        w = std::max(8, static_cast<int>(static_cast<float>(w) * s));
        h = std::max(8, static_cast<int>(static_cast<float>(h) * s));
    }
    if (!ensureTarget(w, h)) return;

    // Pastel colours from the theme: the window and surface faces pushed towards the
    // streaming / running / in-progress state fields. A theme switch only changes
    // these uniforms.
    const ui::Palette p = ui::palette();
    const ImU32 c0 = studio_theme::mix(p.window, studio_theme::field(&ThemeColors::phaseStreaming),
                                       0.55f);
    const ImU32 c1 =
        studio_theme::mix(p.surface, studio_theme::field(&ThemeColors::statusRunning), 0.50f);
    const ImU32 c2 =
        studio_theme::mix(p.window, studio_theme::field(&ThemeColors::todoInProgress), 0.45f);
    float k0[3], k1[3], k2[3];
    toRgb(c0, k0);
    toRgb(c1, k1);
    toRgb(c2, k2);

    // The shader clock is the studio's own accumulation: multiplying ImGui::GetTime()
    // by 0.5 while the idle pass dims the field would halve the timestamp and jump the
    // pattern's phase on every 0<->1 switch of wishGlowDim(). Accumulate so the motion
    // only slows down / speeds up, continuously.
    gGlowTime += static_cast<double>(std::min(ImGui::GetIO().DeltaTime, 0.1f)) *
                 (app.wishGlowDim() ? 0.5 : 1.0);
    const float t = static_cast<float>(gGlowTime);

    GLint fboPrev = 0;
    GLint vp[4] = {0, 0, 0, 0};
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &fboPrev);
    glGetIntegerv(GL_VIEWPORT, vp);
    const GLboolean hadDepth = glIsEnabled(GL_DEPTH_TEST);
    glDisable(GL_DEPTH_TEST);

    GlApi::BindFramebuffer(GL_FRAMEBUFFER, g.fbo);
    glViewport(0, 0, w, h);
    GlApi::UseProgram(g.prog);
    GlApi::Uniform1f(g.uTime, t);
    GlApi::Uniform2f(g.uRes, static_cast<GLfloat>(w), static_cast<GLfloat>(h));
    GlApi::Uniform3f(g.uC0, k0[0], k0[1], k0[2]);
    GlApi::Uniform3f(g.uC1, k1[0], k1[1], k1[2]);
    GlApi::Uniform3f(g.uC2, k2[0], k2[1], k2[2]);
    GlApi::BindVertexArray(g.vao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    GlApi::BindVertexArray(0);
    GlApi::UseProgram(0);
    glViewport(vp[0], vp[1], vp[2], vp[3]);
    GlApi::BindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(fboPrev));
    if (hadDepth) glEnable(GL_DEPTH_TEST);

    // Composite through ImGui: the alpha is the vertex colour's, so the gradient sits
    // over the card fill and under every bubble (which keeps its own opaque surface).
    float alpha = glow * 0.09f;
    if (app.wishGlowDim()) alpha *= 0.60f;
    if (app.busy()) alpha *= 1.10f;
    alpha = std::min(alpha, 0.14f);
    const ImU32 tint = IM_COL32(255, 255, 255, static_cast<int>(alpha * 255.0f + 0.5f));
    ImGui::GetWindowDrawList()->AddImage(static_cast<ImTextureID>(g.tex),
                                         ImVec2(chat.x, chat.y), ImVec2(chat.right(), chat.bottom()),
                                         ImVec2(0.0f, 1.0f), ImVec2(1.0f, 0.0f), tint);
}

void shutdown() {
    if (!g.tried) return;
    if (GlApi::DeleteProgram && g.prog) GlApi::DeleteProgram(g.prog);
    if (GlApi::DeleteFramebuffers && g.fbo) GlApi::DeleteFramebuffers(1, &g.fbo);
    if (GlApi::DeleteVertexArrays && g.vao) GlApi::DeleteVertexArrays(1, &g.vao);
    if (g.tex && glIsTexture(g.tex)) glDeleteTextures(1, &g.tex);
    g = Glow{};
    gGlowTime = 0.0;
}

} // namespace wish_glow
} // namespace studio
