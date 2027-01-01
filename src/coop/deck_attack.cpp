#include "coop/deck_attack.h"

#include "kernel/kernel.h"

namespace game {
using kernel::R16;
using kernel::R32;

void DeckPlaneRemoved(X86Context& ctx, uint32_t spawn_script) {
    // 0x571A0 appends the BPD records to the level's 12-byte binding table.
    // 5_1_p.bpd: Kate01 (179) normally flies through the torpedo trigger (51).
    // That trigger also starts an off-screen object (174) which releases the other aircraft.
    uint32_t profile = R32(0x23C9D0);
    if (!profile || R16(profile + 0x31664) != 0x105) return;
    uint32_t count = (R32(0x256BB4) - R32(0x256BB0)) / 4;
    uint32_t total = R32(0x25CDE0);
    if (count <= 179 || total < count || total > 2000) return;
    uint32_t first = 0x257020 + (total - count) * 12;
    uint32_t binding = first + 179 * 12;
    if (!spawn_script || R32(binding + 4) != spawn_script) return;
    uint32_t lead = R32(binding + 8);
    uint32_t mover = first + 174 * 12;
    uint32_t record = R32(mover + 8);
    if (!lead || R32(lead + 8) != 0x100 || R32(lead + 0xF8) != 0x600B6 ||
        !record || R32(record + 8) != 0xBC || R32(record + 0xB8) != 0x1001E) return;

    // As in 0x4D8A0, but only queue the mover's waiting StartByIdObject listener.
    // A broadcast would also spawn a torpedo from the destroyed plane.
    uint32_t target = R32(mover + 4), trigger = first + 51 * 12;
    uint32_t sender = R32(trigger + 4);
    if (!target || !sender || R32(target + 0x24) == 0xFFFFFFFF) return;
    uint32_t machine = R32(target + 4);
    if (!machine || R16(machine + 0x1C) != 2) return;
    for (uint32_t link = R32(machine + 0x18); link; link = R32(link + 8)) {
        uint32_t listener = R32(link);
        if (R16(listener + 6) != 2 || (kernel::G<uint8_t>(listener + 0xD) & 2)) continue;
        uint32_t event = R32(listener + 8);
        if (R16(event + 8) != 4 || R32(event + 4) != 0x10001) continue;
        uint32_t result = kernel::CallGuest(ctx, 0x4D210, {sender, sender, trigger, listener, 0});
        if (result) LOGE("deck attack: could not start launch sequence (error %u)", result);
        else LOGR("deck attack: started launch sequence after lead plane was lost");
        return;
    }
}

}  // namespace game
