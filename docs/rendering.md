# Rendering fixes

## Clear texels write no depth

The game sets its render states from state blocks. The block apply (thiscall block) sends each field that differs from
its cache, and it is the only place the game sets alpha test. Model draws reach it from the render command stream
(`0x184240`, a command that applies a block from the table at `[0x39D17C]`).

| | default.xbe | moh3rdc.xbe |
|---|---:|---:|
| State block apply | `0x17D010` | `0x1763E0` |

| Block field | Render state |
|---|---|
| `+0x10` | Z func |
| `+0x18` (byte) | alpha test enable |
| `+0x1C` | alpha ref |
| `+0x20` | alpha func |
| `+0x24` (byte) | textures on (off unbinds all four stages) |
| `+0x28` | alpha blend enable: 0 off, 1 on, other values leave it |
| `+0x30`, `+0x34`, `+0x38` | blend op, source blend, destination blend |
| `+0x48` | Z write enable; -1 takes the device setting's `+0x85` (on in game) |

Character meshes run blocks from their materials with blend op add, source alpha / inverse source alpha, Z write -1
and alpha test off. A texel of alpha 0 then adds no colour but still writes depth. A sleeve patch (for example the
sergeant's chevrons, a 64x64 P8 texture whose palette alpha is 0 around the insignia) is a mesh of its own, drawn before
the uniform under it: the uniform failed the depth test inside the patch's square, and what was behind the soldier
showed there. The console does the same.

`ApplyStateBlock` (`src/common/transparent_depth.cpp`) overrides the block apply. A block with alpha test off, Z write
1 or -1, blending on with op add, source alpha and destination inverse source alpha or one is applied with alpha test
on, func greater and ref 0; the block's fields are put back after the call, and the apply's caches hold what the device
was sent. With those blend factors a texel of alpha 0 leaves the target as it was, so only its depth (and stencil)
write is dropped. Partly clear texels (hair edges) still write depth, as before.

## Picture

The frame reaches the window through one full-screen blit (`BlitFrame`, `sdk/runtime/gpu/d3d12.cpp`). It applies, in
order, the game's gamma ramp, then the player's gamma and brightness (PC Options > Picture, `gamma` and `brightness`
in `settings.toml`). The F3 captures and the overlay (ImGui) are not changed.

- Gamma: each channel to the power 1 / gamma, 0.5 to 2.0 (`app::PictureGamma`). Above 1 brightens the mid tones,
  black and white stay.
- Brightness: the black level, -10 to +10 in steps of 0.025 (`app::PictureBlack`). Above 0, black is lifted to that
  level and the rest is scaled into what is left (`b + c(1 - b)`); below 0, that much is taken off and the rest
  stretched back to white (`(c - |b|) / (1 - |b|)`, clamped). White stays white either way.

The game's ramp comes from two functions, the only callers of `D3DDevice_SetGammaRamp`: one builds a ramp from base
ramps (`0x39CAD0` in default.xbe, red, green and blue, 256 bytes each) with a scale per channel and an offset, the
other sets a ramp it is given. The SDK keeps the ramp as a 256 x 1 lookup and skips it while it is the identity.

| | default.xbe | moh3rdc.xbe |
|---|---:|---:|
| Ramp from the base ramps (scales in XMM1 to XMM3, offset in XMM0) | `0x17089D` | `0x169C6D` |
| Ramp set from a given one | `0x170950` | `0x169D20` |
| `D3DDevice_SetGammaRamp` | `0x1BB7E0` | `0x1B4BE0` |

## Exclusive fullscreen on Vulkan

The window is a popup covering the monitor in fullscreen and borderless. Left to its default, a Vulkan driver may
give such a window the display exclusively; alt-tab then blanks the screen for a moment, as a mode change does.
Where the device has `VK_EXT_full_screen_exclusive` (with `VK_KHR_get_surface_capabilities2` on the instance), the
Vulkan renderer creates its swap chain with `VK_FULL_SCREEN_EXCLUSIVE_DISALLOWED_EXT`, so it stays composed as the
Direct3D 12 flip model swap chain does. The `vulkan:` start line in the log says whether it was refused or left to
the driver.

## Dust volumes

A room's floating dust is a dust volume: one draw of camera-facing quads that the game generates every frame from a
seeded random sequence, so the particles stay put. It is the Xbox's CPU version of the PS2's VU1 program
`MOHParticle`, and it computes the same values: the definition's colours and alphas are in the PS2's units (`0x80` is
1) and are scaled by 255/128 (`[0x1E6618]`) before packing, the half size is 2.5 times the definition's size times
0.5 (the PS2 works it out in screen space to the same size), and the blend comes from the definition (0 adds, 1
subtracts, 2 blends by alpha).

Before it emits a particle, the volume compares the particle's packed alpha (0 to 255) with a threshold kept on its
stack: 5, or 3 when the definition's largest alpha is under 7. The PS2 has no such test. Dust is made of many faint
particles, so in a dusty room it left out about half of them (181 of 341 quads in the 1_1 crate store). On the PS2
the particles' alphas run from 0 to 6 of its 128 (a GS dump of the 1_1 dock: 209 quads, alphas 0 to 6), so the test
keeps only those of alpha 3 and up.

A particle turns by (spin min + r * (spin max - spin min)) * 2pi * life * t, where r is its random number, t is its
age over 59.94 * life (50 * life on PAL), and spin min, spin max and life are the definition's `+0x94`, `+0x98` and
`+0x90`. The loop keeps the two terms on its stack: spin min * 2pi * life and (spin max - spin min) * 2pi * life. The
PS2 turns its dust in the rotating VU1 program beside `MOHParticle`, which gets the same t and computes
2pi * spin * t, with no life factor. The Xbox's dust therefore turns life times faster: 10.6 times in the 1_1 dock
(life 10.59, spin -0.062 to 0.198).

The texture's alpha counts twice as much on the PS2. Both versions hold the same bytes for the dust texture (the 1_1
smoke puff, Xbox `864A3D80`, PS2 PSMT8 with a CT32 CLUT, alpha up to 224 on both). The PS2 modulates (`Av * At >> 7`)
and blends (`(Cs - Cd) * As >> 7`) with 128 as 1, so 224 weighs 1.75; the Xbox's combiner multiplies the vertex alpha
by the texture alpha with 255 as 1. The vertex alpha is already scaled by 255/128, so each Xbox quad is half as opaque
as the PS2's. The colour is not affected: both modulate RGB with the texture's 0-255 values.

