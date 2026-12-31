# Widescreen

The game draws a 640x480 4:3 frame only and never reads the console's widescreen flag. `widescreen` in
`settings.toml` (default on) or PC Options shows that frame stretched to the output's shape and widens the 3D view to
match. Off, or on an output narrower than 3:2, the frame is shown 4:3 with bars at the sides.

## Frame shape

`app::FrameAspect()` (`sdk/runtime/app/settings.cpp`) is the shape the frame is shown at: 4:3 without widescreen,
else the output's width over height (the resolution setting, or the desktop's), up to `GameInfo::widest_aspect`.
MOHRS sets that to 32:9, so 16:10, 16:9, 21:9 and 32:9 outputs are filled; a wider output gets bars at the sides.
With `widest_aspect` 0 (the SDK default) a widescreen frame is 16:9. The output is read again when the resolution
setting changes; resizing a window does not change the shape, the picture is fitted into it with bars.

`widen = FrameAspect / (4/3)`. Everything below uses it:

| Part | Where | What |
|---|---|---|
| Presentation | `BlitFrame`, `sdk/runtime/gpu/d3d12.cpp` and `vulkan.cpp` | the frame fitted into the window at `FrameAspect` |
| 3D view | `WidenView`, after `SetFov` (default.xbe `0x82BA0`, moh3rdc.xbe `0x754F0`) | the camera's horizontal tangent (`+0x40`) times `widen`, vertical kept (Hor+) |
| 3D projection's aspect | `ProjectionAspect`, `[[hook]]` before the renderer call in the projection build | the game's own angle ratio times `widen`, see below |
| HUD, text, menus | `Hud::ScreenX`, `src/common/widescreen.cpp` | 2D draws on the frame squeezed toward the centre by `1/widen`, so they keep their shape in the middle 4:3 |
| Full-screen masks | `Hud::Decoded` | textures with an opaque black border (the sniper scope) keep their shape, the border fills the sides |
| Menu mouse, overlays, cursor | `menu_pointer.h`, `game_info.cpp`, `quick_save.cpp`, `software_cursor.cpp` | placed on the same fitted picture |

The squeeze leaves a vertex on the frame's left or right edge where it is, so full-width 2D quads (loading screens,
the cinematic letterbox bars, fades) stay full width.

### Loading pictures

The mission name is part of the 1024x512 loading picture. The game draws the stars separately and clears a
32x32 black square behind each on every update. Stretching the whole picture while squeezing the stars moves
those squares over the ends of long names.

`DrawLoadingPicture` intercepts the two picture calls to the sprite renderer. In widescreen it replaces the
four-vertex fan with a triangle list. The upper sixth has seams at 1/16 and 15/16 of the width, both in black.
The HUD shader squeezes the part between them with the stars and leaves the outer edges at the sides of the
frame. The split runs through the black gap below the letters. The illustration below it and the separate
progress bar keep their full width. At 4:3 the original fan is used.

| | default.xbe | moh3rdc.xbe |
|---|---|---|
| Sprite renderer (thiscall, vertices, count, primitive) | `0xB6DD0` | `0xAB670` |
| Picture call with progress bar | `0xFCB9D` | `0xF56AD` |
| Picture call without progress bar | `0xFD08B` | `0xF5B9B` |
| Bar and star updates | `0xFD280` | `0xF5D90` |

### Sniper scope

The Springfield's 256×256 scope texture has its vertical wire in column 129. The view center falls between
texels 127 and 128. The fire routine (`0x1506C0` / `0x149A90`) uses the weapon direction at `+0x320` / `+0x330`
and applies random spread from the weapon definition at `+0x5C`. The scope image plays no part in that calculation.

At upload, `Hud::Decoded` checks the opaque black border. `CleanScopeMask` matches the vertical wire and the
horizontal alpha pattern across columns 55 through 200. It interpolates the old wire column from its neighbors,
clears the faint echoes on rows 124 and 131, and centers both wires on the middle pair of texels using the
average horizontal opacity. Only the decoded upload buffer changes. This applies at every aspect ratio on
both renderers.

