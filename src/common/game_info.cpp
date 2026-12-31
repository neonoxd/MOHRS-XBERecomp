#include <algorithm>
#include <cstdio>
#include <string>
#include <string_view>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <imgui.h>
#include <toml++/toml.hpp>

#include "app/app.h"
#include "common/cheats.h"
#include "common/controller_routing.h"
#include "common/custom_movement.h"
#include "common/keep_bodies.h"
#include "common/level_weapons.h"
#include "common/loop_seam.h"
#include "common/mission_timer.h"
#include "common/modern_aim.h"
#include "common/mouse_keyboard.h"
#include "common/options.h"
#include "common/options_menu.h"
#include "common/pad_map.h"
#include "common/quick_save.h"
#include "common/software_cursor.h"
#include "common/test_hooks.h"
#include "common/widescreen.h"
#include "core/log.h"
#include "image_symbols.h"

namespace game {

namespace {

// The overlay draws the menu pointer; keep the Windows cursor hidden in the client area and during play.
bool Message(void* hwnd, uint32_t msg, uintptr_t wp, intptr_t lp, intptr_t* result) {
    switch (msg) {
        case WM_SYSCOMMAND:
            // a bound Alt must not open the window menu
            if ((wp & 0xFFF0) == SC_KEYMENU) {
                *result = 0;
                return true;
            }
            break;
        case WM_INPUT:
            input::OnRawInput(reinterpret_cast<void*>(lp));
            break;
        case WM_ACTIVATE:
            if (LOWORD(wp) == WA_INACTIVE) input::ReleaseCursor();
            break;
        case WM_SETCURSOR:
            if (LOWORD(lp) == HTCLIENT) {
                static const HCURSOR arrow = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));  // IDC_ARROW
                bool focused = GetForegroundWindow() == static_cast<HWND>(hwnd);
                SetCursor(focused && (cursor::Ready() || input::Playing()) ? nullptr : arrow);
                *result = TRUE;
                return true;
            }
            break;
    }
    return false;
}

// the frames presented a second, over the top left corner of the picture
void FpsCounter(double fps) {
    if (!Opt().fps_counter) return;
    // the picture is shown in the middle of the window, as BlitFrame places it
    ImVec2 window = ImGui::GetIO().DisplaySize;
    float aspect = app::FrameAspect();
    float w = std::min(window.x, window.y * aspect);
    float h = w / aspect;
    float size = std::max(13.0f, h / 36.0f);
    ImVec2 at((window.x - w) / 2 + size * 0.5f, (window.y - h) / 2 + size * 0.4f);
    char text[16];
    std::snprintf(text, sizeof(text), "%.0f FPS", fps);
    ImDrawList* draw = ImGui::GetForegroundDrawList();
    draw->AddText(nullptr, size, ImVec2(at.x + 2, at.y + 2), IM_COL32(0, 0, 0, 200), text);
    draw->AddText(nullptr, size, at, IM_COL32(255, 255, 255, 230), text);
}

// the level's time (src/common/mission_timer.h), over the top right corner of the picture during play
void MissionTimer() {
    uint32_t ticks;
    if (!Opt().mission_timer || !MissionTimerTicks(ticks)) return;
    ImVec2 window = ImGui::GetIO().DisplaySize;
    float aspect = app::FrameAspect();
    float w = std::min(window.x, window.y * aspect);
    float h = w / aspect;
    float size = std::max(13.0f, h / 36.0f);
    std::string text = FormatMissionTime(ticks);
    // the longest text of its length, so the digits changing do not move it
    std::string widest(text.size(), '0');
    for (size_t i = 0; i < text.size(); i++)
        if (text[i] == ':' || text[i] == '.') widest[i] = text[i];
    ImVec2 extent = ImGui::GetFont()->CalcTextSizeA(size, 1e9f, 0, widest.c_str());
    ImVec2 at((window.x + w) / 2 - size * 0.5f - extent.x, (window.y - h) / 2 + size * 0.4f);
    ImDrawList* draw = ImGui::GetForegroundDrawList();
    draw->AddText(nullptr, size, ImVec2(at.x + 2, at.y + 2), IM_COL32(0, 0, 0, 200), text.c_str());
    draw->AddText(nullptr, size, at, IM_COL32(255, 255, 255, 230), text.c_str());
}

// Custom Movement's speed (src/common/custom_movement.h), Quake's units a second across, under the middle of the
// picture while the rules move the first player
void SpeedCounter() {
    float speed;
    if (!MovementSpeed(speed)) return;
    ImVec2 window = ImGui::GetIO().DisplaySize;
    float aspect = app::FrameAspect();
    float w = std::min(window.x, window.y * aspect);
    float h = w / aspect;
    float size = std::max(13.0f, h / 30.0f);
    char text[16];
    std::snprintf(text, sizeof(text), "%.0f ups", speed);
    ImVec2 extent = ImGui::GetFont()->CalcTextSizeA(size, 1e9f, 0, text);
    // below the crosshair, clear of it
    ImVec2 at(window.x / 2 - extent.x / 2, window.y / 2 + size * 1.5f);
    ImDrawList* draw = ImGui::GetForegroundDrawList();
    draw->AddText(nullptr, size, ImVec2(at.x + 2, at.y + 2), IM_COL32(0, 0, 0, 200), text);
    draw->AddText(nullptr, size, at, IM_COL32(255, 255, 255, 230), text);
}

