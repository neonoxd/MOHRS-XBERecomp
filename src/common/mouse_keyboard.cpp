// the keyboard and mouse as the controller on port 0
#include "common/mouse_keyboard.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstring>
#include <iterator>
#include <mutex>
#include <vector>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "common/options.h"
#include "common/pad_map.h"

namespace input {

namespace {

HWND g_hwnd = nullptr;
std::atomic<int> g_dx{0};
std::atomic<int> g_dy{0};
std::atomic<uint64_t> g_take_ms{0};  // TakeMouse, asked every tick in play
std::atomic<bool> g_settle{false};
std::atomic<bool> g_keyboard{true};
std::atomic<bool> g_menu{false};
std::atomic<uint32_t> g_menu_pressed{0}, g_block_mouse{0};
std::atomic<int> g_menu_wheel{0};
std::atomic<uint64_t> g_resume_until{0};
std::atomic<bool> g_front_end{false};
std::atomic<bool> g_save_menu{false};
// what the weapon keys and the wheel asked for, taken by the game's switch query (src/common/weapon_select.h)
std::mutex g_weapon_lock;
WeaponRequest g_weapon;
uint64_t g_weapon_ms = 0;
std::atomic<bool> g_scoped{false};  // KBM's player looks through a sniper scope, from the game's look update
std::atomic<uint64_t> g_scoped_ms{0};
constexpr uint64_t kPlayMs = 250;
constexpr uint64_t kTapMs = 80;
// The wheel binds as two keys, codes Windows leaves unassigned. A notch holds what is bound to it for one tap.
constexpr int kWheelUp = 0x0E;
constexpr int kWheelDown = 0x0F;
std::atomic<uint64_t> g_wheel_ms[2] = {};  // the last notch up, down
std::atomic<int> g_wheel_notches[2] = {};  // notches up, down not yet taken: each steps the weapon once

uint64_t NowMs() {
    auto since = std::chrono::steady_clock::now().time_since_epoch();
    return uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(since).count()) + 1;
}

// what an action presses: 0-7 analog A B X Y black white LT RT, 8-15 the buttons bits (dpad up down left right,
// start, back, left thumb, right thumb), 16-19 the move keys, 20-23 the look keys, or for kGame the game action the
// controller layout in use reads (src/common/pad_map.h)
struct Target {
    Action action;
    int button;
    uint16_t game = 0;
};
constexpr int kGame = -12;
constexpr int kWalk = -3;
constexpr int kLean = -11;  // aims, and on the ground leans even with Modern Aiming on (src/common/modern_aim.h)
constexpr int kQuickSave = -4;  // keys of their own, outside the pad (src/common/quick_save.cpp)
constexpr int kQuickLoad = -5;
constexpr int kFirstWeapon = -6;  // primary, then -7 secondary, -8 special: a weapon group (src/common/weapon_select.h)
constexpr int kWeaponKeys = 3;
constexpr int kNextWeapon = -9;  // a step through every weapon; on the wheel, one per notch
constexpr int kPrevWeapon = -10;
constexpr int kZoomUp = 8, kZoomDown = 9;  // dpad up and down: the sniper zoom
constexpr int kFirstButtonBit = 8;
constexpr int kStart = 12;
constexpr int kFirstMoveKey = 16;
constexpr int kFirstLookKey = 20;
// The moves, the looks and the kGame keys press what the controller layout in use reads for their game action, so
// they do the same in every layout picked in Controller Options. The other keys press the buttons of the game's
// default layout, MOH Sharpshooter, which no layout changes.
constexpr Target kActions[] = {
    {{"move_forward", "W"}, 16},
    {{"move_back", "S"}, 17},
    {{"strafe_left", "A"}, 18},
    {{"strafe_right", "D"}, 19},
    {{"walk", "Shift"}, kWalk},
    {{"lean", "Alt"}, kLean},
    {{"fire", "LMB"}, kGame, padmap::kFire},
    {{"aim_mode", "RMB"}, kGame, padmap::kAim},
    {{"action", "E,F"}, kGame, padmap::kUse},
    {{"change_weapon", "Q,Mouse4"}, kGame, padmap::kSwitch},
    {{"grenade_throw", "G"}, kGame, padmap::kGrenade},
    {{"jump", "Space"}, kGame, padmap::kJump},
    {{"reload", "R"}, kGame, padmap::kReload},
    {{"crouch", "C,Ctrl"}, kGame, padmap::kCrouch},
    {{"center_view", "Z"}, kGame, padmap::kCenterView},
    {{"melee_attack", "V,MMB"}, kGame, padmap::kMelee},
    {{"primary_weapon", "1"}, kFirstWeapon},
    {{"secondary_weapon", "2"}, kFirstWeapon - 1},
    {{"special_weapon", "3"}, kFirstWeapon - 2},
    {{"next_weapon", "Wheel Down"}, kNextWeapon},
    {{"prev_weapon", "Wheel Up"}, kPrevWeapon},
    {{"sniper_zoom_up", "Wheel Up"}, kZoomUp},  // the dpad
    {{"sniper_zoom_down", "Wheel Down"}, kZoomDown},
    {{"dpad_left", "4"}, 10},
    {{"dpad_right", "5"}, 11},
    {{"back", "Tab"}, 13},
    {{"pause", "Escape"}, kStart},
    {{"look_up", "Up"}, 20},
    {{"look_down", "Down"}, 21},
    {{"look_left", "Left"}, 22},
    {{"look_right", "Right"}, 23},
    {{"quick_save", "F5"}, kQuickSave},
    {{"quick_load", "F9"}, kQuickLoad},
};
constexpr size_t kCount = std::size(kActions);
struct Name {
    int vk;
    const char* name;
};
constexpr Name kNames[] = {
    {VK_LBUTTON, "LMB"}, {VK_RBUTTON, "RMB"}, {VK_MBUTTON, "MMB"}, {VK_XBUTTON1, "Mouse4"}, {VK_XBUTTON2, "Mouse5"},
    {kWheelUp, "Wheel Up"}, {kWheelDown, "Wheel Down"},
    {VK_SPACE, "Space"}, {VK_RETURN, "Enter"}, {VK_ESCAPE, "Escape"}, {VK_BACK, "Backspace"}, {VK_TAB, "Tab"},
    {VK_SHIFT, "Shift"}, {VK_CONTROL, "Ctrl"}, {VK_MENU, "Alt"}, {VK_CAPITAL, "CapsLock"},
    {VK_UP, "Up"}, {VK_DOWN, "Down"}, {VK_LEFT, "Left"}, {VK_RIGHT, "Right"},
    {VK_INSERT, "Insert"}, {VK_DELETE, "Delete"}, {VK_HOME, "Home"}, {VK_END, "End"},
    {VK_PRIOR, "PageUp"}, {VK_NEXT, "PageDown"},
    {'A', "A"}, {'B', "B"}, {'C', "C"}, {'D', "D"}, {'E', "E"}, {'F', "F"}, {'G', "G"}, {'H', "H"}, {'I', "I"},
    {'J', "J"}, {'K', "K"}, {'L', "L"}, {'M', "M"}, {'N', "N"}, {'O', "O"}, {'P', "P"}, {'Q', "Q"}, {'R', "R"},
    {'S', "S"}, {'T', "T"}, {'U', "U"}, {'V', "V"}, {'W', "W"}, {'X', "X"}, {'Y', "Y"}, {'Z', "Z"},
    {'0', "0"}, {'1', "1"}, {'2', "2"}, {'3', "3"}, {'4', "4"}, {'5', "5"}, {'6', "6"}, {'7', "7"}, {'8', "8"},
    {'9', "9"},
    {VK_F1, "F1"}, {VK_F2, "F2"}, {VK_F4, "F4"}, {VK_F5, "F5"}, {VK_F6, "F6"}, {VK_F7, "F7"},
    {VK_F8, "F8"}, {VK_F9, "F9"}, {VK_F10, "F10"}, {VK_F11, "F11"}, {VK_F12, "F12"},
    {VK_NUMPAD0, "Numpad0"}, {VK_NUMPAD1, "Numpad1"}, {VK_NUMPAD2, "Numpad2"}, {VK_NUMPAD3, "Numpad3"},
    {VK_NUMPAD4, "Numpad4"}, {VK_NUMPAD5, "Numpad5"}, {VK_NUMPAD6, "Numpad6"}, {VK_NUMPAD7, "Numpad7"},
    {VK_NUMPAD8, "Numpad8"}, {VK_NUMPAD9, "Numpad9"}, {VK_ADD, "NumpadPlus"}, {VK_SUBTRACT, "NumpadMinus"},
    {VK_MULTIPLY, "NumpadStar"}, {VK_DIVIDE, "NumpadSlash"}, {VK_DECIMAL, "NumpadPeriod"},
    {VK_OEM_3, "Backtick"}, {VK_OEM_MINUS, "Minus"}, {VK_OEM_PLUS, "Equals"}, {VK_OEM_4, "LBracket"},
    {VK_OEM_6, "RBracket"}, {VK_OEM_5, "Backslash"}, {VK_OEM_1, "Semicolon"}, {VK_OEM_7, "Quote"},
    {VK_OEM_COMMA, "Comma"}, {VK_OEM_PERIOD, "Period"}, {VK_OEM_2, "Slash"},
};

// not bindable: in the game's menus the arrows are the dpad, Enter accepts, Backspace backs out
constexpr int kFixed[] = {VK_UP, VK_DOWN, VK_LEFT, VK_RIGHT, VK_RETURN, VK_BACK};

// US layout scan codes of the keys that move with the layout: a bind names the US key at that position
struct Position {
    int vk;
    UINT scan;
};
constexpr Position kPositions[] = {
    {'1', 0x02}, {'2', 0x03}, {'3', 0x04}, {'4', 0x05}, {'5', 0x06}, {'6', 0x07}, {'7', 0x08}, {'8', 0x09},
    {'9', 0x0A}, {'0', 0x0B}, {VK_OEM_MINUS, 0x0C}, {VK_OEM_PLUS, 0x0D},
    {'Q', 0x10}, {'W', 0x11}, {'E', 0x12}, {'R', 0x13}, {'T', 0x14}, {'Y', 0x15}, {'U', 0x16}, {'I', 0x17},
    {'O', 0x18}, {'P', 0x19}, {VK_OEM_4, 0x1A}, {VK_OEM_6, 0x1B},
    {'A', 0x1E}, {'S', 0x1F}, {'D', 0x20}, {'F', 0x21}, {'G', 0x22}, {'H', 0x23}, {'J', 0x24}, {'K', 0x25},
    {'L', 0x26}, {VK_OEM_1, 0x27}, {VK_OEM_7, 0x28}, {VK_OEM_3, 0x29}, {VK_OEM_5, 0x2B},
    {'Z', 0x2C}, {'X', 0x2D}, {'C', 0x2E}, {'V', 0x2F}, {'B', 0x30}, {'N', 0x31}, {'M', 0x32},
    {VK_OEM_COMMA, 0x33}, {VK_OEM_PERIOD, 0x34}, {VK_OEM_2, 0x35},
};

using Binds = std::array<std::vector<int>, kCount>;
std::mutex g_bind_lock;
Binds g_binds;

int Vk(const std::string& name) {
    for (const Name& n : kNames)
        if (_stricmp(n.name, name.c_str()) == 0) return n.vk;
    return 0;
}

UINT ScanOf(int vk) {
    for (const Position& p : kPositions)
        if (p.vk == vk) return p.scan;
    return 0;
}

// the keyboard layout the player types with, switched per window thread
HKL Layout() { return GetKeyboardLayout(GetWindowThreadProcessId(g_hwnd, nullptr)); }

// the key the current layout has at the bind's position
int LiveVk(int vk) {
    UINT scan = ScanOf(vk);
    if (!scan) return vk;
    UINT live = MapVirtualKeyExW(scan, MAPVK_VSC_TO_VK_EX, Layout());
    return live ? int(live) : vk;
}

std::vector<int> Parse(const std::string& list) {
    std::vector<int> out;
    size_t start = 0;
    while (start <= list.size()) {
        size_t comma = list.find(',', start);
        if (comma == std::string::npos) comma = list.size();
        std::string name = list.substr(start, comma - start);
        name.erase(0, name.find_first_not_of(' '));
        name.erase(name.find_last_not_of(' ') + 1);
        if (int vk = Vk(name)) out.push_back(vk);
        start = comma + 1;
    }
    return out;
}

bool Active() { return g_hwnd && GetForegroundWindow() == g_hwnd; }
bool Wheel(int vk) { return vk == kWheelUp || vk == kWheelDown; }
bool Down(int vk) {
    if (Wheel(vk)) return NowMs() - g_wheel_ms[vk == kWheelDown] < kTapMs;
    return GetAsyncKeyState(LiveVk(vk)) < 0;
}

void Clip() {
    RECT r;
    RECT cur;
    GetClientRect(g_hwnd, &r);
    MapWindowPoints(g_hwnd, nullptr, reinterpret_cast<POINT*>(&r), 2);
    if (!GetClipCursor(&cur) || !EqualRect(&r, &cur)) ClipCursor(&r);
}

// Windows asks for the cursor only when the mouse moves
void RefreshCursor() {
    if (g_hwnd) PostMessageW(g_hwnd, WM_SETCURSOR, WPARAM(g_hwnd), MAKELPARAM(HTCLIENT, WM_MOUSEMOVE));
}

void SetKeyboard(bool on) {
    if (g_keyboard.exchange(on) != on) RefreshCursor();
}

// keys held from before the game had the input wait for release; true once none is held
bool UpdateSettle(const Binds& binds) {
    if (!g_settle) return true;
    for (auto& b : binds)
        for (int vk : b)
            if (Down(vk)) return false;
    for (int vk : kFixed)
        if (Down(vk)) return false;
    g_settle = false;
    return true;
}

// the bound keys held this tick, beside the pad buttons they pressed
struct Held {
    bool used = false;
    bool walk = false;
    bool lean = false;
    bool pause = false;
    uint32_t weapons = 0;  // weapon keys held, bit 0 primary_weapon
    uint32_t cycle = 0;    // keys other than the wheel held for next_weapon (bit 0), prev_weapon (bit 1)
    int stick[8] = {};  // move forward back left right, look up down left right
};

bool Scoped() { return g_scoped && NowMs() - g_scoped_ms < kPlayMs; }

// a game action as the port's controller layout reads it, else as the default layout does
void PressGame(Pad& p, const padmap::PortMap& map, uint16_t action) {
    if (!padmap::PressAction(p, map.source[action])) padmap::PressAction(p, padmap::DefaultMap().source[action]);
}
void PressAxis(Pad& p, const padmap::PortMap& map, uint16_t action, float share) {
    if (!padmap::PressAxis(p, map.source[action], share, map.rescale))
        padmap::PressAxis(p, padmap::DefaultMap().source[action], share);
}

Held PressActions(const Binds& binds, bool play, const padmap::PortMap& map, Pad& p) {
    Held held;
    // The wheel zooms while a sniper scope is up and steps through the weapons otherwise, so it can be bound to both;
    // its weapon steps are counted by notch in Keyboard. Other keys bound to either always act.
    bool scoped = Scoped();
    // in a menu the wheel and the mouse buttons do nothing, a bound key presses its button
    auto pressed = [play](int vk) {
        constexpr int buttons[] = {VK_LBUTTON, VK_RBUTTON, VK_MBUTTON, VK_XBUTTON1, VK_XBUTTON2};
        uint32_t mask = 0;
        for (int i = 0; i < 5; i++) if (buttons[i] == vk) mask = 1u << i;
        bool mouse = Wheel(vk) || mask;
        return Down(vk) && (play || !mouse) && !(mask & g_block_mouse.load());
    };
    for (size_t i = 0; i < kCount; i++) {
        int b = kActions[i].button;
        if (b == kQuickSave || b == kQuickLoad) continue;
        bool cycle = b == kNextWeapon || b == kPrevWeapon, zoom = b == kZoomUp || b == kZoomDown;
        auto down = [&](int vk) { return (!Wheel(vk) || (!cycle && (!zoom || scoped))) && pressed(vk); };
        if (!std::any_of(binds[i].begin(), binds[i].end(), down)) continue;
        held.used = true;
        if (b == kWalk) {
            held.walk = true;
        } else if (b == kLean) {
            if (play) {
                held.lean = true;
                PressGame(p, map, padmap::kAim);
            }
        } else if (b <= kFirstWeapon && b > kFirstWeapon - kWeaponKeys) {
            if (play) held.weapons |= 1u << (kFirstWeapon - b);
        } else if (cycle) {
            if (play) held.cycle |= b == kNextWeapon ? 1u : 2u;
        } else if (b == kStart) {
            held.pause = true;
        } else if (b >= kFirstLookKey && !play) {
            continue;
        } else if (b >= kFirstMoveKey) {
            held.stick[b - kFirstMoveKey] = 1;
        } else if (b == kGame) {
            PressGame(p, map, kActions[i].game);
        } else if (b < kFirstButtonBit) {
            p.analog[b] = 0xFF;
        } else {
            p.buttons |= uint16_t(1u << (b - kFirstButtonBit));
        }
    }
    return held;
}

// Pads are polled from more than one thread: the edges below are atomic.
std::atomic<bool> g_pause_held{false}, g_pause_back{false};
std::atomic<uint32_t> g_weapons_held{0}, g_cycle_held{0};
std::atomic<bool> g_lean{false};

// The pause key presses Start, which pauses and resumes; in the front end and on the in-game save screens, where
// Start accepts, it presses B to go back. What it presses is decided when it goes down, so a hold across loading
// does not turn into the other button.
void PressPause(bool held, bool play, Pad& p) {
    if (!g_pause_held.exchange(held) && held) g_pause_back = (g_front_end && !play) || g_save_menu;
    if (!held) return;
    if (g_pause_back) p.analog[1] = 0xFF;
    else p.buttons |= uint16_t(1u << (kStart - kFirstButtonBit));
}

// The wheel's notches for next_weapon and prev_weapon since the last call, in play with no scope up; later notches
// are dropped, so a scroll while zoomed or in a menu does not step the weapon afterwards.
int WheelSteps(const Binds& binds, bool play) {
    int notches[2] = {g_wheel_notches[0].exchange(0), g_wheel_notches[1].exchange(0)};  // up, down
    if (!play || Scoped()) return 0;
    int steps = 0;
    for (size_t i = 0; i < kCount; i++) {
        int b = kActions[i].button;
        if (b != kNextWeapon && b != kPrevWeapon) continue;
        for (int vk : binds[i])
            if (Wheel(vk)) steps += (b == kNextWeapon ? 1 : -1) * notches[vk == kWheelDown];
    }
    return steps;
}

// weapon key and step presses, kept for the game's next switch query: the last kind asked for wins, steps add up
void PressWeapons(uint32_t held, uint32_t cycle, int steps) {
    uint32_t pressed = held & ~g_weapons_held.exchange(held);
    uint32_t stepped = cycle & ~g_cycle_held.exchange(cycle);
    steps += int(stepped & 1) - int(stepped >> 1 & 1);
    if (!pressed && !steps) return;
    std::lock_guard lock(g_weapon_lock);
    if (NowMs() - g_weapon_ms >= kPlayMs) g_weapon = {};
    g_weapon_ms = NowMs();
    for (int i = 0; i < kWeaponKeys; i++)
        if (pressed >> i & 1) g_weapon = {i + 1, 0};
    if (steps) g_weapon = {0, g_weapon.steps + steps};
}

}  // namespace

