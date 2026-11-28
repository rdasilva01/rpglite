#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>

#include "engine/math/hash.h"
#include "engine/math/noise.h"

using namespace engine;

TEST_CASE("hash: fixed outputs, so generation stays identical across builds and machines") {
    // If these change, every procedurally generated world and texture changes too.
    CHECK(hash32(0) == 0u);
    CHECK(hash32(1) == 0x688990c0u);
    CHECK(hash32(12345) == 0x912efcf7u);
    CHECK(hashString("grass") == hashString("grass"));
    CHECK(hashString("grass") != hashString("grasS"));
    CHECK(hash2(3, 4, 7) != hash2(4, 3, 7));
}

TEST_CASE("unitFloat stays in [0, 1)") {
    CHECK(unitFloat(0) == 0.0f);
    CHECK(unitFloat(0xffffffffu) < 1.0f);
}

TEST_CASE("valueNoise: in [0, 1], deterministic, and seeds differ") {
    float lo = 1.0f, hi = 0.0f;
    bool seedsDiffer = false;
    for (int i = 0; i < 2000; ++i) {
        const float x = static_cast<float>(i) * 0.137f;
        const float y = static_cast<float>(i) * 0.291f;
        const float v = valueNoise(x, y, 42);
        lo = std::min(lo, v);
        hi = std::max(hi, v);
        REQUIRE(v == valueNoise(x, y, 42));
        seedsDiffer = seedsDiffer || v != valueNoise(x, y, 43);
    }
    CHECK(lo >= 0.0f);
    CHECK(hi <= 1.0f);
    CHECK(hi - lo > 0.5f);  // actually varies
    CHECK(seedsDiffer);
}

TEST_CASE("fbm with a period tiles: shifting by the period gives the same value") {
    const int period = 4;
    for (int i = 0; i < 200; ++i) {
        const float x = static_cast<float>(i) * 0.173f;
        const float y = static_cast<float>(i) * 0.059f;
        const float v = fbm(x, y, 9, 3, period);
        CHECK(fbm(x + period, y, 9, 3, period) == doctest::Approx(v).epsilon(1e-5));
        CHECK(fbm(x, y + period, 9, 3, period) == doctest::Approx(v).epsilon(1e-5));
    }
}
