#pragma once

#include <cstdint>

namespace engine {

// Monotonic time in nanoseconds since the platform layer started.
std::uint64_t nowNs();

}  // namespace engine