void StartMouse(void* hwnd) {
    g_hwnd = static_cast<HWND>(hwnd);
    RAWINPUTDEVICE mouse{1, 2, 0, g_hwnd};  // generic desktop page, mouse usage
    RegisterRawInputDevices(&mouse, 1, sizeof(mouse));
}

void OnRawInput(void* handle) {
    RAWINPUT ri;
    UINT size = sizeof(ri);
    HRAWINPUT input = static_cast<HRAWINPUT>(handle);
    if (GetRawInputData(input, RID_INPUT, &ri, &size, sizeof(RAWINPUTHEADER)) == UINT(-1)) return;
    if (ri.header.dwType != RIM_TYPEMOUSE || !Active()) return;
    const RAWMOUSE& m = ri.data.mouse;
    if (m.usButtonFlags & RI_MOUSE_WHEEL) {
        bool down = SHORT(m.usButtonData) < 0;
        g_wheel_ms[down] = NowMs();
        g_wheel_notches[down]++;
    }
    if (g_menu) {
        if (m.usButtonFlags & RI_MOUSE_LEFT_BUTTON_DOWN) g_menu_pressed.fetch_or(1);
        if (m.usButtonFlags & RI_MOUSE_RIGHT_BUTTON_DOWN) g_menu_pressed.fetch_or(2);
        if (m.usButtonFlags & RI_MOUSE_WHEEL) g_menu_wheel += SHORT(m.usButtonData);
    }
    // the cursor is free outside play
    if (!Playing()) {
        ClipCursor(nullptr);
        return;
    }
    SetKeyboard(true);
    Clip();
    if (!(m.usFlags & MOUSE_MOVE_ABSOLUTE)) {
        g_dx += m.lLastX;
        g_dy += m.lLastY;
    }
}

