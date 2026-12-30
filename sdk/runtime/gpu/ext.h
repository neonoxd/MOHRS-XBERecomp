#pragma once
// A game's additions to the renderer: hooks at fixed points of the console path, none of which run without one.
// This part names no graphics API; ext_d3d12.h adds what the Direct3D 12 renderer lends an extension.
#include <cstdint>
#include <memory>
#include <vector>

#include "app/app.h"
#include "gpu/shaders.h"
#include "gpu/state.h"
#include "gpu/target.h"
#include "gpu/texture.h"
#include "gpu/vertex.h"

namespace gpu {

// what every renderer lends an extension, on the render thread; Direct3D 12's is a D3D12Context (ext_d3d12.h)
class Context {
public:
    virtual float Scale() const = 0;                             // render scale
    virtual void GuestSize(uint32_t& w, uint32_t& h) const = 0;  // the title's back buffer
    virtual uint64_t Presents() const = 0;
};

// The draw hooks (Settings, Reset, BeginDraw, EndDraw, Bound, Sampled, Decoded, Constants, ScreenX) are called by
// the Direct3D 12 and Vulkan renderers. Shaders, TargetKey, MakeTarget, Sample, Resolve, Bound's true and the
// D3D12Context are Direct3D 12's only: an extension that uses them runs on Direct3D 12 alone (Runs).
class Extension {
public:
    virtual ~Extension() = default;
    // the renderers that call every hook this extension relies on; any other setting is drawn with Direct3D 12
    virtual bool Runs(app::Renderer r) const { return r == app::Renderer::D3D12; }
    virtual const ShaderHooks* Shaders() const { return nullptr; }
    // settings at init and each present; true remakes every target
    virtual bool Settings() { return false; }
    // after Init, and after the targets were dropped for a remake
    virtual void Reset(Context&) {}
    // a surface looked up as a target: false leaves it unbound, key picks another copy of it
    virtual bool TargetKey(const Surface&, bool /*depth*/, uint64_t& /*key*/) { return true; }
    // a new target: scale from the render scale, fmt of a colour target
    virtual void MakeTarget(const Surface&, bool /*depth*/, uint32_t /*gw*/, uint32_t /*gh*/, float& /*scale*/, DXGI_FORMAT& /*fmt*/) {}
    virtual void BeginDraw(const State&) {}
    virtual void EndDraw() {}
    // targets bound for a draw; true binds them again (Direct3D 12)
    virtual bool Bound(Context&, const State&, TargetBase* /*rt*/, TargetBase* /*ds*/, bool /*pretransformed*/) { return false; }
    // stage samples surface data: key picks the copy, k its texels per render scale texel, box allows the spread taps
    virtual void Sample(uint32_t /*data*/, bool /*depth*/, int /*stage*/, uint64_t& /*key*/, float& /*k*/, bool& /*box*/) {}
    // bound: the target, or a texture with the flags Decoded gave it
    virtual void Sampled(const TextureDesc&, const TargetBase*, uint8_t /*flags*/, TexInfo&) {}
    // a texture level decoded for upload. Edits affect only this upload, not the guest texture.
    virtual void Decoded(const TextureDesc&, const FormatInfo&, uint32_t /*face*/, uint32_t /*level*/, std::vector<uint8_t>& /*px*/,
                         uint32_t /*pitch*/, uint8_t& /*flags*/) {}
    // a draw's constants: the vertex registers as uploaded, DrawConstants::ext; src_blend 1 without blending
    virtual void Constants(float (*/*vsc*/)[4], float* /*ext*/, const TargetBase* /*rt*/, uint32_t /*src_blend*/) {}
    // a draw's screen x, screen = scale, center, texture mode, edges too: console pixels drawn at
    // center + (x - center) * scale, a vertex on the target's left or right edge kept there unless edges too is non
    // zero, and in texture mode (non zero) that vertex's first texture coordinate scaled out from 0.5 by 1 / scale
    // instead; vsc the vertex registers as uploaded. Untouched (scale 1) draws as the console does. a: the draw's vertices, as the input assembler reads them.
    virtual void ScreenX(const State&, const Assembled& /*a*/, const float (*/*vsc*/)[4], const TargetBase* /*rt*/,
                         float* /*screen*/) {}
    // a target with range other than 1 is read, copied or presented
    virtual void Resolve(Context&, TargetBase&) {}
};

inline std::unique_ptr<Extension> g_extension;

// before the backend is made
inline void SetExtension(std::unique_ptr<Extension> e) {
    g_extension = std::move(e);
    g_shader_hooks = g_extension ? g_extension->Shaders() : nullptr;
}

}  // namespace gpu
