#pragma once
// The game's controller layouts, as the keyboard and the sticks need them (docs/input.md "Controller layouts").
//
// The input update (default.xbe 0xB8820, co-op 0xAD0C0) gives each input manager entry its actions from a table of
// (action, source) pairs. A layout picked in Controller Options rewrites the sources of 14 actions (0x9DB90 from the
// layout 0x9DC90 builds); the rest of the table stays. The keyboard presses what the table reads for those actions,
// so a key does the same thing in every layout. A source is a bit of the entry's button word for a digital action,
// and a byte of the entry's pad for an analog one (flags bit 0):
//
//   word: 0x01-0x80 A B X Y black white LT RT (pressed past 0x7F), 0x100 down, 0x200 up, 0x400 left, 0x800 right,
//         0x1000 left thumb, 0x2000 right thumb, 0x4000 start, 0x8000 back
//   byte: 0-7 A B X Y black white LT RT, 8 down, 9 up, 10 left, 11 right, 12 left thumb, 13 right thumb, 14 start,
//         15 back (0 or 0xFF), 0x10 right x, 0x11 right y (down positive), 0x12 left x, 0x13 left y (down positive),
//         0x14-0x1B two elements' difference halved (doubled again when read)
//
// The sticks reach the actions one axis at a time: each axis is cut below a quarter (0x1616C0), made a byte, put
// through the action's deadzone (35 of 127 for look, 38 for move) and for look a power curve (power 3 - 2 x Analog
// Sensitivity, scaled by Turn Speed). A diagonal push loses most of its smaller part, so the look stick turns nearly
// only along the axes. ShapeSticks feeds the game a stick that comes out of that round: one deadzone on the stick's
// distance, and the direction kept.
#include <cstdint>

#include "core/input.h"

namespace padmap {

// the actions a controller layout sets
enum Action : uint16_t {
    kForward = 6,  // negative forward
    kStrafe = 7,   // negative left
    kTurn = 8,     // negative left
    kPitch = 9,    // negative up
    kJump = 0xA,
    kCrouch = 0xB,
    kUse = 0xC,
    kFire = 0xD,
    kReload = 0xE,
    kAim = 0xF,
    kSwitch = 0x12,
    kMelee = 0x13,
    kCenterView = 0x14,
    kGrenade = 0x16,
};
constexpr int kSlots = 0x17;
constexpr uint16_t kNone = 0xFFFF;

// an action's table source and its input manager record's flags (bit 0 analog, 1 edge, 2 signed, 3 curve) and deadzone
struct Source {
    uint16_t code = kNone;
    uint8_t flags = 0;
    uint8_t deadzone = 0;
};

// what one guest port's player has
struct PortMap {
    bool known = false;
    bool rescale = true;    // the deadzone stretches the rest to the full range (default.xbe 0x1FF855)
    float exponent = 2.0f;  // the look curve's: 3 - 2 x the profile's Analog Sensitivity, 3 with the cubic switch
    Source source[kSlots];
};

// MOH Sharpshooter, the game's default layout, which the key bindings are named after
const PortMap& DefaultMap();

// guest thread: the port's map, or none known
void Set(int port, const PortMap& map);
PortMap Get(int port);

// The pad presses that give a digital or unsigned analog action at full; false when its source can't be pressed.
bool PressAction(input::Pad& pad, const Source& source);
// The pad presses that give a signed axis action `share` (-1..1) of its range; false when its source isn't an axis.
bool PressAxis(input::Pad& pad, const Source& source, float share, bool rescale = true);

// a controller's report on the port: its move and look sticks shaped round (any thread, from the published map)
void ShapeSticks(int port, input::Pad& pad);
void ShapeSticks(const PortMap& map, input::Pad& pad);

// Where each image keeps it: the input manager (entries 0x8F8 bytes: guest port +0, action records +0x7C of 0xC
// bytes, flags +0 and deadzone +1; entry count +0x23E0; table +0x23E4, per entry +0x23E8 in split screen), the game
// state pointer (an entry's profile index at +0x321C8, profiles 0xC598 bytes, Analog Sensitivity +0x24), the cubic
// curve switch, the deadzone stretch switch and the gameplay co-op and multiplayer flags (which pick the per entry
// tables).
struct Layout {
    uint32_t manager, game_state, cubic, rescale, game_coop, game_multiplayer;
};
inline constexpr Layout kDefaultLayout{0x271188, 0x2447D8, 0x271180, 0x1FF855, 0x20EDB0, 0x20EDB1};
inline constexpr Layout kCoopLayout{0x266618, 0x23C9D0, 0x266610, 0x1F7975, 0x206F90, 0x206F91};
// guest thread, before the pads are read: each port's map from its entry (src/common/pad_map_publish.cpp)
void Publish(const Layout& layout);

// the game's numbers, for the tests
int StickByte(int16_t raw, bool down_positive);   // the byte value -128..126 the game makes of a stick axis
int16_t StickRaw(int value, bool down_positive);  // the report that makes it (not -32..29 but -1: the quarter cut)
int Deadzoned(int value, int deadzone, bool rescale, bool is_signed = true);  // 0xB8820's deadzone and clamp

}  // namespace padmap
