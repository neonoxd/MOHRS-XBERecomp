# Frame timing: 60 FPS and unlocked

`settings.toml`, before any `[keys]` table:

```toml
unlocked_fps = true   # experimental, default false; takes precedence over fps60
fps60 = true          # when unlocked_fps is false: the 60 FPS patch; false is the original two-blank wait
fps_cap = 144         # 0 = no cap below 2400 (app::kMaxFps), 1 = monitor refresh minus three
vsync = false
fps_counter = true
```

The 2400 FPS ceiling keeps frames longer than the entity manager's smallest step (1/64 tick, about 3,840 FPS).
Both executables have every hook below except the multiplayer bots', which only default.xbe has. The original
30 FPS mode runs unchanged guest code for all of them.

## Mechanism

The game already has a float delta path. Frame end (`0x13A90`) returns the whole vertical blanks passed (minimum 1);
each of its nine callers (gameplay, loading, front end, shutdown) converts that with `cvtsi2ss xmm0,eax`, multiplies
it by the PAL/NTSC scale and stores the global float delta. One tick is 1/60 s.

- `FrameDelta` runs after the conversion on all nine paths and replaces XMM0 with steady-clock elapsed seconds
  times 60. The first delta is one tick; a stall is capped at six ticks (the entity manager's maximum) and the rest
  is dropped, not caught up.
- `FrameWait` lets zero blanks pass in unlocked mode. The SDK still raises 60 Hz vertical blank callbacks, so console
  time is unchanged. Presentation uses the SDK's `fps_cap`/vsync.

The main update passes float deltas to entities, animations, camera, fades and player turning, and the entity
manager subdivides deltas above one tick. Everything below is a system that counted frames or whole ticks instead.
Render frame counters are left alone: some readers use their parity to spread work across frames. Each remainder is
advanced once at its conversion site, not per entity.

## Addresses

| Operation | default.xbe | moh3rdc.xbe |
|---|---:|---:|
| Frame end, returns whole vertical blanks passed, minimum 1 | `0x13A90` | `0x13AE0` |
| Wait compares against 2, EAX / ECX | `0x13AAF` / `0x13ACA` | `0x13AFF` / `0x13B1A` |
| Main gameplay frame | `0xA4A90` | `0x98A40` |
| Global float frame delta | `0x1FF528` | `0x1F7648` |
| PAL/NTSC delta multiplier, initially 1 | `0x1FC678` | `0x1F54D8` |
| Player look update, float delta at EBP+8 | `0xE0A50` | `0xD8980` |
| Integer mission timer conversion, hook before PUSH EAX | `0xA4C32` | `0x98C88` |
| Integer UI delta conversion, hook before PUSH EAX | `0xA4CEC` | `0x98D94` |
| In-game menu units (`0x11DD20` / `0x118150`), hook before PUSH EAX | `0x11DDCB` | `0x11823D` |
| In-game menu modal loop units (end-of-mission screens), hook before PUSH EAX | `0x11DC48` | `0x118078` |
| Save/profile popup units (`0xF68A0` / `0xEF2C0`), hook before PUSH EAX | `0xF68D6` | `0xEF2F6` |
| Entity delayed-message delta, hook before SUBSS XMM0,XMM3 | `0xFABB4` | `0xF3684` |
| Loading animation initialisation, resets phase | `0xFC9FD` | `0xF550D` |
| Loading animation float phase, hook after CVTSI2SS | `0xFD3DC` | `0xF5EEC` |
| Profile/save popup animation initialisation | `0xF6B74` | `0xEF594` |
| Profile/save popup float phase, hook after CVTSI2SS | `0xF6C5A` | `0xEF67A` |
| Soldier brain goal ticks, hook after CVTTSS2SI | `0x197C6` | `0x19056` |
| Threat memory decay, hook after the 0.01 load | `0x223A8` | `0x21F58` |
| Light update keyframe ticks, hook after CVTTSS2SI | `0x8599E` | `0x782EE` |
| Footstep and landing sounds, late landing countdown, hook after CVTTSS2SI EDX | `0xD6DFA` | `0xCBA9A` |
| Clip channel update (`0x6FCE0` / `0x62720`), hook after its sample call | `0x6FDA9` | `0x627E9` |
| Clip sample, thiscall (skeleton, seconds, pose, joint mask) | `0x68B40` | `0x5B510` |
| Animation graph stack top, `stack[depth]` | `0x269CE4[0x269D68]` | `0x25EE4C[0x25EED0]` |
| Multiplayer bot AI update test, hook at XOR ECX,[0x270140] | `0x65A95` | none (no bots) |
| Its time, hook after MULSS by 2 | `0x65ABA` | none |
| Player floor ray: collision world before the cast | `0xDAC19` | `0xD1581` |
| Player floor ray result, hook at cmp edi, 1 | `0xDAC2A` | `0xD1592` |
| Script system frame update, function override | `0x4C0F0` | `0x4F220` |
| Script message queue function, function override | `0x481F0` | `0x4B340` |
| Its entry pool's free list | `0x255748` | `0x24D974` |
| Entity manager update, function override | `0xFAB00` | `0xF35D0` |
| Player view shake and recoil update, function override | `0xD6700` | `0xCB440` |
| Mounted gun firing kick block, skip hook to its end | `0xDDA3F` -> `0xDDC23` | `0xD75F5` -> `0xD7848` |
| Its oscillator steps (time), hook after MULSS by [EBP+8] | `0xDDB92` | `0xD774D`, `0xD77BC` |
| Animation event scan | `0x6FA30` | `0x62470` |
| Its loop wrap branch, hook jumping to the forward scan | `0x6FB74` -> `0x6FB0D` | `0x625B4` -> `0x6254D` |
| Timed particle update (`0xA7ED0` / `0x9C110`), hook after keep = 1 - drag | `0xA7F16` | `0x9C156` |
| Pooled particle update (`0xABD10` / `0xA0690`), hook after keep = 1 - drag | `0xABD70` | `0xA06E0` |
| Weapon muzzle puff spawn, function override | `0xE2CF0` | `0xDAE10` |
| Weapon state update, function override (its time) | `0x151320` | `0x14A6A0` |
| Its fire routine's refire add, hook before ADDSS XMM0,[ESI+timer] | `0x151234` | `0x14A5B2` |
| Soldier model contact handler | `0xE51E0` | `0xDD370` |
| Its dead-body `0xAB` post, skip hook to the handler's return | `0xE5393` -> `0xE5571` | `0xDD523` -> `0xDD6ED` |

Addresses in the text below are default.xbe unless a co-op one is given.

## Frame-dependent systems

Several fixes run a system once per **console frame** (two ticks, 1/30 s) with all the time since its last run.
Where a `*_EVERY_FRAME` switch is named, it restores the old per-frame behaviour for comparison.

### Whole-tick conversions

- **Mission timer** is an integer: fractional ticks accumulate until whole.
- **UI/front-end update** takes whole ticks: separate remainder in its own scaled units.
- **In-game menus** (post-mission stats, save screens, `0x11DD20`) and the **save/profile popup** (`0xF68A0`, vtable
  `0x1EA340`) convert the delta to FEng units as `(int)(dt * 20)`, 1,200 a second. Truncated per frame that is 4%
  slow at 144 FPS and zero above 1,200 FPS (no blinking highlights, stalled transitions and button responses). The
  in-game menu shares the front end's FEng remainder (`MenuTicks`), the popup has its own (`PopupTicks`). The
  end-of-mission screens run in the in-game menu's modal loop (from `0x11DA95`, each pass ending in `0xA2E20`),
  which converts at `0x11DC42` (co-op `0x118072`) and shares `MenuTicks`.
- **Delayed entity messages** keep float countdowns but truncated their delta to an integer: the original float
  delta in XMM2 is used instead of the truncated copy in XMM3.

### Loading and popup animations

The loading stars/medal renderer (`0xFD280`, co-op `0xF5D90`) increments a float draw counter at loading-object
`+0x10` every draw, wraps at 33 and multiplies by `2*pi/33`, so it sped up with the render rate. `LoadingAnimation`
supplies a continuous phase at 30 steps a second (the console's 1.1-second cycle), reset at texture initialisation.
The profile/save popup renderer (`0xF6C30`, co-op `0xEF650`, the `MemoryCardPopup.fng` hierarchy) uses the same
`medal.xsh` texture, cycle and constant with its counter at `+0x14`; `PopupAnimation` does the same with its own
clock, reset at popup initialisation. Integer counters and draw calls are untouched.

### Animation events

The scan at `0x6FA30` fires an animation's events (dialogue lines, opcode `0xCAF0`, sounds, effects) to the entity's
listener (vtable `0x1E84F0`, handler `0xCF780`). It turns previous and current animation time into whole frames at 30
a second and keeps a started flag at `+0xE4`. Previous below current fires the events in between (on the first scan,
all up to current); previous at or above current is a loop wrap, which with the flag clear fires every event. At 30
FPS a first scan always advances a frame; faster, it can stay on frame 0 and fire every event at once and again on
time (dialogue heard twice). `AnimEventFirstScan` sends equal frames to the forward scan. `MOHRS_EVENT_TRACE=1` logs
every event with the guest call chain.

### Soldier AI

- **Goal re-scoring.** The brain update (`0x197C0`, co-op `0x19050`) truncates its delta to whole ticks
  (`cvttss2si eax,[esp+4]`) and adds them to each active goal's counter (`0x18D40` -> `0x243C0`). Past the goal's
  period (60, 10 or 1 ticks) the goal is re-scored, a change posts message `0x10C` to the NPC's script and `0x192C0`
  picks the best goal. Above 60 FPS the truncation gives 0 and goals were only re-scored when a script changed the AI
  state (`0x3ED90` -> `0x18F90`). `BrainTicks` gives each brain whole ticks from a `KeyedTickRemainder` keyed by ECX.
- **Threat memory.** The same update calls `0x223A0` (co-op `0x21F50`), which lowers each of 15 remembered threats
  (priority up to 2.0 plus a distance term, set by `0x22410`) by 0.01 per call and forgets those below zero, ignoring
  its delta (`ret 4`): 6.7 s at 30 FPS, 1.4 s at 144. `ThreatDecay` scales the step by ticks / 2.

Both apply in the 60 FPS and unlocked modes; at 60 FPS the exact one-tick frames give the same goal timing as before.

### Lights

A light entity's update (`0x85990`, co-op `0x782E0`; thiscall (time), slot 4 of both light vtables, `0x1E3EE8` for level
lights and `0x1E4050` for the pooled ones) truncates its delta to whole ticks (`cvttss2si eax,[ebp+8]`) and steps its
keyframe (`+0xE4`) through its definition (`+0xE0`: mode `+0x70`, keyframe count `+0x72`, colours `+0x74`, scales
`+0x78`) into its colour (`+0xC8`..`+0xD4`). Mode 0 plays once and destroys the light after the last keyframe, mode 1
loops, mode 2 goes back and forth. An explosion's flash is a pooled light: the grenade explosion (`0x14F770`) calls
`0x14E7E0`, which takes light definition `0x9BCE1511` from the light block (`0x86360`, `g_pMOHLightBlock`) and places it
at the blast. On frames shorter than a tick the truncation gave 0, so the flash kept its first keyframe and never ended
(it only advanced on frames longer than a tick) and looping lamps froze. `LightTicks` gives each light whole ticks from
a `KeyedTickRemainder` keyed by ECX. It applies in the 60 FPS and unlocked modes.

### Landing sounds

The player's footstep and landing sounds (`0xD6C70`, co-op `0xCB910`; thiscall, time at `[ebp+0x14]`) play a
landing's sounds (`0xFFE30`, `Mvmt_<name>` events) and set a counter (player `+0x10C0`, co-op `+0x11A0`) to 1 tick, or
10 for a hard landing. Each call counts it down by `(int)(time + 0.5)` (`cvttss2si edx,xmm0`) and at zero plays
Step_Hard and Rustle_Dramatic (types 9 and 0x14). At 30 FPS that is 2 a frame, at 60 FPS 1; between 60 and 120 FPS it
rounds up and the sounds came early, above 120 FPS it is 0 and they never played. `LandingTicks` gives each player
whole ticks from a `KeyedTickRemainder` keyed by ESI. It applies in the 60 FPS and unlocked modes.

### Animation loop seams

The first-person weapon's bob is its holder's skeletal animation: the holder (player `+0xE6C`, co-op `+0xF4C`) holds
its animation graph at `+0x54`, updated (`0x69BD0`, co-op `0x5C5A0`) with the frame's time in seconds. A clip channel
(update `0x6FCE0`, co-op `0x62720`; thiscall (time, pose)) adds the time to `+0x3C`, wraps it by the length `+0x44`
and samples the clip (`0x68B40`) into the pose: 12 floats a joint, scale `+0x00`, quaternion `+0x10`, translation
`+0x20`, for the joints of the graph's mask. The length is (keys - 1) / 30 s (`0x68A60`, co-op `0x5B430`), so the last
key and key 0 share a moment; a channel plays a random number of loops (`0x6DAF0`, duration `+0x40`, 0 for endless)
and the graph then starts a new channel. The decoders (`0x18B640` -> `0x19B7E0`) interpolate between keys per
component.

At 30 FPS every frame lands on a key, so a repeat shows the last key and then key 1. Faster, the first gap after a
wrap runs from key 0 to key 1, and a clip whose last key is not key 0 jumps at the seam, which the 30 Hz steps hid.
Most first-person clips are played once per channel. The walk is two 23-key clips (0.733 s) played in turn with no
blend: the graph ends a channel when its elapsed time is within 0.001 s of its duration (`0x6F340`) and starts the next
at time 0 in the following frame, in the memory of a finished channel. Faster than 30 FPS that is the last key followed
by the new clip's key 0; at 30 FPS the new clip's first frame is a key gap in, key 1.

A graph runs one or more layers (the map at graph `+0x1C`, walked by `0x69BD0`): each has a joint mask (node `+0x10`,
null for all joints, made current through `0x6EFA0` and read by the channel update through graph vtable `+0x24`,
`0x69800`, which gives null for the full mask), a state (node `+0x14`, update `0x74820`) that picks its next channel
when the current one is finished, an active flag `+0x1C` and a blend weight `+0x20`. Every layer samples into the same
pose. The T-11's holder has two: all joints, and one over the 7 joints of its hopper.

`LoopSeam`, right after the sample call, finds the graph on the update's stack (`0x69770` reads its top) and works for
a player's holder. It keeps the pose of each layer's (graph and mask in EDI) last channel to run out. On a wrap it
samples the clip at its length; on a channel's first update (its time was 0 and its elapsed time is this update's)
within 0.1 s of the same layer's last channel running out it takes that kept pose. A layer never takes another layer's
pose: the full layer's pose of the hopper joints is not where the hopper layer left them. Either way it samples the clip
at 1/30 s and then at the frame's time again, so the pose and the decoders are as the game left them. Until the time
passes 1/30 s it sets every masked joint but the root (joint 0, taken by the root motion next) to that end pose
interpolated towards key 1 by the time in key gaps. That is what the console shows at its frames, and a clip that
continues from where the last one ended is unchanged. It applies in the 60 FPS and unlocked modes;
`MOHRS_LOOP_SEAM_ORIGINAL=1` turns it off and `MOHRS_LOOP_SEAM_TRACE=1` logs each wrap and clip change with the angle
from the end pose to key 0 (the seam) and from key 0 to key 1 (a normal step).

