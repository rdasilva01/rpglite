#pragma once

#include <cstdint>
#include <string_view>

// Stateless integer hashes: the only randomness procedural generation may use.
// The same inputs always give the same output, on every machine.

namespace engine {

// lowbias32 (Chris Wellons): a fast, well-mixed 32-bit integer hash.
constexpr std::uint32_t hash32(std::uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352dU;
    x ^= x >> 15;
    x *= 0x846ca68bU;
    x ^= x >> 16;
    return x;
}

constexpr std::uint32_t hashCombine(std::uint32_t seed, std::uint32_t value) {
    return hash32(seed ^ (value + 0x9e3779b9U + (seed << 6) + (seed >> 2)));
}

constexpr std::uint32_t hash2(std::int32_t x, std::int32_t y, std::uint32_t seed) {
    return hashCombine(hashCombine(hash32(seed), static_cast<std::uint32_t>(x)), static_cast<std::uint32_t>(y));
}

// FNV-1a, then mixed. Used to turn names into seeds.
constexpr std::uint32_t hashString(std::string_view text) {
    std::uint32_t h = 2166136261U;
    for (char c : text) {
        h = (h ^ static_cast<std::uint8_t>(c)) * 16777619U;
    }
    return hash32(h);
}

// Uniform float in [0, 1) from a hash (uses the top 24 bits).
constexpr float unitFloat(std::uint32_t h) {
    return static_cast<float>(h >> 8) * (1.0f / 16777216.0f);
}

}  // namespace engine
