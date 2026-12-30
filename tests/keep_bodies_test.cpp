// Host test: Keep Bodies (src/common/keep_bodies.h) on fake soldier models in a fake world, with the game's calls
// stubbed.
// tools\dev.bat clang++ -std=c++20 -D_CRT_SECURE_NO_WARNINGS -Isrc -Isdk/runtime tests/keep_bodies_test.cpp
//     src/common/keep_bodies.cpp src/common/guest_block.cpp -o re/keep_bodies_test.exe
#include "common/keep_bodies.h"
#include "common/options.h"
#include "core/log.h"
#include "kernel/kernel.h"
#include "kernel/memory.h"

#include <cstdio>
#include <cstdlib>
#include <unordered_map>
#include <vector>

namespace {

std::vector<uint8_t> memory(0x600000);
std::vector<uint32_t> freed, deactivated, drawn, deleted, shapes, scripts;

void Check(bool ok, const char* message) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", message); std::exit(1); }
}

using kernel::G;
using kernel::R32;
game::BodyLayout L;
constexpr uint32_t kDeactivate = 0x123456;  // the model vtable's deactivate entry
// the model vtable's draw entries: +0x68 shown, +0x64 in the view, +0x34 draw
constexpr uint32_t kShown = 0x123460, kInView = 0x123470, kDraw = 0x123480;
constexpr uint32_t kView = 0x5E0000;
constexpr uint32_t kCollision = 0x5D0000, kDelete = 0x123490;  // the collision objects' vtable, its delete

// models at 0x300000 + i * 0x2400, records at 0x10000 + i * 0x200, watch list nodes at 0x480000 + i * 0x10
uint32_t Model(int i) { return 0x300000 + uint32_t(i) * 0x2400; }
uint32_t Record(int i) { return 0x10000 + uint32_t(i) * 0x200; }
uint32_t Entry(int i) { return Model(i) + 0x1800 + L.watch_entry; }  // its AI controller at model +0x1800

// the watch list: the head node's +0 the last node, +4 the first; a node is previous, next, entry
void Unlink(uint32_t node) {
    uint32_t prev = R32(node), next = R32(node + 4);
    G<uint32_t>(prev + 4) = next;
    G<uint32_t>(next) = prev;
}

// the model pool's slot i: its 0x10-byte header just before model i (a model size of 0x23F0)
uint32_t Slot(int i) { return Model(i) - 0x10; }

// a soldier model in the world (newest first) and in pool slot i (header +4 the model's +0x3C, +8 in use), team 7, a
// brain and its AI controller on the watch list
void Spawn(int i) {
    uint32_t m = Model(i), r = Record(i);
    G<uint32_t>(Slot(i) + 4) = m + 0x3C;
    G<uint32_t>(Slot(i) + 8) = uint32_t(i) + 1;
    G<uint32_t>(m + 0x40) = Slot(i);
    uint32_t node = 0x480000 + uint32_t(i) * 0x10, first = R32(L.watch_list + 4);
    G<uint32_t>(m + 0x14D0) = m + 0x1800;
    G<uint32_t>(node) = L.watch_list;
    G<uint32_t>(node + 4) = first;
    G<uint32_t>(node + 8) = Entry(i);
    G<uint32_t>(first) = node;
    G<uint32_t>(L.watch_list + 4) = node;
    G<uint32_t>(m) = L.model_vtable;
    G<uint32_t>(m + 0x2000) = kCollision;  // the collision objects: +0x114 (also at +0x128) and +0x11C
    G<uint32_t>(m + 0x2100) = kCollision;
    G<uint32_t>(m + 0x114) = m + 0x2000;
    G<uint32_t>(m + 0x128) = m + 0x2000;
    G<uint32_t>(m + 0x11C) = m + 0x2100;
    G<uint32_t>(m + 0x110) = m + 0x2200;  // the shapes
    G<uint32_t>(m + 0x118) = m + 0x2300;
    G<int32_t>(m + 0x124) = 7;
    G<uint32_t>(m + 0x120) = 0x40000 + uint32_t(i) * 0x100;
    G<uint32_t>(R32(m + 0x120) + 0x20) = r;  // the brain's owner: the record, with hit points
    G<uint32_t>(r) = L.record_vtable;
    G<float>(r + 0x14) = 16.0f;
    G<uint32_t>(m + 0xFB0) = 0;
    G<uint32_t>(m + 0x1C) = R32(L.world);
    G<uint32_t>(L.world) = m;
    G<uint32_t>(r + 0xF8) = m;
}
// the part pool: slots of a 0x10-byte header and a 0x3C0-byte object from 0x500000
constexpr uint32_t kPartSlots = 0x500000, kPartStep = 0x3C0 + 0x10;
uint32_t PartSlot(uint32_t n) { return kPartSlots + n * kPartStep; }
// soldier i takes n parts (its slots i * 4 ..): pointed at by +0xB54.., the first also through its +0x38 at +0x1040
void GiveParts(int i, uint32_t n) {
    for (uint32_t k = 0; k < n; k++) {
        uint32_t slot = PartSlot(uint32_t(i) * 4 + k);
        G<uint32_t>(slot + 8) = 1;
        G<uint32_t>(Model(i) + 0xB54 + k * 4) = slot + 0x10;
    }
    if (n) G<uint32_t>(Model(i) + 0x1040) = PartSlot(uint32_t(i) * 4) + 0x10 + 0x38;
}
void Die(int i) {
    G<float>(Record(i) + 0x14) = 0.0f;
    G<int32_t>(Model(i) + 0x124) = -1;
}
// a soldier with no team that a script removes alive (team -1 is the model's default)
void NoTeam(int i) { G<int32_t>(Model(i) + 0x124) = -1; }
bool InWorld(uint32_t m) {
    for (uint32_t o = R32(L.world); o; o = R32(o + 0x1C))
        if (o == m) return true;
    return false;
}
void LeaveWorld(uint32_t m) {
    uint32_t* at = reinterpret_cast<uint32_t*>(memory.data() + L.world);
    while (*at && *at != m) at = reinterpret_cast<uint32_t*>(memory.data() + *at + 0x1C);
    if (*at == m) *at = R32(m + 0x1C);
}

