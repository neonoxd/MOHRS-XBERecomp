// Hooks for moh3rdc.xbe (co-op). A strong definition replaces the recompiled function at that address. The same
// game functions as in src/game/hooks.cpp, found by their bytes in this build of the game code.
#include "coop/deck_attack.h"
#include "common/mouse_look.h"
#include "common/cheats.h"
#include "common/controller_routing.h"
#include "common/custom_movement.h"
#include "common/dust_cull.h"
#include "common/fov.h"
#include "common/frame_timing.h"
#include "common/keep_bodies.h"
#include "common/loop_seam.h"
#include "common/mission_timer.h"
#include "common/modern_aim.h"
#include "common/options_menu.h"
#include "common/button_prompts.h"
#include "common/pad_map.h"
#include "common/pool_lock.h"
#include "common/script_guard.h"
#include "common/menu_mouse.h"
#include "common/stream_lock.h"
#include "common/test_hooks.h"
#include "common/transparent_depth.h"
#include "common/weapon_select.h"
#include "common/widescreen.h"
#include "common/mouse_keyboard.h"
#include "core/log.h"
#include "kernel/kernel.h"
#include "xdk/d3d8.h"
#include "xdk/hle.h"

using kernel::R32;

X86_EXTERN_FUNC(__imp__sub_0015AA90);
X86_FUNC(sub_0015AA90) {
    game::UpdateControllerMode({0x23E5B1, 0x23A615, 0x23A616, 0x206F90, 0x206F91});
    input::SetFrontEnd(kernel::G<uint8_t>(0x23E5B1) != 0);
    input::SetSaveMenu(kernel::G<uint8_t>(0x23C959) != 0);  // the in-game menu's save byte (docs/input.md)
    padmap::Publish(padmap::kCoopLayout);  // each port's controller layout (src/common/pad_map.h)
    __imp__sub_0015AA90(ctx, base);
}

// the main gameplay frame, default.xbe's 0xA4A90 (its "Gameloop Update" profile name): the cheats applied, the
// players being live there (src/common/cheats.h), and the level's time published for the overlay
// (src/common/mission_timer.h)
X86_EXTERN_FUNC(__imp__sub_00098A40);
X86_FUNC(sub_00098A40) {
    game::CheatFrame(ctx, game::kCoopCheats);
    game::MissionTimerFrame(game::kCoopMissionTimer);
    __imp__sub_00098A40(ctx, base);
}

// the player's holder insert, default.xbe's 0xDF320 (src/common/cheats.h)
X86_EXTERN_FUNC(__imp__sub_000D3400);
X86_FUNC(sub_000D3400) {
    game::CheatRingBuilt(ctx.ecx);
    __imp__sub_000D3400(ctx, base);
}

// the small-block pools' search and free, default.xbe's 0x111BE0 and 0x111C30 (src/common/pool_lock.h)
X86_EXTERN_FUNC(__imp__sub_0010A760);
X86_FUNC(sub_0010A760) { game::LockedPool(ctx, base, __imp__sub_0010A760); }
X86_EXTERN_FUNC(__imp__sub_0010A7B0);
X86_FUNC(sub_0010A7B0) { game::LockedPool(ctx, base, __imp__sub_0010A7B0); }

// the EA stream library's packet take, default.xbe's 0x165390, under its stream's lock (src/common/stream_lock.h)
X86_EXTERN_FUNC(__imp__sub_0015E760);
X86_FUNC(sub_0015E760) { game::LockedStreamTake(ctx, base, __imp__sub_0015E760, game::kCoopStreams); }

// render state blocks, default.xbe's 0x17D010: clear texels of a blended, depth writing block write no depth
// (src/common/transparent_depth.h)
X86_EXTERN_FUNC(__imp__sub_001763E0);
X86_FUNC(sub_001763E0) { game::ApplyStateBlock(ctx, base, __imp__sub_001763E0); }