### Multiplayer bots

A bot's update (`0x65A80`, thiscall (time); moh3rdc.xbe has no bots) runs its AI when the frame counter
(`0x270140`) and the bot's number (`+0x1938`) differ in parity, with twice the frame's time: at 30 FPS once each
4 ticks, alternating bots. Its checks count AI updates (`0x62380`, counter `+0x1D40`). A bot not getting closer to
its goal jumps after 8 updates, picks a new goal after 30 and goes into recovery after 60. Recovery (`0x5BD80`) posts
the bot 100 damage (message `0x28`, argument `0x267C18`) after 150 more (`[0x1FE6E4]`), 10 s on the console: a
suicide, which costs the bot a point. Every 15 updates a below-the-floor check (`0x62260`: under its nav area's
lowest node by 1.5) adds one to `+0x1E10` or takes one off, with the same suicide past 30 (`[0x1FE930]`). Above
30 FPS the AI ran every other frame: at 1,700 FPS recovery ended 0.2 s in, and a 7-bot match had 705 suicides in
a minute. `BotThink` (at the XOR, `0x65A95`) sets ECX so the parity test passes once per 4 ticks of that bot's
time, odd bots half a period after even ones; `BotThinkTime` (`0x65ABA`) puts the time since that bot's last AI
update in XMM0. With it the same minute had none. `MOHRS_BOT_EVERY_FRAME`.