std::unordered_map<uint32_t, uint32_t> blocks;
uint32_t next_block;
bool fail_alloc;
void Level(int32_t limit) {
    blocks.clear();
    next_block = 0x5F0000;
    fail_alloc = false;
    std::fill(memory.begin(), memory.end(), uint8_t(0));
    G<uint32_t>(L.model_vtable + L.deactivate) = kDeactivate;
    G<uint32_t>(L.model_vtable + 0x68) = kShown;
    G<uint32_t>(L.model_vtable + 0x64) = kInView;
    G<uint32_t>(L.model_vtable + 0x34) = kDraw;
    G<uint32_t>(kCollision) = kDelete;
    G<uint32_t>(L.model_pool + 0xC) = 0x2400 - 0x10;
    G<uint32_t>(L.model_pool + 0x10) = Slot(0);
    G<int32_t>(L.limit) = limit;
    G<uint32_t>(L.watch_list) = L.watch_list;
    G<uint32_t>(L.watch_list + 4) = L.watch_list;
    G<uint32_t>(L.model_pool) = game::ModelPoolCount(L.model_pool, uint32_t(limit), L);
    G<uint32_t>(L.part_pool) = game::ModelPoolCount(L.part_pool, L.part_count, L);
    G<uint32_t>(L.part_pool + 0xC) = kPartStep - 0x10;
    G<uint32_t>(L.part_pool + 0x10) = kPartSlots;
    game::ForgetBodies();
    freed.clear();
    deactivated.clear();
    drawn.clear();
    deleted.clear();
    shapes.clear();
    scripts.clear();
}
// a shape given back to the level's shape pool (taken at +0xC)
void ShapeBack() {
    if (R32(L.shape_pool + 0xC)) G<uint32_t>(L.shape_pool + 0xC) -= 1;
}
// the shape pool made with `number`, `left` of them free
void Shapes(uint32_t number, uint32_t left) {
    G<uint32_t>(L.shape_pool + 4) = 0x18;
    G<uint32_t>(L.shape_pool + 0x14) = 0x580000;
    G<uint32_t>(L.shape_pool + 8) = number;
    G<uint32_t>(L.shape_pool + 0xC) = number - left;
}
uint32_t ShapesLeft() { return R32(L.shape_pool + 8) - R32(L.shape_pool + 0xC); }
// soldier i's part k with a weapon script at +0x140
uint32_t Weapon(int i, uint32_t k) {
    uint32_t part = R32(Model(i) + 0xB54 + k * 4);
    G<uint32_t>(part + 0x140) = 0x5C0000 + part;
    return part;
}
// the world's draw reaching its objects' end
void DrawWorld(X86Context& ctx, uint32_t world = L.world) {
    drawn.clear();
    ctx.esi = world;
    ctx.ebp = kView;
    game::DrawBodies(ctx, L);
}

}  // namespace

