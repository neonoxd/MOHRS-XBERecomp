#include "common/dust_cull.h"

#include "common/options.h"
#include "kernel/kernel.h"

using kernel::R32;
using kernel::W32;

namespace game {

void DrawAllDust(X86Context& ctx, uint8_t* base, DustCall original, uint32_t ret, uint32_t threshold) {
    if (Opt().ps2_dust && R32(ctx.esp) == ret) W32(ctx.esp + 0x40 + threshold, 0);
    original(ctx, base);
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
