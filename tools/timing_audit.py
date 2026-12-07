"""Validate timing hook locations against both locally supplied XBEs (Python + capstone).

  python tools/timing_audit.py

Checks every frame-end caller, not just the in-game path, and the opcodes/registers the timer hooks depend on.
"""
import re
import struct
from pathlib import Path

from disasm import load

ROOT = Path(__file__).resolve().parent.parent


def audit(image, config, frame_end, expected, scan, brain, menus, floor, scripts, entities):
    base, data, sections = load(str(ROOT / "assets/xbe" / image))
    text = (ROOT / "config" / config).read_text()
    hooks = {}
    for block in text.split("[[hook]]")[1:]:
        address = re.search(r"^at = (0x[\dA-Fa-f]+)", block, re.M)
        call = re.search(r'^call = "(\w+)"', block, re.M)
        if address and call:
            hooks[int(address[1], 16)] = (call[1], bool(re.search(r"^after = true", block, re.M)))
    callers = set()
    for _, va, size, flags in sections:
        if not flags & 4:
            continue
        for offset in range(va - base, va - base + size - 5):
            if data[offset] == 0xE8:
                target = (base + offset + 5 + struct.unpack_from("<i", data, offset + 1)[0]) & 0xFFFFFFFF
                if target == frame_end:
                    callers.add(base + offset + 5)
    delta_hooks = {va for va, hook in hooks.items() if hook == ("FrameDelta", True)}
    assert len(callers) == 9 and delta_hooks == callers, f"{image}: frame-end callers not all hooked"
    for va in callers:
        assert data[va - base:va - base + 4] == bytes.fromhex("f30f2ac0"), f"{va:X}: expected cvtsi2ss xmm0,eax"
    for va, name, code in expected:
        assert hooks.get(va) == (name, name in ("LoadingAnimation", "PopupAnimation")), f"{image}: missing {name} at {va:X}"
        code = bytes.fromhex(code)
        assert data[va - base:va - base + len(code)] == code, f"{image}: unexpected instruction at {va:X}"
    # the animation event scan: cmp ebx, edx; jae wrap at compare + 10, the forward scan right after it
    compare, wrap, forward = scan
    assert data[compare - base:compare - base + 2] == bytes.fromhex("3bda"), f"{image}: expected cmp ebx,edx"
    jae = data[compare - base + 10:compare - base + 12]
    assert jae[0] == 0x73 and compare + 12 + jae[1] == wrap and forward == compare + 12, f"{image}: event scan branch"
    assert data[forward - base:forward - base + 2] == bytes.fromhex("33ed"), f"{image}: expected xor ebp,ebp"
    assert hooks.get(wrap) == ("AnimEventFirstScan", False), f"{image}: missing AnimEventFirstScan at {wrap:X}"
    jump = rf'at = 0x{wrap:X}\ncall = "AnimEventFirstScan"\non_true = 0x{forward:X}'
    assert re.search(jump, text), f"{image}: AnimEventFirstScan must jump to {forward:X}"
    # soldier AI brain: cvttss2si eax,[esp+4] right before the goal tick hook; movss xmm2,[0.01] before the decay
    # hook, in a function that ends in ret 4 (its delta argument)
    ticks, decay = brain
    assert data[ticks - 6 - base:ticks - base] == bytes.fromhex("f30f2c442404"), f"{image}: expected cvttss2si eax"
    assert hooks.get(ticks) == ("BrainTicks", False), f"{image}: missing BrainTicks at {ticks:X}"
    assert data[decay - 8 - base:decay - 4 - base] == bytes.fromhex("f30f1015"), f"{image}: expected movss xmm2"
    constant = struct.unpack_from("<I", data, decay - 4 - base)[0]
    assert struct.unpack_from("<f", data, constant - base)[0] == struct.unpack("<f", struct.pack("<f", 0.01))[0],         f"{image}: threat decay constant"
    assert data[decay - base:decay - base + 3] == bytes.fromhex("0f57c9"), f"{image}: expected xorps xmm1,xmm1"
    assert hooks.get(decay) == ("ThreatDecay", False), f"{image}: missing ThreatDecay at {decay:X}"
    # in-game menu and save/profile popup: dt * 20 in xmm0, cvttss2si eax right before the hook at push eax
    for va, name, convert in menus:
        convert = bytes.fromhex(convert)
        assert data[va - len(convert) - base:va - base] == convert, f"{image}: expected cvttss2si eax before {va:X}"
        assert data[va - base] == 0x50, f"{image}: expected push eax at {va:X}"
        assert hooks.get(va) == (name, False), f"{image}: missing {name} at {va:X}"
    # the player's floor ray: lea eax,[esp+hit+4]; push eax; lea ecx,[esp+segment+8]; push ecx | mov ecx,edi;
    # call [edx+0x24] ... cmp edi,1, with the segment, hit record and flag helpers called just before
    world, retry, (ray, segment, hit), helpers = floor
    assert data[world - base:world - base + 5] == bytes.fromhex("8bcfff5224"), f"{image}: expected the ray cast"
    assert data[retry - base:retry - base + 3] == bytes.fromhex("83ff01"), f"{image}: expected cmp edi,1"
    lea = data[world - 13 - base:world - base]
    assert lea[:3] == bytes.fromhex("8d4424") and lea[3] == hit + 4 and lea[4] == 0x50, f"{image}: hit record offset"
    assert lea[5:8] == bytes.fromhex("8d8c24") and struct.unpack_from("<I", lea, 8)[0] == segment + 8 and         lea[12] == 0x51, f"{image}: ray segment offset"
    # the input the segment is built from: lea eax,[esp+ray] (start, end 0x10 on) shortly before
    assert bytes.fromhex("8d8424") + struct.pack("<I", ray) in data[world - 0xC0 - base:world - base],         f"{image}: ray input offset"
    calls = set()
    for at in range(world - 0x50 - base, retry + 0x80 - base):
        if data[at] == 0xE8:
            calls.add((base + at + 5 + struct.unpack_from("<i", data, at + 1)[0]) & 0xFFFFFFFF)
    assert set(helpers) <= calls, f"{image}: floor ray helpers {[hex(h) for h in set(helpers) - calls]} not called"
    assert hooks.get(world) == ("FloorRayWorld", False), f"{image}: missing FloorRayWorld at {world:X}"
    assert hooks.get(retry) == ("FloorRayRetry", False), f"{image}: missing FloorRayRetry at {retry:X}"
    # the script system's frame update, overridden in src/<game>/hooks.cpp: movss xmm1,[esp+4] (its time), then
    # push 0x100 / call (scripts) and push 0x400 / call (messages)
    update, caller = scripts
    assert data[update - base:update - base + 6] == bytes.fromhex("f30f104c2404"), f"{image}: script update prologue"
    assert data[update + 0x19 - base:update + 0x1F - base] == bytes.fromhex("680001000" "0e8"), f"{image}: script runs"
    assert data[update + 0x23 - base:update + 0x29 - base] == bytes.fromhex("6800040000e8"), f"{image}: messages"
    target = (caller + 5 + struct.unpack_from("<i", data, caller + 1 - base)[0]) & 0xFFFFFFFF
    assert data[caller - base] == 0xE8 and target == update, f"{image}: the gameplay frame must call {update:X}"
    source = (ROOT / "src" / ("game" if image == "default.xbe" else "coop") / "hooks.cpp").read_text()
    assert f"X86_FUNC(sub_{update:08X})" in source and "ScriptFrame" in source, f"{image}: script update override"
    # the entity manager's update, overridden too: movss xmm2,[esp+4]; xorps; sub esp,0x14; ucomiss (zero time)
    manager, manager_call = entities
    assert data[manager - base:manager - base + 15] == bytes.fromhex("f30f105424040f57c983ec140f2ed1"),         f"{image}: entity manager prologue"
    target = (manager_call + 5 + struct.unpack_from("<i", data, manager_call + 1 - base)[0]) & 0xFFFFFFFF
    assert data[manager_call - base] == 0xE8 and target == manager, f"{image}: the gameplay frame must call {manager:X}"
    assert f"X86_FUNC(sub_{manager:08X})" in source and "EntityStep" in source, f"{image}: entity manager override"
    print(f"{image}: 9 frame deltas, both wait compares, 3 timer hooks, 4 cosmetic animation hooks, the animation "
          "event scan, 2 AI brain hooks, 3 menu unit hooks, the floor ray retry, the script update and the entity manager verified")


