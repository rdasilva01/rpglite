#pragma once

#include <cstdint>

namespace engine {

// Value noise in [0, 1], smooth between integer lattice points. With period > 0 the
// lattice wraps, so the noise tiles every `period` units in x and y.
float valueNoise(float x, float y, std::uint32_t seed, int period = 0);

// Sum of `octaves` value-noise layers. Each layer doubles the frequency and halves the
// amplitude, and the result is normalized to [0, 1]. A period > 0 tiles as above
// (every octave tiles).
float fbm(float x, float y, std::uint32_t seed, int octaves, int period = 0);

}  // namespace engine
