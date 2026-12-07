#pragma once
// What the Direct3D 12 renderer lends an extension (ext.h): its targets and its device. An extension that casts to
// these runs on Direct3D 12 alone (Extension::Runs).
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d12.h>
#include <wrl/client.h>

#include "gpu/ext.h"

namespace gpu {

// a console surface the Direct3D 12 renderer draws into; the TargetBase its hooks get
struct Target : TargetBase {
    Microsoft::WRL::ComPtr<ID3D12Resource> res;
    uint32_t view = 0;
    D3D12_RESOURCE_STATES state = D3D12_RESOURCE_STATE_COMMON;
    Microsoft::WRL::ComPtr<ID3D12Resource> fb;  // copy read by draws that sample the target they render to
    D3D12_RESOURCE_STATES fb_state = D3D12_RESOURCE_STATE_COPY_DEST;
};

// the Context the Direct3D 12 renderer passes
class D3D12Context : public Context {
public:
    virtual ID3D12Device* Device() = 0;
    virtual ID3D12GraphicsCommandList* List() = 0;
    virtual void Transition(ID3D12Resource* r, D3D12_RESOURCE_STATES& cur, D3D12_RESOURCE_STATES want) = 0;
    virtual void Release(Microsoft::WRL::ComPtr<ID3D12Resource> r) = 0;  // once the GPU is past this frame
    virtual D3D12_CPU_DESCRIPTOR_HANDLE View(const Target& t) = 0;       // a colour target's RTV
    virtual void Unbind() = 0;                                           // the next draw binds its targets again
    virtual ID3D12Resource* Feedback(Target& t) = 0;                     // a copy of t to read while drawing to it
    // src over the bound viewport; taps per axis, colour times mul
    virtual void Blit(ID3D12Resource* src, DXGI_FORMAT fmt, const float uvrect[4], bool gamma, bool alpha, uint32_t taps, float mul,
                      DXGI_FORMAT rtv) = 0;
    // a full screen pass: hlsl holds vs and entry, src is t0 to t2, p is b1, blend >= 0 blends by that factor
    virtual void Pass(const char* hlsl, const char* entry, DXGI_FORMAT rtv, D3D12_CPU_DESCRIPTOR_HANDLE rh, uint32_t w, uint32_t h,
                      ID3D12Resource* const src[3], const DXGI_FORMAT fmt[3], const float p[8], float blend) = 0;
    virtual void Capture(Target& t, const char* tag, float mul) = 0;  // F3: saves t as NNNN_tag_data
};

}  // namespace gpu
