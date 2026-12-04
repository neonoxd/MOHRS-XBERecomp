#pragma once
// The dust volume (0xB1110, co-op 0xA5A90) is the Xbox's CPU version of the PS2's VU1 particle programs. Its dust
// differs from the PS2's in five ways, which PS2 Dust (PC Options > Picture, setting ps2_dust, on by default)
// takes back:
// - it draws a particle when its alpha, packed into 0-255, is above a threshold kept on its stack: 5, or 3 when the
//   definition's largest alpha is under 7. The PS2 draws every particle. The dust is made of many faint particles
//   (alpha 0 to 6 of the PS2's 128), so the ones skipped held a good part of its density. PS2 Dust sets the
//   threshold to 0, so only particles that would pack to alpha 0 are left out.
// - it turns a particle by (spin min + random * (spin max - spin min)) * 2pi * life * t, where t is its age over
//   59.94 * life (the definition's +0x94, +0x98 and +0x90), so spin is in turns a second. The PS2's program (the
//   rotating one beside MOHParticle) leaves life out: spin * t turns, life times slower. PS2 Dust rewrites the two
//   terms the loop keeps on its stack to spin min * 2pi and (spin max - spin min) * 2pi.
// - its texture's alpha counts half as much. Both versions hold the same texture bytes (the 1_1 smoke puff's alpha
//   runs up to 224), and the PS2 modulates and blends with 128 as 1 (224 is 1.75), where the Xbox's combiner reads
//   255 as 1. The particle's own alpha is already scaled by 255/128, so its quads were half as opaque as the PS2's.
//   PS2 Dust doubles the particle's alpha after the loop computes it (about 0 to 15 of 255 there, before the doubling).
// - it draws its batch with fog on, which pulls its colour toward the fog colour by depth (about half at the dust's
//   usual distance), where the PS2 draws it with fog off. PS2 Dust clears D3DRS_FOGENABLE around the call that ends
//   the batch (0x17E880, co-op 0x177C50, which runs D3DDevice_End and so the draw) and puts it back after it.
// - it fades each emission in and out: when the definition's +0xBC and +0xC0 (t where the fade in ends and the
//   fade out starts) are both set, the volume's flag 0x80 at +0x170 is on (0xB4820, co-op 0xA9200) and the loop
//   scales the alpha by t * [+0x164] below +0xBC and by t * [+0x168] + [+0x16C] above +0xC0 (slopes set by 0xB1070,
//   co-op 0xA59F0). The PS2's volume has no such fields (its flags sit at +0x164) and its programs only lerp the alpha
//   from the start colour to the end colour over t, so young particles are at their brightest. The 1_1 dock's
//   dust peaks at about 4 of the PS2's 128 on the Xbox and 6 on the PS2. PS2 Dust has the flag's getter (virtual
//   +0x1AC = 0xB4CA0, co-op +0x1A4 = 0xA9680) answer no when the loop asks.
// The threshold and the spin terms are set from the last call before the particle's alpha test (0xB4FA0, co-op
// 0xA9980), which is entered with the stack 0x40 below the loop's.
#include <cstdint>

#include "cpu/x86_context.h"

namespace game {

using DustCall = void (*)(X86Context&, uint8_t*);

// the dust loop's return address from its last call before the alpha test, and stack offsets from the loop's esp
struct DustLoop {
    uint32_t ret;
    uint32_t threshold;
    uint32_t spin_min;    // spin min * 2pi * life
    uint32_t spin_range;  // (spin max - spin min) * 2pi * life
    uint32_t colour;      // the particle's colour, 4 floats r g b a in 0-255 (0xB4E20 / 0xA9800 writes it)
};
void Ps2DustParticle(X86Context& ctx, uint8_t* base, DustCall original, const DustLoop& loop);
// ret: the dust volume's return address for its batch end call; render_state: the XDK's D3D_RenderState table
// ret: the dust loop's return address from its fade flag call (virtual 0xB4CA0 / 0xA9680, fastcall, no arguments)
void DustNoFade(X86Context& ctx, uint8_t* base, DustCall original, uint32_t ret);
void EndDustUnfogged(X86Context& ctx, uint8_t* base, DustCall original, uint32_t ret, uint32_t render_state);

}  // namespace game