void Ui(double fps) {
    FpsCounter(fps);
    MissionTimer();
    SpeedCounter();
    QuickSaveUi();
    cursor::Draw();
}

// ImGui would set its arrow on every WM_SETCURSOR before Message sees it, and the window class has no cursor
void Window(void* hwnd) {
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
    input::StartMouse(hwnd);
    cursor::Init(hwnd);
}

// Port 0 is KBM, with the first controller beside it only in singleplayer.
void Pad(int port, input::Pad& pad) {
    ProbePad(port, pad, false);
    FilterController(port, pad);
    padmap::ShapeSticks(port, pad);  // a controller's sticks round for the game's per-axis reading
    // a PC Options key row waiting for a key: no pad reaches the menus
    if (input::CapturePad(pad)) {
        if (port == 0) pad.connected = true;
        return;
    }
    if (port != 0) return;
    input::SeenPad(pad);
    pad.connected = true;
    input::Keyboard(pad);
    ProbePad(port, pad, true);
}

// no vibration while the keyboard and mouse are in use
void Rumble(int port, uint16_t& left, uint16_t& right) {
    if (port == 0 && input::KeyboardActive()) left = right = 0;
}

float ReadFloat(const toml::table& t, const char* key, float fallback) {
    return float(t[key].value_or(double(fallback)));
}

bool g_complete = false;  // the settings file has every game setting, each action's keys too

// what the options list cannot hold
void Load(const void* table) {
    const toml::table& t = *static_cast<const toml::table*>(table);
    Options& o = Opt();
    g_complete = t.contains("mouse_sensitivity");
    for (const app::Option& option : app::kGame.options) g_complete = g_complete && t.contains(option.key);
    size_t count;
    const input::Action* actions = input::Actions(&count);
    for (size_t i = 0; i < count; i++) g_complete = g_complete && t["keys"][actions[i].id];
    uint32_t requested_fov = o.fov;
    o.fov = ClampFov(o.fov);
    if (requested_fov != o.fov) g_complete = false;
    if (o.hud_offset > kHudOffsetMax) {
        o.hud_offset = kHudOffsetMax;
        g_complete = false;
    }
    o.mouse_sensitivity = ReadFloat(t, "mouse_sensitivity", o.mouse_sensitivity);
    o.mouse_vertical_sensitivity = ReadFloat(t, "mouse_vertical_sensitivity", o.mouse_vertical_sensitivity);
    if (const toml::table* keys = t["keys"].as_table()) {
        for (auto&& [id, value] : *keys)
            if (auto v = value.value<std::string>()) o.keys[std::string(id.str())] = *v;
        // Before the weapon keys, 1-4 were zoom and the dpad. A file written then that still has those defaults gets
        // the new ones, so the number keys do one thing each. (weapon_1 was the first weapon key's name.)
        if (!keys->contains("weapon_1") && !keys->contains("primary_weapon")) {
            constexpr std::pair<const char*, const char*> kOld[] = {
                {"sniper_zoom_up", "Wheel Up,1"}, {"sniper_zoom_down", "Wheel Down,2"},
                {"dpad_left", "3"}, {"dpad_right", "4"}};
            for (auto [id, old] : kOld)
                if (auto it = o.keys.find(id); it != o.keys.end() && it->second == old) o.keys.erase(it);
        }
        // Before the lean key, walk was on Alt. A file written then that still has it there gets walk on Shift (when
        // Shift is free) and lean on Alt; with Alt still bound elsewhere, lean is left unbound.
        if (!keys->contains("lean")) {
            auto bound = [&o](const char* key, const char* except) {
                for (auto& [id, list] : o.keys) {
                    if (id == except) continue;
                    for (size_t start = 0; start <= list.size();) {
                        size_t comma = std::min(list.find(',', start), list.size());
                        std::string name = list.substr(start, comma - start);
                        name.erase(0, name.find_first_not_of(' '));
                        name.erase(name.find_last_not_of(' ') + 1);
                        if (_stricmp(name.c_str(), key) == 0) return true;
                        start = comma + 1;
                    }
                }
                return false;
            };
            if (auto it = o.keys.find("walk"); it != o.keys.end() && it->second == "Alt" && !bound("Shift", "walk"))
                o.keys.erase(it);
            if (bound("Alt", "lean")) o.keys["lean"] = "";
        }
    }
}

// each action's keys, the defaults written out so the file shows what can be bound
void Save(void* table) {
    toml::table& t = *static_cast<toml::table*>(table);
    const Options& o = Opt();
    t.insert("mouse_sensitivity", double(o.mouse_sensitivity));
    t.insert("mouse_vertical_sensitivity", double(o.mouse_vertical_sensitivity));
    size_t count;
    const input::Action* actions = input::Actions(&count);
    toml::table keys;
    for (size_t i = 0; i < count; i++) {
        auto it = o.keys.find(actions[i].id);
        keys.insert(actions[i].id, it != o.keys.end() ? it->second : std::string(actions[i].defaults));
    }
    t.insert("keys", keys);
}

