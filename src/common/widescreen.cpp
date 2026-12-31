#include "common/widescreen.h"

#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "app/app.h"
#include "common/feng.h"
#include "common/fov.h"
#include "common/hud_art.h"
#include "common/options.h"
#include "gpu/ext.h"
#include "gpu/shaders.h"
#include "gpu/texture.h"
#include "core/log.h"
#include "kernel/kernel.h"
#include "xdk/d3d8.h"

using kernel::G;

namespace game {

namespace {

constexpr uint32_t kTanAcross = 0x40;
constexpr uint32_t kTanDown = 0x44;

// camera -> the aspect its projection is built with (ViewAspect), recorded at its SetFov, and its tangents' ratio
// then (the FoV setting scales both), so an entry left by another camera at the same address is not used
struct ViewShape {
    float aspect, tangents, widen;  // widen: what the across tangent was multiplied by
};

constexpr uint32_t kFrustumBuilt = 0x152;     // set by the frustum build (0x82E50), cleared by SetFov
constexpr uint32_t kCullBuilt = 0x153;        // the frustum moved to the camera's place (0x837D0), cleared by SetFov
constexpr uint32_t kProjectionDirty = 0x154;  // set by SetFov, the projection build (0x84290) rebuilds and clears it

float CurrentWidening() { return app::Widescreen() ? FrameWidening() : 1.0f; }
std::mutex g_aspects_lock;
std::unordered_map<uint32_t, ViewShape> g_aspects;
constexpr uint32_t kZAlways = 0x207;  // NV2A depth function
constexpr uint32_t kHudTag = 0x48554431;  // State::tag of the gameplay HUD's draws ("HUD1")
constexpr uint32_t kHudLeft = 0x4855444C, kHudRight = 0x48554452;
constexpr uint32_t kWholeTag = 0x57484C31;  // State::tag of a menu picture squeezed edges and all ("WHL1")

// FEng objects (name hash at +0x10) drawn edge to edge that other objects are placed over: the typewriter of the name
// entry screens, 640 units wide, whose keys' highlights are images of their own. Left on the frame's edges by the side
// rule it would be stretched while its highlights are squeezed into the middle.
bool SqueezedWhole(uint32_t name) {
    static const uint32_t keyboard = feng::Hash("Keyboard_OFF");
    return name == keyboard;
}

// the playing movie's frame size (0 none), which its texture has: its draw is placed for the widened frame already
std::atomic<uint32_t> g_movie{0};

// how a vertex program places its vertices: the game's 2D is drawn in screen pixels, either passed through or through
// an orthographic matrix (the 2D renderer's, 0x17E780, and the sprite batches'), its 3D through a perspective one
struct Placement {
    bool passthrough = false;  // oPos = v0
    int matrix = -1;           // oPos.x = dot(v0, c[matrix]) and on through c[matrix + 3] for w
    // then the viewport, as the XDK's screen space programs end: oPos.xyz * c[scale] / w + c[offset], -1 none
    int scale = -1, offset = -1;
};

// from the runtime's HLSL for the program: its own translation, so the patterns hold for this SDK
Placement Classify(const std::vector<uint32_t>& program) {
    Placement p;
    std::string h = gpu::VertexProgramHlsl(program, 0xFFFF);
    if (h.find("precise float4 mr = ((i.v0).xyzw);\n        oPos.xyzw = mr.xyzw;") != std::string::npos) {
        p.passthrough = true;
        return p;
    }
    size_t x = h.find("oPos.x = mr.x;");
    if (x == std::string::npos) return p;
    const std::string dot = "dot(((i.v0).xyzw), ((c[";
    size_t d = h.rfind(dot, x);
    if (d != std::string::npos && x - d < 80) p.matrix = std::atoi(h.c_str() + d + dot.size());
    // the sprite batches' program: the matrix gives clip space, the viewport (c[58], c[59]) the console's pixels
    // oPos * c[scale], then oPos * (1 / w) + c[offset] on a line of its own (other outputs can come between)
    const std::string scale = "mac_mul(((oPos).xyzw), ((c[", divide = "(mac_mul(((oPos).xyzw), ((R", offset = "+ ((c[";
    size_t s = h.find(scale, x);
    if (p.matrix >= 0 && s != std::string::npos) {
        p.scale = std::atoi(h.c_str() + s + scale.size());
        size_t d = h.find(divide, s);
        size_t o = d == std::string::npos ? d : h.find(offset, d);
        if (o != std::string::npos && h.find('\n', d) > o) p.offset = std::atoi(h.c_str() + o + offset.size());
    }
    return p;
}

// the console x range of a draw's vertices as its program places them (v0, passed through, or through the matrix and
// the viewport); false when its positions are not plain floats
bool DrawX(const gpu::Assembled& a, const Placement& p, const float (*vsc)[4], float& lo, float& hi) {
    if (!(a.regs & 1) || (a.decode & 0xF)) return false;
    const gpu::VertexElement& e = a.elements[0];
    if (e.buffer >= a.buffer_count) return false;
    uint32_t n = e.format == DXGI_FORMAT_R32G32B32A32_FLOAT ? 4
                 : e.format == DXGI_FORMAT_R32G32B32_FLOAT  ? 3
                 : e.format == DXGI_FORMAT_R32G32_FLOAT     ? 2
                                                            : 0;
    const gpu::VertexBuffer& b = a.buffers[e.buffer];
    if (!n || !b.src || !b.stride) return false;
    lo = 1e30f;
    hi = -1e30f;
    for (uint32_t i = 0; i < a.vertex_count; i++) {
        size_t at = size_t(i) * b.stride + e.offset;
        if (at + n * 4 > b.bytes) break;
        float v[4] = {0, 0, 0, 1};
        std::memcpy(v, b.src + at, n * 4);
        float x = v[0];
        if (!p.passthrough) {
            // w is 1: the draw is flat (c[matrix + 3] is 0 0 0 1)
            const float* m = vsc[p.matrix];
            x = v[0] * m[0] + v[1] * m[1] + v[2] * m[2] + v[3] * m[3];
            if (p.scale >= 0 && p.scale < 192) x *= vsc[p.scale][0];
            if (p.offset >= 0 && p.offset < 192) x += vsc[p.offset][0];
        }
        if (!std::isfinite(x)) return false;
        lo = std::min(lo, x);
        hi = std::max(hi, x);
    }
    return lo <= hi;
}

class Hud : public gpu::Extension {
public:
    // only the draw hooks, which both call
    bool Runs(app::Renderer r) const override { return r == app::Renderer::D3D12 || r == app::Renderer::Vulkan; }