void ReleaseCursor() {
    ClipCursor(nullptr);
    g_settle = true;
    g_menu_pressed = 0;
    g_menu_wheel = 0;
    g_resume_until = 0;
}

bool Playing() { return !g_menu && NowMs() - g_take_ms < kPlayMs; }

bool TakeMouse(float& dx, float& dy) {
    if (g_menu.exchange(false)) {
        g_dx = g_dy = 0;
        g_wheel_ms[0] = g_wheel_ms[1] = 0;
        RefreshCursor();
    }
    uint64_t now = NowMs();
    bool stale = now - g_take_ms.exchange(now) >= kPlayMs;
    if (stale) RefreshCursor();
    int x = g_dx.exchange(0);
    int y = g_dy.exchange(0);
    if ((!x && !y) || stale || !Active()) return false;
    const game::Options& o = game::Opt();
    dx = float(o.invert_mouse_x ? -x : x) * o.mouse_sensitivity;
    dy = float(o.invert_mouse ? -y : y) * o.mouse_vertical_sensitivity;
    return true;
}

void Keyboard(Pad& p) {
    constexpr int mouse_buttons[] = {VK_LBUTTON, VK_RBUTTON, VK_MBUTTON, VK_XBUTTON1, VK_XBUTTON2};
    uint32_t mouse_down = 0;
    for (int i = 0; i < 5; i++) if (Down(mouse_buttons[i])) mouse_down |= 1u << i;
    uint32_t blocked = g_block_mouse.load() & mouse_down;
    if (g_menu || g_settle || !Active()) blocked |= mouse_down;
    g_block_mouse = blocked;
    if (!Active()) {
        g_settle = true;
        g_lean = false;
        return;
    }
    Binds binds;
    {
        std::lock_guard lock(g_bind_lock);
        binds = g_binds;
    }
    if (!UpdateSettle(binds)) {
        g_wheel_notches[0] = g_wheel_notches[1] = 0;
        g_lean = false;
        return;
    }
    bool play = Playing();
    bool fixed_down = std::any_of(std::begin(kFixed), std::end(kFixed), Down);
    padmap::PortMap map = padmap::Get(0);  // the keyboard is port 0's
    if (!map.known) map = padmap::DefaultMap();
    Held held = PressActions(binds, play, map, p);
    g_lean = held.lean;
    PressPause(held.pause, play, p);
    PressWeapons(held.weapons, held.cycle, WheelSteps(binds, play));
    // Enter, Space and Backspace act in menus; in play they do what they are bound to
    if (!play && (Down(VK_RETURN) || Down(VK_SPACE))) p.analog[0] = 0xFF;
    if (!play && Down(VK_BACK)) p.analog[1] = 0xFF;
    if (NowMs() < g_resume_until) p.buttons |= 0x10;
    // the arrows, kFixed's first four, are the dpad's bits
    if (!play) {
        for (int i = 0; i < 4; i++) p.buttons |= uint16_t(Down(kFixed[i]) << i);
    }
    const int* stick = held.stick;
    float speed = held.walk ? float(std::clamp(game::Opt().walk_speed, 10u, 100u)) / 100.0f : 1.0f;
    int move_x = stick[3] - stick[2];
    int move_y = stick[0] - stick[1];
    // On foot the game sets the velocity from the two move actions with no length clamp (default.xbe 0xDD070), so
    // both axes at full speed would move diagonally 1.41 times as fast. Forward and up are negative.
    if (move_x && move_y) speed *= 0.70710678f;
    if (move_x) PressAxis(p, map, padmap::kStrafe, float(move_x) * speed);
    if (move_y) PressAxis(p, map, padmap::kForward, -float(move_y) * speed);
    if (int x = stick[7] - stick[6]) PressAxis(p, map, padmap::kTurn, float(x));
    if (int y = stick[4] - stick[5]) PressAxis(p, map, padmap::kPitch, -float(y));
    if (fixed_down || held.used) SetKeyboard(true);
}

