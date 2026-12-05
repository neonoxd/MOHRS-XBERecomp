// Each guest port's controller layout, read on the guest thread (src/common/pad_map.h)
#include <algorithm>
#include <cmath>

#include "common/pad_map.h"
#include "kernel/kernel.h"

namespace padmap {

namespace {
constexpr uint32_t kEntrySize = 0x8F8, kRecords = 0x7C, kRecordSize = 0xC;
constexpr uint32_t kCount = 0x23E0, kTable = 0x23E4, kEntryTables = 0x23E8;
constexpr uint32_t kProfileIndex = 0x321C8, kProfileSize = 0xC598, kSensitivity = 0x24;
// the layout tables are the image's own data (default.xbe 0x2000D8-0x2019D8, 0x2019D8 + player * 0x100)
constexpr uint32_t kImageEnd = 0x800000;
constexpr int kMostPairs = 0xB5;  // one per action
}  // namespace

void Publish(const Layout& l) {
    using kernel::G;
    using kernel::R16;
    using kernel::R32;
    PortMap ports[4];
    bool split = G<uint8_t>(l.game_coop) || G<uint8_t>(l.game_multiplayer);
    bool rescale = G<uint8_t>(l.rescale) != 0;
    bool cubic = G<uint8_t>(l.cubic) != 0;
    uint32_t state = R32(l.game_state);
    int count = std::min<int>(G<uint8_t>(l.manager + kCount), 4);
    for (int i = 0; i < count; i++) {
        uint32_t entry = l.manager + uint32_t(i) * kEntrySize;
        int port = G<int8_t>(entry);
        if (port < 0 || port > 3) continue;
        uint32_t table = R32(split ? l.manager + kEntryTables + uint32_t(i) * 4 : l.manager + kTable);
        if (table < 0x10000 || table >= kImageEnd) continue;
        PortMap& m = ports[port];
        m.known = true;
        m.rescale = rescale;
        for (int k = 0; k < kMostPairs; k++) {
            uint16_t action = R16(table + uint32_t(k) * 4);
            if (action == kNone) break;
            if (action < kSlots) m.source[action].code = R16(table + uint32_t(k) * 4 + 2);
        }
        for (int a = 0; a < kSlots; a++) {
            uint32_t record = entry + kRecords + uint32_t(a) * kRecordSize;
            m.source[a].flags = G<uint8_t>(record);
            m.source[a].deadzone = G<uint8_t>(record + 1);
        }
        // the look curve's power (0xB8820): 3 - 2 x Analog Sensitivity (at least 0.01), or cubic
        float sensitivity = 0.5f;
        if (state) {
            int profile = G<int8_t>(state + kProfileIndex + uint32_t(i));
            if (profile >= 0) sensitivity = G<float>(state + uint32_t(profile) * kProfileSize + kSensitivity);
        }
        if (!std::isfinite(sensitivity)) sensitivity = 0.5f;
        m.exponent = cubic ? 3.0f : 3.0f - 2.0f * std::max(sensitivity, 0.01f);
    }
    for (int port = 0; port < 4; port++) Set(port, ports[port]);
}

}  // namespace padmap