### Pictures squeezed whole

The name entry screens (`ProfileNameEntry`, `CoopProfileNameEntry`, `MPProfileNameEntry`, `SaveProfileKeyboard`,
`VirtualKeyboard`, `OnlineVirtualKeyboard`) draw a typewriter, the object `Keyboard_OFF` (texture 1024x512), 640
units wide and centred: edge to edge on the 640 wide frame, so the side rule would leave it stretched. Each key's
highlight is its own 64x64 image (`Key_On_A` and so on, the button objects named after the keys) placed over it and
squeezed like any other menu draw, so they would land off their keys and look too small.

`game::DrawMenuObject` (`src/common/widescreen.cpp`) overrides the FEng object draw callbacks, which get the object
at `[esp+4]` and issue its sprite's draw before they return (`0xB6B90` ends with `D3DDevice_End`). For an object
whose name hash (`+0x10`) is `Keyboard_OFF` it sets `gpu::State::tag` to the whole-picture tag for the draw and puts
the previous tag back after. `ScreenX` sets `screen.w` for a draw with that tag, and the vertex shader squeezes its
edge vertices too, so the typewriter keeps its shape in the middle 4:3 under its highlights.

| | default.xbe | moh3rdc.xbe |
|---|---|---|
| Base FEng render object callback | `0x1164E0` | `0x10EFB0` |
| ShellManager render override | `0x125E10` | `0x11FE90` |
| Sprite quad draw (begin, four vertices, `D3DDevice_End`) | `0xB6B90` | `0xAB430` |

The player camera's near plane is pulled in while the view is widened, see [fov.md](fov.md).

## Renderers

The HUD squeeze is a renderer extension (`Hud`, `src/common/widescreen.cpp`, installed by `StartWidescreen`). It
uses only the draw hooks of `sdk/runtime/gpu/ext.h` (`Bound` for the frame's size, `BeginDraw`, `Decoded`,
`Sampled`, `ScreenX`), which the Direct3D 12 and Vulkan renderers call; `ScreenX` fills `DrawConstants::screen`
(scale, centre, texture mode, edges too), which the vertex shader code shared by both applies. `Hud::Runs` names those two, so `renderer` in `settings.toml`
picks either. Direct3D 11 does not call the hooks: with it set, `gpu::Renderer` draws with Direct3D 12 instead.
The Direct3D 12 only parts of the interface (target keys and formats, `Resolve`, the command list) are in
`ext_d3d12.h`.

## Projection

The view's projection build (default.xbe `0x84290`, moh3rdc.xbe `0x76BE0`, camera at `[view + 0xE4]`) does not
use the camera's vertical tangent. It passes the renderer (default.xbe `0x1743A0`, moh3rdc.xbe `0x16D770`) the full
horizontal angle `H = 2 atan(+0x40)` in degrees and `aspect = H / V`, the ratio of the full angles
(`V = 2 atan(+0x44)`). The renderer scales x by `cot(H/2)` and y by `cot(H/2) * aspect`. It keeps the angle and
the aspect at `+0x130` / `+0x134` and builds them again when the viewport changes (`0x174860`).

The player's own view is `SetFov(35, 26.25)` degrees half, so `aspect` is 4/3 and the 4:3 frame has square pixels.
A wider tangent raises `H / V` by less than its own factor (86.07 / 52.5 = 1.64 at 16:9, not 1.78), so the y scale
drops: the picture is flattened and the vertical view grows (55.4 to 59.3 degrees at 16:9). Scaling both tangents
for the FoV setting changes the ratio too.

`WidenView` records each camera's aspect, `ViewAspect` (`src/common/fov.h`): its `SetFov` half angles' ratio times
`widen`, with the camera's tangent ratio after the change. The `[[hook]]` `ProjectionAspect` at the renderer call
(default.xbe `0x843DB`, moh3rdc.xbe `0x76D2B`; `[esp]` the angle, `[esp+4]` the aspect, `[esp+8]` / `[esp+0xC]`
near and far, `esi` the view) puts that aspect in place while the camera's tangents still have the recorded ratio.
x is then `cot` of the widened angle and y the game's own, so the shown frame keeps square pixels and the vertical
view of the 4:3 game. At 4:3 and FoV 70 the aspect is the game's. The frustum build (`0x82E50`, moh3rdc.xbe
`0x757A0`) reads the tangents themselves and is not changed.