The volume fades each emission in and out, which the PS2 does not. When the definition's `+0xBC` and `+0xC0` (the t
at which the fade in ends and the one at which the fade out starts) are both non-zero, the volume's setup sets flag
`0x80` of its byte `+0x170` and the slopes at `+0x164`, `+0x168` and `+0x16C` (table below). Once per
emission the loop asks the flag's getter (virtual `+0x1AC`, co-op `+0x1A4`) and scales the particles' alpha by
t * `[+0x164]` below `+0xBC` and by t * `[+0x168]` + `[+0x16C]` above `+0xC0`. The PS2's volume has no such fields
(its flags word is at `+0x164`), and both of its VU1 programs only interpolate the alpha from the start colour to the
end colour over t, so its particles are brightest when they are young. In the 1_1 dock the Xbox's dust peaks at about
4 of the PS2's 128 and averages 1.4, against 6 and 2.0 in a PS2 GS dump of the same view. Positions are worked out
the same way on both (the start box plus the velocity times the age plus the emitter's terms): the PS2's particles
in that dump land on the Xbox's volumes' planes.

The volume draws its quads in one immediate mode batch with fog on, so they are fogged like the level, by depth
(linear from -25 to 55 there): at the dust's distance (depth 2 to 39 in the dock, 19 in the middle) about half of
their colour goes to the fog colour, and a faint quad's difference from what is behind it shrinks by two to three
times. The PS2 draws them with fog off (`FGE` 0 in the dump).

| | default.xbe | moh3rdc.xbe |
|---|---:|---:|
| Dust volume draw | `0xB1110` | `0xA5A90` |
| Threshold, from the loop's `esp` | `+0xEC` | `+0xFC` |
| Spin min term, from the loop's `esp` | `+0xB0` | `+0xB8` |
| Spin range term, from the loop's `esp` | `+0x14C` | `+0x1C0` |
| Alpha compared with the threshold | `0xB20AA` | `0xA6A4A` |
| Particle colour (r, g, b, a floats, 0-255), from the loop's `esp` | `+0xC0` | `+0xC0` |
| Call that writes it | `0xB4E20` | `0xA9800` |
| Last call before the comparison | `0xB4FA0` | `0xA9980` |
| Its return address | `0xB204A` | `0xA69EA` |
| Fade flag getter (virtual `+0x1AC`, co-op `+0x1A4`) | `0xB4CA0` | `0xA9680` |
| Its return address in the volume | `0xB1F1B` | `0xA68BE` |
| Fade setup (flag) / slopes | `0xB4820` / `0xB1070` | `0xA9200` / `0xA59F0` |
| Call that ends the batch (runs `D3DDevice_End`) | `0x17E880` | `0x177C50` |
| Its return address | `0xB2768` | `0xA7112` |
| `D3D_RenderState` | `0x1CC630` | `0x1C5A30` |

With PS2 Dust on (PC Options > Picture, `ps2_dust` in `settings.toml`, on by default), `Ps2DustParticle`
(`src/common/dust_cull.cpp`), which overrides that last call, sets the threshold to 0 and rewrites the spin terms to
spin min * 2pi and (spin max - spin min) * 2pi, reading the definition through `this` (`[[[ebx+0x140]+8]+8]`, each
field's value at `+8` of the object it points to). Called from the volume, the call is entered with the stack 0x40
below the loop's. Only particles that would pack to alpha 0 are then left out, and the dust turns at the PS2's rate.
After the call returns it doubles the particle's alpha (`+0xCC`, read next by the threshold test and the packing), so
the texture's alpha weighs as on the PS2; the alpha is at most about 30 there, so it is not clamped in practice.
`DustNoFade`, which overrides the fade flag getter, answers no when the volume asks, so every particle gets its alpha
unfaded as on the PS2. `EndDustUnfogged`, which overrides the batch end call, clears `D3DRS_FOGENABLE` (deferred state
92 in `D3D_RenderState`, read again at the draw) when called from the volume and puts it back after it, so the dust is
drawn unfogged as on the PS2.
