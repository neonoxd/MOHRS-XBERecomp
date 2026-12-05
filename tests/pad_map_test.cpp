// Host test: the controller layouts (src/common/pad_map.cpp) against a model of the game's own reading of a pad: the
// entry's pad (default.xbe 0xB7390, 0xB74A0, 0xB7580, 0xB7690) and the input update's actions (0xB8820).
// tools\dev.bat clang++ -std=c++20 -D_CRT_SECURE_NO_WARNINGS -Isrc -Isdk/runtime tests/pad_map_test.cpp
//     src/common/pad_map.cpp -o re/pad_map_test.exe
#include "common/pad_map.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

void Check(bool ok, const char* message) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", message);
        std::exit(1);
    }
}

// the entry's pad as 0xB8820 reads it: the button word, then the source bytes 0-0x1B
struct Entry {
    uint16_t word = 0;
    uint8_t bytes[0x1C] = {};
};

Entry Convert(const input::Pad& p) {
    uint8_t e[0x30] = {};  // the entry from +0, as 0xB7390 and the rest fill it
    for (int i = 0; i < 8; i++) e[0x22 + i] = p.analog[i];
    e[0x2A] = uint8_t(padmap::StickByte(p.rx, false) + 128);
    e[0x2B] = uint8_t(padmap::StickByte(p.ry, true) + 128);
    e[0x2C] = uint8_t(padmap::StickByte(p.lx, false) + 128);
    e[0x2D] = uint8_t(padmap::StickByte(p.ly, true) + 128);
    uint16_t x = p.buttons;  // the XInput buttons
    // 0xB74A0
    e[5] = e[0x23]; e[7] = e[0x25]; e[9] = e[0x27]; e[0xB] = e[0x29]; e[0x15] = e[0x2B]; e[0x17] = e[0x2D];
    e[4] = e[0x22]; e[6] = e[0x24]; e[8] = e[0x26]; e[0xA] = e[0x28]; e[0x14] = e[0x2A]; e[0x16] = e[0x2C];
    e[0xC] = (x & 2) ? 0xFF : 0; e[0xD] = (x & 1) ? 0xFF : 0; e[0xE] = (x & 4) ? 0xFF : 0;
    e[0xF] = (x & 8) ? 0xFF : 0; e[0x10] = (x & 0x40) ? 0xFF : 0; e[0x11] = (x & 0x80) ? 0xFF : 0;
    e[0x12] = (x & 0x10) ? 0xFF : 0; e[0x13] = (x & 0x20) ? 0xFF : 0;
    // 0xB7580
    uint16_t w = (x & 1) ? 0x200 : 0;
    if (x & 2) w |= 0x100;
    if (x & 4) w |= 0x400;
    if (x & 8) w |= 0x800;
    if (x & 0x10) w |= 0x4000;
    if (x & 0x20) w |= 0x8000;
    if (x & 0x40) w |= 0x1000;
    if (x & 0x80) w |= 0x2000;
    const int bits[8] = {0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29};
    const uint16_t masks[8] = {1, 2, 4, 8, 0x10, 0x20, 0x40, 0x80};
    for (int i = 0; i < 8; i++) if (e[bits[i]] > 0x7F) w |= masks[i];
    // 0xB7690
    auto half = [](int a, int b) { return uint8_t(int8_t(((a - b) >> 1) - 0x80)); };
    e[0x18] = half(e[0xF], e[0xE]);
    e[0x19] = half(e[0xC], e[0xD]);
    e[0x1A] = half(e[5], e[6]);
    e[0x1B] = half(e[4], e[7]);
    e[0x1C] = half(e[0xA], e[9]);
    e[0x1D] = half(e[0xB], e[8]);
    e[0x1E] = half(e[0xB], e[0xA]);
    if (e[0x1E] == 0x80) e[0x1E] = half(e[0x14], 0x80);
    e[0x1F] = half(e[8], e[9]);
    Entry out;
    out.word = w;
    std::memcpy(out.bytes, e + 4, 0x1C);
    return out;
}

struct Profile {
    float sensitivity = 0.5f, turn = 0.5f;
};

// one action's value, as 0xB8820 sets it (edges left out: the held value)
int Action(const Entry& en, const padmap::Source& s, const Profile& pr = {}) {
    if (s.code == padmap::kNone) return 0;
    int v;
    if (!(s.flags & 1)) {
        v = (en.word & s.code) ? 1 : 0;
    } else {
        v = en.bytes[s.code];
        if (s.flags & 4) v -= 0x80;
        if (s.code >= 0x14) v <<= 1;
        v = padmap::Deadzoned(v, s.deadzone, true, (s.flags & 4) != 0);
    }
    if ((s.flags & 8) && (s.flags & 4) && v) {
        bool negative = v < 0;
        float sens = std::max(pr.sensitivity, 0.01f);
        float k = pr.turn < 0.5f ? (pr.turn * 2.0f + 1.0f) * 0.5f : (pr.turn - 0.5f) * 2.0f * 1.5f + 1.0f;
        double base = double(std::abs(v)) * double(0.007874016f);
        double out = std::pow(base, 3.0 - 2.0 * sens) * (sens * sens * 0.5 + 0.8725) * k * 127.0;
        v = int(out);
        if (negative) v = -v;
    } else if (!(s.flags & 4) && (s.flags & 8)) {
        v = v * v / 0xFF;
    }
    return v;
}

