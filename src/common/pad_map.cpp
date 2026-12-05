// The game's controller layouts, as the keyboard and the sticks need them (src/common/pad_map.h)
#include "common/pad_map.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <mutex>

namespace padmap {

namespace {

// pad elements, numbered as the key bindings number them: 0-7 analog A B X Y black white LT RT, 8-15 the buttons
// bits (dpad up down left right, start, back, left thumb, right thumb)
constexpr int kUp = 8, kDown = 9, kLeft = 10, kRight = 11, kStart = 12, kBack = 13, kLeftThumb = 14, kRightThumb = 15;
// a byte source 0-15 (0xB74A0), and a bit 0-15 of the button word (0xB7580): the same order
constexpr int kElement[16] = {0, 1, 2, 3, 4, 5, 6, 7, kDown, kUp, kLeft, kRight, kLeftThumb, kRightThumb, kStart, kBack};
// the difference sources 0x14-0x1B, (pushes it up, pushes it down) (0xB7690); 0x1A reads the right stick's x when
// the triggers are level
struct Pair {
    int up, down;
};
constexpr Pair kDifference[8] = {{kRight, kLeft}, {kDown, kUp}, {1, 2}, {0, 3}, {6, 5}, {7, 4}, {7, 6}, {4, 5}};
constexpr uint16_t kFirstStick = 0x10, kFirstDifference = 0x14, kLastDifference = 0x1B;
constexpr int kStickMin = -32768, kStickMax = 32767;
constexpr float kAxisScale = 3.0518044e-05f;  // 0x38000080, 1 / 32767.5 (0x1F66E8)

std::mutex g_lock;
PortMap g_ports[4];

void PressElement(input::Pad& pad, int element, uint8_t amount = 0xFF) {
    if (element < 8) pad.analog[element] = std::max(pad.analog[element], amount);
    else pad.buttons |= uint16_t(1u << (element - 8));
}

// a stick source's axis in the report; y axes read down as positive
int16_t& StickAxis(input::Pad& pad, uint16_t code) {
    switch (code - kFirstStick) {
        case 0: return pad.rx;
        case 1: return pad.ry;
        case 2: return pad.lx;
        default: return pad.ly;
    }
}
bool DownPositive(uint16_t code) { return (code & 1) != 0; }

bool SignedAxis(const Source& s) { return (s.flags & 5) == 5; }

// the smallest byte value (up to `most`) the action reads at least `target` of; `most` when none does
int ValueFor(int target, int sign, int deadzone, bool rescale, int most) {
    for (int v = 1; v <= most; v++)
        if (std::abs(Deadzoned(sign * v, deadzone, rescale)) >= target) return v;
    return most;
}

}  // namespace

int StickByte(int16_t raw, bool down_positive) {
    float f = (float(raw) + 0.5f) * kAxisScale;
    if (std::fabs(f) < 0.25f) f = 0.0f;
    double b = down_positive ? (1.0 - double(f)) * 127.0 : (double(f) + 1.0) * 127.0;
    return int(b) - 128;
}

int16_t StickRaw(int value, bool down_positive) {
    value = std::clamp(value, -128, 126);
    // the middle of the value's span, so truncation lands on it either way
    double b = double(value + 128) + 0.5;
    double f = down_positive ? 1.0 - b / 127.0 : b / 127.0 - 1.0;
    long raw = std::clamp(std::lround(f * 32767.5 - 0.5), long(kStickMin), long(kStickMax));
    if (StickByte(int16_t(raw), down_positive) == value) return int16_t(raw);
    for (long d = 1; d < 512; d++) {
        for (long r : {raw - d, raw + d})
            if (r >= kStickMin && r <= kStickMax && StickByte(int16_t(r), down_positive) == value) return int16_t(r);
    }
    return int16_t(raw);
}

int Deadzoned(int v, int deadzone, bool rescale, bool is_signed) {
    int top = is_signed ? 0x7F : 0xFF;
    if (rescale) {
        if (v > 0) {
            v = (v - deadzone) * top / (top - deadzone);
            if (v < 0) v = 0;
        } else {
            v = (deadzone + v) * top / (top - deadzone);
            if (v > 0) v = 0;
        }
    } else if (std::abs(v) < deadzone) {
        v = 0;
    }
    return is_signed ? std::clamp(v, -0x7F, 0x7F) : std::clamp(v, 0, 0xFF);
}

const PortMap& DefaultMap() {
    static const PortMap map = [] {
        PortMap m;
        m.known = true;
        auto set = [&m](Action a, uint16_t code, uint8_t flags, uint8_t deadzone = 0) {
            m.source[a] = {code, flags, deadzone};
        };
        set(kForward, 0x13, 5, 38);
        set(kStrafe, 0x12, 5, 38);
        set(kTurn, 0x10, 0xD, 35);
        set(kPitch, 0x11, 0xD, 35);
        set(kJump, 0x08, 2);          // Y
        set(kCrouch, 0x20, 2);        // white
        set(kUse, 0x01, 2);           // A
        set(kFire, 0x80, 0);          // RT
        set(kReload, 0x10, 2);        // black
        set(kAim, 6, 1);              // LT, analog
        set(kSwitch, 0x02, 2);        // B
        set(kMelee, 0x2000, 2);       // right thumb
        set(kCenterView, 0x1000, 2);  // left thumb
        set(kGrenade, 0x04, 0);       // X
        return m;
    }();
    return map;
}

void Set(int port, const PortMap& map) {
    if (port < 0 || port > 3) return;
    std::lock_guard lock(g_lock);
    g_ports[port] = map;
}

PortMap Get(int port) {
    if (port < 0 || port > 3) return {};
    std::lock_guard lock(g_lock);
    return g_ports[port];
}

bool PressAction(input::Pad& pad, const Source& s) {
    if (s.code == kNone) return false;
    if (!(s.flags & 1)) {
        if (!s.code) return false;
        int bit = 0;
        while (!(s.code >> bit & 1)) bit++;
        PressElement(pad, kElement[bit]);
        return true;
    }
    if (s.flags & 4) return false;  // an axis, not a button
    if (s.code < kFirstStick) {
        PressElement(pad, kElement[s.code]);
    } else if (s.code < kFirstDifference) {
        StickAxis(pad, s.code) = DownPositive(s.code) ? int16_t(kStickMin) : int16_t(kStickMax);
    } else if (s.code <= kLastDifference) {
        PressElement(pad, kDifference[s.code - kFirstDifference].up);
    } else {
        return false;
    }
    return true;
}

bool PressAxis(input::Pad& pad, const Source& s, float share, bool rescale) {
    if (s.code < kFirstStick || s.code > kLastDifference || !SignedAxis(s)) return false;
    if (share == 0.0f) return true;
    int sign = share > 0.0f ? 1 : -1;
    int target = std::clamp(int(std::lround(std::fabs(share) * 127.0f)), 1, 127);
    if (s.code < kFirstDifference) {
        int v = ValueFor(target, sign, s.deadzone, rescale, sign > 0 ? 126 : 128);
        StickAxis(pad, s.code) = StickRaw(sign * v, DownPositive(s.code));
        return true;
    }
    // the difference of two elements, halved, read doubled: an analog element pressed by v gives about v
    int v = ValueFor(target, sign, s.deadzone, rescale, 254);
    const Pair& pair = kDifference[s.code - kFirstDifference];
    PressElement(pad, sign > 0 ? pair.up : pair.down, uint8_t(std::min(v + (v & 1), 255)));
    return true;
}

namespace {

// one stick's two axes, as the game reads them through two actions with the same deadzone and curve
void Shape(int16_t& x, int16_t& y, bool y_down_positive, int deadzone, float exponent, bool rescale) {
    // the stick as the game's byte values see it (-1..1)
    double gx = (double(x) + 0.5) / 32767.5;
    double gy = (double(y) + 0.5) / 32767.5;
    if (y_down_positive) gy = -gy;
    double r = std::hypot(gx, gy);
    // the stick's distance as a report along one axis
    long along = std::lround(std::min(r, 1.0) * 32767.5 - 0.5);
    if (r <= 0.0 || StickByte(int16_t(along), false) <= deadzone) {
        x = y = 0;
        return;
    }
    double inverse = 1.0 / std::max(exponent, 0.1f);
    auto axis = [&](double g, bool down_positive) -> int16_t {
        if (g == 0.0) return 0;
        int sign = g > 0.0 ? 1 : -1;
        // what the action reads with the whole distance along this axis, this way (so along an axis nothing
        // changes), then the part of it that, put through the curve, keeps the stick's direction
        int full = std::abs(Deadzoned(StickByte(int16_t(sign * along), false), deadzone, rescale));
        int target = int(std::lround(full * std::pow(std::fabs(g) / r, inverse)));
        if (target <= 0) return 0;
        int v = ValueFor(target, sign, deadzone, rescale, sign > 0 ? 126 : 128);
        return StickRaw(sign * v, down_positive);
    };
    int16_t nx = axis(gx, false);
    int16_t ny = axis(gy, y_down_positive);
    x = nx;
    y = ny;
}

// move or look on the two axes of one stick, read the same way: the stick's x and y
void ShapePair(const PortMap& map, Action a, Action b, input::Pad& pad) {
    const Source& sa = map.source[a];
    const Source& sb = map.source[b];
    auto stick = [](const Source& s) { return s.code >= kFirstStick && s.code < kFirstDifference && SignedAxis(s); };
    if (!stick(sa) || !stick(sb) || sa.code == sb.code || (sa.code >> 1) != (sb.code >> 1)) return;
    if (sa.deadzone != sb.deadzone || (sa.flags & 8) != (sb.flags & 8)) return;
    uint16_t x_code = sa.code & ~1, y_code = sa.code | 1;
    float exponent = (sa.flags & 8) ? map.exponent : 1.0f;
    Shape(StickAxis(pad, x_code), StickAxis(pad, y_code), DownPositive(y_code), sa.deadzone, exponent, map.rescale);
}

}  // namespace

void ShapeSticks(const PortMap& map, input::Pad& pad) {
    if (!map.known) return;
    ShapePair(map, kTurn, kPitch, pad);
    ShapePair(map, kStrafe, kForward, pad);
}

void ShapeSticks(int port, input::Pad& pad) { ShapeSticks(Get(port), pad); }

}  // namespace padmap
