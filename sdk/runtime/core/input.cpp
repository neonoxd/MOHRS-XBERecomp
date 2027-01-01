// controllers through SDL: Xbox, PlayStation and Switch pads read into the console controller's report
#include "core/input.h"

#include <algorithm>
#include <mutex>
#include <utility>
#include <vector>

#include <SDL3/SDL.h>

#include "app/app.h"
#include "core/gamepad_slots.h"
#include "core/log.h"

namespace input {

namespace {

std::mutex g_lock;
bool g_sdl = false;
std::vector<SDL_Gamepad*> g_open;
GamepadSlots g_slots{};
SDL_Gamepad* g_pads[4] = {};

void RefreshPads() {
    std::vector<GamepadDevice> devices;
    for (auto* pad : g_open)
        devices.push_back({SDL_GetGamepadID(pad), SDL_GetGamepadSteamHandle(pad)});
    auto slots = AssignGamepads(devices, g_slots);
    for (size_t i = 0; i < slots.size(); i++) {
        auto [id, handle] = slots[i];
        if (id == g_slots[i].id && handle == g_slots[i].steam_handle) continue;
        if (g_pads[i] && id != g_slots[i].id) SDL_RumbleGamepad(g_pads[i], 0, 0, 0);
        g_pads[i] = nullptr;
        if (!id) continue;
        auto it = std::find_if(devices.begin(), devices.end(), [=](auto d) { return d.id == id; });
        auto* pad = g_pads[i] = g_open[it - devices.begin()];
        const char* name = SDL_GetGamepadName(pad);
        LOGR("input: controller %d connected: %s (%04X:%04X, SDL id %u, Steam handle %llX)", int(i + 1),
             name ? name : "", SDL_GetGamepadVendor(pad), SDL_GetGamepadProduct(pad), id,
             static_cast<unsigned long long>(handle));
    }
    for (auto d : devices) {
        if (!d.steam_handle) continue;
        for (auto s : slots)
            if (s.id != d.id && s.steam_handle == d.steam_handle)
                LOGR("input: ignoring SDL id %u sharing Steam handle with SDL id %u", d.id, s.id);
    }
    g_slots = slots;
}

void AddPad(SDL_JoystickID id) {
    for (auto* pad : g_open)
        if (SDL_GetGamepadID(pad) == id) return;
    if (auto* pad = SDL_OpenGamepad(id)) g_open.push_back(pad);
    else LOGE("input: SDL id %u failed to open: %s", id, SDL_GetError());
}

void RemovePad(SDL_JoystickID id) {
    auto it = std::find_if(g_open.begin(), g_open.end(), [=](auto* pad) { return SDL_GetGamepadID(pad) == id; });
    if (it == g_open.end()) return;
    for (auto& pad : g_pads)
        if (pad == *it) pad = nullptr;
    SDL_CloseGamepad(*it);
    g_open.erase(it);
    LOGR("input: unplugged SDL id %u", id);
}

// once a millisecond at most, however many ports and threads read
void UpdatePads() {
    static uint64_t last = 0;
    uint64_t now = SDL_GetTicks();
    if (!g_sdl || now == last) return;
    last = now;
    SDL_PumpEvents();
    bool changed = false;
    SDL_Event e;
    while (SDL_PeepEvents(&e, 1, SDL_GETEVENT, SDL_EVENT_FIRST, SDL_EVENT_LAST) == 1) {
        if (e.type == SDL_EVENT_GAMEPAD_ADDED) AddPad(e.gdevice.which);
        else if (e.type == SDL_EVENT_GAMEPAD_REMOVED) RemovePad(e.gdevice.which);
        else if (e.type != SDL_EVENT_GAMEPAD_STEAM_HANDLE_UPDATED && e.type != SDL_EVENT_GAMEPAD_REMAPPED) continue;
        changed = true;
    }
    if (changed) RefreshPads();
}

}  // namespace

void Init() {
    if (g_sdl) return;  // started already for the game code window
    // WGI reads the triggers apart and HIDAPI takes PlayStation and Switch pads. Reads come from the guest's threads,
    // so SDL's own thread takes the device notices.
    SDL_SetHint(SDL_HINT_JOYSTICK_THREAD, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_WGI, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_RAWINPUT, "0");
    SDL_SetHint(SDL_HINT_XINPUT_ENABLED, "0");
    SDL_SetHint(SDL_HINT_JOYSTICK_DIRECTINPUT, "0");
    if (!SDL_Init(SDL_INIT_GAMEPAD)) {
        LOGE("input: SDL failed to start, no controllers: %s", SDL_GetError());
        return;
    }
    int v = SDL_GetVersion();
    LOGI("input: SDL %d.%d.%d", SDL_VERSIONNUM_MAJOR(v), SDL_VERSIONNUM_MINOR(v), SDL_VERSIONNUM_MICRO(v));
    std::lock_guard lock(g_lock);
    g_sdl = true;
    int count = 0;
    if (SDL_JoystickID* ids = SDL_GetGamepads(&count)) {
        for (int i = 0; i < count; i++) AddPad(ids[i]);
        SDL_free(ids);
        RefreshPads();
    }
}

Pad Poll(int port) {
    Pad p;
    int device = app::kGame.controller_port ? app::kGame.controller_port(port, false) : port;
    {
        std::lock_guard lock(g_lock);
        UpdatePads();
        if (SDL_Gamepad* pad = device >= 0 && device < 4 ? g_pads[device] : nullptr) {
            p.connected = true;
            constexpr SDL_GamepadButton kButtons[] = {
                SDL_GAMEPAD_BUTTON_DPAD_UP,   SDL_GAMEPAD_BUTTON_DPAD_DOWN,  SDL_GAMEPAD_BUTTON_DPAD_LEFT,
                SDL_GAMEPAD_BUTTON_DPAD_RIGHT, SDL_GAMEPAD_BUTTON_START,     SDL_GAMEPAD_BUTTON_BACK,
                SDL_GAMEPAD_BUTTON_LEFT_STICK, SDL_GAMEPAD_BUTTON_RIGHT_STICK};
            for (int i = 0; i < 8; i++) p.buttons |= uint16_t(SDL_GetGamepadButton(pad, kButtons[i]) << i);
            // A B X Y black white
            constexpr SDL_GamepadButton kAnalog[] = {SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST,
                                                     SDL_GAMEPAD_BUTTON_WEST,  SDL_GAMEPAD_BUTTON_NORTH,
                                                     SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER};
            for (int i = 0; i < 6; i++) p.analog[i] = SDL_GetGamepadButton(pad, kAnalog[i]) ? 0xFF : 0;
            auto axis = [&](SDL_GamepadAxis a) { return int(SDL_GetGamepadAxis(pad, a)); };
            // 0 to 32767 into 0 to 255
            p.analog[6] = uint8_t(std::max(axis(SDL_GAMEPAD_AXIS_LEFT_TRIGGER), 0) >> 7);
            p.analog[7] = uint8_t(std::max(axis(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER), 0) >> 7);
            // SDL's sticks have y down
            // not plain negation: -32768 has no positive
            p.lx = int16_t(axis(SDL_GAMEPAD_AXIS_LEFTX));
            p.ly = int16_t(-1 - axis(SDL_GAMEPAD_AXIS_LEFTY));
            p.rx = int16_t(axis(SDL_GAMEPAD_AXIS_RIGHTX));
            p.ry = int16_t(-1 - axis(SDL_GAMEPAD_AXIS_RIGHTY));
        }
    }
    if (app::kGame.pad) app::kGame.pad(port, p);
    return p;
}

uint16_t HeldOnAnyController() {
    constexpr std::pair<SDL_GamepadButton, uint16_t> kFaceButtons[] = {
        {SDL_GAMEPAD_BUTTON_SOUTH, 0x1000}, {SDL_GAMEPAD_BUTTON_EAST, 0x2000},
        {SDL_GAMEPAD_BUTTON_WEST, 0x4000},  {SDL_GAMEPAD_BUTTON_NORTH, 0x8000}};
    std::lock_guard lock(g_lock);
    UpdatePads();
    uint16_t held = 0;
    for (SDL_Gamepad* pad : g_pads)
        for (auto [button, mask] : kFaceButtons)
            if (pad && SDL_GetGamepadButton(pad, button)) held |= mask;
    return held;
}

// the motors run until set again
void Rumble(int port, uint16_t left, uint16_t right) {
    if (app::kGame.rumble) app::kGame.rumble(port, left, right);
    int device = app::kGame.controller_port ? app::kGame.controller_port(port, true) : port;
    std::lock_guard lock(g_lock);
    if (device >= 0 && device < 4 && g_pads[device]) SDL_RumbleGamepad(g_pads[device], left, right, 0);
}

}  // namespace input