### Player floor ray

Each player physics step ends in `0xDA7D0` (co-op `0xD104A`), casting a ray down from 0.39 above the player to
z = -10000. A miss (result 1) is taken as off the world: velocity is zeroed and the movement step runs with no time,
putting the player back. Seams in the collision mesh also miss (1_1: a doorway lip early in the ship, x -41.88 to
-41.90), and the same step length from the same place hits the seam again, so the player stops. Short unlocked
steps land in seams far more often than one-tick steps. `FloorRayWorld` keeps the cast's collision world and
`FloorRayRetry` casts again 0.05 and then 0.15 units to each side before a miss stands, using the game's segment
(`0x144C30`), hit record (`0x142AB0`, `0x142910`) and flag (`0x7A8A0`) functions.

### Script system

The script frame update (`0x4C0F0`, called from the gameplay frame at `0xA4B52` / co-op `0x98B07`) runs scripts
(`0x48470`), their messages (`0x4A700`), 11 condition watch lists (`0x2E0C0`), the timer wheel (`0x4BD10`, in time)
and frame queues (`0x511B0`). Each watch list (`0x4B700`) polls its conditions every n calls and posts a message
(0x7B, 0x132, ...) for each that holds, so polling and the AI loops it wakes scaled with frame rate (a 1_1 soldier
restarted his 0.6 s reload animation every 0.15 s at 144 FPS instead of 0.7 s). `ScriptFrame` runs the update once
per console frame; the timer wheel still gets every tick. `MOHRS_SCRIPT_EVERY_FRAME`.