// PS2 Dust, default.xbe's 0xB4FA0 (src/common/dust_cull.h): 0xA9980 is the last call before 0xA5A90 compares a
// particle's alpha with the threshold at its [esp+0xFC] and turns it by [esp+0xB8] + random * [esp+0x1C0]; its
// colour is at [esp+0xC0]
X86_EXTERN_FUNC(__imp__sub_000A9980);
X86_FUNC(sub_000A9980) {
    static constexpr game::DustLoop kLoop{0xA69EA, 0xFC, 0xB8, 0x1C0, 0xC0};
    game::Ps2DustParticle(ctx, base, __imp__sub_000A9980, kLoop);
}
// without the fade, default.xbe's 0xB4CA0: 0xA9680 is the volume's fade flag getter (virtual +0x1A4), which 0xA5A90
// calls once per emission
X86_EXTERN_FUNC(__imp__sub_000A9680);
X86_FUNC(sub_000A9680) { game::DustNoFade(ctx, base, __imp__sub_000A9680, 0xA68BE); }
// and unfogged, default.xbe's 0x17E880: 0x177C50 ends 0xA5A90's batch, which draws it
X86_EXTERN_FUNC(__imp__sub_00177C50);
X86_FUNC(sub_00177C50) { game::EndDustUnfogged(ctx, base, __imp__sub_00177C50, 0xA7112, 0x1C5A30); }

// the script's native call opcode, default.xbe's 0x497D0 (src/common/script_guard.h): a native given a destroyed
// script object does not run
X86_EXTERN_FUNC(__imp__sub_0004C920);
X86_FUNC(sub_0004C920) {
    if (game::NativeOnDestroyed(ctx, game::kCoopScripts)) return;
    // the player's script starting a switch a weapon key asked for (src/common/weapon_select.h)
    game::WeaponNative(game::RunningNative(game::kCoopScripts), game::kCoopWeapons);
    __imp__sub_0004C920(ctx, base);
}
// a slot lookup (0xD2D60) with no owner, which the native 0x3AD30 makes when its second object is null: none found
// (src/common/script_guard.h)
X86_EXTERN_FUNC(__imp__sub_000C7810);
X86_FUNC(sub_000C7810) {
    if (!game::SlotLookupWithoutOwner(ctx)) __imp__sub_000C7810(ctx, base);
}

// Weapon keys (src/common/weapon_select.h): the input manager's action query and the weapon select, default.xbe's
// 0xB83E0 and 0xD8720
X86_EXTERN_FUNC(__imp__sub_000ACC80);
X86_FUNC(sub_000ACC80) {
    uint32_t index = R32(ctx.esp + 4), action = kernel::G<uint16_t>(ctx.esp + 8);
    __imp__sub_000ACC80(ctx, base);
    game::WeaponSwitchQuery(ctx, index, action, game::kCoopWeapons);
    game::MovementQuery(ctx, index, action);
}

// the player's update and movement step, default.xbe's 0xDB530 and 0xE0E50 (player vtable 0x1E1D18 slots +0x10,
// +0x1C): Custom Movement (src/common/custom_movement.h)
X86_EXTERN_FUNC(__imp__sub_000D4BF0);
X86_FUNC(sub_000D4BF0) {
    uint32_t player = ctx.ecx;
    game::MovementUpdateBegin(ctx, game::kCoopMovement);
    __imp__sub_000D4BF0(ctx, base);
    game::MovementUpdateEnd(player, game::kCoopMovement);
}
X86_EXTERN_FUNC(__imp__sub_000D8DD0);
X86_FUNC(sub_000D8DD0) {
    game::MovementStep(ctx, game::kCoopMovement);
    __imp__sub_000D8DD0(ctx, base);
}
// the player's contact pair handler (player vtable +0x24), default.xbe's 0xDEFA0: the floors Custom Movement goes up
X86_EXTERN_FUNC(__imp__sub_000D3040);
X86_FUNC(sub_000D3040) {
    game::MovementContact(ctx);
    __imp__sub_000D3040(ctx, base);
}
// an explosion's apply to one object in reach, default.xbe's 0x14B020 (vtable 0x1EB6D8 slot +4): with Custom
// Movement a player's own blast does them no damage and pushes them
X86_EXTERN_FUNC(__imp__sub_00144360);
X86_FUNC(sub_00144360) { game::MovementBlast(ctx, base, __imp__sub_00144360, game::kCoopMovement); }
// the player's view shake start, default.xbe's 0xD6670: lighter for one's own blast
X86_EXTERN_FUNC(__imp__sub_000CB3B0);
X86_FUNC(sub_000CB3B0) {
    game::MovementShake(ctx);
    __imp__sub_000CB3B0(ctx, base);
}
X86_EXTERN_FUNC(__imp__sub_000CD820);
X86_FUNC(sub_000CD820) {
    game::WeaponSelect(ctx, game::kCoopWeapons);
    __imp__sub_000CD820(ctx, base);
}

