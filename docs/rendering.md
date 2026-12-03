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