// after the settings load, before boot; a settings file missing a game setting or an action's keys is written out
// with them (keys of actions no longer bound drop out)
void Init() {
    LOGR("MOHRS-XBERecomp %s", MOHRS_VERSION);
    StartWidescreen();
    InstallLevelWeapons();
    input::LoadBindings();
    if (!g_complete) app::Save();
}

// an in-place reboot (sdk kernel/reboot.cpp), every guest thread gone: what the hooks kept of the last machine goes,
// the settings and the cheat switches stay
void Reboot() {
    ResetCheatState();
    ResetMovementState();
    ResetKeptBodies();
    ResetLevelWeapons();
    ResetLoopSeams();
    ResetModernAim();
    ResetWidescreenShapes();
    ResetMenuState();
    input::SetFrontEnd(false);
    input::SetSaveMenu(false);
}

}  // namespace

Options& Opt() {
    static Options o;
    return o;
}

}  // namespace game

// what the runtime asks of the game; strings must be set, hooks may stay null
const app::GameInfo app::kGame = {
    .title = L"Medal of Honor: Rising Sun",  // window and splash
    .short_title = L"MOHRS",                 // message boxes
    .name = L"MOHRS",                        // window classes, crash dumps, handover event
    .log = "mohrs",                          // log file prefix
    .settings = "settings.toml",             // settings file beside the exe
    .splash = L"splash",                     // optional splash.png or splash.bmp beside the exe
    .missing = L"Put the game in the assets folder: its disc image (.iso), or default.xbe with its folders beside it.",
    .images = {{"default.xbe", "MOHRS"}, {"moh3rdc.xbe", "MOHRSCoop"}},  // each recompiled xbe and its exe, for title launches
    .options = {{"skip_intros", &game::Opt().skip_intros, nullptr},          // game settings kept in the settings file
                {"skip_cutscenes", &game::Opt().skip_cutscenes, nullptr},
                {"fps_counter", &game::Opt().fps_counter, nullptr},
                {"mission_timer", &game::Opt().mission_timer, nullptr},
                {"widescreen", &game::Opt().widescreen, nullptr},
                {"hud_edge", &game::Opt().hud_edge, nullptr},
                {"hud_offset", nullptr, &game::Opt().hud_offset},
                {"fps60", &game::Opt().fps60, nullptr},
                {"unlocked_fps", &game::Opt().unlocked_fps, nullptr},
                {"fov", nullptr, &game::Opt().fov},
                {"keep_bodies", &game::Opt().keep_bodies, nullptr},
                {"ps2_dust", &game::Opt().ps2_dust, nullptr},
                {"invert_mouse", &game::Opt().invert_mouse, nullptr},
                {"invert_mouse_x", &game::Opt().invert_mouse_x, nullptr},
                {"walk_speed", nullptr, &game::Opt().walk_speed},
                {"modern_aiming", &game::Opt().modern_aiming, nullptr}},
    .load = game::Load,                   // reads more from the settings file's toml::table
    .save = game::Save,                   // writes more into it
    .init = game::Init,                   // after the settings load, before the window and boot
    .loaded = nullptr,                    // image in memory, before its entry point runs
    .window = game::Window,               // the game window is up
    .message = game::Message,             // window messages first; true takes one
    .ui = game::Ui,                       // ImGui drawing each frame
    .pad = game::Pad,                     // changes a polled pad
    .rumble = game::Rumble,               // changes a rumble before it is set
    .widescreen = true,                   // MOHRS draws 4:3 only; src/common/widescreen.cpp widens its view for 16:9
    .widescreen_option = &game::Opt().widescreen,  // off: 4:3 on any output
    .widest_aspect = 32.0f / 9.0f,        // Hor+ to the output's shape, 16:10 to 32:9
    .controller_port = game::ControllerPort,
    .supported_hashes = {
        {"default.xbe", "9f5197f8ded3ce1cd3e1c1cae14a756a17c39d56"},  // Original modified USA dump
        {"moh3rdc.xbe", "a9d9a2b524a8bf37d28d8e7d0004ddbee847a78e"},  // Original modified USA dump
        {"default.xbe", "247b9eef7f96e23ddc3a794985a8cb6e3afc8433"},  // USA Redump
        {"default.xbe", "ace5406789a9bcc325be895df67d4e5f4301cf0c"},  // Europe Redump
        {"moh3rdc.xbe", "c8d6bf573ffbb32d2df3b9298a41fde4f831e4e7"},  // USA Redump
        {"moh3rdc.xbe", "9828a3ff41de9439d6fd0eb561a8b453414002f4"},  // Europe Redump
    },
    // single player only: the co-op image's session state has no reset, it reboots into a new process
    .reboot = std::string_view(IMAGE_XBE) == "default.xbe" ? game::Reboot : nullptr,
};
