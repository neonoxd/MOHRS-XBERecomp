// Host test: the real keyboard mapper (src/common/mouse_keyboard.cpp) with faked key state and focus, no OS input.
// tools\dev.bat clang++ -std=c++20 -D_CRT_SECURE_NO_WARNINGS -Isrc -Isdk/runtime tests/keyboard_mapper_test.cpp
//     src/common/pad_map.cpp -luser32 -o re/keyboard_mapper_test.exe
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <cstdio>
#include <cstdlib>

namespace {
int held_key;
HWND const kWindow = reinterpret_cast<HWND>(0x1234);
SHORT FakeKeyState(int vk) { return vk == held_key ? SHORT(0x8000) : 0; }
HWND FakeForeground() { return kWindow; }
UINT FakeMapKey(UINT, UINT, HKL) { return 0; }  // binds stay the US keys, whatever the layout here
}  // namespace
#define GetAsyncKeyState FakeKeyState
#define GetForegroundWindow FakeForeground
#define MapVirtualKeyExW FakeMapKey
#include "../src/common/mouse_keyboard.cpp"
#undef GetAsyncKeyState
#undef GetForegroundWindow
#undef MapVirtualKeyExW

namespace game {
Options& Opt() {
    static Options options;
    return options;
}
}  // namespace game

namespace {
void Check(bool ok, const char* message) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", message); std::exit(1); }
}

constexpr uint16_t kStartBit = 1u << 4;

// one poll of port 0 with this key held, in play (the game took mouse counts) or not
input::Pad Poll(int key, bool play) {
    if (play) {
        float dx, dy;
        input::TakeMouse(dx, dy);
    } else {
        input::g_take_ms = 0;
    }
    held_key = key;
    input::Pad pad;
    input::Keyboard(pad);
    return pad;
}

bool Start(const input::Pad& p) { return (p.buttons & kStartBit) != 0; }
bool Back(const input::Pad& p) { return p.analog[1] == 0xFF; }
}  // namespace

