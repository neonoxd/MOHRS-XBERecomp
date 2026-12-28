#pragma once
#include <algorithm>
#include <chrono>
#include <cstdint>

namespace audio {

// Each block is 10 ms. The title's 10 ms writer fills 960 frames beyond the 256-frame
// write cursor lead. Two 480-frame reads fit, but a third needs another writer tick.
class OutputQueue {
public:
    using Clock = std::chrono::steady_clock;
    static constexpr uint32_t kInitial = 3;
    static constexpr uint32_t kMax = 10;

    uint32_t Depth() const { return depth_; }

    // Cover the passes that ran short during the stall. Don't grow again for
    // the same stall while the mixer is still catching up.
    bool Observe(uint32_t queued, uint32_t short_passes) {
        if (queued >= depth_) recovering_ = false;
        if (!short_passes || recovering_) return false;
        recovering_ = true;
        depth_ += std::min(short_passes, kMax - depth_);
        return true;
    }

    bool Ready(uint32_t queued, Clock::time_point now) const {
        return queued < depth_ && now >= next_;
    }

    void Submitted(Clock::time_point finished) {
        // Leave a writer tick plus 4 ms of scheduling slack between the first and third
        // reads. Measure from completion so a stall inside render doesn't buy a burst.
        next_ = after_last_;
        after_last_ = finished + std::chrono::milliseconds(14);
    }

private:
    uint32_t depth_ = kInitial;
    bool recovering_ = false;
    Clock::time_point next_{}, after_last_{};
};

}  // namespace audio