// post a message to an object's script (0x4ADB0): a weapon key's switch message no handler took
// (src/common/weapon_select.h)
X86_EXTERN_FUNC(__imp__sub_0004DF00);
X86_FUNC(sub_0004DF00) {
    uint32_t target = R32(ctx.esp + 4), message = R32(ctx.esp + 8);
    // 0x51DB0 notifies the spawn script when its aircraft is removed.
    if (R32(ctx.esp) == 0x51E03 && message == 0x17C) game::DeckPlaneRemoved(ctx, target);
    __imp__sub_0004DF00(ctx, base);
    game::WeaponSwitchPosted(target, message, (ctx.eax & 0xFF) != 0, game::kCoopWeapons);
}

// the script system's frame update, default.xbe's 0x4C0F0: at the console's 30 Hz in the 60 FPS and unlocked modes
X86_EXTERN_FUNC(__imp__sub_0004F220);
X86_FUNC(sub_0004F220) {
    if (game::ScriptFrame(ctx)) __imp__sub_0004F220(ctx, base);
    else kernel::Return(ctx, ctx.eax, 0);
}

// the script system's message queue function, default.xbe's 0x481F0 (src/common/frame_timing.h)
X86_EXTERN_FUNC(__imp__sub_0004B340);
X86_FUNC(sub_0004B340) { game::QueuePost(ctx, base, __imp__sub_0004B340, 0x24D974); }

// the entity manager's update, default.xbe's 0xFAB00: short steps carried over in the 60 FPS and unlocked modes
X86_EXTERN_FUNC(__imp__sub_000F35D0);
X86_FUNC(sub_000F35D0) {
    if (game::EntityStep(ctx)) __imp__sub_000F35D0(ctx, base);
    else kernel::Return(ctx, ctx.eax, 1);
}

// the player's view shake and recoil update, default.xbe's 0xD6700: at the console's 30 Hz in the 60 FPS and
// unlocked modes
X86_EXTERN_FUNC(__imp__sub_000CB440);
X86_FUNC(sub_000CB440) {
    if (game::ShakeFrame(ctx)) __imp__sub_000CB440(ctx, base);
    else kernel::Return(ctx, ctx.eax, 3);
}

// the game's vertex helper, stdcall (position, color): SetVertexDataColor(3) and
// SetVertexData4f(-1), one call each per vertex of every effect (38 callers); here the values go to the primitive
// directly (docs/performance.md)
X86_FUNC(sub_001776C0) {
    (void)base;
    uint32_t pos = kernel::R32(ctx.esp + 4), color = kernel::R32(ctx.esp + 8);
    d3d::ImmediateColor(3, kernel::R32(color));
    float v[4] = {kernel::G<float>(pos), kernel::G<float>(pos + 4), kernel::G<float>(pos + 8), kernel::G<float>(pos + 12)};
    d3d::ImmediateData(0, v);
    kernel::Return(ctx, ctx.eax, 2);
}

// the game state's SetCurrentLevel(mission, level), which the boot calls at 0x125E3 and 0x125FD
X86_EXTERN_FUNC(__imp__sub_0008FB00);
X86_FUNC(sub_0008FB00) {
    game::PickStartLevel(ctx);
    __imp__sub_0008FB00(ctx, base);
}

// the config's GetString(key, buffer, size), which reads data\game.cfg; true when the key exists. 0x1071B0 has the
// same bytes, but the movie keys (0x949AD, 0x914AF, 0x914EB, 0x949D2) are read through this one
X86_EXTERN_FUNC(__imp__sub_00107280);
X86_FUNC(sub_00107280) {
    uint32_t key = R32(ctx.esp + 4), buffer = R32(ctx.esp + 8), size = R32(ctx.esp + 12);
    __imp__sub_00107280(ctx, base);
    if (ctx.eax & 0xFF) game::SkipMovie(key, buffer, size);
}

// Mouse look, using the native player-to-port assignments (default.xbe's input manager at 0x271188).
constexpr uint32_t kPlayers = 0x265278;
// [[hook]] 0xD8A1E in the player's look update 0xD8980: esi the player, before the stick's rates are added.
void MouseLook(X86Context& ctx, uint8_t*) {
    game::MouseLook(ctx, kPlayers, 0x266618, game::kCoopMouseLook);
    game::WeaponScope(ctx.esi, game::kCoopWeapons);
}
// [[hook]] 0xD6151 in the mounted gun branch of 0xD4BF0, before angle integration and the native co-op limits.
void TurretLook(X86Context& ctx, uint8_t*) { game::TurretLook(ctx, kPlayers, 0x266618, game::kCoopMouseLook); }

