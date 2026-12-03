#pragma once
// The dust volume (0xB1110, co-op 0xA5A90; the PS2's MOHParticle VU1 program) draws a particle when its alpha, packed
// into 0-255, is above a threshold the function keeps on its stack: 5, or 3 when the definition's largest alpha is
// under 7. The PS2 draws every particle. The dust is made of many faint particles (alpha 0 to 6 of the PS2's 128), so
// the ones skipped held a good part of its density. The Xbox also draws the dust with fog on, which pulls its colour
// toward the fog colour by depth (about half at the dust's usual distance), where the PS2 draws it with fog off.
// With PS2 Dust on (PC Options > Picture, setting ps2_dust, off by default):
// - the threshold is set to 0, so only particles that would pack to alpha 0 are left out. It is set from the last
//   call before the comparison (0xB4FA0, co-op 0xA9980), which is entered with the stack 0x40 below the loop's.
// - D3DRS_FOGENABLE is cleared around the call that ends the dust's immediate mode batch (0x17E880, co-op 0x177C50,
//   which runs D3DDevice_End and so the draw) and put back after it.
#include <cstdint>

#include "cpu/x86_context.h"

namespace game {

using DustCall = void (*)(X86Context&, uint8_t*);
// ret: the dust loop's return address for this call; threshold: the threshold's offset from the loop's esp
void DrawAllDust(X86Context& ctx, uint8_t* base, DustCall original, uint32_t ret, uint32_t threshold);
// ret: the dust volume's return address for its batch end call; render_state: the XDK's D3D_RenderState table
void EndDustUnfogged(X86Context& ctx, uint8_t* base, DustCall original, uint32_t ret, uint32_t render_state);

}  // namespace game
