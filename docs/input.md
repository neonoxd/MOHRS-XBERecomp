# Input: controller routing and mouse look

## Routing

- Singleplayer and ordinary front-end menus: keyboard/mouse (KBM) and the first connected controller both drive
  player 1.
- Two Player Campaign and split-screen multiplayer setup separate them automatically. At the join prompt, Enter
  joins KBM and A joins a controller. Joining KBM first makes it player 1; mouse aim follows KBM in either order.
- Gameplay, loading and pause keep the multiplayer assignment. Returning to the singleplayer/main menu shares input
  again. No setting or restart is involved.

Ports: KBM owns Xbox port 0 (the game's controller 1), leaving ports 1-3 for up to three physical controllers. The
first physical controller shares port 0 in singleplayer, while its own port 1 stays connected and sends a neutral
report; in multiplayer it sends only on port 1. The others keep ports 2 and 3. SDL slots keep their identity until
unplugged.

Port 1 stays connected in both modes so opening the join screen does not wait for XAPI's 250 ms device-discovery
poll. A held button or pushed stick must return to neutral before it acts on the first controller's new port, so a
mode change produces no duplicate actions; fresh buttons work immediately. Rumble follows the same assignment, and
the previous owner's motors are stopped on a mode change. Another player's input never moves KBM's cursor ownership.

### Implementation

`sdk/runtime/core/input.cpp` assigns one slot per nonzero `SDL_GetGamepadSteamHandle` value before mapping
slots to Xbox ports. If multiple SDL instances share that handle, the current instance keeps the slot and
another can take it over on unplug. Devices without a handle stay independent. The SDK refreshes slots on
connect, disconnect, remap and Steam handle changes. The release log lists handles in hex and identifies
skipped SDL IDs with `sharing Steam handle`.

`src/common/controller_routing.{h,cpp}` owns routing and the transition filter. The SDK's optional
`GameInfo::controller_port(port, rumble)` maps guest ports to SDL slots before reading input or setting motors (null
keeps the SDK mapping). The pad callback adds KBM to port 0.

The controller-update overrides publish the game's own mode flags on the guest thread, before that frame's input
update. Background XAPI reads use the host copy under a mutex and never read guest memory.

| Role | default.xbe | moh3rdc.xbe |
|---|---:|---:|
| Native controller update | `0x1616C0` | `0x15AA90` |
| In front-end shell (level 1_16) | `0x2463B1` | `0x23E5B1` |
| Shell co-op setup | `0x242435` | `0x23A615` |
| Shell multiplayer setup | `0x242436` | `0x23A616` |
| Gameplay co-op | `0x20EDB0` | `0x206F90` |
| Gameplay multiplayer | `0x20EDB1` | `0x206F91` |
| Player list | `0x270108` | `0x265278` |
| Input manager | `0x271188` | `0x266618` |

Inside the front end the shell flags win; otherwise the gameplay flags apply, including while paused. This needs no
heuristics (mouse activity, pad count, package names) and restores multiplayer routing from the co-op image's own
state after an executable switch.

In default.xbe, `0x1285C0` sets co-op setup before creating the two `MPJoin.fng` packages, `0x136640` sets
multiplayer setup for PvP and `0x12B5E0` clears both in `Setup First Menu`. Initialisation at `0x120F0` (co-op
`0x120B0`) derives the gameplay mode from the loader's saved game-settings flags.

Input manager entries are `0x8F8` bytes, each starting with its guest port; `+0x23E0` is the entry count. In
default.xbe `0xB8200` assigns the port, `0xB82D0` reads it and `0xB8280` reads the controller with it. Player
`+0x10DC` is a player index and `+0x10D8` a viewport index; neither identifies a physical controller.

## Keyboard movement

On foot the game sets velocity from move actions 6 (forward) and 7 (strafe) with no length clamp (`0xDD070`), so
speed is linear in each action. Each axis is mapped on its own: `|f| < 0.25` is zeroed (`0x1616C0`), the byte
`trunc((f + 1) * 127) - 128` loses a deadzone of 38 and the rest is stretched to 127 (`0xB8A16`, enabled by
`0x1FF855`; action table `0x1FF858`, co-op `0x1F7978`, same entries for 6 and 7). The keyboard asks for a share of
each action (`padmap::PressAxis`, see [Controller layouts](#controller-layouts)), which inverts that, so a held
diagonal (each axis at 1/√2) and `walk_speed` give the speed asked for. A plain scale of the stick value lands
lower: 0.707 per axis moved diagonally at 79%, and a 50% walk at 27%.

## Keyboard keys

The actions are bound in `settings.toml`'s `[keys]` and on PC Options' key pages ([menus.md](menus.md#pc-options)).

Escape (the `pause` binding) presses Start in play and on pause pages, which pauses and resumes. In the front-end
shell (byte `0x2463B1`, co-op `0x23E5B1`, published by the controller-update override) it presses B instead, so it
goes back like Backspace rather than accepting. It does the same on the in-game save screens, whatever the mouse
did last: the save machine's slot select and the end-of-level save, where Start accepts and B (`Pad_Back`) cancels.
Those set byte `+9` of the in-game menu manager (`0x244770`, co-op `0x23C950`): `0x244779` / `0x23C959`, set by
`0x11D9E0` / `0x117E10` (opens `SaveSlotSelect.fng`) and `0x11CFF0` / `0x117410`, read by the game loop to stop the
world and run FEng. Which button a press sends is decided when the key goes down.

### Weapon keys

`primary_weapon` (1), `secondary_weapon` (2) and `special_weapon` (3) pick the KBM player's weapons by group
(`src/common/weapon_select.{h,cpp}`), using the weapon definition's WeaponType (definition `+0x68`, copied to the
weapon at `0x1504C3`):

| Key | WeaponType | Player weapons |
|---|---|---|
| Primary | 2 bolt rifle, 3 semi-automatic rifle or shotgun, 4 sniper, 5 automatic | M1 Garand, Springfield, shotgun, Thompson, Type 100, BAR |
| Secondary | 1 pistol | Colt .45, Welrod |
| Special | anything else: 6 launcher, 7 grenade, 8 thrown | Bazooka |

The game calls types 1-5 firearms (`0x150090`) and keeps the ring sorted by type as weapons are added (`0xDF320`),
which is why the switch steps pistol, rifle, automatic. A key picks its group's first usable weapon, or, when one of
the group is out, the next one after it, wrapping; a group with nothing else usable does nothing.

`next_weapon` (wheel down) and `prev_weapon` (wheel up) step through every usable weapon in that order, wrapping, one
step per wheel notch (counted from raw input, so a quick scroll takes several steps). The wheel is also sniper zoom
(dpad up and down): it zooms only while KBM's player looks through a scope and steps the weapon otherwise. The mouse
look hook publishes that state each on-foot look update (`WeaponScope`); notches while scoped or outside play are
dropped. Other keys bound to the zoom or the steps always act.

The scope test is the player update's own, the one that sends the zoom action (`0x84`) to the scope: player
`+0xD46` bit 1 (aiming a weapon whose holder has `+0x37C` 3, set by default.xbe `0xD7810`) or `+0xD44` bit 7 (a
scope the level's script puts up, default.xbe native `0x3A100`). The zoom field can't tell: the scope's zoom
(`+0xE34`, co-op `+0xF14`) is clamped to 5..35 and fully zoomed out equals the hip's 35.

| Scope | default.xbe | moh3rdc.xbe |
|---|---:|---:|
| Scope test, then zoom action `0x84` | `0xDB923`, `0xDB9E6` | `0xD5018`, `0xD5174` |
| Scope zoom clamp (min, max) | `0x1E8F18` 5, `0x1E8F1C` 35 | `0x1DA7AC` 5, `0x1E1ADC` 35 |

The switch stays the game's own, holster and draw included:

| Role | default.xbe | moh3rdc.xbe |
|---|---:|---:|
| Action query (thiscall (player index, action), ret 8; 0 when not pressed) | `0xB83E0` | `0xACC80` |
| Switch action 0x12 read, then message 0x12 to the player's script | `0xDDCB0` | `0xD78E3`, `0xD7AC6` |
| Script native NextWeapon(direction), return address from the select | `0x33CD0`, `0x33D09` | `0x332C0`, `0x332F9` |
| Weapon select (thiscall (direction, id), ret 8) | `0xD8720` | `0xCD820` |
| Message post to a script (cdecl (script object, message, ...); true when a handler of its current state took it) | `0x4ADB0` | `0x4DF00` |
| Player: script object | `+0x220` | `+0x220` |
| The running script object | `0x2557C0` | `0x24D9E8` |
| Native the switch handler calls first (before the holster), native drawing a weapon | `0x2E6B0`, `0x30590` | `0x2DC40`, `0x2F620` |
| Usable test (fastcall holder) | `0xE27E0` | `0xDA900` |
| Player: current holder, ring head | `+0xE6C`, `+0xE70` | `+0xF4C`, `+0xF50` |
| Weapon: id, WeaponType, counts | `+0x2F8`, `+0x310`, `+0x2FC/+0x2FE` | `+0x308`, `+0x320`, `+0x30C/+0x30E` |

Holders link through `+0x2B4` (next) and `+0x2B0` (previous), hold their weapon at `+0x2BC` and flags at `+0x3C0`
(bit 2: picked up). A weapon is usable when it is picked up, or for type 7 when its two counts are not both zero. The
select walks the ring in the given direction to the next usable holder whose weapon id matches (any, for id 0); with
a current holder and no match the walk never ends, so a match must exist before an id is passed.

A key press is held for 250 ms. The action query override answers the switch action as pressed for the player on
port 0 when the key's group has another usable weapon and the player is not on a gun (`+0xD46` bit 0; `0x10` is
only the way onto one). A level starts with no current holder (`0xE0020`); the game's switch then equips from the
ring's head, and a key equips its group's first. The override remembers that weapon's id for two seconds. The select override gives that id to the next select NextWeapon makes for the same
player, if the weapon is still usable; any other select is left alone. A key pressed again before that select moves
the remembered weapon on in its group without starting a second switch (the script would step past it afterwards),
and never to the weapon out: the select given that id puts it away and leaves the player unarmed. Such a press keeps
the first press's two seconds. The switch message 0x12 the player update posts to the player's script after a press
goes through the post `0x4ADB0` / `0x4DF00`, which only queues it when a handler of the script's current state takes
the message; when the first post after a press is taken by none, the switch never started and the request is
dropped, so the next press starts a switch of its own. A handler can take it and still do nothing: a switch starts
with the player's script calling `0x2E6B0` / `0x2DC40` in its next run, then stopping fire (`0x2EE70`), and playing
the holster animation (`0x304C0`, `PlayerWeapon/<weapon>/<weapon>:<state>`); NextWeapon follows 0.33 s later (0.93 s
from the bazooka), then the draw (`0x304C0`, `0x30590` / `0x2F620`). Right after a level restart the script draws
the first weapon and takes a switch message without starting a switch. A press counts as switching only while the
switch has started or its message is under 150 ms old (the script runs at 30 Hz); a draw with no select (the level's
first) ends the request. The natives are seen at the native opcode (`0x497D0` / `0x4C920`), running in the player's
script object. Weapon definitions
come from `weapbul_<easy|medium|hard|mp>.dat` in each level archive (loader `0x151EC0`, names hashed with CRC-32,
`0x10EB60`). Number keys used to be zoom (1, 2) and dpad left/right (3, 4); a settings file with neither
`primary_weapon` nor the first build's `weapon_1` that still has those defaults gets the new ones (wheel only, 4
and 5).

## Controller layouts

`src/common/pad_map.{h,cpp}`, `src/common/pad_map_publish.cpp`.

### How the game reads a pad

Each input manager entry (`0x8F8` bytes, guest port at `+0`) gets its pad from the native controller state
(`0xB7390`, called from `0xB7690`): the XInput buttons at `+0x20`, the analog buttons at `+0x22..+0x29` and the
sticks as bytes at `+0x2A..+0x2D`: right x `(x + 1) * 127`, right y `(1 - y) * 127`, left x, left y, each from a
float the controller update cut to 0 below a quarter (`0x1616C0`). `0xB74A0` lays them out as source bytes at
`+4`, `0xB7580` makes the button word at `+2`, `0xB7690` adds eight differences. The input update (`0xB8820`) walks
a table of `(action, source)` word pairs ended by `0xFFFF` and sets each action record (`+0x7C + action * 0xC`:
flags `+0`, deadzone `+1`, held `+4`, value `+8`):

- Flags bit 0 clear: the source is a mask of the button word, the value 0 or 1.
- Flags bit 0 set: the source is a byte (bit 2: less `0x80`, signed; sources from `0x14` doubled), then the deadzone
  (with `0x1FF855` set: zero inside, the rest stretched to 127 or 255), clamped.
- Bit 3, signed: `|v| / 127` to the power `3 - 2 * s`, `s` being Analog Sensitivity (at least 0.01), times
  `(s * s * 0.5 + 0.8725) * k * 127`, `k` being Turn Speed through `0xD57A0` (0.5..1 below 0.5, then 1..2.5). With
  `0x271180` set it is `v^3 / 0x3F01` instead. Bit 3, unsigned: `v^2 / 255`.
- Bit 1: the value is 1 only on the update the held value goes from 0 to non-zero.

| Word bit | Element | Source byte | Element |
|---|---|---|---|
| `0x01`..`0x80` | A B X Y black white LT RT past `0x7F` | `0`..`7` | A B X Y black white LT RT |
| `0x100` / `0x200` | dpad down / up | `8` / `9` | dpad down / up (0 or `0xFF`) |
| `0x400` / `0x800` | dpad left / right | `0xA` / `0xB` | dpad left / right |
| `0x1000` / `0x2000` | left / right thumb | `0xC` / `0xD` | left / right thumb |
| `0x4000` / `0x8000` | start / back | `0xE` / `0xF` | start / back |
| | | `0x10` / `0x11` | right stick x / y (down positive) |
| | | `0x12` / `0x13` | left stick x / y (down positive) |
| | | `0x14`..`0x1B` | (a - b) / 2: right-left, down-up, B-X, A-Y, LT-white, RT-black, RT-LT (right x when level), black-white |

| Action | Id | Flags, deadzone | MOH Sharpshooter |
|---|---:|---|---|
| Forward (negative forward) | `6` | `5`, 38 | left y |
| Strafe | `7` | `5`, 38 | left x |
| Turn | `8` | `0xD`, 35 | right x |
| Pitch (negative up) | `9` | `0xD`, 35 | right y |
| Jump, crouch, use | `0xA`, `0xB`, `0xC` | `2` | Y, white, A |
| Fire | `0xD` | `0` | RT |
| Reload | `0xE` | `2` | black |
| Aim | `0xF` | `1` | LT (byte) |
| Switch, melee, center view | `0x12`, `0x13`, `0x14` | `2` | B, right thumb, left thumb |
| Grenade | `0x16` | `0` | X |

### Layouts

Controller Options' layout is the profile's byte `+0x14` (profiles at `[0x2447D8] + index * 0xC598`, an entry's
profile index at `[0x2447D8] + 0x321C8 + entry`). `0x9F5A0` builds the 14 sources of a layout (`0x9DC90` for the
four built in, 0 being MOH Sharpshooter; past 3 the profile's own at `+(n * 0x1C) - 0x3E`) and `0x9DB90` writes them
into the table at `0x2000D8` and the player's at `0x2019D8 + player * 0x100`; the other pairs (menus, pause, the
dpad zoom `0x84`) never change. The update uses the manager's table `+0x23E4`, or in gameplay co-op and multiplayer
(`0x20EDB0`, `0x20EDB1`) the entry's own `+0x23E8 + entry * 4`. Controller Options' handler (`0x127FD0`) keeps
Analog Sensitivity at profile `+0x24` and Turn Speed at `+0x28`, both 0..1.

The controller-update overrides publish, for each entry, its port's sources, flags and deadzones, the stretch
switch and the look power (`padmap::Publish`). The move, look, lean and game-action keys (`kGame` in
`mouse_keyboard.cpp`) press what port 0's table reads for their action: a button, an analog button at full, a stick
axis or one side of a difference at the value that reads the share asked for. Unknown or unusable sources fall back
to MOH Sharpshooter's. The other keys (dpad, back, pause) press fixed buttons, which no layout changes.

| | default.xbe | moh3rdc.xbe |
|---|---:|---:|
| Input update | `0xB8820` | `0xAD0C0` |
| Input manager | `0x271188` | `0x266618` |
| Game state pointer | `0x2447D8` | `0x23C9D0` |
| Cubic curve switch | `0x271180` | `0x266610` |
| Deadzone stretch switch | `0x1FF855` | `0x1F7975` |
| Look power's floor 0.01, 3 | `0x1E11C8`, `0x1E13C8` | `0x1DA4B0`, `0x1DA6A8` |
| Turn Speed scale | `0xD57A0` | `0xCA240` |

### Round sticks

Read one axis at a time, a diagonal push loses most of its smaller part: pushed fully at 45 degrees each axis reads
0.57 of its range past the deadzone and, squared by the default look curve, 0.33, so the view turns at half the
speed of a straight push; less than about 16 degrees off an axis the smaller part is inside the deadzone. `padmap::ShapeSticks`, called on each controller report before the keys join
port 0, replaces the look stick (actions 8 and 9 on the two axes of one stick with the same flags and deadzone) and
the move stick (6 and 7) with values the game's own reading turns into a round response:

1. The distance `r` of the stick (at most 1). At or inside the deadzone both axes are 0.
2. Each axis's full value: what the action reads with the whole distance along that axis, that way.
3. Each axis's target: full value times `(|axis| / r)^(1 / power)` (power 1 for move), so after the curve the two
   keep the stick's direction and their length is the straight push's.
4. The smallest byte that reads the target, and the report that makes it.

Along an axis nothing changes. Shaped, the look turns within 3 degrees of the stick's direction (the game's whole
units); read per axis it was off by up to 39. The game reads a push up or left a few units stronger than the same
push down or right (the byte truncates), and each axis keeps that. Layouts with an action on a difference or on two
sticks are left as they are.

## Mouse look

Raw mouse counts are added to the KBM player's angles before the native stick integration; the game then applies
its own limits, wrapping, camera and gun transforms. The hook looks up which player the input manager assigned to
port 0 before consuming counts, so it works with KBM as player 2. `src/common/mouse_look.{h,cpp}`.

Both images share the on-foot yaw/pitch fields (`+0x274/+0x278`); later player fields differ:

| Field or hook | default.xbe | moh3rdc.xbe |
|---|---:|---:|
| On-foot look hook | `0xE0AEE` | `0xD8A1E` |
| Mounted look hook | `0xDC911` | `0xD6151` |
| Gun yaw / pitch | `+0xE1C/+0xE20` | `+0xEFC/+0xF00` |
| Gun yaw / pitch limits | `+0xE14/+0xE18` | `+0xEF4/+0xEF8` |
| Zoom (half FoV in degrees) | `+0xE30` | `+0xF10` |

The mounted hooks sit after the call to the player's recoil update (`0xD6700` / `0xCB440`) and before the angle
loads and integration. In co-op, `0xD614C` calls `0xCB440`, `0xD6151` starts integration, `0xD6162` addresses gun yaw
and `0xD6174` adds gun pitch; the following branches enforce the limits, including two players on one shared gun.
The zoom fields are updated in the player update (`0xDB530` / `0xD4BF0`).

On a mounted gun (player `+0xD46` bit 0) the normal look function skips its mouse hook, so each image needs its own
mounted hook. Without it, aim is lost and `TakeMouse` is not called; its timestamp keeps `input::Playing()` true
(250 ms) and enables mouse button bindings.

## Modern Aiming

Controller Options' **Modern Aiming** row (setting `modern_aiming`, default off; the row is in
[menus.md](menus.md#controller-options)) lets the player walk and jump while aiming. `src/common/modern_aim.{h,cpp}`.

The game's aiming, in the player update (`0xDB530` / `0xD4BF0`):

- The aim bit (`+0xD44` bit 4) follows the aim action (15) and can only come on while the ground test (`bl`) passed,
  a floor is touched (`+0xD44` bit 1), the player is scripted (`+0xD46` bit 6) or it was on the last frame (bit 5).
- While aiming, the look stick is read at the zoom's slower turn rates, kept in the update's frame (default
  `[esp+0x2C]` yaw, `[esp+0x28]` pitch; co-op `[esp+0x38]`, `[esp+0x1C]`) and written to `+0x27C` / `+0x280`.
- Then, unless in the air (`+0xD45` bit 6), the walk velocity (`+0x240` strafe, `+0x244` forward) is zeroed and the
  lean runs (`0xD9A20` / `0xCF1A0`): the strafe stick moves the player up to a unit sideways from where the aim
  started (`+0xDE0` / `+0xEC0`), with `+0xD45` bit 3 set while out of place; when the aim ends the player is put
  back there (`0xC7490`). The jump (`[esp+0x5C]` / `[esp+0x7C]`) is dropped and the walk code skipped.
- Crouched (`+0xD45` bit 1) and aiming, pushing forward raises the eye over cover; standing with `+0xD4C` bit 5,
  pulling back lowers it (`+0x28C`).

With the setting on, for a player on foot (not `+0xD46` bits 0, 4 or 6, not on a ladder `+0xD45` bit 0, and in
co-op not `+0xE44`, `+0xE45` or `+0xD4E` bits 6-7), instruction hooks change that:

| Hook | default.xbe | moh3rdc.xbe |
|---|---:|---:|
| `ModernAim`: the aim may start off the ground (`test bl, bl` passed over) | `0xDBB48` -> `0xDBB56` | `0xD52D6` -> `0xD52E4` |
| `ModernAim`: the crouched raise reads 0 | `0xDBDEE` -> `0xDBE45` | `0xD55AD` -> `0xD5604` |
| `ModernAim`: the standing lower reads 0 | `0xDBE75` -> `0xDBECC` | `0xD5635` -> `0xD568C` |
| `ModernAimHold`: the aim block's stop, lean and dropped jump passed over, its look rates kept | `0xDC1D2` -> `0xDC26D` | `0xD5981` -> `0xD5A1C` |
| `ModernAimWalk`: the walk code runs while aiming (`test al, 0x10` passed over) | `0xDCF41` -> `0xDCF49` | `0xD6A1A` -> `0xD6A22` |
| `ModernAimWalked`: where the walk code and the aim path meet | `0xDD4A2` | `0xD6F60` |
| Ground byte at the join | `[esp+0x58]` | `[esp+0x5C]` |
| Lean anchor | `+0xDE0` | `+0xEC0` |
| Lean | `0xD9A20` | `0xCF1A0` |

`ModernAimWalked` writes the kept look rates back over the walk code's (which are the hip's, with its turn
acceleration) and slows the walk on the ground, where the walk code sets the velocity from the stick each update:
strafe and forward are halved (`kAimWalk`). In the air the walk code adds to the velocity the player has, and it is
left as when not aiming. The jump is the walk code's own, so it goes off as when not aiming. A lean already out
when the setting comes on is put back at the anchor on the ground (where it stays in the air).

The lean (`0xD9A20` / `0xCF1A0`) reads the strafe action (7). Outside the deadzone it starts a lean (only with a
floor touched, `+0xD44` bit 1), sets `+0xD45` bit 3 and `+0xD46` bit 2; inside it a lean that is out is put back at
the anchor at once (position `+0x80` set to it, `0xC7490` on `+0x50`). Either way it sets the walk velocity towards
the anchor plus the player's right vector (`+0x50`) times the stick, so a stale anchor pulls the player back to it.
The aim start (`+0xD44` bit 4 on, bit 5 off) sets the anchor to the position; in the air the aim block sets it each
update. While `ModernAimHold` passes over the aim block it sets the anchor to the position too.

**Lean key.** The `lean` action (default Alt, `src/common/mouse_keyboard.cpp`) presses the aim (action `0xF`, as the
layout reads it) in play and is reported by `input::LeanHeld`. For KBM's player (the input manager entry with port 0,
as the weapon keys find it) on the ground (`+0xD45` bit 6 clear) with it held, `ModernAim` and `ModernAimHold` return
false, so the update runs the game's aim rules: the stop, the lean, the eye raise and lower and the dropped jump.
`ModernAimHold` remembers the player; `ModernAimWalk` then keeps the walk code skipped for it that update, and Custom
Movement leaves an aiming player to the game while it is remembered (`ModernAimLeaning`). The first such update moves
the anchor to the position, so a lean taken mid-aim starts where the player stands. The aim bit stays on across the
switch either way: let go of with the aim still held, the next `ModernAimHold` puts a lean that is out back at the
anchor and the walk goes on. In the air the key only aims, with Modern Aiming's rules.

With the lean key held, KBM's player on the ground has the lean (`0xD9A20` / `0xCF1A0`) overridden (`game::Lean`,
Modern Aiming on or off). The game's lean runs, then its walk velocity (`+0x240`, `+0x244`) is scaled by `kLeanSpeed`
(0.75).
When a lean is out (`+0xD45` bit 3) and the strafe is centred, the game puts the player back at the anchor and clears
the bit; the override puts the position (`+0x80`) back where it was, sets the bit again and zeroes the velocity, so the
lean stays out. It goes back when the lean key is let go of: the aim's end (`0xC7490`), `ModernAimHold`, or the
game's lean with the strafe centred if the aim is still held. Without the lean key (the aim key or a controller) the
lean is the game's.