void SeenPad(const Pad& p) {
    constexpr int16_t kStickPushed = 16000;
    constexpr uint8_t kAnalogPushed = 0x20;
    auto pushed = [](int16_t v) { return v > kStickPushed || v < -kStickPushed; };
    auto pressed = [](uint8_t a) { return a > kAnalogPushed; };
    bool analog = std::any_of(std::begin(p.analog), std::end(p.analog), pressed);
    bool sticks = pushed(p.lx) || pushed(p.ly) || pushed(p.rx) || pushed(p.ry);
    if (p.buttons || analog || sticks) SetKeyboard(false);
}

bool KeyboardActive() { return g_keyboard; }
bool LeanHeld() { return g_lean; }

MenuPointer ReadMenuPointer() {
    MenuPointer p;
    p.pressed = g_menu_pressed.exchange(0);
    p.wheel = g_menu_wheel.exchange(0);
    POINT point;
    RECT rect;
    if (!Active() || !GetCursorPos(&point) || !ScreenToClient(g_hwnd, &point) || !GetClientRect(g_hwnd, &rect)) return p;
    p.active = true;
    p.x = float(point.x); p.y = float(point.y);
    p.width = float(rect.right); p.height = float(rect.bottom);
    p.buttons = uint32_t(Down(VK_LBUTTON)) | uint32_t(Down(VK_RBUTTON)) << 1;
    return p;
}