Messages posted to scripts (`0x4ADB0`, one entry per matching handler) wait in a queue that the script update
drains (`0x48470`, at most 256 a run). The queue function (`0x481F0`) takes each entry from a 256-entry pool
(`0x255744`, free list `0x255748`) without checking it is empty. Code that runs every frame posts every frame: a
multiplayer player standing still posts 300 to its `MultiPlayer` script (`0xCC9A0`, 4 handlers), so with one drain
per console frame about 1,700 FPS filled the pool and the next post read a null entry at `0x48253`. `QueuePost`
drops a post that equals one its target got on the last frame it got any, from an earlier frame since the last
drain: the console would have drained in between. Posts within one frame, and any after a different post to the
same target, stand, so the order the script sees is kept. While the pool is empty any post is dropped (logged as
"script messages: queue full", first 4). A drop goes through the function's own path for a target that is gone
(`+0x24` = -1), which releases a pooled argument object. `MOHRS_SCRIPT_EVERY_FRAME` turns the drops off with the
rest.

### View shake and recoil

The view shake and recoil update (`0xD6700`; thiscall, yaw and pitch offset pointers and the time, `ret 0xC`) is
called each frame on foot (`0xE0AE9` / co-op `0xD8A19`) and on a mounted gun (`0xDC90C` / `0xD614C`). Its two shake
slots (`+0xD58`, `+0xD7C`, started by script natives through `0xD5F70`) advance in time, but each call adds a random
jolt to the persistent view offsets `+0x284`/`+0x288`, and while a mounted gun fires (`+0xD4C` bit 0x40) steps its
shake level `+0xDA8` by a fixed amount, so shake scaled with frame count. `ShakeFrame` runs it once per console frame
per player. `MOHRS_SHAKE_EVERY_FRAME`.

