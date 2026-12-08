#pragma once
#include "core/snapshot.h"
#include "cpu/x86_ops.h"

// A quick save of the whole machine: guest memory and the kernel's, the renderer's and the sound library's state
// beside it (core/snapshot.h has the parts). It is kept in memory, and written to quicksave/<name>.qsv beside the
// executable in the background, so a later run of the same build can load it too.
//
// The host's call stack cannot be saved, so Save and Load are called by one guest thread at one point it reaches
// with the same host call chain every time, the entry of the title's frame function: site is that function (the
// caller of the code that calls Save or Load), and the chain below it must match the save's.
// A load puts that thread's registers and every byte of guest memory back, so the frame starts again as the saved
// one did. Every other guest thread is stopped in a kernel wait, delay or yield meanwhile, keeps its own stack and
// goes on where it was: a later run must have the same threads at the same addresses, as it does when it boots the
// same way. Guest clocks resume from the saved moment.
namespace snapshot {

enum class Result {
    Done,
    Busy,       // another guest thread did not reach a kernel wait in time
    Missing,    // nothing saved yet, in memory or in the file
    Elsewhere,  // saved from another thread or call depth
    Mismatch,   // this run's threads, host memory or files differ from the save's
    NotYet,     // another guest thread is parked elsewhere than at the save: the game should run on and try again
};

Result Save(X86Context& ctx, const void* site);
Result Load(X86Context& ctx, const void* site);
bool Has();

// Called by a load once guest memory and every part are back, before the other guest threads go on, with how far the
// guest clocks moved (nanoseconds, negative to an earlier save). For what the title keeps on those threads' stacks,
// which a load leaves as they are: absolute guest times there are that far off.
using AfterRestore = void (*)(int64_t clock_moved_ns);
void SetAfterRestore(AfterRestore fn);

// What the title keeps on the host that belongs with the machine's state (its switches, what they changed in guest
// memory): save writes it at each save, and it is kept with the save, in memory and in the file; restore reads it back
// at a load, after every part is back and before AfterRestore, with the world still stopped. Neither set: a save holds
// nothing for the title.
using SaveTitle = void (*)(Writer&);
using RestoreTitle = void (*)(Reader&);
void SetTitleState(SaveTitle save, RestoreTitle restore);

// An in-place reboot (kernel/reboot.cpp) started a new machine. A save kept in memory from before is loaded as a later
// run loads the file: its kernel objects are matched to the new machine's, not taken as they were.
void Reset();

}  // namespace snapshot