void SetMenuInput(bool active) {
    if (g_menu.exchange(active) != active) {
        g_dx = g_dy = 0;
        g_wheel_ms[0] = g_wheel_ms[1] = 0;
        g_menu_pressed = 0;
        g_menu_wheel = 0;
        RefreshCursor();
    }
    if (active) {
        // A mouse click which closes a menu must be released before it can become fire/aim in play.
        constexpr int buttons[] = {VK_LBUTTON, VK_RBUTTON, VK_MBUTTON, VK_XBUTTON1, VK_XBUTTON2};
        uint32_t down = 0;
        for (int i = 0; i < 5; i++) if (Down(buttons[i])) down |= 1u << i;
        g_block_mouse.fetch_or(down);
    }
}

void UseMenuMouse() { SetKeyboard(true); }
void SetFrontEnd(bool front_end) { g_front_end = front_end; }
void SetSaveMenu(bool save_menu) { g_save_menu = save_menu; }

WeaponRequest TakeWeaponRequest() {
    std::lock_guard lock(g_weapon_lock);
    WeaponRequest r = g_weapon;
    g_weapon = {};
    return NowMs() - g_weapon_ms < kPlayMs ? r : WeaponRequest{};
}

void SetScoped(bool scoped) {
    g_scoped = scoped;
    g_scoped_ms = NowMs();
}
void MenuResume() { g_resume_until = NowMs() + kTapMs; }