int main() {
    input::g_hwnd = kWindow;
    input::LoadBindings();

    // Escape: Start in play and the pause menu, B in the front end
    Check(Start(Poll(VK_ESCAPE, true)) && !Back(Poll(VK_ESCAPE, true)), "Escape pauses with Start");
    Check(Start(Poll(VK_ESCAPE, false)), "held across the pause it stays Start");
    Check(!Start(Poll(0, false)), "released");
    Check(Start(Poll(VK_ESCAPE, false)), "in the pause menu Escape resumes with Start");
    Poll(0, false);
    input::SetFrontEnd(true);
    auto front = Poll(VK_ESCAPE, false);
    Check(Back(front) && !Start(front), "in the front end Escape is B");
    input::SetFrontEnd(false);
    Check(Back(Poll(VK_ESCAPE, false)) && !Start(Poll(VK_ESCAPE, true)), "held out of the front end it stays B");
    Poll(0, true);
    Check(Start(Poll(VK_ESCAPE, true)), "a new press in play is Start again");
    Poll(0, true);
    Check(Back(Poll(VK_BACK, false)), "Backspace still backs out of menus");
    Poll(0, false);
    input::SetSaveMenu(true);
    Check(Back(Poll(VK_ESCAPE, true)) && !Start(Poll(VK_ESCAPE, true)), "on a save screen Escape is B, even in play");
    Poll(0, false);
    Check(Back(Poll(VK_ESCAPE, false)), "and out of play");
    input::SetSaveMenu(false);
    Check(Back(Poll(VK_ESCAPE, false)), "held off the save screen it stays B");
    Poll(0, true);
    Check(Start(Poll(VK_ESCAPE, true)), "back in play Escape pauses again");
    Poll(0, true);

    // weapon keys: a press in play, once
    Check(input::TakeWeaponRequest().group == 0, "no key");
    auto pad = Poll('2', true);
    Check(!(pad.buttons & 0xF), "2 no longer presses the dpad");
    Check(input::TakeWeaponRequest().group == 2 && input::TakeWeaponRequest().group == 0, "2 asks for the second weapon once");
    Poll('2', true);
    Check(input::TakeWeaponRequest().group == 0, "holding it asks nothing more");
    Poll(0, true);
    Poll('3', true);
    Check(input::TakeWeaponRequest().group == 3, "3 the third");
    Poll(0, true);
    Poll('1', false);
    Check(input::TakeWeaponRequest().group == 0, "nothing in menus");
    Poll(0, false);
    // the wheel: weapon steps, zoom only with a scope up
    auto notches = [](int up, int down) {
        input::g_wheel_notches[0] = up;
        input::g_wheel_notches[1] = down;
        if (up) input::g_wheel_ms[0] = input::NowMs();
        if (down) input::g_wheel_ms[1] = input::NowMs();
    };
    notches(0, 2);
    pad = Poll(0, true);
    auto request = input::TakeWeaponRequest();
    Check(request.steps == 2 && request.group == 0, "two notches down: two steps on");
    Check(!(pad.buttons & 0xF), "and no zoom");
    input::g_wheel_ms[1] = 0;
    notches(1, 0);
    Poll(0, true);
    Check(input::TakeWeaponRequest().steps == -1, "a notch up: one step back");
    input::g_wheel_ms[0] = 0;
    input::SetScoped(true);
    notches(0, 1);
    pad = Poll(0, true);
    Check(input::TakeWeaponRequest().steps == 0 && (pad.buttons & 0xF) == 1u << 1, "scoped: the notch zooms out");
    input::g_wheel_ms[1] = 0;
    input::SetScoped(false);
    notches(0, 1);
    Poll(0, false);
    Check(input::TakeWeaponRequest().steps == 0, "in a menu: no step, and none left over");
    Poll(0, true);
    Check(input::TakeWeaponRequest().steps == 0, "none left over in play");
    input::g_wheel_ms[1] = 0;
    Poll('2', true);
    notches(0, 1);
    Poll('2', true);
    request = input::TakeWeaponRequest();
    Check(request.group == 0 && request.steps == 1, "a step after a group key: the step wins");
    input::g_wheel_ms[1] = 0;
    Poll(0, true);

    // Alt leans: in play it aims too; Shift walks
    pad = Poll(VK_MENU, true);
    Check(pad.analog[6] == 0xFF && input::LeanHeld(), "Alt in play aims and leans");
    pad = Poll(VK_MENU, false);
    Check(pad.analog[6] == 0 && !input::LeanHeld(), "Alt in a menu does nothing");
    Poll(0, true);
    Check(!input::LeanHeld(), "let go of, no lean");
    Check(input::BoundKeys("walk") == "Shift" && input::BoundKeys("lean") == "Alt", "walk on Shift, lean on Alt");

    Check((Poll('4', true).buttons & 0xF) == 1u << 2, "4 is dpad left");
    Check((Poll('5', true).buttons & 0xF) == 1u << 3, "5 is dpad right");

    // PC Options' key rows: a key bound to one action leaves the others, but the wheel the steps and zoom share
    Check(input::BoundKeys("crouch") == "C, Ctrl" && input::BoundKeys("action") == "E, F", "defaults shown");
    input::BindKey("jump", "Ctrl");
    Check(input::BoundKeys("jump") == "Ctrl" && input::BoundKeys("crouch") == "C", "Ctrl moves from crouch to jump");
    Check(game::Opt().keys["crouch"] == "C" && game::Opt().keys["jump"] == "Ctrl", "kept as the settings file names");
    Check(Poll(VK_CONTROL, true).analog[3] == 0xFF && Poll(VK_CONTROL, true).analog[5] == 0, "Ctrl jumps at once");
    input::BindKey("next_weapon", "Wheel Up");
    Check(input::BoundKeys("sniper_zoom_up") == "Wheel Up" && input::BoundKeys("prev_weapon") == "None",
          "the wheel stays on the zoom, leaves the other step");
    input::BindKey("move_forward", "Up");
    Check(input::BoundKeys("look_up") == "None", "Up leaves look_up");
    input::ClearKeys("reload");
    Check(input::BoundKeys("reload") == "None" && game::Opt().keys["reload"].empty(), "cleared");
    Check(Poll('R', true).analog[4] == 0, "R reloads no more");

    // the capture: held keys first let go, then the first key down; pads read as released meanwhile
    held_key = VK_RETURN;  // the press that opened it
    input::StartCapture();
    input::Pad pad2;
    pad2.connected = true;
    pad2.buttons = 0xF;
    Check(input::CapturePad(pad2) && pad2.buttons == 0 && pad2.connected, "a pad reads released");
    std::string key;
    Check(input::TakeCapture(key) == input::Capture::Waiting, "Enter still held");
    held_key = 'K';
    input::CapturePad(pad2);  // Enter let go: now waiting
    Check(input::TakeCapture(key) == input::Capture::Waiting, "K held since before: waits for it to go");
    held_key = 0;
    input::CapturePad(pad2);
    held_key = 'K';
    input::CapturePad(pad2);
    Check(input::TakeCapture(key) == input::Capture::Key && key == "K", "K pressed");
    Check(!input::Capturing() && !input::CapturePad(pad2), "done");
    Check(Poll('K', true).analog[4] == 0 && !input::HotkeyHeld(input::Hotkey::QuickSave), "K waits to be let go");
    input::StartCapture();
    held_key = 0;
    input::CapturePad(pad2);
    held_key = VK_ESCAPE;
    input::CapturePad(pad2);
    Check(input::TakeCapture(key) == input::Capture::Cancel, "Escape cancels");
    input::StartCapture();
    held_key = 0;
    input::CapturePad(pad2);
    held_key = VK_BACK;
    input::CapturePad(pad2);
    Check(input::TakeCapture(key) == input::Capture::Clear, "Backspace clears");
    input::StartCapture();
    held_key = 0;
    input::Pad b;
    b.analog[1] = 0xFF;
    input::CapturePad(b);
    Check(input::TakeCapture(key) == input::Capture::Cancel, "a controller's B cancels");

    // another controller layout picked: the keys press what it reads for their game actions (src/common/pad_map.h)
    Poll(0, true);
    padmap::PortMap layout = padmap::DefaultMap();
    layout.source[padmap::kJump].code = 0x01;        // A
    layout.source[padmap::kFire].code = 0x02;        // B
    layout.source[padmap::kAim].code = 2;            // X, analog
    layout.source[padmap::kStrafe].code = 0x1A;      // the triggers
    layout.source[padmap::kTurn].code = 0x12;        // the left stick's x
    padmap::Set(0, layout);
    pad = Poll(VK_CONTROL, true);  // jump's key since the rebind above
    Check(pad.analog[0] == 0xFF && pad.analog[3] == 0, "the jump key jumps with A in that layout");
    pad = Poll(VK_LBUTTON, true);
    Check(pad.analog[1] == 0xFF && pad.analog[7] == 0, "the left button fires with B");
    pad = Poll(VK_RBUTTON, true);
    Check(pad.analog[2] == 0xFF && pad.analog[6] == 0, "the right button aims with X");
    pad = Poll('D', true);
    Check(pad.analog[7] >= 0x80 && pad.lx == 0, "D strafes with the right trigger");
    pad = Poll(VK_RIGHT, true);
    Check(pad.lx > 30000 && pad.rx == 0, "Right turns with the left stick");
    pad = Poll(VK_UP, true);  // move_forward's key since the rebind above
    Check(pad.ly > 30000, "forward still pushes the left stick up");
    padmap::Set(0, {});  // none published: the default layout
    pad = Poll(VK_CONTROL, true);
    Check(pad.analog[3] == 0xFF && pad.analog[0] == 0, "with no layout known the jump key presses Y");
    Poll(0, true);

    std::puts("keyboard mapper: all checks passed");
}
