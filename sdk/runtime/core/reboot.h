#pragma once

// An in-place reboot (kernel/reboot.cpp) starts the machine again in this process. Once every thread that ran guest
// code has ended, each subsystem with state outside guest memory goes back to what a new process has, keeping its
// host objects (the window, the renderer, the sound output) for the next machine.
namespace mem {
void Reset();  // every page zeroed or decommitted, the allocators new; the host's own blocks stay (KeepOnRestore)
}

namespace d3d {
void Reset();  // no device: the next CreateDevice makes its buffers again, on the renderer there is
}

namespace dsound {
void Reset();  // no voices or streams, no effects image (dsp::Reset); the output goes on
}

namespace xapi {
void Reset();  // no controller handles
}

namespace xnet {
void Reset();  // no sockets
}

namespace bink {
void Reset();
}