// the camera's SetFov(half width, half height) in radians (thiscall, ret 8), the bytes of default.xbe's 0x82BA0: the
// view widened for 16:9
X86_EXTERN_FUNC(__imp__sub_000754F0);
X86_FUNC(sub_000754F0) {
    uint32_t camera = ctx.ecx;
    __imp__sub_000754F0(ctx, base);
    game::WidenView(camera);
    game::AdjustPlayerFov(camera, kPlayers, 0x1F54B8, 0x1230);
}

// the view's projection build 0x76BE0: [[hook]] 0x76D2B before its renderer call gives the projection the aspect
// recorded at SetFov, so widening the view does not change the picture's shape (docs/widescreen.md)
void ProjectionAspect(X86Context& ctx, uint8_t*) { game::ProjectionAspect(ctx); }

// the movie player (docs/widescreen.md): [[hook]] 0xF4E82 sets its scales for the widened frame
void MovieScale(X86Context& ctx, uint8_t*) { game::MovieScale(ctx); }
X86_EXTERN_FUNC(__imp__sub_000F4C80);
X86_FUNC(sub_000F4C80) {
    game::MovieStarted();
    __imp__sub_000F4C80(ctx, base);
    game::MovieEnded();
}
// the movie player's skip callback (cdecl (movie player), al 0 stops the movie), passed by the level load
// 0x96290: every movie skippable, the EA logo and Pearl Harbor too (their byte 0 is cleared at 0x96397), one press
// skipping one movie (src/common/test_hooks.h)
X86_EXTERN_FUNC(__imp__sub_000948A0);
X86_FUNC(sub_000948A0) {
    game::MovieSkippable(R32(ctx.esp + 4));
    __imp__sub_000948A0(ctx, base);
    game::MovieSkipPress(ctx);
}
// the rest of a level's load after its movie, default.xbe's 0xA3020: the loading screen set up when a skipped boot
// movie left it empty (src/common/test_hooks.h)
X86_EXTERN_FUNC(__imp__sub_00096200);
X86_FUNC(sub_00096200) {
    game::BootLoadScreen(ctx, game::kCoopLoadScreen);
    __imp__sub_00096200(ctx, base);
}
// The loading picture only, default.xbe's 0xB6DD0.
X86_EXTERN_FUNC(__imp__sub_000AB670);
X86_FUNC(sub_000AB670) {
    uint32_t caller = R32(ctx.esp);
    if (caller == 0xF56B2 || caller == 0xF5BA0)
        game::DrawLoadingPicture(ctx, base, __imp__sub_000AB670);
    else
        __imp__sub_000AB670(ctx, base);
}
// the gameplay HUD's draw (docs/widescreen.md), default.xbe's 0x11B560: its draws tagged for HUD Position and Offset
X86_EXTERN_FUNC(__imp__sub_00115600);
X86_FUNC(sub_00115600) { game::DrawHud(ctx, base, __imp__sub_00115600, 0x1F76C0); }