def audit_loader():
    # quick load: the resource loader worker (0x162E30) takes its slot from [0x399758] into ebx once; LoaderSlot
    # re-reads it at the top of its loop (cmp dword [ebx],0), where its index is at [esp+0x24]
    base, data, _ = load(str(ROOT / "assets/xbe/default.xbe"))
    text = (ROOT / "config/game.toml").read_text()
    assert data[0x162E30 - base:0x162E36 - base] == bytes.fromhex("8b1558973900"), "loader worker prologue"
    assert data[0x162E3A - base:0x162E44 - base] == bytes.fromhex("8b5c241869dbb8000000"), "loader slot index"
    assert data[0x162E70 - base:0x162E73 - base] == bytes.fromhex("833b00"), "loader loop head"
    assert data[0x16314F - base:0x163155 - base] == bytes.fromhex("0f841bfdffff"), "loader loop back edge"
    assert 'at = 0x162E70\ncall = "LoaderSlot"' in text, "missing LoaderSlot"
    print("default.xbe: the loader worker's slot hook verified")


def audit_shake(image, update, offset, callers, ret):
    # the player's view shake update (thiscall, 3 arguments): push ecx; xorps xmm1,xmm1; push ebp; push esi; mov esi,ecx;
    # movss xmm0,[esi+rate] (its first shake slot), overridden by ShakeFrame; called on foot and mounted
    base, data, sections = load(str(ROOT / "assets/xbe" / image))
    code = bytes.fromhex("510f57c955568bf1f30f1086") + struct.pack("<I", offset)
    assert data[update - base:update - base + len(code)] == code, f"{image}: shake update prologue"
    assert data[ret - base:ret - base + 3] == bytes.fromhex("c20c00"), f"{image}: shake update ret 0xc at {ret:X}"
    found = set()
    for _, va, size, flags in sections:
        if not flags & 4:
            continue
        for off in range(va - base, va - base + size - 5):
            if data[off] == 0xE8 and (base + off + 5 + struct.unpack_from("<i", data, off + 1)[0]) & 0xFFFFFFFF == update:
                found.add(base + off)
    assert found == set(callers), f"{image}: shake update callers {sorted(hex(c) for c in found)}"
    source = (ROOT / "src" / ("game" if image == "default.xbe" else "coop") / "hooks.cpp").read_text()
    assert f"X86_FUNC(sub_{update:08X})" in source and "ShakeFrame" in source, f"{image}: shake update override"
    print(f"{image}: the view shake update and its {len(callers)} callers verified")