// MOH Sharpshooter and the three other layouts (0x9DC90), into the 14 actions' sources (0x9DB90)
padmap::PortMap Layout(int preset) {
    uint16_t l[14] = {};
    switch (preset) {
        default: l[5] = 0x20; l[9] = 2; l[10] = 0x2000; l[11] = 1; l[12] = 0x1000; l[13] = 4; l[4] = 8; l[8] = 0x10; break;
        case 1: l[4] = 1; l[5] = 0x1000; l[8] = 4; l[9] = 8; l[10] = 2; l[11] = 0x20; l[12] = 0x2000; l[13] = 0x10; break;
        case 2:
            l[2] = 0x12; l[3] = 0x1A; l[4] = 8; l[5] = 0x800; l[6] = 2; l[7] = 1; l[8] = 0x10; l[9] = 0x400;
            l[10] = 0x2000; l[11] = 0x20; l[12] = 0x1000; l[13] = 2; l[0] = 0x13; l[1] = 0x11;
            break;
        case 3: l[5] = 4; l[9] = 1; l[10] = 0x1000; l[11] = 2; l[12] = 0x20; l[13] = 0x2000; l[4] = 8; l[8] = 0x10; break;
    }
    if (preset != 2) { l[2] = 0x10; l[3] = 0x12; l[6] = 6; l[7] = 0x80; l[0] = 0x13; l[1] = 0x11; }
    padmap::PortMap m = padmap::DefaultMap();  // for the records' flags and deadzones (0x1FF858)
    const uint16_t action[14] = {6, 9, 8, 7, 10, 11, 0x13, 0xD, 0xE, 0xF, 0x12, 0xC, 0x14, 0x16};
    const int index[14] = {0, 1, 2, 3, 4, 5, 10, 7, 8, 6, 9, 11, 12, 13};
    for (int i = 0; i < 14; i++) m.source[action[i]].code = l[index[i]];
    return m;
}

constexpr uint16_t kAll[] = {padmap::kForward, padmap::kStrafe, padmap::kTurn,   padmap::kPitch, padmap::kJump,
                             padmap::kCrouch,  padmap::kUse,    padmap::kFire,   padmap::kReload, padmap::kAim,
                             padmap::kSwitch,  padmap::kMelee,  padmap::kCenterView, padmap::kGrenade};

void Numbers() {
    for (int v = -128; v <= 126; v++) {
        if (v >= -32 && v <= 29) continue;
        for (bool down : {false, true})
            Check(padmap::StickByte(padmap::StickRaw(v, down), down) == v, "StickRaw makes the byte asked for");
    }
    Check(padmap::StickByte(0, false) == -1 && padmap::StickByte(8000, true) == -1, "the quarter cut centres an axis");
    Check(padmap::StickByte(32767, false) == 126 && padmap::StickByte(32767, true) == -128, "full is 126 and -128");
}

// every layout: a key's press gives its own game action and no other of the 14
void Layouts() {
    for (int preset = 0; preset < 4; preset++) {
        padmap::PortMap m = Layout(preset);
        for (uint16_t a : kAll) {
            bool axis = a <= padmap::kPitch;
            for (float share : {1.0f, -1.0f, 0.5f, -0.35f}) {
                if (!axis && share != 1.0f) continue;
                input::Pad pad;
                bool pressed = axis ? padmap::PressAxis(pad, m.source[a], share) : padmap::PressAction(pad, m.source[a]);
                Check(pressed, "a layout's source can be pressed");
                Entry en = Convert(pad);
                int got = Action(en, m.source[a]);
                if (a == padmap::kAim) {
                    Check(got == 0xFF, "the aim reads full");
                } else if (!axis) {
                    Check(got == 1, "a button action reads pressed");
                } else if (a == padmap::kTurn || a == padmap::kPitch) {
                    // look reads through the curve: the share before it
                    padmap::Source flat = m.source[a];
                    flat.flags &= ~8;
                    int before = Action(en, flat);
                    Check(before * share > 0 && std::abs(before - share * 127) <= (std::fabs(share) == 1 ? 2 : 4),
                          "a look key reads its share of the range");
                } else {
                    int want = int(std::lround(share * 127));
                    Check(got * share > 0 && std::abs(got - want) <= (std::fabs(share) == 1 ? 2 : 4),
                          "a move key reads its share of the range");
                }
                for (uint16_t b : kAll) {
                    if (b == a) continue;
                    Check(Action(en, m.source[b]) == 0, "and no other action");
                }
            }
        }
    }
    std::puts("pad map: every layout's 14 actions pressed alone");
}