    bool Bound(gpu::Context& c, const gpu::State&, gpu::TargetBase*, gpu::TargetBase*, bool) override {
        c.GuestSize(frame_w_, frame_h_);
        return false;
    }

    void BeginDraw(const gpu::State&) override { masked_ = movie_ = false; }

    // a texture with an opaque black border: a full screen mask like the sniper scope's, whose corners are on the
    // screen's edges; drawn in texture mode its middle keeps its shape and the border fills the sides
    void Decoded(const gpu::TextureDesc& d, const gpu::FormatInfo& f, uint32_t face, uint32_t level,
                 std::vector<uint8_t>& px, uint32_t pitch, uint8_t& flags) override {
        if (face || level || f.host != gpu::Host::BGRA8 || d.width < 16 || d.height < 16) return;
        auto black = [&](uint32_t x, uint32_t y) {
            const uint8_t* t = px.data() + size_t(y) * pitch + size_t(x) * 4;
            return t[0] < 8 && t[1] < 8 && t[2] < 8 && t[3] > 247;
        };
        for (uint32_t x = 0; x < d.width; x++)
            if (!black(x, 0) || !black(x, d.height - 1)) return;
        for (uint32_t y = 0; y < d.height; y++)
            if (!black(0, y) || !black(d.width - 1, y)) return;
        flags |= kMaskTexture;
        if (d.format == 0x0B && d.width == 256 && d.height == 256) CleanScopeMask(px.data(), pitch);
    }

    void Sampled(const gpu::TextureDesc& d, const gpu::TargetBase* t, uint8_t flags, gpu::TexInfo&) override {
        masked_ = masked_ || (flags & kMaskTexture);
        uint32_t movie = g_movie.load(std::memory_order_relaxed);
        if (!t && movie && d.width == (movie >> 16) && d.height == (movie & 0xFFFF)) {
            movie_ = true;
            if (movie != logged_) {
                logged_ = movie;
                LOGR("widescreen: movie %ux%u drawn for the %.2f frame", d.width, d.height, app::FrameAspect());
            }
        }
    }

