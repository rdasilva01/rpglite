#include "engine/math/noise.h"

#include <cmath>

#include "engine/math/hash.h"
#include "engine/math/scalar.h"

namespace engine {
namespace {

int wrapLattice(int v, int period) {
    if (period <= 0) {
        return v;
    }
    const int r = v % period;
    return r < 0 ? r + period : r;
}

float latticeValue(int x, int y, std::uint32_t seed, int period) {
    return unitFloat(hash2(wrapLattice(x, period), wrapLattice(y, period), seed));
}

float smoothstep01(float t) {
    return t * t * (3.0f - 2.0f * t);
}

}  // namespace

float valueNoise(float x, float y, std::uint32_t seed, int period) {
    const float fx = std::floor(x);
    const float fy = std::floor(y);
    const int ix = static_cast<int>(fx);
    const int iy = static_cast<int>(fy);
    const float tx = smoothstep01(x - fx);
    const float ty = smoothstep01(y - fy);
    const float v00 = latticeValue(ix, iy, seed, period);
    const float v10 = latticeValue(ix + 1, iy, seed, period);
    const float v01 = latticeValue(ix, iy + 1, seed, period);
    const float v11 = latticeValue(ix + 1, iy + 1, seed, period);
    return lerp(lerp(v00, v10, tx), lerp(v01, v11, tx), ty);
}

float fbm(float x, float y, std::uint32_t seed, int octaves, int period) {
    float sum = 0.0f;
    float norm = 0.0f;
    float amplitude = 1.0f;
    float frequency = 1.0f;
    for (int i = 0; i < octaves; ++i) {
        sum += amplitude * valueNoise(x * frequency, y * frequency, hashCombine(seed, static_cast<std::uint32_t>(i)),
                                      period);
        norm += amplitude;
        amplitude *= 0.5f;
        frequency *= 2.0f;
        if (period > 0) {
            period *= 2;
        }
    }
    return norm > 0.0f ? sum / norm : 0.0f;
}

}  // namespace engine
