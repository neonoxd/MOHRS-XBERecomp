#pragma once
// Widescreen: MOHRS draws 4:3 only (it never reads the video flags). With app::Widescreen() the runtime shows its 4:3
// frame stretched to app::FrameAspect(), the output's own shape from 16:10 to 32:9 (GameInfo::widest_aspect); the 3D
// view is widened to match, keeping the vertical field of view (Hor+), and the HUD, text and menus are squeezed back
// to their shape in the middle 4:3 of the frame. Movies are placed for the stretched frame and not squeezed. The
// gameplay HUD's pieces can sit at the frame's edges instead (HUD Position and HUD Offset in HUD Options).
#include <algorithm>
#include <cstdint>

#include "cpu/x86_context.h"

namespace game {

// how much wider than 4:3 the frame is shown: 1 without widescreen
float FrameWidening();

// after the camera's SetFov(half width, half height) (default.xbe 0x82BA0): its half angles in radians go in as their
// tangents at +0x40 (across) and +0x44 (down), which the projection and the view frustum's planes are built from.
// Widens the across tangent and records the aspect the camera's projection is to be built with (ViewAspect).
void WidenView(uint32_t camera);

// before the view's projection build (default.xbe 0x84290, moh3rdc.xbe 0x76BE0): a camera whose SetFov has not run
// since widescreen or the frame's shape changed (the paused game's) gets the new widening, and its projection and
// frustum are built again
void RefreshView(uint32_t camera);

// [[hook]] before the view's projection build calls the renderer (default.xbe 0x843DB, moh3rdc.xbe 0x76D2B): the
// aspect WidenView recorded for the view's camera in place of the game's angle ratio
void ProjectionAspect(X86Context& ctx);

// the renderer extension that squeezes the 2D draws; before the renderer starts
void StartWidescreen();
// an in-place reboot: the cameras and movies are gone with the machine
void ResetWidescreenShapes();

// The full-screen picture in the loading draws with and without the bar and stars.
void DrawLoadingPicture(X86Context& ctx, uint8_t* base, void (*original)(X86Context&, uint8_t*));

// HUD Offset's step: a fraction of the shown frame's width
inline constexpr float kHudOffsetStep = 0.025f;
inline constexpr uint32_t kHudOffsetMax = 10;

// The centre a gameplay HUD draw is squeezed toward (console x drawn at center + (x - center) / widen), for a draw
// from lo to hi across a frame w console pixels wide. A draw across the middle keeps the middle. One left of it (the
// compass) is drawn x / widen + in, one right of it (the ammo) mirrored: in 0 puts the HUD's 4:3 layout against the
// frame's edges, in = gap the middle 4:3 as the menus. Centre mode starts at gap and moves out by offset steps, edge
// mode starts at 0 and moves in, neither past the other's place.
inline float HudCenter(float lo, float hi, float w, float widen, bool edge, uint32_t offset) {
    float mid = w / 2;
    if (!(widen > 1.0f) || !(hi < mid || lo > mid)) return mid;
    float squeeze = 1.0f - 1.0f / widen;
    float gap = mid * squeeze;
    float move = float(std::min(offset, kHudOffsetMax)) * kHudOffsetStep * w;
    float in = edge ? std::min(move, gap) : std::max(gap - move, 0.0f);
    float c = in / squeeze;
    return hi < mid ? c : w - c;
}

// The three- and four-player HUD has one compact layout per quadrant. Its timer and ammo can straddle
// the sight, so keep the group together. Player one also draws both dividers in full-frame coordinates.
inline void PlaceSplitHud(float* screen, bool right, float lo, float hi, float width) {
    float half = width / 2;
    float left = right ? half : 0;
    screen[1] = left + half / 2;
    if (lo <= left + 0.5f && hi >= left + half - 1.5f) {
        // A mask covers the entire view, right up to its inside edge. Scale its UVs only.
        if (screen[2] != 0) screen[3] = -1;
        else screen[0] = 1;
    } else if (lo >= half - 1.5f && lo < half && hi > half && hi <= half + 1.5f) {
        screen[0] = 1;
    }
}

// [[hook]]-style override of the gameplay HUD's draw (default.xbe 0x11B560, moh3rdc.xbe 0x115600, thiscall, ret 4):
// its draws are tagged for the extension, which places them by HUD Position and HUD Offset
void DrawHud(X86Context& ctx, uint8_t* base, void (*original)(X86Context&, uint8_t*), uint32_t view);

// override of the FEng object draw callbacks (default.xbe 0x1164E0 and ShellManager's 0x125E10, moh3rdc.xbe 0x10EFB0
// and 0x11FE90; thiscall, the object at [esp+4]): a picture drawn edge to edge that other objects line up with (the
// name entry screens' typewriter) is squeezed whole, its edges too, instead of being left full width
void DrawMenuObject(X86Context& ctx, uint8_t* base, void (*original)(X86Context&, uint8_t*));

// A movie's scales on a screen_w x screen_h console screen shown widen times wider than 4:3: as large as fits, its
// shape kept on the stretched frame, so an x scale widen times smaller than the y scale. Widen 1 is the game's fit.
inline void MovieFit(float screen_w, float screen_h, float movie_w, float movie_h, float widen, float& scale_x,
                     float& scale_y) {
    scale_y = std::min(screen_h / movie_h, screen_w * widen / movie_w);
    scale_x = scale_y / widen;
}

// [[hook]] in the movie player (default 0xFC170, co-op 0xF4C80) at the FLD after its fit (0xFC372 / 0xF4E82): the
// scales for the widened frame, and the movie's size for the extension, whose draw then is not squeezed
void MovieScale(X86Context& ctx);
// after the movie player returns
void MovieEnded();

}  // namespace game