| Lean override | default.xbe | moh3rdc.xbe |
|---|---:|---:|
| Lean | `0xD9A20` | `0xCF1A0` |
| Strafe deadzone / scale | `0x1E11C8` / `0x1E8EB8` | `0x1DA4B0` / `0x1E1A5C` |
| Lean speed | `0x1E8EEC` (119.88) | `0x1E1AAC` |
| Right vector kept | `+0xDF0` | `+0xED0` |

The eye raise and lower works the same way with the lean key. The game keeps the eye offset at `+0x270`: crouched
(`+0xD45` bit 1) it rests at 0 and forward (action 6, negative) raises it toward the full height (1.1); standing with
`+0xD4C` bit 5 (and the ground byte) it rests at the full height and back lowers it toward 0. Each update it sets the
step `+0x28C` to (target - offset) * 0.417, limits it to 0.04 and divides it by the update's ticks (`[ebp+8]`, 60 a second), so the
eye goes most of the way at once. `EyeHold` runs where the two paths meet, before the limit, for KBM's player on the
ground with the lean key held, aiming, and the game's own blocks clear (`bl` zero; the ground byte when standing).
It reads action 6 from the player's input manager entry (`+0x7C + 8 + action * 0xC`, as `0xB83E0`) and sets the
step to `kEyeSpeed` (0.9 a second, the game's 0.04 at 30 updates a second times 0.75) times the update's ticks / 60,
up for forward and down for back, not past 0 or the full height, and 0 with neither, so the eye stays. Let go of the
lean key, the game's rules take the eye back to rest.

| Eye hold | default.xbe | moh3rdc.xbe |
|---|---:|---:|
| `EyeHold` | `0xDBF04` | `0xD56C4` |
| Crouched raise / standing lower | `0xDBDEE` / `0xDBE75` | `0xD55AD` / `0xD5635` |
| Full height (1.1) | `0x1E8F04` | `0x1E1AC4` |
| Step gain (0.417) | `0x1E8F64` | `0x1E1B28` |
| Step limit (0.04) | `0x201EF0` | `0x1FA010` |
| Ground byte | `[esp+0x58]` | `[esp+0x5C]` |

The first-person weapon's walk bob follows the move event the player update sends to `+0x220` (event `0x84`, through
`0x4ADB0` / co-op `0x4DF00`): from the ground speed |(`+0x230`, `+0x234`)| (per tick) it sends 2 above 0.0534, 1
above 0.00667 and 0 below, when the level (`+0x112C` / `+0x120C`) changes. The lean moves the player by velocity, so it
sent 1 and the weapon bobbed. `LeanStill`, right after the speed is stored, sets it to 0 for KBM's player aiming on the
ground with the lean key held (the walk is stopped or skipped then, so any speed is the lean's).

| Lean bob | default.xbe | moh3rdc.xbe |
|---|---:|---:|
| `LeanStill` (after `fst`) | `0xDDE60` | `0xD7C4B` |
| Ground speed | `[esp+0x14]` | `[esp+0x10]` |
| Run / walk speed | `0x201EF4` / `0x201EF8` | `0x1FA014` / `0x1FA018` |
| Move level | `+0x112C` | `+0x120C` |

Settings files from before the lean key with `walk = "Alt"` get walk on Shift (if Shift is not bound to another
action) and lean on Alt; if Alt is still bound to another action, lean is written unbound (`game_info.cpp` Load).

Custom Movement (Quake, [menus.md](menus.md#custom-movement)) leaves an aiming player (`+0xD44` bit 4) to the game,
unless Modern Aiming is on: then its rules keep the velocity while aiming, with the ground's `maxspeed` halved
(`kAimWalk`) and the air's rules as they are, and its velocity replaces the walk code's as at any other time.

## Tests

```powershell
cmd /c "tools\dev.bat cmake --build out\build\release --target MOHRS MOHRS_code MOHRSCoop MOHRSCoop_code -- -j 12"
cmd /c "tools\dev.bat clang++ -std=c++20 -D_CRT_SECURE_NO_WARNINGS -Isrc -Isdk/runtime tests/controller_routing_test.cpp src/common/controller_routing.cpp src/common/mouse_look.cpp -o re/controller_routing_test.exe"
& re/controller_routing_test.exe
cmd /c "tools\dev.bat clang++ -std=c++20 -Isdk/runtime tests/gamepad_slots_test.cpp -o re/gamepad_slots_test.exe"
& re/gamepad_slots_test.exe
```

```powershell
cmd /c "tools\dev.bat clang++ -std=c++20 -D_CRT_SECURE_NO_WARNINGS -Isrc -Isdk/runtime tests/pad_map_test.cpp src/common/pad_map.cpp -o re/pad_map_test.exe"
& re/pad_map_test.exe
cmd /c "tools\dev.bat clang++ -std=c++20 -D_CRT_SECURE_NO_WARNINGS -Isrc -Isdk/runtime tests/keyboard_mapper_test.cpp src/common/pad_map.cpp -luser32 -o re/keyboard_mapper_test.exe"
& re/keyboard_mapper_test.exe
cmd /c "tools\dev.bat clang++ -std=c++20 -D_CRT_SECURE_NO_WARNINGS -Isrc -Isdk/runtime tests/weapon_select_test.cpp src/common/weapon_select.cpp -o re/weapon_select_test.exe"
& re/weapon_select_test.exe
```

The layout test models the game's pad and input update (`0xB7390`..`0xB8820`): in each built-in layout each of the
14 keys reads its own action alone, at full and at part shares; the look stick shaped keeps its direction at three
Analog Sensitivity settings and reads as before along the axes; the move stick's full diagonal; a layout with look
split over two sources left alone. The mapper test drives the real `Keyboard()` with faked keys: Escape as Start in play and pause, as B in the front
end and latched while held, weapon key presses once per press and only in play, Alt as aim and lean only in play, wheel notches as steps and as zoom
only with a scope up, none kept from a menu, the moved dpad keys, and with another layout published the keys pressing its buttons, stick and trigger. The weapon test
runs both overrides on a ring sorted like the game's: each group, cycling and wrapping within it, weapons not picked
up and empty grenades skipped, a second press before the select, another player's port, mounted and unarmed players,
selects from elsewhere, a weapon lost before the select, no current holder, bit `0x10`, wheel steps either way
(wrapping, added up, from no holder, a second before the select) and the scope test. With `XBE_LOG_INFO`
set the log says why each key press switched or did not.

The routing test covers shared singleplayer input, joining in either order, both setup flags, co-op/PvP gameplay and pause,
return to the main menu with stale gameplay flags, held-input suppression, unplug/reconnect, extra pads, rumble
ownership, both mounted-gun layouts and zoom scaling. Not covered by automated tests: play with physical hardware
(swapping devices mid-mission, joining in co-op and PvP, pausing from each player, KBM on the 5_4 howitzer in co-op).