const Action* Actions(size_t* count) {
    static const auto list = [] {
        std::array<Action, kCount> a{};
        for (size_t i = 0; i < kCount; i++) a[i] = kActions[i].action;
        return a;
    }();
    *count = kCount;
    return list.data();
}

bool HotkeyHeld(Hotkey key) {
    // nor while a key row waits for a key, nor until the keys pressed for it are let go
    if (!Active() || g_settle || Capturing()) return false;
    int button = key == Hotkey::QuickSave ? kQuickSave : kQuickLoad;
    std::lock_guard lock(g_bind_lock);
    for (size_t i = 0; i < kCount; i++)
        if (kActions[i].button == button)
            return std::any_of(g_binds[i].begin(), g_binds[i].end(), [](int vk) { return !Wheel(vk) && Down(vk); });
    return false;
}

void LoadBindings() {
    std::lock_guard lock(g_bind_lock);
    const auto& keys = game::Opt().keys;
    for (size_t i = 0; i < kCount; i++) {
        auto it = keys.find(kActions[i].action.id);
        g_binds[i] = Parse(it != keys.end() ? it->second : kActions[i].action.defaults);
    }
}

// PC Options' key rows

namespace {

const char* NameOf(int vk) {
    for (const Name& n : kNames)
        if (n.vk == vk) return n.name;
    return nullptr;
}

size_t ActionIndex(const char* id) {
    for (size_t i = 0; i < kCount; i++)
        if (std::strcmp(kActions[i].action.id, id) == 0) return i;
    return kCount;
}

// an action's keys as the settings file has them, or its defaults
std::vector<int> KeysOf(size_t i) {
    const auto& keys = game::Opt().keys;
    auto it = keys.find(kActions[i].action.id);
    return Parse(it != keys.end() ? it->second : kActions[i].action.defaults);
}

std::string Join(const std::vector<int>& keys, const char* between) {
    std::string out;
    for (int vk : keys) {
        if (const char* name = NameOf(vk)) {
            if (!out.empty()) out += between;
            out += name;
        }
    }
    return out;
}

void SetKeys(size_t i, const std::vector<int>& keys) { game::Opt().keys[kActions[i].action.id] = Join(keys, ","); }

// the wheel steps the weapons, and zooms instead while a scope is up (PressActions): a step and a zoom may share it
bool SharesWheel(int a, int b) {
    auto step = [](int x) { return x == kNextWeapon || x == kPrevWeapon; };
    auto zoom = [](int x) { return x == kZoomUp || x == kZoomDown; };
    return (step(a) && zoom(b)) || (zoom(a) && step(b));
}

enum class Stage { Off, Release, Wait, Done };
std::mutex g_capture_lock;
Stage g_stage = Stage::Off;
Capture g_captured = Capture::None;
std::string g_captured_key;

// a pad's or the keyboard's report while capturing; with g_capture_lock held
void PollCapture(const Pad& pad) {
    if (g_stage == Stage::Done || g_stage == Stage::Off) return;
    // a controller's B cancels
    if (pad.analog[1] > 0x20) {
        g_stage = Stage::Done;
        g_captured = Capture::Cancel;
        return;
    }
    if (!Active()) return;
    if (g_stage == Stage::Release) {
        for (const Name& n : kNames)
            if (Down(n.vk)) return;
        g_stage = Stage::Wait;
        return;
    }
    for (const Name& n : kNames) {
        if (n.vk == VK_RETURN || !Down(n.vk)) continue;
        g_stage = Stage::Done;
        g_captured = n.vk == VK_ESCAPE ? Capture::Cancel : n.vk == VK_BACK ? Capture::Clear : Capture::Key;
        g_captured_key = n.name;
        return;
    }
}

}  // namespace