def audit_kick(image, config, block, end, steps):
    # a mounted gun's firing kick in the player update: test byte [esi+0xd46],8 at its start (MountedKick jumps past it
    # to end), each oscillator step a mulss xmm0,[ebp+8] right before its hook, with the step where the hook reads it
    base, data, _ = load(str(ROOT / "assets/xbe" / image))
    text = (ROOT / "config" / config).read_text()
    assert data[block - base:block - base + 7] == bytes.fromhex("f68646" "0d000008"), f"{image}: kick block start"
    assert f'at = 0x{block:X}\ncall = "MountedKick"\non_true = 0x{end:X}' in text, f"{image}: MountedKick hook"
    for at, call, before in steps:
        code = bytes.fromhex(before + "f30f594508")
        assert data[at - len(code) - base:at - base] == code, f"{image}: oscillator step before {at:X}"
        assert f'at = 0x{at:X}\ncall = "{call}"' in text, f"{image}: {call} hook"
    print(f"{image}: the mounted gun kick block and its {len(steps)} oscillator steps verified")


def audit_release(image, config, test, store, shot, drain, lists, rest):
    # the fire button's release test in the player update (HoldFireRelease jumps to the fire-held store), the mounted
    # gun shot's queued 0x18 (push 0; push 0; push 0x18; call [eax+0x7c]) and the queue's globals in its drain
    base, data, _ = load(str(ROOT / "assets/xbe" / image))
    text = (ROOT / "config" / config).read_text()
    code = {"default.xbe": ("f6864e0d000008", "8a964e0d0000c0e303"), "moh3rdc.xbe": ("a808", "8a44240f8a8e4e0d0000")}
    assert data[test - base:test - base + len(code[image][0]) // 2] == bytes.fromhex(code[image][0]), \
        f"{image}: release test at {test:X}"
    assert data[store - base:store - base + len(code[image][1]) // 2] == bytes.fromhex(code[image][1]), \
        f"{image}: fire-held store at {store:X}"
    assert f'at = 0x{test:X}\ncall = "HoldFireRelease"\non_true = 0x{store:X}' in text, f"{image}: HoldFireRelease hook"
    post = bytes.fromhex("6a006a006a18ff507c")
    assert data[shot - base:shot - base + len(post)] == post, f"{image}: mounted shot's 0x18 at {shot:X}"
    body = data[drain - base:drain - base + 0x180]
    for address in (lists, rest):
        assert struct.pack("<I", address) in body, f"{image}: queue global {address:X} not in the drain"
    print(f"{image}: the fire release hold, the mounted shot's post and the queue globals verified")


def audit_dead_contact(image, config, post, ret):
    # the dead body's 0xAB post: mov eax,[ebp+8]; mov ecx,[esi+0x120]; push 1; push 0; push eax; push 0xab; push ecx
    # (DeadContactPost jumps to the handler's return: pop edi; pop esi; pop ebx; mov esp,ebp; pop ebp; ret 4)
    base, data, _ = load(str(ROOT / "assets/xbe" / image))
    text = (ROOT / "config" / config).read_text()
    code = bytes.fromhex("8b4508" "8b8e20010000" "6a01" "6a00" "50" "68ab000000" "51")
    assert data[post - base:post - base + len(code)] == code, f"{image}: dead contact post at {post:X}"
    assert data[ret - base:ret - base + 9] == bytes.fromhex("5f5e5b8be55dc20400"), f"{image}: handler return {ret:X}"
    hook = f'at = 0x{post:X}\ncall = "DeadContactPost"\non_true = 0x{ret:X}'
    assert hook in text, f"{image}: DeadContactPost hook"
    print(f"{image}: the dead body contact post and its return verified")


def audit_refire(image, config, update, timer, add):
    # a weapon's state update (thiscall (time, flag), ret 8; push ebp; mov ebp,esp; ...; mov esi,ecx; mov cl,[esi+flags]),
    # overridden for its time; in the fire routine, cvtsi2ss xmm0,ecx then addss xmm0,[esi+timer], where RefireTime hooks
    base, data, _ = load(str(ROOT / "assets/xbe" / image))
    text = (ROOT / "config" / config).read_text()
    prologue = bytes.fromhex("558bec83e4f081ecf400000053568bf18a8e")
    assert data[update - base:update - base + len(prologue)] == prologue, f"{image}: weapon update prologue"
    code = bytes.fromhex("f30f2ac1f30f5886") + struct.pack("<I", timer)
    assert data[add - 4 - base:add - 4 - base + len(code)] == code, f"{image}: refire add at {add:X}"
    assert f'at = 0x{add:X}\ncall = "RefireTime"' in text, f"{image}: RefireTime hook"
    source = (ROOT / "src" / ("game" if image == "default.xbe" else "coop") / "hooks.cpp").read_text()
    assert f"X86_FUNC(sub_{update:08X})" in source and "WeaponUpdate(ctx)" in source, f"{image}: weapon update override"
    print(f"{image}: the weapon update and its refire add verified")


def audit_bots(image, config, gate, time):
    """The multiplayer bot update's AI parity test and its doubled time (default.xbe only: co-op has no bots)."""
    base, data, _ = load(str(ROOT / "assets/xbe" / image))
    text = (ROOT / "config" / config).read_text()
    # mov ecx,[esi+0x1938] | xor ecx,[0x270140]; xor ebx,ebx; test cl,1; jz
    assert data[gate - 6 - base:gate - base] == bytes.fromhex("8b8e38190000"), f"{image}: expected the bot number"
    assert data[gate - base:gate - base + 6] == bytes.fromhex("330d40012700"), f"{image}: expected xor ecx,[frame]"
    assert data[gate + 6 - base:gate + 13 - base] == bytes.fromhex("33dbf6c1010f84"), f"{image}: expected the test"
    assert f'at = 0x{gate:X}\ncall = "BotThink"' in text, f"{image}: BotThink hook"
    # movss xmm0,[esp+0x10]; mulss xmm0,[2.0] | the hook
    assert data[time - 14 - base:time - 8 - base] == bytes.fromhex("f30f10442410"), f"{image}: expected the time"
    assert data[time - 8 - base:time - 4 - base] == bytes.fromhex("f30f5905"), f"{image}: expected mulss xmm0"
    constant = struct.unpack_from("<I", data, time - 4 - base)[0]
    assert struct.unpack_from("<f", data, constant - base)[0] == 2.0, f"{image}: bot time constant"
    assert f'at = 0x{time:X}\ncall = "BotThinkTime"' in text, f"{image}: BotThinkTime hook"
    print(f"{image}: the bot AI update test and time verified")


def audit_queue(image, function, free_list):
    """The script message queue function: its free list read at +0x5E, and the override."""
    base, data, _ = load(str(ROOT / "assets/xbe" / image))
    read = bytes.fromhex("a1") + struct.pack("<I", free_list) + bytes.fromhex("8b5008")
    assert data[function + 0x5E - base:function + 0x66 - base] == read, f"{image}: expected the free list read"
    source = (ROOT / "src" / ("game" if image == "default.xbe" else "coop") / "hooks.cpp").read_text()
    assert f"X86_FUNC(sub_{function:08X}) {{ game::QueuePost(ctx, base, __imp__sub_{function:08X}, 0x{free_list:X}); }}" \
        in source, f"{image}: queue function override"
    print(f"{image}: the script message queue function verified")


def audit_landing(image, config, hook, counter, half):
    # the late landing sounds' countdown: movss xmm2,[ebp+0x14] (the time); xor eax,eax; mov ax,[esi+counter];
    # cmp ax,bx; jz; movaps xmm0,xmm2; addss xmm0,[0.5]; cvttss2si edx,xmm0, then the hook at sub eax,edx
    base, data, _ = load(str(ROOT / "assets/xbe" / image))
    text = (ROOT / "config" / config).read_text()
    code = (bytes.fromhex("f30f10551433c0668b86") + struct.pack("<I", counter) + bytes.fromhex("663bc30f84"))
    assert data[hook - 0x26 - base:hook - 0x26 + len(code) - base] == code, f"{image}: landing counter load"
    code = bytes.fromhex("0f28c2f30f5805") + struct.pack("<I", half) + bytes.fromhex("f30f2cd0")
    assert data[hook - len(code) - base:hook - base] == code, f"{image}: expected time + 0.5, cvttss2si edx"
    assert struct.unpack_from("<f", data, half - base)[0] == 0.5, f"{image}: landing rounding constant"
    assert data[hook - base:hook - base + 2] == bytes.fromhex("2bc2"), f"{image}: expected sub eax,edx"
    assert f'at = 0x{hook:X}\ncall = "LandingTicks"' in text, f"{image}: missing LandingTicks at {hook:X}"
    print(f"{image}: the landing sound countdown verified")


def audit_loop_seam(image, config, update, hook, sample, getter, stack, depth):
    # the clip channel update (thiscall (time, pose)): sub esp,0x88; push ebx/ebp/esi; mov esi,ecx; call the graph
    # stack's top (mov eax,[depth]; mov eax,[stack+eax*4]); later mov eax,[esp+0x10] (the new time); mov ecx,[esi+0x34];
    # push edi/ebp/eax/ebx; call the sample, then the hook at lea ecx,[esp+0x24]
    base, data, _ = load(str(ROOT / "assets/xbe" / image))
    text = (ROOT / "config" / config).read_text()

    def call_target(at):
        assert data[at - base] == 0xE8, f"{image}: expected a call at {at:X}"
        return (at + 5 + struct.unpack_from("<i", data, at + 1 - base)[0]) & 0xFFFFFFFF

    assert data[update - base:update + 11 - base] == bytes.fromhex("81ec88000000535556" "8bf1"), f"{image}: clip update"
    assert call_target(update + 11) == getter, f"{image}: clip update must read the graph stack"
    code = bytes.fromhex("a1") + struct.pack("<I", depth) + bytes.fromhex("8b0485") + struct.pack("<I", stack)
    assert data[getter - base:getter + len(code) + 1 - base] == code + b"\xc3", f"{image}: graph stack top"
    assert data[hook - 16 - base:hook - 5 - base] == bytes.fromhex("8b4424108b4e345755" "5053"), f"{image}: sample args"
    assert call_target(hook - 5) == sample, f"{image}: the sample call before {hook:X}"
    assert data[hook - base:hook + 4 - base] == bytes.fromhex("8d4c2424"), f"{image}: expected lea ecx,[esp+0x24]"
    assert f'at = 0x{hook:X}\ncall = "LoopSeam"' in text, f"{image}: missing LoopSeam at {hook:X}"
    print(f"{image}: the clip channel's sample and graph stack verified")


if __name__ == "__main__":
    audit_loader()
    audit_loop_seam("default.xbe", "game.toml", 0x6FCE0, 0x6FDA9, 0x68B40, 0x69770, 0x269CE4, 0x269D68)
    audit_loop_seam("moh3rdc.xbe", "coop.toml", 0x62720, 0x627E9, 0x5B510, 0x5C140, 0x25EE4C, 0x25EED0)
    audit_landing("default.xbe", "game.toml", 0xD6DFA, 0x10C0, 0x1E0478)
    audit_landing("moh3rdc.xbe", "coop.toml", 0xCBA9A, 0x11A0, 0x1D9878)
    audit_bots("default.xbe", "game.toml", 0x65A95, 0x65ABA)
    audit_queue("default.xbe", 0x481F0, 0x255748)
    audit_queue("moh3rdc.xbe", 0x4B340, 0x24D974)
    audit_refire("default.xbe", "game.toml", 0x151320, 0x300, 0x151234)
    audit_dead_contact("default.xbe", "game.toml", 0xE5393, 0xE5571)
    audit_dead_contact("moh3rdc.xbe", "coop.toml", 0xDD523, 0xDD6ED)
    audit_refire("moh3rdc.xbe", "coop.toml", 0x14A6A0, 0x310, 0x14A5B2)
    audit_shake("default.xbe", 0xD6700, 0xD78, (0xDC90C, 0xE0AE9), 0xD6A49)
    audit_kick("default.xbe", "game.toml", 0xDDA3F, 0xDDC23, [(0xDDB92, "MountedKickStep", "0f28c3")])
    audit_kick("moh3rdc.xbe", "coop.toml", 0xD75F5, 0xD7848,
               [(0xD774D, "MountedKickSeatStep", "f30f10867c0e0000"), (0xD77BC, "MountedKickStep", "0f28c2")])
    audit_shake("moh3rdc.xbe", 0xCB440, 0xD90, (0xD614C, 0xD8A19), 0xCB789)
    audit_release("default.xbe", "game.toml", 0xDDBCD, 0xDDC23, 0x15088D, 0x48470, 0x255740, 0x25574C)
    audit_release("moh3rdc.xbe", "coop.toml", 0xD77F7, 0xD7848, 0x149C5D, 0x4B5C0, 0x24D96C, 0x24D978)
    audit("default.xbe", "game.toml", 0x13A90, [
        (0x13AAF, "FrameWaitEax", "83f802"), (0x13ACA, "FrameWaitEcx", "83f902"),
        (0xA4C32, "MissionTicks", "506a00"), (0xA4CEC, "MenuTicks", "50"),
        (0xFABB4, "MessageTicks", "f30f5cc3"),
        (0xFC9FD, "ResetLoadingAnimation", "895e10"),
        (0xFD3DC, "LoadingAnimation", "f30f2ac04083f821"),
        (0xF6B74, "ResetPopupAnimation", "c7461400000000"),
        (0xF6C5A, "PopupAnimation", "f30f2ac04083f821"),
    ], (0x6FB01, 0x6FB74, 0x6FB0D), (0x197C6, 0x223A8),
        [(0x11DDCB, "MenuTicks", "f30f2c44240c"), (0x11DC48, "MenuTicks", "f30f2c442428"), (0xF68D6, "PopupTicks", "f30f2cc0")],
        (0xDAC19, 0xDAC2A, (0x80, 0xC0, 0x40), (0x144C30, 0x142910, 0x142AB0, 0x7A8A0)), (0x4C0F0, 0xA4B52), (0xFAB00, 0xA4C7B))
    audit("moh3rdc.xbe", "coop.toml", 0x13AE0, [
        (0x13AFF, "FrameWaitEax", "83f802"), (0x13B1A, "FrameWaitEcx", "83f902"),
        (0x98C88, "MissionTicks", "506a00"), (0x98D94, "MenuTicks", "50"),
        (0xF3684, "MessageTicks", "f30f5cc3"),
        (0xF550D, "ResetLoadingAnimation", "895e10"),
        (0xF5EEC, "LoadingAnimation", "f30f2ac04083f821"),
        (0xEF594, "ResetPopupAnimation", "c7461400000000"),
        (0xEF67A, "PopupAnimation", "f30f2ac04083f821"),
    ], (0x62541, 0x625B4, 0x6254D), (0x19056, 0x21F58),
        [(0x11823D, "MenuTicks", "f30f2c442410"), (0x118078, "MenuTicks", "f30f2c442428"), (0xEF2F6, "PopupTicks", "f30f2cc0")],
        (0xD1581, 0xD1592, (0x90, 0xE0, 0x50), (0x13DF00, 0x13BBE0, 0x13BD80, 0x6D290)), (0x4F220, 0x98B07), (0xF35D0, 0x98CB9))
