// cmd /c "tools\dev.bat clang++ -std=c++20 -Isdk/runtime tests/gamepad_slots_test.cpp -o re/gamepad_slots_test.exe"
#include "core/gamepad_slots.h"

#include <cassert>
#include <cstdio>
#include <initializer_list>

using namespace input;

static GamepadSlots Check(std::initializer_list<GamepadDevice> devices, std::array<uint32_t, 4> expected,
                          GamepadSlots previous = {}) {
    auto slots = AssignGamepads(devices, previous);
    for (size_t i = 0; i < slots.size(); i++) assert(slots[i].id == expected[i]);
    return slots;
}

int main() {
    // Two SDL instances of the same Steam pad, and a second pad differing only in the high bits.
    constexpr GamepadDevice a{1, 123}, alias{4, 123}, b{2, 0x10000007B}, c{3}, d{5}, e{6};
    Check({}, {});
    Check({a, alias}, {1});
    Check({alias, a}, {4});
    Check({a, b}, {1, 2});
    Check({c, d}, {3, 5});
    Check({a, alias, b, c, d, e}, {1, 2, 3, 5});
    auto initial = Check({c, a, b}, {3, 1, 2});
    auto open = Check({alias, b, a}, {0, 1, 2}, initial);
    auto fallback = Check({alias, b}, {0, 4, 2}, open);
    Check({a, b, alias, d}, {5, 4, 2}, fallback);
    // SDL publishes a handle after the device-added event, then remaps it.
    auto pending = Check({a, {4}, c}, {1, 4, 3});
    auto merged = Check({a, alias, c}, {1, 0, 3}, pending);
    Check({a, {4, 456}, c}, {1, 4, 3}, merged);
    std::puts("Gamepad slots passed");
}