    void ScreenX(const gpu::State& s, const gpu::Assembled& a, const float (*vsc)[4], const gpu::TargetBase* rt,
                 float* screen) override {
        // the frame's own target with a depth test that always passes, as the HUD and menus have it: no 3D effect
        // projected on the CPU
        bool depth = s.rs[gpu::kRsZEnable] && s.simple[gpu::kMZFunc >> 2] != kZAlways;
        if (!app::Widescreen() || movie_ || !rt || rt->gw != frame_w_ || rt->gh != frame_h_ || depth) return;
        if (!s.vs || !(s.vs_handle & 1)) return;
        const Placement& p = Lookup(*s.vs);
        bool flat = p.passthrough;
        if (p.matrix >= 0 && p.matrix + 3 < 192) {
            const float* w = vsc[p.matrix + 3];
            flat = std::fabs(w[0]) < 1e-6f && std::fabs(w[1]) < 1e-6f && std::fabs(w[2]) < 1e-6f &&
                   std::fabs(w[3] - 1.0f) < 1e-6f;
        }
        if (!flat) return;
        float widen = FrameWidening();
        screen[0] = 1.0f / widen;
        screen[1] = float(rt->gw) / 2;
        screen[2] = masked_ ? 1.0f : 0.0f;
        screen[3] = s.tag == kWholeTag ? 1.0f : 0.0f;
        if (s.tag == kHudLeft || s.tag == kHudRight) {
            float lo, hi;
            if (DrawX(a, p, vsc, lo, hi))
                PlaceSplitHud(screen, s.tag == kHudRight, lo, hi, float(rt->gw));
            return;
        }
        // the gameplay HUD's pieces placed by HUD Position and HUD Offset; the default (centre, 0) is the middle
        if (s.tag != kHudTag) return;
        bool edge = std::atomic_ref<bool>(Opt().hud_edge).load(std::memory_order_relaxed);
        uint32_t offset = std::atomic_ref<uint32_t>(Opt().hud_offset).load(std::memory_order_relaxed);
        float lo, hi;
        if ((edge || offset) && DrawX(a, p, vsc, lo, hi))
            screen[1] = HudCenter(lo, hi, float(rt->gw), widen, edge, offset);
    }

private:
    const Placement& Lookup(const gpu::VertexShader& vs) {
        uint64_t key = vs.hash ? vs.hash : gpu::Hash(vs.program.data(), vs.program.size() * 4) | 1;
        auto it = programs_.find(key);
        if (it == programs_.end()) it = programs_.emplace(key, Classify(vs.program)).first;
        return it->second;
    }

