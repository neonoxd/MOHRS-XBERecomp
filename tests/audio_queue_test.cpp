// tools\dev.bat clang++ -std=c++20 -Isdk/runtime tests/audio_queue_test.cpp -o re/audio_queue_test.exe
#include "audio/output_queue.h"

#include <cstdio>
#include <cstdlib>

using namespace std::chrono_literals;
using audio::OutputQueue;

static void Check(bool ok, const char* message) {
    if (!ok) {
        std::fprintf(stderr, "%s\n", message);
        std::exit(1);
    }
}

// Model a writer that refills 256 + 960 frames every 10 ms. During a stall
// it keeps seeing the same cursor until the delayed render actually reads.
static void CheckRecovery(int phase, int stall) {
    OutputQueue queue;
    OutputQueue::Clock::time_point start{};
    int queued = 3, available = 1216;
    for (int ms = 0; ms <= 250; ++ms) {
        if (ms % 10 == phase) available = 1216;
        if (ms % 10 == 0 && queued) --queued;
        if (ms < stall) continue;
        auto now = start + std::chrono::milliseconds(ms);
        queue.Observe(queued, ms == stall ? 3 : 0);
        while (queue.Ready(queued, now)) {
            Check(available >= 480, "catch-up read overtook the game's writer");
            available -= 480;
            queue.Submitted(now);
            ++queued;
        }
    }
    Check(queued == 6, "queue did not recover while playback continued");
}

int main() {
    OutputQueue queue;
    OutputQueue::Clock::time_point start{};
    Check(queue.Depth() == 3 && !queue.Ready(3, start), "initial target must be 30 ms");
    for (int i = 0; i < 50; ++i) {
        auto now = start + 10ms * i;
        Check(queue.Ready(2, now), "normal playback must mix one block every 10 ms");
        queue.Submitted(now);
    }
    Check(!queue.Observe(0, 0), "an empty queue between passes alone is not an underrun");
    Check(queue.Observe(1, 3) && queue.Depth() == 6, "a submission must not hide a missed pass");
    Check(!queue.Observe(2, 1) && queue.Depth() == 6, "one stall grew the queue twice");
    queue.Observe(6, 0);
    Check(queue.Observe(0, 40) && queue.Depth() == 10, "a later stall must respect the 100 ms cap");
    for (int phase = 0; phase < 10; ++phase) {
        for (int delay : {25, 40, 65}) CheckRecovery(phase, delay);
    }
    std::puts("audio queue tests passed");
}