### Mounted gun kick

While a mounted gun fires, the player update (`0xDB530`, co-op `0xD4BF0`) moves the gun along its axis by 0.006
times an oscillator, or for a gun with a seat (player `+0xD46` bit 8, the 1_11 boat turret) the seat matrix `+0xEE0`
(co-op `+0xFC0`) by 0.02 times it, cumulatively each frame. The oscillator (`0x27465C`, step `0x201F0C`, limit
`0x201F08`; co-op also a seat one at player `+0xE78`) moves its step of 1 a tick and flips at +-1: at 30 FPS it flips
every frame (+-0.02 twitch), faster it ramps and the additions pile up into a violent swing. `MountedKick` skips the
block between console frames and `MountedKickStep` gives the oscillator exactly two ticks per console frame (fewer
would miss a flip and let the seat drift). `MOHRS_SHAKE_EVERY_FRAME`.

### Mounted gun shake after a release

| | default.xbe | moh3rdc.xbe |
|---|---|---|
| Mounted gun shot, queues 0x18 to the player's script | `0x1506C0` (post at `0x150891`) | `0x149A90` (`0x149C61`) |
| Player update: release test, posts 0x95 | `0xDDBCD` (post `0xDDBEC`) | `0xD77F7` (post `0xD7811`) |
| Fire-held store (player `+0xD4E` bit 3) | `0xDDC23` (from BL) | `0xD7848` (from `[esp+0xF]`) |
| Message queue: lists pointer, left-over chain | `0x255740`, `0x25574C` | `0x24D96C`, `0x24D978` |

