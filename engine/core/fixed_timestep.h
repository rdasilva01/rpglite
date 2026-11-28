#pragma once

#include <cstdint>

namespace engine {

// Turns variable real frame times into a whole number of fixed simulation ticks.
// Works in integer nanoseconds so the result is exact: a frame exactly one tick long
// always yields exactly one tick, with no floating-point drift.
class FixedTimestep {
public:
    explicit FixedTimestep(std::uint64_t tickNs, std::uint64_t maxFrameNs = 250'000'000);

    // Adds elapsed real time and returns how many ticks to simulate now. Frames longer
    // than maxFrameNs are clamped, so a stall (debugger, window drag) can't cause a
    // long burst of catch-up ticks.
    int advance(std::uint64_t frameNs);

    // How far we are into the next tick, from 0 to 1. Rendering blends from the
    // previous tick's state to the current one by this amount.
    float alpha() const;

    std::uint64_t tickNs() const { return tickNs_; }
    double tickSeconds() const { return static_cast<double>(tickNs_) * 1e-9; }
    std::uint64_t totalTicks() const { return totalTicks_; }

private:
    std::uint64_t tickNs_;
    std::uint64_t maxFrameNs_;
    std::uint64_t accumulatorNs_ = 0;
    std::uint64_t totalTicks_ = 0;
};

constexpr std::uint64_t tickNsForRate(unsigned ticksPerSecond) {
    return 1'000'000'000ull / ticksPerSecond;
}

}  // namespace engine