// Keep Bodies (src/common/keep_bodies.h) and MOHRS_CORPSE_TRACE (src/common/test_hooks.h). kSoldiers: the first AI
// soldier record (next +0xC)
constexpr uint32_t kSoldiers = 0x256BE0;
// an AI soldier's record destroy (record vtable +8, fastcall)
X86_EXTERN_FUNC(__imp__sub_00052CF0);
X86_FUNC(sub_00052CF0) {
    game::TraceSoldierRemoval(ctx);
    __imp__sub_00052CF0(ctx, base);
}
// [[hook]] 0x52D2D, the record destroy's model removal (esi the record); true goes past it to 0x52D5D
bool KeepBodyModel(X86Context& ctx, uint8_t*) { return game::KeepBodyModel(ctx, game::kCoopBodies); }
// [[hook]] 0xC2EBD, the model release's world removal (esi the model); true goes past it to 0xC2EC8
bool KeepBodyInWorld(X86Context& ctx, uint8_t*) { return game::KeepBodyInWorld(ctx, game::kCoopBodies); }
// [[hook]] 0xF2030, the world's draw after its objects' loop (esi the world, ebp the view)
void DrawBodies(X86Context& ctx, uint8_t*) { game::DrawBodies(ctx, game::kCoopBodies); }
// the AI controllers' projectile watch list removal (cdecl entry): passed over for a body's controller, which left
// the list when the body was kept
X86_EXTERN_FUNC(__imp__sub_00027420);
X86_FUNC(sub_00027420) {
    if (game::OnWatchList(R32(ctx.esp + 4), game::kCoopBodies)) __imp__sub_00027420(ctx, base);
    else kernel::Return(ctx, ctx.eax, 0);
}
// an object's removal from the world (thiscall world, object): MOHRS_CORPSE_TRACE
X86_EXTERN_FUNC(__imp__sub_000F2EB0);
X86_FUNC(sub_000F2EB0) {
    game::TraceWorldRemoval(ctx, kSoldiers, R32(ctx.esp + 4), "leaves the world");
    __imp__sub_000F2EB0(ctx, base);
}
// the soldier model's fade (vtable +0x1B0: thiscall model, seconds; ret 4)
X86_EXTERN_FUNC(__imp__sub_000DD940);
X86_FUNC(sub_000DD940) {
    uint32_t model = ctx.ecx;
    __imp__sub_000DD940(ctx, base);
    game::KeepBodyFade(model, game::kCoopBodies);
}
// the deferred-delete pass, each game loop update
X86_EXTERN_FUNC(__imp__sub_000F0FE0);
X86_FUNC(sub_000F0FE0) {
    game::KeepBodiesPass(ctx, game::kCoopBodies);
    __imp__sub_000F0FE0(ctx, base);
}
// a game object pool's creation (thiscall pool, size, count, flags; ret 0xC): the soldier models and the part pool
// get room for the bodies. Should the larger block not be had, the pool is made with the game's count.
X86_EXTERN_FUNC(__imp__sub_000C6940);
X86_FUNC(sub_000C6940) {
    uint32_t esp = ctx.esp, count = R32(esp + 8);
    uint32_t more = game::ModelPoolCount(ctx.ecx, count, game::kCoopBodies);
    uint32_t pool = ctx.ecx;
    kernel::W32(esp + 8, more);
    __imp__sub_000C6940(ctx, base);
    if (ctx.eax || more == count) return;
    LOGR("keep bodies: no room for %u more objects in pool %08X", more - count, pool);
    ctx.esp = esp;
    ctx.ecx = pool;
    kernel::W32(esp + 8, count);
    __imp__sub_000C6940(ctx, base);
}
// a level's AI records start (lists, count and limit)
X86_EXTERN_FUNC(__imp__sub_000519F0);
X86_FUNC(sub_000519F0) {
    game::ForgetBodies();
    __imp__sub_000519F0(ctx, base);
}
// the level's shutdown ("Gameloop_Shutdown"): the bodies are freed while the world and the pools are still there
X86_EXTERN_FUNC(__imp__sub_000965B0);
X86_FUNC(sub_000965B0) {
    game::BodiesShutdown(ctx, game::kCoopBodies, true);
    __imp__sub_000965B0(ctx, base);
    game::BodiesShutdown(ctx, game::kCoopBodies, false);
}

// The player's near plane pulled in while the view is wider than the original (src/common/fov.h, docs/fov.md):
// the frustum build 0x757A0 and the projection build 0x76BE0 (camera at [view + 0xE4]), default.xbe's 0x82E50/0x84290
X86_EXTERN_FUNC(__imp__sub_000757A0);
X86_FUNC(sub_000757A0) {
    game::PlayerNearPlane near(ctx.ecx, kPlayers, 0x1F54B8, 0x1230);
    __imp__sub_000757A0(ctx, base);
}
X86_EXTERN_FUNC(__imp__sub_00076BE0);
X86_FUNC(sub_00076BE0) {
    game::RefreshView(R32(ctx.ecx + 0xE4));  // widescreen switched while paused (docs/widescreen.md)
    game::PlayerNearPlane near(R32(ctx.ecx + 0xE4), kPlayers, 0x1F54B8, 0x1230);
    __imp__sub_00076BE0(ctx, base);
}

// 60 fps (src/common/test_hooks.h): [[hook]]s on the frame's end compares of the blanks passed with 2, eax at 0x13AFF and
// ecx at 0x13B1A
void FrameWaitEax(X86Context& ctx, uint8_t*) { game::FrameWait(ctx.eax); }
void FrameWaitEcx(X86Context& ctx, uint8_t*) { game::FrameWait(ctx.ecx); }