A mounted gun's shot sends message 0x18 to its player's script through the queue (player vtable `+0x7C`,
`0xD5C80`), so the script handles it at the next drain. The fire button's release (0x95) goes in at once. In the
player script the firing state (0x12) handles 0x95: it stops the view shake (native 0x138) and goes back to the
mounted state (0x11). The mounted state's 0x18 handler (reached from 0x12 too) starts the shake in slot `+0xD58`
(native 0x137, `0xD6680`) with no end. On the console the queue drains every frame, between a shot and a release.
With one drain per console frame a release could come first: the late 0x18 then started the shake in 0x11, and it
stayed until the next burst's release. `HoldFireRelease` keeps the button held (the fire-held bit stays set, no
0x95) while the player's script still has a queued 0x18, for at most two script runs. Off with the script frame
(`MOHRS_SCRIPT_EVERY_FRAME`, or 30 FPS).

### Entity manager minimum step

The entity manager (`0xFAB00`) steps physics in steps of at most one tick, but a first step under 1/64 tick
(`0x1EAA2C`) only runs a zero-length step and returns before the post-step and attached updates: nothing moves.
Besides very high frame rates, slow motion triggers it: `0xA4F30` scales frame time by a script-ramped factor
(`0x1FF614`..`0x1FF620`), and at the end of 1_1 everything froze at 240 FPS and above. `EntityStep` carries short
steps over and runs the manager once the carried time reaches 1/64 tick.

### Particles

The timed class (vtable `0x1E5E78`, update `0xA8810`, callback `0xA7ED0`; co-op `0x9C110`) and pooled class (vtable
`0x1E61E8`, `0xACC10` -> `0xABD10`; co-op `0xA0690`) compute `keep = 1 - drag` and apply `v = v * keep + accel *
seconds` once per frame, so damping scaled with frame rate. `ParticleDrag`, after the subtraction (keep in XMM7 /
XMM1, seconds in XMM3 / XMM0), raises keep to the power `seconds * 30`. The stateless class (`0x1E6460`, update
`0xB2AF0`, draw `0xB1110`) computes particles from their age and needs nothing. `MOHRS_PARTICLE_DRAG_EVERY_FRAME`.
Not yet checked in a scene that uses these classes.

### Muzzle puffs and the effect pool

Effects come from a pool of 128 emitters (`0xB0120`, in use at `0x270E10`). An effect of priority 0 is only created
while more than nine are free; otherwise its spawn (`0xB55B0`) returns nothing. A weapon's muzzle puff (`0xE2CF0`,
from the weapon update `0xE3330`) spawns a 0.54 s emitter every frame while its flash flag (`+0x340` bit 0x20) is
set: about 16 alive at 30 FPS, about 130 at 240, exhausting the pool so script effects failed (1_1: the floor-fire
burst, hash `0xC4DE5EC2`, spawned through native `0x43830`, stopped by `0x38B90`). `MuzzlePuffFrame` spawns at most
one puff per weapon per console frame. `MOHRS_PUFF_EVERY_FRAME`.

### Weapon refire

Every weapon (players, mounted guns, NPCs) runs a state update (`0x151320`, co-op `0x14A6A0`; from the weapon entity's
update `0xE3330`, the player update for a mounted gun, and NPC code) once a frame with the whole frame's time. While
the trigger is held (state `+0x304` = 0) it either counts the refire timer `+0x300` (co-op `+0x310`) down by the time
or, at zero or below, fires (`0x1506C0`, co-op `0x149A90`), which adds the weapon's refire ticks (definition `+6`) to
the timer, keeping the remainder. The firing frame's time is never counted, so a shot takes refire + one frame: refire
+ 2 ticks at 30 FPS, refire + 1 at 60, about refire unlocked. A gun with a 2-tick refire fired twice as fast.