std::string KeyLabel(int vk) {
    // a key that moves with the layout: what that layout prints there, when it is plain ASCII
    if (ScanOf(vk)) {
        UINT ch = MapVirtualKeyExW(UINT(LiveVk(vk)), MAPVK_VK_TO_CHAR, Layout()) & 0x7FFF;
        if (ch > 0x20 && ch < 0x7F) return std::string(1, char(std::toupper(int(ch))));
    }
    static constexpr Name kShown[] = {
        {VK_ESCAPE, "Esc"},         {VK_LBUTTON, "Left Mouse"}, {VK_RBUTTON, "Right Mouse"},
        {VK_MBUTTON, "Middle Mouse"}, {VK_XBUTTON1, "Mouse 4"},  {VK_XBUTTON2, "Mouse 5"},
        {VK_CAPITAL, "Caps Lock"},  {VK_PRIOR, "Page Up"},     {VK_NEXT, "Page Down"},
    };
    for (const Name& n : kShown)
        if (n.vk == vk) return n.name;
    const char* name = NameOf(vk);
    return name ? name : "";
}

std::string PromptKey(const char* id) {
    size_t i = ActionIndex(id);
    if (i == kCount) return "";
    std::lock_guard lock(g_bind_lock);
    return g_binds[i].empty() ? "" : KeyLabel(g_binds[i].front());
}