void FrameDelta(X86Context& ctx, uint8_t*) {
    game::FrameDelta(ctx);
    game::TimingFrame(ctx.xmm[0].f[0], 0x265278, 0x23C9D0);
}
void MissionTicks(X86Context& ctx, uint8_t*) { game::MissionTicks(ctx); }
void MenuTicks(X86Context& ctx, uint8_t*) { game::MenuTicks(ctx); }
void PopupTicks(X86Context& ctx, uint8_t*) { game::PopupTicks(ctx); }
void MessageTicks(X86Context& ctx, uint8_t*) { game::MessageTicks(ctx); }
// [[hook]]s in the soldier AI brain: goal timer ticks at 0x19056, threat memory decay at 0x21F58
void BrainTicks(X86Context& ctx, uint8_t*) { game::BrainTicks(ctx); }
void ThreatDecay(X86Context& ctx, uint8_t*) { game::ThreatDecay(ctx); }
// [[hook]] 0x782EE in the light update 0x782E0: its keyframe ticks
void LightTicks(X86Context& ctx, uint8_t*) { game::LightTicks(ctx); }
// [[hook]] 0xCBA9A in the footstep and landing sounds 0xCB910, default.xbe's 0xD6DFA in 0xD6C70
void LandingTicks(X86Context& ctx, uint8_t*) { game::LandingTicks(ctx); }
// [[hook]] 0x627E9 in the clip channel update 0x62720, default.xbe's 0x6FDA9 in 0x6FCE0: loop seams
void LoopSeam(X86Context& ctx, uint8_t*) { game::LoopSeam(ctx, game::kCoopLoopSeam); }
void FloorRayWorld(X86Context& ctx, uint8_t*) { game::FloorRayWorld(ctx); }
// [[hook]] 0xD4EB9 in the player update 0xD4BF0, default.xbe's 0xDB7C4: Custom Movement's rules
void MovementGround(X86Context& ctx, uint8_t*) {
    game::MovementGround(ctx, (ctx.ebx & 0xFF) != 0, game::kCoopMovement);
}
// [[hook]]s in the player update 0xD4BF0 (src/common/modern_aim.h), default.xbe's in 0xDB530: ModernAim at 0xD52D6
// (0xDBB48), 0xD55AD (0xDBDEE) and 0xD5635 (0xDBE75), ModernAimWalk at 0xD6A1A (0xDCF41); the aim block at 0xD5981
// (0xDC1D2) and the join at 0xD6F60 (0xDD4A2)
bool ModernAim(X86Context& ctx, uint8_t*) { return game::ModernAim(ctx, game::kCoopAim); }
bool ModernAimWalk(X86Context& ctx, uint8_t*) { return game::ModernAimWalk(ctx, game::kCoopAim); }
bool ModernAimHold(X86Context& ctx, uint8_t*) { return game::ModernAimHold(ctx, game::kCoopAim); }
void ModernAimWalked(X86Context& ctx, uint8_t*) { game::ModernAimWalked(ctx, game::kCoopAim); }
// [[hook]] 0xD56C4 in the player update 0xD4BF0, default.xbe's 0xDBF04: the eye raise and lower (src/common/modern_aim.h)
void EyeHold(X86Context& ctx, uint8_t*) { game::EyeHold(ctx, game::kCoopAim); }
// [[hook]] 0xD7C4B in the player update 0xD4BF0, default.xbe's 0xDDE60: the move event's ground speed
void LeanStill(X86Context& ctx, uint8_t*) { game::LeanStill(ctx, game::kCoopAim); }
// the lean 0xCF1A0 (src/common/modern_aim.h): slower with the lean key, held out when the strafe centres; default.xbe's 0xD9A20
X86_EXTERN_FUNC(__imp__sub_000CF1A0);
X86_FUNC(sub_000CF1A0) { game::Lean(ctx, base, __imp__sub_000CF1A0, game::kCoopAim); }
void FloorRayRetry(X86Context& ctx, uint8_t*) {
    game::FloorRayRetry(ctx, {0x90, 0xE0, 0x50, 0x13DF00, 0x13BBE0, 0x13BD80, 0x6D290});
}
void ResetLoadingAnimation(X86Context&, uint8_t*) { game::ResetLoadingAnimation(); }
void LoadingAnimation(X86Context& ctx, uint8_t*) { game::LoadingAnimation(ctx); }
void ResetPopupAnimation(X86Context&, uint8_t*) { game::ResetPopupAnimation(); }
void PopupAnimation(X86Context& ctx, uint8_t*) { game::PopupAnimation(ctx); }
// [[hook]] 0x625B4, the animation event scan's loop wrap branch; true goes to its forward scan at 0x6254D
bool AnimEventFirstScan(X86Context& ctx, uint8_t*) { return game::AnimEventFirstScan(ctx); }
// [[hook]] 0xD75F5, a mounted gun's firing kick; true goes past it to 0xD7848. Its seat oscillator steps at 0xD774D
// (step at player +0xE7C), the shared one at 0xD77BC (step in XMM2)
bool MountedKick(X86Context& ctx, uint8_t*) { return game::MountedKickSkip(ctx); }
// [[hook]] 0xDD523, a dead soldier model's contact posting 0xAB to its script; true goes to the return at 0xDD6ED
bool DeadContactPost(X86Context& ctx, uint8_t*) { return game::DeadContactPost(ctx); }
void MountedKickSeatStep(X86Context& ctx, uint8_t*) { game::MountedKickStep(ctx, kernel::G<float>(ctx.esi + 0xE7C)); }
void MountedKickStep(X86Context& ctx, uint8_t*) { game::MountedKickStep(ctx, ctx.xmm[2].f[0]); }
// [[hook]] 0xD77F7, the fire button's release test (fire held in the byte at [esp+0xF], 0 here); true keeps it held
// this frame: the byte 1 for the store at 0xD7848
bool HoldFireRelease(X86Context& ctx, uint8_t*) {
    if (!game::HoldFireRelease(ctx.esi, {0x24D96C, 0x24D978})) return false;
    kernel::G<uint8_t>(ctx.esp + 0xF) = 1;
    return true;
}
// [[hook]]s after keep = 1 - drag in the particle updates: 0x9C156 (keep XMM7, seconds XMM3), 0xA06E0 (XMM1, XMM0)
void ParticleDragTimed(X86Context& ctx, uint8_t*) { game::ParticleDrag(ctx.xmm[7].f[0], ctx.xmm[3].f[0]); }
void ParticleDragPooled(X86Context& ctx, uint8_t*) { game::ParticleDrag(ctx.xmm[1].f[0], ctx.xmm[0].f[0]); }
// [[hook]] 0x14A5B2 in a weapon's fire routine 0x149A90 (default.xbe's 0x151234), before the refire ticks in XMM0 are
// added to its timer
void RefireTime(X86Context& ctx, uint8_t*) { game::RefireTime(ctx.xmm[0].f[0]); }