namespace kernel {
uint8_t* g_base = memory.data();
uint32_t CallGuest(X86Context& ctx, uint32_t fn, const uint32_t* args, size_t count) {
    if (fn == L.leave_world) {
        Check(ctx.ecx == L.world && count == 1, "world removal on the world");
        LeaveWorld(args[0]);
    } else if (fn == L.watch_leave) {
        Check(count == 1, "the watch list removal takes the entry");
        uint32_t node = R32(L.watch_list + 4);
        while (node != L.watch_list && R32(node + 8) != args[0]) node = R32(node + 4);
        Check(node != L.watch_list, "the removal finds its entry");
        Unlink(node);
    } else if (fn == kShown) {
        Check(count == 0, "shown takes nothing");
        return 1;
    } else if (fn == kInView) {
        Check(count == 1 && args[0] == kView, "in the view takes the view");
        return 1;
    } else if (fn == kDraw) {
        Check(count == 1 && args[0] == kView, "the draw takes the view");
        drawn.push_back(ctx.ecx);
    } else if (fn == kDelete) {
        Check(count == 1 && args[0] == 1, "the collision object's delete");
        deleted.push_back(ctx.ecx);
    } else if (fn == L.free_shape) {
        Check(count == 1, "the shape's free takes the shape");
        Check(!blocks.count(args[0]), "only pooled shapes go back to the level");
        shapes.push_back(args[0]);
        ShapeBack();
    } else if (fn == kDeactivate) {
        deactivated.push_back(ctx.ecx);
        if (R32(ctx.ecx + 0x118)) {  // the deactivation gives the shapes back
            Check(!blocks.count(R32(ctx.ecx + 0x118)), "private shape detached before deactivation");
            G<uint32_t>(ctx.ecx + 0x118) = 0;
            ShapeBack();
        }
    } else if (fn == L.part_script) {
        Check(count == 0 && R32(ctx.ecx + 0x140), "the part's script release takes a part with a script");
        scripts.push_back(ctx.ecx);
        G<uint32_t>(ctx.ecx + 0x140) = 0;
    } else if (fn == L.free_model) {
        Check(ctx.ecx == L.factory && count == 1, "free on the factory");
        freed.push_back(args[0]);
    } else {
        Check(false, "an unknown guest call");
    }
    return 0;  // the real CallGuest puts eax, ecx and edx back as they were at the call
}
}  // namespace kernel
namespace mem {
uint32_t AllocContiguous(uint32_t, uint32_t, uint32_t, uint32_t) {
    Check(false, "body data needs only system memory");
    return 0;
}
uint32_t AllocSystem(uint32_t size, uint32_t) {
    if (fail_alloc) return 0;
    uint32_t block = next_block;
    next_block += size;
    Check(next_block <= memory.size(), "test allocator has room");
    blocks[block] = size;
    return block;
}
void FreeSystem(uint32_t va) {
    Check(blocks.erase(va) == 1, "private shape freed once");
}
uint32_t AllocationSize(uint32_t va) { return blocks.count(va) ? blocks.at(va) : 0; }
}  // namespace mem
namespace logx { void Write(Level, const char*, ...) {} }
namespace game {
Options& Opt() {
    static Options o;
    return o;
}
}  // namespace game

