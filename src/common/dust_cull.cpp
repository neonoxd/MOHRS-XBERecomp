#include "common/dust_cull.h"

#include <bit>

#include "common/options.h"
#include "kernel/kernel.h"

using kernel::R32;
using kernel::W32;

namespace game {

namespace {

constexpr float kTwoPi = 6.2831855f;  // the volume's own 2pi, [0x1E14C0]

// a definition value: the field's object holds it at +8
float DefFloat(uint32_t def, uint32_t field) { return std::bit_cast<float>(R32(R32(def + field) + 8)); }

}  // namespace

void Ps2DustParticle(X86Context& ctx, uint8_t* base, DustCall original, const DustLoop& loop) {
    if (!Opt().ps2_dust || R32(ctx.esp) != loop.ret) return original(ctx, base);
    uint32_t sp = ctx.esp + 0x40;
    W32(sp + loop.threshold, 0);
    // the volume (ebx, kept across the loop) -> +0x140 -> +8 -> +8: the definition
    uint32_t def = R32(R32(R32(ctx.ebx + 0x140) + 8) + 8);
    float lo = DefFloat(def, 0x94) * kTwoPi;
    float hi = DefFloat(def, 0x98) * kTwoPi;
    W32(sp + loop.spin_min, std::bit_cast<uint32_t>(lo));
    W32(sp + loop.spin_range, std::bit_cast<uint32_t>(hi - lo));
    original(ctx, base);
    // the alpha the loop tests and packs next; the texture's alpha then weighs as on the PS2
    uint32_t alpha = sp + loop.colour + 12;
    float a = std::bit_cast<float>(R32(alpha)) * 2.0f;
    W32(alpha, std::bit_cast<uint32_t>(a < 255.0f ? a : 255.0f));
}

void DustNoFade(X86Context& ctx, uint8_t* base, DustCall original, uint32_t ret) {
    if (!Opt().ps2_dust || R32(ctx.esp) != ret) return original(ctx, base);
    kernel::Return(ctx, ctx.eax & ~0xFFu, 0);  // al = 0: no fade
}

void EndDustUnfogged(X86Context& ctx, uint8_t* base, DustCall original, uint32_t ret, uint32_t render_state) {
    if (!Opt().ps2_dust || R32(ctx.esp) != ret) return original(ctx, base);
    uint32_t fog = render_state + 92 * 4;  // D3DRS_FOGENABLE, a deferred state the next draw reads
    uint32_t was = R32(fog);
    W32(fog, 0);
    original(ctx, base);
    W32(fog, was);
}

}  // namespace game
