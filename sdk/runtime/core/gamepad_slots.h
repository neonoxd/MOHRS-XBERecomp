#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>

namespace input {

struct GamepadDevice {
    uint32_t id = 0;
    uint64_t steam_handle = 0;
};
using GamepadSlots = std::array<GamepadDevice, 4>;

// One Steam Input controller can have several SDL instance IDs. Never merge by model
// or by a zero handle (including two ordinary pads of the same model).
inline GamepadSlots AssignGamepads(std::span<const GamepadDevice> devices, const GamepadSlots& previous) {
    GamepadSlots slots{};
    auto assigned = [&](GamepadDevice d) {
        return std::any_of(slots.begin(), slots.end(), [=](auto s) {
            return s.id == d.id || (d.steam_handle && s.steam_handle == d.steam_handle);
        });
    };
    // Preserve existing ports, including when a second backend takes over a Steam handle.
    for (size_t i = 0; i < slots.size(); i++) {
        auto old = previous[i];
        if (!old.id) continue;
        auto it = std::find_if(devices.begin(), devices.end(), [=](auto d) { return d.id == old.id; });
        if (it == devices.end() && old.steam_handle)
            it = std::find_if(devices.begin(), devices.end(), [=](auto d) { return d.steam_handle == old.steam_handle; });
        if (it != devices.end() && !assigned(*it)) slots[i] = *it;
    }
    for (auto d : devices) {
        if (assigned(d)) continue;
        auto free = std::find_if(slots.begin(), slots.end(), [](auto s) { return !s.id; });
        if (free == slots.end()) break;
        *free = d;
    }
    return slots;
}

}  // namespace input
