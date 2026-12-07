// mem::Reset for an in-place reboot (sdk kernel/reboot.cpp): the allocators hand out what a new process's would, the
// host's kept block stays where it is with its bytes, and the rest of memory is zero or decommitted.
// tools\dev.bat clang++ -std=c++20 -O2 -Isdk/runtime tests/memory_reset_test.cpp sdk/runtime/kernel/memory.cpp
//   sdk/runtime/core/log.cpp -o re/memory_reset_test.exe
#include <cstdio>
#include <cstring>
#include <vector>

#include "core/reboot.h"
#include "core/snapshot.h"
#include "kernel/memory.h"

static int failures = 0;
#define CHECK(c)                                                    \
    do {                                                            \
        if (!(c)) {                                                 \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
            failures++;                                             \
        }                                                           \
    } while (0)

namespace {

struct Boot {
    uint32_t image_page = 0, system1 = 0, system2 = 0, contiguous = 0, stack = 0, user = 0, blocks = 0;
};

// what a boot allocates, in the same order each time; ring: the host's kept block, made once in the first boot
Boot Allocate(uint8_t* base, uint32_t& ring) {
    Boot b;
    mem::ReserveImage(0x10000, 0x300000);
    b.image_page = 0x10000;
    std::memset(base + 0x10000, 0xAB, 0x1000);
    b.system1 = mem::AllocSystem(0x100);
    std::memset(base + b.system1, 0x22, 0x100);
    if (!ring) {
        ring = mem::AllocSystem(0x4000, 64);
        std::memset(base + ring, 0x5A, 0x4000);
        mem::KeepOnRestore(ring, 0x4000);
    }
    b.system2 = mem::AllocSystem(0x2000);
    b.contiguous = mem::AllocContiguous(0x10000, 0, 0xFFFFFFFF, 0x1000);
    std::memset(base + b.contiguous, 0x77, 0x10000);
    b.stack = mem::AllocStack(0x10000);
    uint32_t at = 0, size = 0x20000;
    mem::AllocateVirtual(at, size, mem::kMemReserve | mem::kMemCommit, 4);
    b.user = at;
    std::memset(base + at, 0x33, 0x1000);
    b.blocks = mem::AllocThreadBlocks(0);
    std::memset(base + b.blocks, 0x44, 0x100);
    return b;
}

bool Zero(const uint8_t* p, size_t n) {
    for (size_t i = 0; i < n; i++)
        if (p[i]) return false;
    return true;
}

}  // namespace

int main() {
    if (!mem::Init()) {
        std::printf("FAIL: no guest space\n");
        return 1;
    }
    uint8_t* base = mem::Base();
    uint32_t ring = 0;
    Boot first = Allocate(base, ring);
    // the machine runs a while: more blocks, some freed
    uint32_t later = mem::AllocContiguous(0x40000, 0, 0xFFFFFFFF, 0x1000);
    std::memset(base + later, 0x11, 0x40000);
    mem::AllocSystem(0x800);
    mem::FreeContiguous(first.contiguous);

    mem::Reset();

    // kept: still allocated, its bytes as they were
    CHECK(mem::AllocationSize(ring) == 0x4000);
    CHECK(base[ring] == 0x5A && base[ring + 0x3FFF] == 0x5A);
    // the rest: physical memory zero, other pages gone
    CHECK(Zero(base + later, 0x40000));
    CHECK(Zero(base + first.contiguous, 0x10000));
    CHECK(!mem::IsCommitted(first.user));
    CHECK(!mem::IsCommitted(first.image_page));
    CHECK(Zero(base + first.system1, 0x100));  // shares the kept block's page: committed, its bytes gone
    CHECK(!mem::IsCommitted(first.system2 + 0x1000));
    CHECK(!mem::IsCommitted(first.blocks));
    CHECK(mem::IsCommitted(ring));
    CHECK(mem::AllocationSize(later) == 0);

    // the next boot gets the same places, the kept block not made again
    uint32_t kept_ring = ring;
    Boot second = Allocate(base, ring);
    CHECK(ring == kept_ring);
    CHECK(second.system1 == first.system1);
    CHECK(second.system2 == first.system2);
    CHECK(second.contiguous == first.contiguous);
    CHECK(second.stack == first.stack);
    CHECK(second.user == first.user);
    CHECK(second.blocks == first.blocks);
    CHECK(base[ring] == 0x5A);
    CHECK(base[second.image_page] == 0xAB);

    // a reset that keeps a block spanning a page boundary leaves both pages committed
    mem::Reset();
    CHECK(mem::IsCommitted(ring) && mem::IsCommitted(ring + 0x3FFF));

    if (failures) {
        std::printf("%d failed\n", failures);
        return 1;
    }
    std::printf("memory reset: all passed (kept %08X, system %08X %08X, contiguous %08X)\n", ring, first.system1,
                first.system2, first.contiguous);
    return 0;
}