// a weapon's state update, default.xbe's 0x151320 (thiscall (time, no-fire flag), ret 8): its time for RefireTime
X86_EXTERN_FUNC(__imp__sub_0014A6A0);
X86_FUNC(sub_0014A6A0) {
    game::WeaponUpdate(ctx);
    __imp__sub_0014A6A0(ctx, base);
    game::WeaponUpdateDone();
}

// an animation graph's update, default.xbe's 0x69BD0 (thiscall (time), ret 4): Quick Reload (src/common/cheats.h)
X86_EXTERN_FUNC(__imp__sub_0005C5A0);
X86_FUNC(sub_0005C5A0) {
    uint32_t arg = ctx.esp + 4;
    float time = kernel::G<float>(arg);
    kernel::G<float>(arg) = game::GraphTime(ctx.ecx, time, game::kCoopCheats);
    __imp__sub_0005C5A0(ctx, base);
    kernel::G<float>(arg) = time;
}

// a weapon's muzzle puff, fastcall (weapon): at most once per console frame above 30 FPS (docs/frame-timing.md)
X86_EXTERN_FUNC(__imp__sub_000DAE10);
X86_FUNC(sub_000DAE10) {
    if (game::MuzzlePuffFrame(ctx.ecx)) __imp__sub_000DAE10(ctx, base);
    else kernel::Return(ctx, ctx.eax, 0);
}

