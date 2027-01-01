// tools\dev.bat clang++ -std=c++20 -D_CRT_SECURE_NO_WARNINGS -Isrc -Isdk/runtime tests/deck_attack_test.cpp
//     src/coop/deck_attack.cpp -o re/deck_attack_test.exe
#include "coop/deck_attack.h"
#include "kernel/kernel.h"

#include <array>
#include <cassert>
#include <cstdio>

namespace {
using namespace kernel;
std::array<uint8_t, 0x260000> memory{};
constexpr uint32_t profile = 0x10000, lead = 0x50000, mover = 0x51000, trigger = 0x52000;
constexpr uint32_t machine = 0x53000, link = 0x54000, listener = 0x55000, event = 0x56000;
constexpr uint32_t lead_record = 0x57000, mover_record = 0x58000;
constexpr uint32_t first = 0x257020 + 6 * 12;
int launches = 0;
}

void logx::Write(Level, const char*, ...) {}
uint8_t* kernel::g_base = memory.data();
uint32_t kernel::CallGuest(X86Context&, uint32_t fn, const uint32_t* args, size_t count) {
    // Only the off-screen mover gets the create event. No torpedo or individual plane events.
    assert(fn == 0x4D210 && count == 5);
    assert(args[0] == trigger && args[1] == trigger && args[2] == first + 51 * 12);
    assert(args[3] == listener && args[4] == 0);
    launches++;
    return 0;
}

int main() {
    X86Context ctx{};
    W32(0x23C9D0, profile);
    W16(profile + 0x31664, 0x105);
    W32(0x256BB0, 0x60000);
    W32(0x256BB4, 0x60000 + 678 * 4);
    W32(0x25CDE0, 684);
    W32(first + 51 * 12 + 4, trigger);
    W32(first + 179 * 12 + 4, lead);
    W32(first + 179 * 12 + 8, lead_record);
    W32(lead_record + 8, 0x100);
    W32(lead_record + 0xF8, 0x600B6);
    W32(first + 174 * 12 + 4, mover);
    W32(first + 174 * 12 + 8, mover_record);
    W32(mover_record + 8, 0xBC);
    W32(mover_record + 0xB8, 0x1001E);
    W32(mover + 4, machine);
    W16(machine + 0x1C, 2);
    W32(machine + 0x18, link);
    W32(link, listener);
    W16(listener + 6, 2);
    W32(listener + 8, event);
    W32(event + 4, 0x10001);
    W32(event + 8, 0x01030004);

    game::DeckPlaneRemoved(ctx, mover);
    W16(profile + 0x31664, 0x205);
    game::DeckPlaneRemoved(ctx, lead);
    W16(profile + 0x31664, 0x105);
    G<uint8_t>(listener + 0xD) = 2;
    game::DeckPlaneRemoved(ctx, lead);
    G<uint8_t>(listener + 0xD) = 0;
    W16(event + 8, 0x35);
    game::DeckPlaneRemoved(ctx, lead);
    assert(launches == 0);

    W16(event + 8, 4);
    game::DeckPlaneRemoved(ctx, lead);
    assert(launches == 1);
    W16(machine + 0x1C, 4);  // the normal trigger has already started the mover
    game::DeckPlaneRemoved(ctx, lead);
    assert(launches == 1);
    std::puts("Deck attack passed");
}