Bullets come from two pools of 64 (`[0x270100]` +0x10 and +0x50, objects of 0x1C0 bytes, built in `0x14A4A0`) shared
by everyone; a bullet lives for its definition's time. With the faster fire the pool ran out, and a shot that gets no
bullet jumps from `0x150CC6` to the refire add, skipping the bullet, the fire sound (`0x100CA0`), the ammo count and
the AI noise: holding a mounted gun's trigger went silent while the gun still kicked. `RefireTime`, at the add,
adds the rest of a console frame (2 - the update's time, when that is under 2 ticks), so the period is refire + 2 ticks
at any frame rate; slower frames keep the game's own timing. In slow motion the added time is game time.
`MOHRS_REFIRE_EVERY_FRAME`.

### Dead bodies against steep surfaces

A soldier model's contact handler (`0xE51E0`, slot 9 of the model vtable `0x1E99A0`) walks the contact's points
(`+0x1C`, next `+0x2C`; normal z `+8`, skipped when `+0x20` is above 0.01). A point with normal z above 0.642 is
floor. With no floor and a point at or below 0.642, a dead model (vtable `+0xA0`) posts message `0xAB` with the contact
to its script (`+0x120`) at once (`0x4ADB0` with flag 1, outside the script update's pacing), every frame it touches.
A balcony death's script answers through a helper script (message `0xAB` there, `0x120` back with the graph state) by
playing `AI/BalconyDeath/BalconyDeath:HitGround` (native `0x303A0` -> model `+0x170` = `0xE4980` -> `0xCE030`). The
animation's first frame has sound event `0xCA0A` (`0x1052D0`), a gunshot.

At 30 and 60 FPS the body slides off within about a second (1_3: about 35 restarts). Above that it stayed: at 350
FPS the animation restarted and the shot played every frame, for good. `DeadContactPost` lets a model post `0xAB` at
most once per console frame and sends the other frames to the handler's return (`+0x222` cleared, as a post does).
`MOHRS_CONTACT_EVERY_FRAME`.

### Deck attack (1_1 and 5_1)

In single player (`1_1_p.bpd`), the lead Kate's spawn script (`StartByIdObject`, record 254) allows
up to 40 spawns (`+0x54 = 1`, `+0x5C = 40`). If the lead goes down before reaching trigger 76, a
replacement can cross it and start the attack through object 249. The co-op lead has both fields
set to zero, so its script stops after the first plane.

In `5_1_p.bpd`, the lead Kate (record 179) flies through the torpedo trigger (51). This creates both a
torpedo and an off-screen object (174) that follows `1_1_jp_torpedo_placeholder01.mvd`. The latter crosses
five one-shot triggers (22–26). They send event `0x35` to groups `0x600B7` through `0x600BB`, releasing
two Kates and seven Vals. If the lead goes down before reaching trigger 51, all nine can stay at spawn.
Some crash paths still cross the trigger. This can happen at both 30 and 60 FPS.

When `0x51DB0` removes the lead, it posts `0x17C` to its spawn script at `0x51DFE` (return `0x51E03`).
The co-op `0x4DF00` override checks the off-screen object's `StartByIdObject` script in
`src/coop/deck_attack.cpp`. If it is still waiting in state 2, `0x4D210` queues trigger 51's create
event (4) for that object alone. This preserves the normal wave sequence and avoids creating a torpedo
from a destroyed plane. The script update rate, flight paths and mission objective are unchanged.

## Verification

```powershell
python tools/timing_audit.py
cmd /c "tools\dev.bat clang++ -std=c++20 -Isrc tests/frame_clock_test.cpp -o re/frame_clock_test.exe"
& re/frame_clock_test.exe
cmd /c "tools\dev.bat clang++ -std=c++20 -D_CRT_SECURE_NO_WARNINGS -Isrc -Isdk/runtime tests/deck_attack_test.cpp src/coop/deck_attack.cpp -o re/deck_attack_test.exe"
& re/deck_attack_test.exe
cmd /c "tools\dev.bat cmake --build out\build\release -- -k 0 -j 12"
```

`timing_audit.py` checks the nine frame-end callers and every hook instruction above against both XBEs, including
the floor ray's stack offsets and helper calls and the script and entity manager overrides. The clock tests check
ten seconds at 30-1,000 FPS, integer timer remainders, zero/negative deltas, stall recovery, 1,200 FEng units a
second at 60-5,000 FPS, goal re-scoring and threat memory at every rate, and the loading animation's phase, period
and reset.

`MOHRS_TIMING=1` logs frame rate, ticks advanced, player look-update rate and ticks, mission ticks and player
position once a second; a steady run reports about 60 ticks a second at any frame rate. Other diagnostics and
`tools/fps_probe.ps1` are in [debugging.md](debugging.md).

Still to play-test: movement distance, weapon cadence, physics, pause/resume, cutscene sync and two-controller
co-op at high frame rates. Other frame-dependent behaviour may need hooks, which is why unlocked stays opt-in.