// PC Options in the options menus (src/common/options_menu.h), the bytes of default.xbe's: SetText 0x131D10 (0x138A40),
// RunScript 0x131600 (0x138330), the menu sound 0x11DC90 (0x123C10), a button enabled 0x131E00 (0x138B30) and
// disabled 0x131E20 (0x138B50)
constexpr game::MenuCalls kMenuCalls = {0x131D10, 0x131600, 0x11DC90, 0x131E00, 0x131E20};
// the hint and popup text table's string by index (0x11E7D0): the keyboard's keys in place of the controls
X86_EXTERN_FUNC(__imp__sub_00118C80);
X86_FUNC(sub_00118C80) { game::PromptString(ctx, base, __imp__sub_00118C80); }
// a font's texture made from its record (0x181DE0): a keycap font's texture coordinates
X86_EXTERN_FUNC(__imp__sub_0017B1B0);
X86_FUNC(sub_0017B1B0) { game::PromptFontInit(ctx, base, __imp__sub_0017B1B0); }
// the open archive's file lookup (0x1132E0)
X86_EXTERN_FUNC(__imp__sub_0010BDA0);
X86_FUNC(sub_0010BDA0) { game::MenuFile(ctx, base, __imp__sub_0010BDA0); }
// the screen handler factory (0x120F00)
X86_EXTERN_FUNC(__imp__sub_0011B1B0);
X86_FUNC(sub_0011B1B0) { game::MenuScreen(ctx, base, __imp__sub_0011B1B0); }
// the HUD options screen's event handler (0x12A620)
X86_EXTERN_FUNC(__imp__sub_00124C20);
X86_FUNC(sub_00124C20) { game::MenuEvent(ctx, base, __imp__sub_00124C20, kMenuCalls); }
// the controller options screen's event handler (0x127FD0, vtable 0x1E6384): the Modern Aiming row
X86_EXTERN_FUNC(__imp__sub_001225D0);
X86_FUNC(sub_001225D0) { game::ControllerMenuEvent(ctx, base, __imp__sub_001225D0, kMenuCalls); }
// the Audio Options screen's event handler (0x127160, vtable 0x1E6354): the Sound Format row is the audio output
X86_EXTERN_FUNC(__imp__sub_00121780);
X86_FUNC(sub_00121780) { game::AudioMenuEvent(ctx, base, __imp__sub_00121780, kMenuCalls); }
// the stats screens' fill (0x136D00), with the game state pointer at 0x23C9D0 (0x2447D8)
X86_EXTERN_FUNC(__imp__sub_0012FFD0);
X86_FUNC(sub_0012FFD0) { game::MenuStats(ctx, base, __imp__sub_0012FFD0, kMenuCalls, 0x23C9D0); }
// the FEng message queue (0x93260): the Exit to Desktop entries' message closes the window
X86_EXTERN_FUNC(__imp__sub_00085BC0);
X86_FUNC(sub_00085BC0) {
    game::MenuMessage(ctx);
    __imp__sub_00085BC0(ctx, base);
}

// The same FEng pointer/drawing paths as default.xbe, verified in the co-op image.
constexpr game::MenuMouseCalls kMouseMenu = {
    0x892A0, 0x85BC0, 0x88270, 0x15BEF0, 0x7AFB0,
    0x1F54E0, 0x1F54E4, 0x23E66C, 0x23E670, 0x23E62C, 0x23E628, 0x266618};
X86_EXTERN_FUNC(__imp__sub_00087B80);
X86_FUNC(sub_00087B80) {
    game::PromptFrame(ctx.ecx);  // the button prompts follow the device used last (src/common/button_prompts.h)
    game::MenuKeys(ctx, kMenuCalls);
    game::MenuMouseUpdate(ctx, base, __imp__sub_00087B80, kMouseMenu);
}
X86_EXTERN_FUNC(__imp__sub_00086840);
X86_FUNC(sub_00086840) { game::MenuMouseRender(ctx, base, __imp__sub_00086840, kMouseMenu); }
X86_EXTERN_FUNC(__imp__sub_0010EFB0);
X86_FUNC(sub_0010EFB0) {
    // the typewriter of the name entry screens squeezed whole in widescreen (src/common/widescreen.h)
    game::DrawMenuObject(ctx, base, [](X86Context& c, uint8_t* b) { game::MenuMouseObject(c, b, __imp__sub_0010EFB0); });
}
// ShellManager's drawing override (default.xbe 0x125E10).
X86_EXTERN_FUNC(__imp__sub_0011FE90);
X86_FUNC(sub_0011FE90) {
    // the typewriter of the name entry screens squeezed whole in widescreen (src/common/widescreen.h)
    game::DrawMenuObject(ctx, base, [](X86Context& c, uint8_t* b) { game::MenuMouseObject(c, b, __imp__sub_0011FE90); });
}
X86_EXTERN_FUNC(__imp__sub_0015BEB0);
X86_FUNC(sub_0015BEB0) { game::MenuMouseText(ctx, base, __imp__sub_0015BEB0, kMouseMenu); }
X86_EXTERN_FUNC(__imp__sub_000AB430);
X86_FUNC(sub_000AB430) { game::MenuMouseSprite(ctx, base, __imp__sub_000AB430, kMouseMenu); }
