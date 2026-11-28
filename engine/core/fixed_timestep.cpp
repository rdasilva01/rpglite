#include "engine/core/fixed_timestep.h"

namespace engine {

FixedTimestep::FixedTimestep(std::uint64_t tickNs, std::uint64_t maxFrameNs)
    : tickNs_(tickNs > 0 ? tickNs : 1), maxFrameNs_(maxFrameNs) {}

int FixedTimestep::advance(std::uint64_t frameNs) {
    if (frameNs > maxFrameNs_) {
        frameNs = maxFrameNs_;
    }
    accumulatorNs_ += frameNs;
    const std::uint64_t ticks = accumulatorNs_ / tickNs_;
    accumulatorNs_ -= ticks * tickNs_;
    totalTicks_ += ticks;
    return static_cast<int>(ticks);
}

float FixedTimestep::alpha() const {
    return static_cast<float>(static_cast<double>(accumulatorNs_) / static_cast<double>(tickNs_));
}

}  // namespace engine