    static constexpr uint8_t kMaskTexture = 1;  // the extension's bit of the texture flags
    bool masked_ = false;  // the draw samples a kMaskTexture
    bool movie_ = false;   // the draw samples the playing movie's frame
    uint32_t logged_ = 0;
    uint32_t frame_w_ = 0, frame_h_ = 0;
    std::unordered_map<uint64_t, Placement> programs_;  // render thread only
};

}  // namespace

float FrameWidening() { return app::FrameAspect() / (4.0f / 3.0f); }

void WidenView(uint32_t camera) {
    if (!camera) return;
    float& across = G<float>(camera + kTanAcross);
    float widen = CurrentWidening();
    float down = G<float>(camera + kTanDown);
    float aspect = ViewAspect(std::atan(across), std::atan(down), widen);
    across *= widen;
    std::lock_guard<std::mutex> lock(g_aspects_lock);
    if (!(aspect > 0.0f) || !(down > 0.0f)) {
        g_aspects.erase(camera);
        return;
    }
    if (g_aspects.size() >= 64 && !g_aspects.count(camera)) g_aspects.clear();
    g_aspects[camera] = {aspect, across / down, widen};
}

void RefreshView(uint32_t camera) {
    if (!camera) return;
    float widen = CurrentWidening();
    float& across = G<float>(camera + kTanAcross);
    float down = G<float>(camera + kTanDown);
    if (!(down > 0.0f)) return;
    std::lock_guard<std::mutex> lock(g_aspects_lock);
    auto it = g_aspects.find(camera);
    if (it == g_aspects.end()) return;
    ViewShape& shape = it->second;
    if (widen == shape.widen) return;
    if (std::abs(across / down - shape.tangents) > shape.tangents * 1e-3f) return;  // not the view recorded
    float change = widen / shape.widen;
    across *= change;
    shape = {shape.aspect * change, shape.tangents * change, widen};
    G<uint8_t>(camera + kFrustumBuilt) = 0;
    G<uint8_t>(camera + kCullBuilt) = 0;
    G<uint8_t>(camera + kProjectionDirty) = 1;
}

void ProjectionAspect(X86Context& ctx) {
    // before the renderer's projection call: [esp] the full across angle in degrees, [esp+4] the aspect (H/V),
    // [esp+8] and [esp+0xC] near and far; the view in esi, its camera at [view + 0xE4]
    uint32_t camera = kernel::R32(ctx.esi + 0xE4);
    if (!camera) return;
    float down = G<float>(camera + kTanDown);
    if (!(down > 0.0f)) return;
    float tangents = G<float>(camera + kTanAcross) / down;
    ViewShape shape{};
    {
        std::lock_guard<std::mutex> lock(g_aspects_lock);
        auto it = g_aspects.find(camera);
        if (it == g_aspects.end()) return;
        shape = it->second;
    }
    if (std::abs(tangents - shape.tangents) > shape.tangents * 1e-3f) return;
    G<float>(ctx.esp + 4) = shape.aspect;
}

void MovieScale(X86Context& ctx) {
    // [esp+0x14] the x scale, [esp+0x20] the y scale (both the smaller fit), [esp+0x18]/[esp+0x1C] the screen and
    // [esp+0x24]/[esp+0x2C] the movie's width and height, as floats; the position is worked out from them after
    float screen_w = G<float>(ctx.esp + 0x18), screen_h = G<float>(ctx.esp + 0x1C);
    float movie_w = G<float>(ctx.esp + 0x24), movie_h = G<float>(ctx.esp + 0x2C);
    if (!(movie_w >= 1 && movie_h >= 1 && movie_w < 65536 && movie_h < 65536 && screen_w > 0 && screen_h > 0)) return;
    float widen = FrameWidening();
    float scale_x, scale_y;
    MovieFit(screen_w, screen_h, movie_w, movie_h, widen, scale_x, scale_y);
    G<float>(ctx.esp + 0x14) = scale_x;
    G<float>(ctx.esp + 0x20) = scale_y;
    g_movie = uint32_t(movie_w) << 16 | uint32_t(movie_h);
}

void MovieEnded() { g_movie = 0; }

void StartWidescreen() { gpu::SetExtension(std::make_unique<Hud>()); }

void DrawLoadingPicture(X86Context& ctx, uint8_t* base, void (*original)(X86Context&, uint8_t*)) {
    if (!app::Widescreen()) {
        original(ctx, base);
        return;
    }
    // Both callers pass the same 0..1 UV fan, uniform colour and z. Submit one triangle list in
    // its place using the sprite renderer's own primitive table (index 3 = D3DPT_TRIANGLELIST).
    uint32_t sp = ctx.esp;
    uint32_t quad = kernel::R32(sp + 4);
    auto triangles = LoadingPicture(G<LoadingVertex>(quad + 2 * sizeof(LoadingVertex)));
    ctx.esp -= sizeof(triangles) + 16;
    G<uint32_t>(ctx.esp) = kernel::R32(sp);
    G<uint32_t>(ctx.esp + 4) = ctx.esp + 16;
    G<uint32_t>(ctx.esp + 8) = uint32_t(triangles.size());
    G<uint32_t>(ctx.esp + 12) = 3;
    std::memcpy(base + ctx.esp + 16, triangles.data(), sizeof(triangles));
    original(ctx, base);
    ctx.esp = sp + 16;  // ret 12
}

void DrawHud(X86Context& ctx, uint8_t* base, void (*original)(X86Context&, uint8_t*), uint32_t view) {
    // the title's thread, which makes the draws: they carry the tag to the render thread with the rest of the state
    auto tag = [](uint32_t t) {
        std::lock_guard<d3d::DeviceLock> lock(d3d::Lock());
        d3d::State().tag = t;
    };
    // The device viewport is already full frame. The game still has this player's HUD rectangle.
    float x = G<float>(view), width = G<float>(view + 0x10);
    tag(width == 320.0f ? (x == 0 ? kHudLeft : kHudRight) : kHudTag);
    original(ctx, base);
    tag(0);
}

void DrawMenuObject(X86Context& ctx, uint8_t* base, void (*original)(X86Context&, uint8_t*)) {
    uint32_t object = G<uint32_t>(ctx.esp + 4);
    if (!object || !SqueezedWhole(G<uint32_t>(object + 0x10))) {
        original(ctx, base);
        return;
    }
    // the title's thread, as DrawHud; the tag before is put back, so a draw inside another tagged one keeps it
    uint32_t previous;
    {
        std::lock_guard<d3d::DeviceLock> lock(d3d::Lock());
        previous = d3d::State().tag;
        d3d::State().tag = kWholeTag;
    }
    original(ctx, base);
    std::lock_guard<d3d::DeviceLock> lock(d3d::Lock());
    d3d::State().tag = previous;
}

void ResetWidescreenShapes() {
    std::lock_guard<std::mutex> lock(g_aspects_lock);
    g_aspects.clear();
    g_movie = 0;
}

}  // namespace game