// The look stick: shaped, the game's per-axis reading turns the way the stick points, as fast as it would along an
// axis pushed as far; along an axis it reads what it read before.
void Shaping() {
    padmap::PortMap m = padmap::DefaultMap();
    constexpr double kPi = 3.14159265358979;
    for (float sensitivity : {0.0f, 0.5f, 1.0f}) {
        Profile pr{sensitivity, 0.5f};
        m.exponent = 3.0f - 2.0f * std::max(sensitivity, 0.01f);
        auto look = [&](const input::Pad& p, int& x, int& y) {
            Entry en = Convert(p);
            x = Action(en, m.source[padmap::kTurn], pr);
            y = -Action(en, m.source[padmap::kPitch], pr);  // up positive
        };
        double worst = 0, worst_before = 0;
        for (double r : {0.3, 0.45, 0.6, 0.8, 1.0}) {
            for (int deg = 0; deg < 360; deg += 3) {
                double a = deg * kPi / 180.0;
                input::Pad pad;
                pad.rx = int16_t(std::lround(std::cos(a) * r * 32767));
                pad.ry = int16_t(std::lround(std::sin(a) * r * 32767));  // up positive
                input::Pad before = pad;
                padmap::ShapeSticks(m, pad);
                int x, y, bx, by;
                look(pad, x, y);
                look(before, bx, by);
                if (deg % 90 == 0) {
                    Check(x == bx && y == by, "along an axis the stick reads as before");
                    continue;
                }
                // each axis as fast as the same distance along it, this way, reads
                auto straight = [&](bool on_x, double part) {
                    input::Pad p;
                    int16_t far = int16_t(std::lround(r * 32767) * (part > 0 ? 1 : -1));
                    (on_x ? p.rx : p.ry) = far;
                    int sx, sy;
                    look(p, sx, sy);
                    return std::fabs(double(on_x ? sx : sy));
                };
                double ix = straight(true, std::cos(a)) * std::cos(a), iy = straight(false, std::sin(a)) * std::sin(a);
                double speed = std::hypot(ix, iy);
                double slack = 1.5 + 0.04 * speed;
                Check(std::fabs(x - ix) <= slack && std::fabs(y - iy) <= slack,
                      "a push turns the way it points, as fast as along an axis");
                if (speed >= 40) {
                    worst = std::max(worst, std::fabs(std::remainder(std::atan2(y, x) - std::atan2(iy, ix), 2 * kPi)));
                    worst_before = std::max(worst_before, (bx || by) ? std::fabs(std::remainder(std::atan2(by, bx) - a, 2 * kPi)) : kPi / 2);
                }
            }
        }
        std::printf("pad map: Analog Sensitivity %.1f, turning off the stick's direction by at most %.1f degrees "
                    "(was %.1f)\n", sensitivity, worst * 180 / kPi, worst_before * 180 / kPi);
        Check(worst * 180 / kPi < 3.5, "the look keeps the stick's direction (to the game's whole units)");
    }
    // inside the deadzone nothing; the move stick too
    input::Pad pad;
    pad.rx = pad.ry = 6000;
    pad.lx = 7000;
    pad.ly = -7000;
    padmap::ShapeSticks(m, pad);
    Check(!pad.rx && !pad.ry && !pad.lx && !pad.ly, "a push inside the deadzone is centred");
    pad = {};
    pad.lx = pad.ly = 32767;
    padmap::ShapeSticks(m, pad);
    Entry en = Convert(pad);
    int fwd = Action(en, m.source[padmap::kForward]), side = Action(en, m.source[padmap::kStrafe]);
    Check(fwd < 0 && side > 0 && std::abs(-fwd - side) <= 3 && std::abs(std::hypot(fwd, side) - 125) <= 4,
          "full diagonal on the move stick: both near 1/sqrt(2) of full (up reads a little more than right)");
    // a layout with look on a difference source is left alone
    padmap::PortMap other = Layout(2);
    pad = {};
    pad.lx = 12000;
    pad.ly = 20000;
    input::Pad copy = pad;
    padmap::ShapeSticks(other, pad);
    Check(pad.lx == copy.lx && pad.ly == copy.ly, "turn and strafe on different sources: not shaped");
    std::puts("pad map: sticks shaped");
}

}  // namespace

int main() {
    Numbers();
    Layouts();
    Shaping();
    std::puts("pad map: all checks passed");
}