void TestBodies(const game::BodyLayout& layout) {
    L = layout;
    X86Context ctx{};
    game::Options& o = game::Opt();

    Check(game::ModelPoolCount(L.model_pool, 15, L) == 15 + L.spare, "the soldier model pool gets the spares");
    Check(game::ModelPoolCount(L.part_pool, 150, L) == 150 + L.spare * game::kPartsPerBody,
          "the part pool gets room for the bodies' parts");
    Check(game::ModelPoolCount(L.model_pool + 0x20, 5, L) == 5, "the other pools keep their count");

    // off: nothing changes
    o.keep_bodies = false;
    Level(4);
    Spawn(0);
    Die(0);
    G<uint32_t>(Model(0) + 0xFB0) = 2;
    game::KeepBodyFade(Model(0), L);
    ctx.esi = Model(0);
    Check(R32(Model(0) + 0xFB0) == 2 && !game::KeepBodyInWorld(ctx, L), "off: the fade runs, the model leaves");
    ctx.esi = Record(0);
    Check(!game::KeepBodyModel(ctx, L), "off: the record destroy frees the model");

    // on: a dead soldier's model stays, a living one's goes
    o.keep_bodies = true;
    Level(4);
    Spawn(0);
    Spawn(1);
    Die(0);
    G<uint32_t>(Model(0) + 0xFB0) = 2;
    G<uint32_t>(Model(1) + 0xFB0) = 2;
    game::KeepBodyFade(Model(0), L);
    game::KeepBodyFade(Model(1), L);
    Check(R32(Model(0) + 0xFB0) == 0 && R32(Model(1) + 0xFB0) == 2, "a dead soldier's model does not fade");
    ctx.esi = Model(0);
    Check(game::KeepBodyInWorld(ctx, L), "a dead soldier's released model stays in the world");
    ctx.esi = Model(1);
    Check(!game::KeepBodyInWorld(ctx, L), "a living soldier's released model leaves");
    ctx.esi = Record(0);
    for (uint32_t i = 0; i < 0x50; i++) G<uint8_t>(Model(0) + 0x2300 + i) = uint8_t(i + 1);
    Check(game::KeepBodyModel(ctx, L) && freed.empty(), "the record goes, its model stays");
    Check(!InWorld(Model(0)) && InWorld(Model(1)), "the body leaves the world");
    {
        uint32_t m = Model(0);
        Check(deleted.size() == 2 && deleted[0] == m + 0x2000 && deleted[1] == m + 0x2100 && shapes.size() == 2 &&
                  shapes[0] == m + 0x2200 && shapes[1] == m + 0x2300,
              "both collision objects and both shapes go back to their pools");
        Check(!R32(m + 0x110) && !R32(m + 0x114) && !R32(m + 0x11C) && !R32(m + 0x128),
              "and the body points at none of them");
        uint32_t copy = R32(m + 0x118);
        Check(mem::AllocationSize(copy) == 0x50, "private shape for the view test and shadow");
        for (uint32_t i = 0; i < 0x50; i++) {
            G<uint8_t>(m + 0x2300 + i) = 0;
            Check(G<uint8_t>(copy + i) == i + 1, "the shadow keeps its data when the level reuses the slot");
        }
    }
    uint32_t brain = R32(Model(0) + 0x120);
    Check(brain && R32(brain) == 0 && R32(brain + 0x20) == 0 && R32(brain + 0x24) == 0xFFFFFFFFu,
          "the body's brain: an ended script with no class and no owner");
    Check(!game::OnWatchList(Entry(0), L) && game::OnWatchList(Entry(1), L),
          "a body's AI controller leaves the watch list, a living soldier's stays");
    DrawWorld(ctx);
    Check(drawn.size() == 1 && drawn[0] == Model(0), "the world's draw draws the body");
    DrawWorld(ctx, L.world + 0x40);
    Check(drawn.empty(), "another world's draw does not");
    ctx.esi = Record(1);
    Check(!game::KeepBodyModel(ctx, L), "a living soldier's record destroy frees its model");

    // a living soldier with no team (a script's): faded, released and freed as in the game
    Level(4);
    Spawn(0);
    NoTeam(0);
    G<uint32_t>(Model(0) + 0xFB0) = 2;
    game::KeepBodyFade(Model(0), L);
    Check(R32(Model(0) + 0xFB0) == 2, "a living soldier with no team still fades");
    ctx.esi = Model(0);
    Check(!game::KeepBodyInWorld(ctx, L), "a living soldier with no team leaves the world at its release");
    ctx.esi = Record(0);
    Check(!game::KeepBodyModel(ctx, L) && freed.empty(), "a living soldier with no team is not kept");
    LeaveWorld(Model(0));
    DrawWorld(ctx);
    Check(drawn.empty(), "and not drawn");

    // no more bodies than spare models: the oldest goes first, the registers put back
    Level(2);
    for (uint32_t i = 0; i <= L.spare; i++) {
        Spawn(int(i));
        Die(int(i));
        ctx.esi = Record(int(i));
        ctx.eax = 7;
        ctx.ecx = 0x55;
        Check(game::KeepBodyModel(ctx, L), "a body is kept");
    }
    Check(freed.size() == 1 && freed[0] == Model(0) && deactivated.size() == 1 && deactivated[0] == Model(0),
          "past the spares the oldest body is freed");
    Check(R32(L.world) == 0, "every body left the world");
    DrawWorld(ctx);
    Check(drawn.size() == L.spare && drawn[0] == Model(1), "the kept bodies are drawn, oldest first");
    Check(ctx.eax == 7 && ctx.ecx == 0x55, "registers are put back");
    Check(R32(L.watch_list + 4) == L.watch_list, "no body is on the watch list");

    // the bodies' parts never take the level's own: with 5 added slots, a third body of 2 parts frees the oldest
    Level(8);
    G<uint32_t>(L.part_pool) = L.part_count + 5;
    for (int i = 0; i < 3; i++) {
        Spawn(i);
        GiveParts(i, 2);
        Die(i);
        ctx.esi = Record(i);
        Check(game::KeepBodyModel(ctx, L), "a body with parts is kept");
    }
    Check(freed.size() == 1 && freed[0] == Model(0), "past the added part slots the oldest body is freed");
    DrawWorld(ctx);
    Check(drawn.size() == 2 && drawn[0] == Model(1) && drawn[1] == Model(2), "the other two stay");
    Spawn(3);
    GiveParts(3, 4);
    G<uint32_t>(PartSlot(3 * 4 + 3) + 8) = 0;  // a pointer to a free slot is no part
    Die(3);
    ctx.esi = Record(3);
    Check(game::KeepBodyModel(ctx, L) && freed.size() == 2 && freed[1] == Model(1),
          "a body of 3 parts frees the oldest one, 2 + 3 fit");
    Spawn(4);
    GiveParts(4, 4);
    Spawn(5);
    GiveParts(5, 2);
    G<uint32_t>(L.part_pool) = L.part_count + 3;
    Die(4);
    ctx.esi = Record(4);
    Check(!game::KeepBodyModel(ctx, L) && freed.size() == 2, "more parts than the added slots: not kept");
    // the part pool at the game's count (its larger block could not be had): bodies with parts are not kept
    G<uint32_t>(L.part_pool) = L.part_count;
    Die(5);
    ctx.esi = Record(5);
    Check(!game::KeepBodyModel(ctx, L), "no added part slots: a body with parts is not kept");

    // a body's weapons' scripts go (the level's script pool is fixed); a weapon still in the world keeps its script,
    // a part with none or a pointer that is no part in use is left alone; a living soldier's weapons keep theirs
    Level(4);
    Spawn(0);
    GiveParts(0, 4);
    uint32_t gun = Weapon(0, 0), pistol = Weapon(0, 2), dropped = Weapon(0, 3);
    G<uint32_t>(dropped + 0x1C) = R32(L.world);
    G<uint32_t>(L.world) = dropped;
    Spawn(1);
    GiveParts(1, 1);
    uint32_t living = Weapon(1, 0);
    G<uint32_t>(Model(0) + 0xB58) = 0x5B0000;  // no part
    Die(0);
    ctx.esi = Record(0);
    Check(game::KeepBodyModel(ctx, L), "a body with weapons is kept");
    Check(scripts.size() == 2 && scripts[0] == gun && scripts[1] == pistol && !R32(gun + 0x140) &&
              !R32(pistol + 0x140),
          "its weapons' scripts are released");
    Check(R32(dropped + 0x140) && R32(living + 0x140), "a weapon in the world and a living soldier's keep theirs");
    // a save from before: the body's weapon still holds its script after the load
    game::ForgetBodies();
    scripts.clear();
    Weapon(0, 0);
    game::BodiesAfterLoad(ctx, L);
    Check(scripts.size() == 1 && scripts[0] == gun, "after a load the bodies' weapons' scripts are released");

    // A full pool has enough for the next spawn as soon as the dead soldier leaves, before another pass.
    Level(15);
    Shapes(450, 0);
    Spawn(0);
    Die(0);
    ctx.esi = Record(0);
    fail_alloc = true;
    Check(!game::KeepBodyModel(ctx, L) && InWorld(Model(0)) && shapes.empty() && R32(Model(0) + 0x118),
          "no memory for a copy leaves the whole model to the record destroy");
    fail_alloc = false;
    Check(game::KeepBodyModel(ctx, L) && ShapesLeft() == 2, "two shapes immediately available for a spawn");
    uint32_t copy = R32(Model(0) + 0x118);
    game::BodiesShutdown(ctx, L, true);
    Check(!mem::AllocationSize(copy) && !R32(Model(0) + 0x118) && ShapesLeft() == 2,
          "shutdown frees the copy without returning it to the level");
    game::BodiesShutdown(ctx, L, false);

    // Guadalcanal dump: 128 kept bodies each holding one of 450 shapes, none left for a rifleman.
    Level(15);
    Shapes(450, 0);
    for (uint32_t i = 0; i < L.spare; i++) {
        Spawn(i);
        Die(i);
        LeaveWorld(Model(i));
        G<uint32_t>(Model(i) + 0x120) = 0x5E1000;
        G<uint32_t>(0x5E1000 + 0x24) = 0xFFFFFFFFu;
        for (uint32_t at : {0x110u, 0x114u, 0x11Cu, 0x128u}) G<uint32_t>(Model(i) + at) = 0;
        uint32_t shape = R32(L.shape_pool + 0x14) + (449 - i) * 0x60;
        G<uint32_t>(Model(i) + 0x118) = shape;
        G<uint32_t>(shape + 0x4C) = i + 1;
    }
    game::BodiesAfterLoad(ctx, L);
    Check(ShapesLeft() == L.spare && shapes.size() == L.spare && freed.empty(), "old save releases all pooled shapes");
    for (uint32_t i = 0; i < L.spare; i++)
        Check(R32(R32(Model(i) + 0x118) + 0x4C) == i + 1, "each body retains its own shape");
    game::BodiesAfterLoad(ctx, L);
    Check(ShapesLeft() == L.spare && blocks.size() == L.spare, "loading private copies again leaves both pools alone");
    game::BodiesShutdown(ctx, L, true);
    Check(ShapesLeft() == L.spare && blocks.empty(), "all restored copies freed exactly once");
    game::BodiesShutdown(ctx, L, false);

    // no spares (the larger pool could not be had): the game's way
    Level(4);
    G<uint32_t>(L.model_pool) = 4;
    Spawn(0);
    Die(0);
    ctx.esi = Model(0);
    Check(!game::KeepBodyInWorld(ctx, L), "no spares: the model leaves");
    ctx.esi = Record(0);
    Check(!game::KeepBodyModel(ctx, L), "no spares: the model is freed");

    // the level's shutdown frees the bodies and keeps none while it runs
    Level(4);
    for (int i = 0; i < 3; i++) {
        Spawn(i);
        Die(i);
        ctx.esi = Record(i);
        game::KeepBodyModel(ctx, L);
    }
    game::BodiesShutdown(ctx, L, true);
    Check(freed.size() == 3, "the shutdown frees every body");
    Spawn(3);
    Die(3);
    ctx.esi = Record(3);
    Check(!game::KeepBodyModel(ctx, L), "none kept while shutting down");
    game::BodiesShutdown(ctx, L, false);

    // turned off: the bodies go at the next pass
    Level(4);
    Spawn(0);
    Die(0);
    ctx.esi = Record(0);
    game::KeepBodyModel(ctx, L);
    o.keep_bodies = false;
    game::KeepBodiesPass(ctx, L);
    Check(freed.size() == 1 && !InWorld(Model(0)), "turned off, every body goes");
    o.keep_bodies = true;

    // a quick load: the bodies are the dead soldier models in the pool with the body brain
    Level(4);
    Spawn(0);
    Spawn(1);
    Spawn(2);
    Die(0);
    Die(1);
    ctx.esi = Record(0);
    game::KeepBodyModel(ctx, L);         // the body brain
    game::ForgetBodies();                // the host's list lost with the load
    G<uint32_t>(Model(2) + 0x120) = 0;  // alive (team 7): a model before its brain is set
    game::BodiesAfterLoad(ctx, L);
    DrawWorld(ctx);
    Check(drawn.size() == 1 && drawn[0] == Model(0), "after a load the body is drawn again");
    o.keep_bodies = false;
    game::KeepBodiesPass(ctx, L);
    Check(freed.size() == 1 && freed[0] == Model(0), "after a load only the dead model with the body brain is a body");
    o.keep_bodies = true;

    // a quick load of a save whose part pool has the game's count: its bodies hold the level's parts and are freed
    Level(4);
    Spawn(0);
    GiveParts(0, 2);
    Spawn(1);
    Die(0);
    ctx.esi = Record(0);
    game::KeepBodyModel(ctx, L);
    Check(freed.empty(), "kept while the pool has room");
    game::ForgetBodies();
    G<uint32_t>(L.part_pool) = L.part_count;
    game::BodiesAfterLoad(ctx, L);
    Check(freed.size() == 1 && freed[0] == Model(0), "after loading such a save the body holding parts is freed");
    DrawWorld(ctx);
    Check(drawn.empty(), "and not drawn");
}

int main() {
    TestBodies(game::kDefaultBodies);
    TestBodies(game::kCoopBodies);
    std::puts("Keep Bodies passed for single player and co-op");
}
