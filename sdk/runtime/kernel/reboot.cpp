// In-place reboot. A title that reboots into itself (XLaunchNewImage of its own xbe, HalReturnToFirmware with a quick
// reboot) starts the machine again in this process, not a new one (kernel::Relaunch, which XBE_REBOOT_IN_PLACE=0
// keeps): the window, the renderer and the sound output stay, so a window capture or a stream follows the game.
//
// Host call stacks cannot be thrown away, so the old machine's threads unwind: the world is stopped as for a quick save
// (every other guest thread parked in a kernel wait, delay or yield, host threads held before guest code), then every
// thread of that machine is doomed and throws kernel::Unwind from where it is parked, up through the guest code to its
// start, where it ends. The thread that asked for the reboot finishes it from its own start: once every other thread
// has ended, each subsystem goes back to what a new process has, and the image boots as at launch, reading the launch
// data page HalReturnToFirmware wrote for the next process.
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "app/app.h"
#include "app/snapshot.h"
#include "core/reboot.h"
#include "core/snapshot.h"
#include "kernel/kernel.h"

namespace kernel {

namespace {

constexpr int kStopMs = 5000;   // the other guest threads parking
constexpr int kEndMs = 10000;   // every thread of the old machine ending

const char* g_exe = nullptr;
int64_t g_started = 0;

int64_t HostNs() {
    using namespace std::chrono;
    return duration_cast<nanoseconds>(steady_clock::now().time_since_epoch()).count();
}

bool Enabled() {
    static const bool on = [] {
        const char* v = std::getenv("XBE_REBOOT_IN_PLACE");
        return !v || std::strcmp(v, "0") != 0;
    }();
    return on;
}

// exe (ImageExe's name, no extension) is this executable
bool IsThisExe(const char* exe) {
    wchar_t self[MAX_PATH];
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    std::wstring stem = std::filesystem::path(self).stem().wstring();
    std::wstring want(exe, exe + std::strlen(exe));
    return _wcsicmp(stem.c_str(), want.c_str()) == 0;
}

bool IsGuestThread(const Thread* self) {
    for (const ThreadRef& t : Threads())
        if (t.get() == self) return true;
    return false;
}

}  // namespace

bool RebootInPlace(const char* exe) {
    if (!Enabled()) return false;
    if (!app::kGame.reboot) {
        LOGI("reboot: this image has no reboot hook, it starts in a new process");
        return false;
    }
    if (!IsThisExe(exe)) {
        LOGI("reboot: %s is another executable, it starts in a new process", exe);
        return false;
    }
    Thread* self = Current();
    if (!self || !IsGuestThread(self)) {
        LOGR("reboot: asked from outside a guest thread, restarting the process instead");
        return false;
    }
    g_started = HostNs();
    if (!StopWorld(kStopMs)) {
        LOGR("reboot: the game's threads did not stop, restarting the process instead");
        return false;
    }
    g_exe = exe;
    LOGR("reboot: in place, thread %X unwinds the machine", self->id);
    EndGeneration();
    WakeDoomed();
    RebootAfterUnwind();
    throw Unwind{};
}

void FinishReboot() {
    if (!WaitThreadsEnded(kEndMs)) {
        LogThreadsLeft();
        LOGR("reboot: the old machine's threads did not end, restarting the process instead");
        Relaunch(g_exe);
    }
    double unwound = double(HostNs() - g_started) / 1e6;
    d3d::Drain();
    app::kGame.reboot();
    bink::Reset();
    xnet::Reset();
    xapi::Reset();
    dsound::Reset();
    d3d::Reset();
    ResetObjects();
    ResetThreads();
    ResetFiles();
    ResetKernelData();
    mem::Reset();
    snapshot::Reset();
    // the guest clocks start again, as at boot
    ShiftGuestClock(GuestClockNs());
    LOGR("reboot: machine reset (%.0f ms to unwind), booting %s again", unwound, g_exe);
    if (!StartImage()) {
        LOGE("reboot: the image did not start again");
        Shutdown(1);
    }
    ResumeWorld();
    LOGR("reboot: done in %.0f ms", double(HostNs() - g_started) / 1e6);
}

}  // namespace kernel
