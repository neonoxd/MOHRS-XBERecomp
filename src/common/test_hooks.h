#pragma once
// Hook bodies both images share (default.xbe in src/game, moh3rdc.xbe in src/coop); each image wraps them at its
// own addresses of the same game functions.
#include <cstdint>

#include "core/input.h"
#include "cpu/x86_context.h"

namespace game {

// Development: MOHRS_START_LEVEL=<mission>_<level> (e.g. 1_2) starts that level instead of the first one. The boot
// picks the level with the game state's SetCurrentLevel(mission, level): 1, 1 on a fresh profile (legal intro, then
// the level), 1, 16 for the logo and the front end. Called at that function's entry; changes only its first call,
// and only the fresh profile's 1, 1, so the menus and later level changes behave as on the console.
void PickStartLevel(X86Context& ctx);

// Movie skipping, after the game's config GetString(key, buffer, size) returned found: game.cfg names each movie,
// and "none" there means no movie. Answers "none" for legal_movie and legal_intro_movie (EA logo, the opening Pearl
// Harbor movie) with skip_intros, and for each level's intro_movie and outro_movie with skip_cutscenes. The bonus
// movies picked in the menus play.
void SkipMovie(uint32_t key, uint32_t buffer, uint32_t size);

// Skipping a playing movie with a button (docs/menus.md "Skipping movies"). The movie player calls its callback each
// frame, which reads the skip actions 0x70 and 0x77 of every player when the player's byte 0 is set; the level load
// clears that byte for the EA logo and the Pearl Harbor movie. At the callback's entry MovieSkippable sets it again
// (player: the movie player, [esp+4]); after it, MovieSkipPress keeps the movie going (al 1) until an update without
// a press has been seen: a press made before the movie (between two of them) shows up on its first update and does
// not count, so one press skips one movie. MovieStarted at the movie player's entry.
void MovieStarted();
void MovieSkippable(uint32_t player);
void MovieSkipPress(X86Context& ctx);

// The loading screen after a skipped boot movie. Each level is a fresh start of the image; the main function sets up
// its loading screen (picture, load bar, medal) only when another level launched it, since on a cold start the logo
// or intro movie always outlasts the load. A skipped one leaves the rest of the load (cdecl (screen, show, ...)) with
// nothing to draw, so the last movie frame stays up. At that function's entry, with show set, the load not done and
// the screen not set up, BootLoadScreen sets it up as a launch does: setup(mode, level, language, 0), thiscall.
struct LoadScreenSite {
    uint32_t screen;   // the loading screen object; +8 the load bar, 0 until set up
    uint32_t setup;    // its setup (thiscall (mode, level, language, 0)), which picks data\loading\*.xsh
    uint32_t profile;  // the game state pointer: +0 language, +0x31664 mode, +0x31665 level
    uint32_t state;    // the load's step, 5 when done
};
constexpr LoadScreenSite kDefaultLoadScreen{0x245F90, 0xFC7D0, 0x2447D8, 0x270128};
constexpr LoadScreenSite kCoopLoadScreen{0x23E188, 0xF52E0, 0x23C9D0, 0x265298};
void BootLoadScreen(X86Context& ctx, const LoadScreenSite& s);

// 60 fps: the frame's end (default.xbe 0x13A90) waits until two vertical blanks have passed since the last frame, then
// runs the game one fixed tick per blank passed. With fps60 a blank passed counts as two at both of its waiting
// compares, so a frame is shown each blank and the game runs one tick a frame: the same speed, twice the frames, as
// the PS2 version's 60 fps patch (sltiu v0, v0, 2 -> 1).
// With unlocked_fps even zero blanks pass the wait; frame_timing.cpp supplies elapsed ticks to every caller.
void FrameWait(uint32_t& blanks);

// Development: MOHRS_MENU_PROBE="<seconds>:<press>,..." presses controller buttons on port 0 inside the game, timed
// from its first controller poll, for menu tests without the PC's keyboard: up down left right start back a b, or
// capture, which saves the next frame under XBE_CAPTURE_DIR. Each press is held a tenth of a second.
// Prefix a press with physical slot 1..3 (e.g. 6:1a,7:2y) to emulate controllers from boot, before port filtering.
void ProbePad(int port, input::Pad& pad, bool keyboard);

// Development: MOHRS_EVENT_TRACE logs each animation event an entity's listener handles (default.xbe 0xCF780, thiscall
// with the event record: opcode at +2, argument at +4), with the caller and the listener.
void TraceAnimEvent(const X86Context& ctx);
// Development: MOHRS_CONTACT_TRACE logs each object the player's contact pair handler (0xDEFA0, thiscall player, pair
// at [esp+4]) sees, once per object and again when its position changes.
void TraceContact(const X86Context& ctx);
// Development: MOHRS_ANIM_TRACE=<event table>[,<event table>...] (hex, the event records MOHRS_EVENT_TRACE logs lie in
// them) logs each animation channel playing one (event scan 0x6FA30, fastcall channel): time +0x38, scanned time
// +0xE0, +0x3C..+0x48, and the channel's first words and events when it starts one.
void TraceAnim(const X86Context& ctx);
void TraceAnimStart(const X86Context& ctx);
void TraceGraphSet(const X86Context& ctx);
void TraceGraphPlay(const X86Context& ctx);
// Development: MOHRS_NATIVE_TRACE=find logs the script owner calling native 0x303A0 (play animation state);
// MOHRS_NATIVE_TRACE=<owner hex> logs every native that owner's script calls (0x497F3: index, function, frame time);
// MOHRS_NATIVE_TRACE=player the first player's; MOHRS_NATIVE_TRACE=dead every native a dead AI soldier's script calls
// (its brain at 0x2557C0, the record at brain +0x20 with the record vtable, and hit points +0x14 not above 0 or its
// model's team, model +0x124, -1), timed.
void TraceNative(const X86Context& ctx);
// Development: MOHRS_MESSAGE_TRACE logs each message posted through 0x4ADB0 with its target, sender and caller
// (MOHRS_MESSAGE_TRACE=0x28: only that message).
void TraceMessage(const X86Context& ctx);
// after the post, with its target and message: whether a handler of the target's current state took it
void TraceMessageTaken(uint32_t target, uint32_t message, bool taken);  // 0xCE030 (thiscall character, state, arg)  // 0x6A120 (thiscall graph, name, value, ...): MOHRS_GRAPH_TRACE  // 0x6F9A0 (thiscall channel, count, table): the guest call chain
// Development: MOHRS_STEP_TRACE="x,y,radius" logs the player's collision resolve (0xD8260, fastcall player) within
// radius of x,y: position before and after, step dt (+0x10C8), velocities (+0x230, +0x240), result and flags.
void TraceStep(X86Context& ctx, bool before);
// Development: MOHRS_CORPSE_TRACE logs each AI soldier's removal (its record's destroy, record vtable +8: default.xbe
// 0x4F990, moh3rdc.xbe 0x52CF0, fastcall record) with its hit points (+0x14), its brain (+8), the seconds since the
// run started, and the guest call chain, to find what removes a dead soldier's body.
void TraceSoldierRemoval(const X86Context& ctx);
// MOHRS_CORPSE_TRACE also logs, for an object that is the model (+0xF8) of a record in the soldier list (first record
// at list, next +0xC), each removal from the world (default.xbe 0xFA3E0, moh3rdc.xbe 0xF2EB0: thiscall world, object
// at [esp+4]), free (0xCA7C0, cdecl model), deactivate (model vtable +0x168, 0xE4CB0, ecx the model) and reset
// (0xCFE20, fastcall model: clears the pose-evaluated flag +0x2AC the draw 0xE9860 needs), with the
// record's hit points, the model's team and the guest call chain
void TraceWorldRemoval(const X86Context& ctx, uint32_t list, uint32_t object, const char* what);
void TraceMove(X86Context& ctx, bool before);  // the movement step 0xE0E50 (thiscall player, step dt at [esp+4])

}  // namespace game