std::string MenuButtonKey(int analog) {
    if (analog < 0 || analog >= kFirstButtonBit) return "";
    padmap::PortMap map = padmap::Get(0);
    if (!map.known) map = padmap::DefaultMap();
    Binds binds;
    {
        std::lock_guard lock(g_bind_lock);
        binds = g_binds;
    }
    constexpr int mouse[] = {VK_LBUTTON, VK_RBUTTON, VK_MBUTTON, VK_XBUTTON1, VK_XBUTTON2};
    for (size_t i = 0; i < kCount; i++) {
        // as PressActions presses them in a menu: the game actions by the layout, the analog buttons as they are
        int b = kActions[i].button;
        Pad p{};
        if (b == kGame) PressGame(p, map, kActions[i].game);
        else if (b >= 0 && b < kFirstButtonBit) p.analog[b] = 0xFF;
        else continue;
        if (p.analog[analog] <= 0x7F) continue;
        for (int vk : binds[i])
            if (!Wheel(vk) && std::find(std::begin(mouse), std::end(mouse), vk) == std::end(mouse)) return KeyLabel(vk);
    }
    return "";
}

bool PauseKeyBacks() { return (g_front_end && !Playing()) || g_save_menu; }

std::string BoundKeys(const char* id) {
    size_t i = ActionIndex(id);
    if (i == kCount) return "";
    std::string text = Join(KeysOf(i), ", ");
    return text.empty() ? "None" : text;
}

std::vector<std::string> BoundKeyLabels(const char* id) {
    std::vector<std::string> out;
    size_t i = ActionIndex(id);
    if (i == kCount) return out;
    for (int vk : KeysOf(i))
        if (NameOf(vk)) out.push_back(KeyLabel(vk));
    return out;
}

void BindKey(const char* id, const std::string& key) {
    size_t i = ActionIndex(id);
    int vk = Vk(key);
    if (i == kCount || !vk) return;
    for (size_t j = 0; j < kCount; j++) {
        if (j == i || (Wheel(vk) && SharesWheel(kActions[i].button, kActions[j].button))) continue;
        std::vector<int> keys = KeysOf(j);
        auto gone = std::remove(keys.begin(), keys.end(), vk);
        if (gone == keys.end()) continue;
        keys.erase(gone, keys.end());
        SetKeys(j, keys);
    }
    SetKeys(i, {vk});
    LoadBindings();
}

void ClearKeys(const char* id) {
    size_t i = ActionIndex(id);
    if (i == kCount) return;
    SetKeys(i, {});
    LoadBindings();
}

void StartCapture() {
    std::lock_guard lock(g_capture_lock);
    g_stage = Stage::Release;
    g_captured = Capture::None;
    g_captured_key.clear();
}

Capture TakeCapture(std::string& key) {
    std::lock_guard lock(g_capture_lock);
    if (g_stage == Stage::Off) return Capture::None;
    if (g_stage != Stage::Done) return Capture::Waiting;
    g_stage = Stage::Off;
    key = g_captured_key;
    // the keys pressed for it act only once let go
    g_settle = true;
    return g_captured;
}

bool Capturing() {
    std::lock_guard lock(g_capture_lock);
    return g_stage != Stage::Off;
}

bool CapturePad(Pad& pad) {
    std::lock_guard lock(g_capture_lock);
    if (g_stage == Stage::Off) return false;
    PollCapture(pad);
    bool connected = pad.connected;
    pad = {};
    pad.connected = connected;
    return true;
}

}  // namespace input