The first-person model's camera (`0xE33B0` copies the world camera with `0x834D0`) calls `SetFov` too and is
recorded the same way.

While the game is paused nothing calls `SetFov`, but the world is still drawn behind the pause screen. So that
switching widescreen (or the output's shape) there shows at once, the record also keeps the widening applied to
the tangent. `RefreshView`, at the start of the projection build (the `0x84290` / `0x76BE0` overrides), compares it
with the current one; when they differ and the camera's tangents still have the recorded ratio, it scales the
tangent and the recorded aspect by the change and clears the camera's frustum and culling flags (`+0x152`, `+0x153`)
and sets its projection flag (`+0x154`), as `SetFov` does, so the game builds them again.

## HUD position

HUD Options' **HUD Position** (`hud_edge`) and **HUD Offset** (`hud_offset`, 0 to 10, see [menus.md](menus.md))
move the gameplay HUD's pieces sideways on the widened frame. The menus and every other 2D draw keep the squeeze
toward the middle.

The gameplay HUD is drawn by one function, which draws the compass, the ammo counter, the crosshair and the rest:

| | default.xbe | moh3rdc.xbe |
|---|---|---|
| HUD draw (thiscall, one argument) | `0x11B560` | `0x115600` |

`game::DrawHud` (`X86_FUNC` override of it) sets `gpu::State::tag` to the HUD's tag for the draws it makes and back
to 0 after. The tag is part of the state the title thread records with each draw, so the render thread sees it on
exactly those draws. The extension's `ScreenX` gets the draw's assembled vertices: for a tagged draw it reads the
console x of each vertex and moves the centre the draw is squeezed toward (`game::HudCenter`,
`src/common/widescreen.h`). The x is `v0.x` for a program that passes `v0` through (the text), and for one with a
matrix `dot(v0, c[m])`; the sprite program (the compass, the ammo and grenade icons, the crosshair) then applies the
viewport, `* c[58].x / w + c[59].x` (320 and 320 on the 640 wide frame), which `Classify` finds after the matrix:

| Draw | Centre |
|---|---|
| across the frame's middle (crosshair, centred text, full-width masks) | the middle, as before |
| left of the middle (the compass) | `in / (1 - 1/widen)` |
| right of the middle (the ammo counter and weapon name) | `w - in / (1 - 1/widen)` |

A left piece is then drawn at `x / widen + in`: with `in` 0 the HUD's 4:3 layout sits against the frame's left
edge (its margins squeezed with it), with `in = gap = w/2 * (1 - 1/widen)` it is where the squeeze puts it. Center
starts at `gap` and each offset step moves it out by `kHudOffsetStep` (2.5% of the frame's width); Edge starts at 0
and each step moves it in. Neither goes past the other's place. The gap is 8.3% of the width at 16:10, 12.5% at 16:9,
21.4% at 21:9 and 31.2% at 32:9. Without widescreen (or at 4:3) nothing is squeezed and nothing moves.

A draw whose positions are not plain floats is left in the middle. Pieces the HUD draw does not make (subtitles,
the pause menu, the PC overlays) are not moved. The render scale is one
factor for both axes (from the output's height), so the frame's horizontal resolution is stretched by `widen`.

### Split screen

The device viewport covers the whole frame during the HUD pass. The game keeps the current player's HUD
rectangle separately. `DrawHud` reads its left coordinate and width before the original function runs.

| HUD rectangle | default.xbe | moh3rdc.xbe |
|---|---|---|
| Left (float) | `0x1FF5A0` | `0x1F76C0` |
| Width (float) | `0x1FF5B0` | `0x1F76D0` |

Two stacked views use the full width and the placement rules above. For three or four players the width is
320. Each draw carries a left or right tag. `PlaceSplitHud` keeps the compact HUD together around x = 160 or 480
regardless of HUD Position and Offset. The two divider bars stay in frame coordinates. A black-bordered scope
quad covering the view sets `screen.w` negative so both ends stay fixed, including the end at the divider.
The shader widens the sampled texture coordinate range around 0.5 to preserve the shape of the sight.

## Movies

Mission intro and outro movies (`.mad`, EA MAD) come in two shapes:

| Movies | Frame | Shape |
|---|---|---|
| `lv_Nin` for 1_2 to 1_9 and 1_11 | 320x144 | 20:9 |
| `lv_Nout`, `Lv_1out`, except 1_9 | 640x288 | 20:9 |
| `lv_1in`, `lv_1inlg`, `logo` (1_16) | 320x224 | 10:7 |
| `demo` (1_16), `Lv_9out` | 640x448 | 10:7 |

The movie player (default.xbe `0xFC170`, moh3rdc.xbe `0xF4C80`, its only caller `0xFC5F0`) fits the movie to the
screen with one scale, `min(screen w / movie w, screen h / movie h)`, centres it and draws it as one quad through
the 2D renderer (renderer `0x1A39E0`, vtable `0x1FAD64`: `+4` position, `+8` x and y scale, `+0xC` draw; quad
`0x1A3560`). On the 640x480 screen a 20:9 movie is 640x288 with bars above and below.

The `[[hook]]` `MovieScale` at the FLD after the fit (default.xbe `0xFC372`, moh3rdc.xbe `0xF4E82`) replaces the two
scales the player passes on. Its stack there:

| | Offset |
|---|---|
| x scale (also used for the x position) | `[esp+0x14]` |
| screen width, height | `[esp+0x18]`, `[esp+0x1C]` |
| y scale (also used for the y position) | `[esp+0x20]` |
| movie width, height (floats) | `[esp+0x24]`, `[esp+0x2C]` |

`MovieFit` (`src/common/widescreen.h`): `y scale = min(screen h / movie h, screen w * widen / movie w)`,
`x scale = y scale / widen`. On the stretched frame the movie keeps its shape at the largest size that fits; at 4:3
it is the game's own fit. A 20:9 movie fills the width at 16:9 (bars above and below) and the height at 21:9 (narrow
bars at the sides); a 10:7 movie fills the height.

The hook also records the movie's size, and the extension's `Sampled` marks a draw that samples a texture of exactly
that size as the movie: `ScreenX` does not squeeze it. The size is cleared when the player returns
(`X86_FUNC` override of `0xFC170` / `0xF4C80`). The first movie draw of each size logs
`widescreen: movie WxH drawn for the A frame`.

## Tests

```powershell
cmd /c "tools\dev.bat clang++ -std=c++20 -Isrc -Isdk/runtime tests/movie_fit_test.cpp -o re/movie_fit_test.exe"
& re/movie_fit_test.exe
cmd /c "tools\dev.bat clang++ -std=c++20 -Isrc tests/menu_pointer_test.cpp -o re/menu_pointer_test.exe"
& re/menu_pointer_test.exe
cmd /c "tools\dev.bat clang++ -std=c++20 -Isrc -Isdk/runtime tests/hud_place_test.cpp -o re/hud_place_test.exe"
& re/hud_place_test.exe
cmd /c "tools\dev.bat clang++ -std=c++20 -Isrc tests/hud_art_test.cpp -o re/hud_art_test.exe"
& re/hud_art_test.exe
```

`movie_fit_test` checks the game's fit at 4:3 and, for each movie shape from 16:10 to 32:9, that the shape is kept,
the movie stays inside the frame and fills its width or height. `menu_pointer_test` maps pointer positions at 4:3,
16:9 and 21:9. `hud_place_test` checks `HudCenter` from 16:10 to 32:9: the middle kept for centre 0 and for a draw
across it, edge 0 against the edges, and each offset step in or out, stopping at the other mode's place.
`hud_art_test` checks the Midnight Raid title's proportions and clearance from the stars, full frame coverage
from 4:3 to 32:9, and the scope cleanup on matching and nonmatching alpha patterns.
