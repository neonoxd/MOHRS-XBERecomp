# Level changes without a new process

The game reboots the console between the front end and a mission, and between missions: the level to load goes to
`Z:\MohLoader.bin`, then `XLaunchNewImageA` starts `default.xbe` again. The single player executable answers that
reboot by starting the game again inside the same process: the window, the renderer and the sound output stay, so a
window capture or a stream (Discord, OBS window capture), which follows a process and a window, goes on. The emulated
machine is new, as after a real reboot. With `XBE_REBOOT_IN_PLACE=0` it starts a new process instead
(`kernel::Relaunch`), which keeps its window up until the new one has drawn.

| | default.xbe | moh3rdc.xbe |
|---|---|---|
| `XLaunchNewImageA` | `0x1A5486` | `0x19E846` |
| In place | yes, into `default.xbe` | no: always a new process |

A launch of the other executable (single player to co-op and back) is always a new process. The co-op image has no
reset for its session state (`app::GameInfo::reboot` is null there), so its own reboots stay new processes too.

## How it works

`HalReturnToFirmware` (quick reboot) writes the launch data page to `launch.bin` as for a new process, then calls
`kernel::RebootInPlace` (`sdk/runtime/kernel/reboot.cpp`). It returns, and the process restarts as before, when the
switch is `0`, the target is another executable, the image has no reboot hook, or the other guest threads do not stop
within 5 seconds.

1. **Stop.** The world stops as for a quick save ([quick-save.md](quick-save.md)): every other guest thread parks in
   a kernel wait, delay or yield, and the host threads that run guest code (vertical blank, DPCs, the DirectSound
   pump) are held before their next guest call.
2. **Unwind.** Every thread that exists now belongs to the old machine (`Thread::generation`). Each throws
   `kernel::Unwind` from where it is parked (`EnterGuest`, the kernel wait loop, `SuspendPoint`, the DPC queue), up
   through the recompiled code to its start, where it ends. Host frames on the way run their destructors, so host
   locks are let go. The thread that asked for the reboot throws too and finishes the reboot from its start.
3. **Reset.** Once every thread has ended (10 seconds at most, otherwise the process restarts), each subsystem goes
   back to what a new process has:

| Subsystem | What goes | What stays |
|---|---|---|
| Memory (`mem::Reset`) | every byte of physical memory zeroed, every other page decommitted, the allocators new | the host's own blocks (`mem::KeepOnRestore`: the render thread's header ring) at their addresses with their bytes |
| Kernel objects | handles (files closed), dispatcher objects, names, timers, queued DPCs | the timer thread |
| Threads | the thread lists; ids start at `0x10` again, so thread blocks land where a new process puts them | |
| Files | the title's links | the devices, the mounted disc |
| Guest clocks | start from 0 again | |
| D3D (`d3d::Reset`) | the device state, shaders, frame buffers, scratch push buffer, DrawPrimitiveUP ring; every texture and surface is checked against its bytes again | the renderer, its window and swap chain |
| DirectSound (`dsound::Reset`) | voices, streams, callbacks due, listener, mix bin headroom, the effects image | the sound output |
| XAPI, XNet, Bink | controller handles, sockets, held movie frames | the controller poller |
| Game hooks (`game::Reboot`) | cheat bytes forced, Custom Movement players, kept bodies, the heap's extra memory and weapon bank block, loop seams, aim state, widescreen view shapes, the key row wait, the front end and save menu flags | settings, cheat switches, Custom Movement, Quick Reload |

4. **Boot.** `kernel::StartImage` does what a new process's boot does: the image's sections, kernel data, kernel
   imports, default links, the launch data page from `launch.bin`, the display kept by `PersistDisplay`, the entry
   thread. The world then runs again.

Host threads that run guest code are made again when the new machine first needs them, at the same points as in a
new process, and the allocators hand out the addresses a new process's would (`tests/memory_reset_test.cpp`).

Guest-thread state the hooks keep in `thread_local` variables (frame timing, the menu mouse) starts fresh with the
new threads.

## Test

```powershell
cmd /c "tools\dev.bat clang++ -std=c++20 -O2 -D_CRT_SECURE_NO_WARNINGS -Isdk/runtime tests/memory_reset_test.cpp sdk/runtime/kernel/memory.cpp sdk/runtime/core/log.cpp -o re/memory_reset_test.exe"
& re/memory_reset_test.exe
```

The log shows `reboot: in place, thread N unwinds the machine`, `reboot: machine reset (N ms to unwind)` and
`reboot: done in N ms`, or the reason it restarted the process instead.
