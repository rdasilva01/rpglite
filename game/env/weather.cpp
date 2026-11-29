#include "game/env/weather.h"

#include <algorithm>
#include <cmath>

#include "engine/math/hash.h"

namespace rpg {
namespace {

constexpr std::uint32_t kWeatherSalt = 0x7ea74e5u;

// How strongly slot `slot` rains, 0 if it's dry.
float slotPeak(std::uint32_t seed, std::int64_t slot) {
    // The first day stays clear (no shower even ramps into it).
    if (static_cast<double>(slot) * kWeatherSlotHours - kRainRampHours < 24.0) return 0.0f;
    const std::uint32_t h = engine::hash2(static_cast<std::int32_t>(slot), static_cast<std::int32_t>(slot >> 31), seed ^ kWeatherSalt);
    if (engine::unitFloat(h) >= kRainChance) return 0.0f;
    return 0.55f + 0.45f * engine::unitFloat(engine::hash32(h));
}

// 0 outside [a - ramp, b + ramp], 1 inside [a + ramp, b - ramp], smooth between.
float plateau(double t, double a, double b, double ramp) {
    const auto ease = [](double x) {
        x = std::clamp(x, 0.0, 1.0);
        return x * x * (3.0 - 2.0 * x);
    };
    return static_cast<float>(std::min(ease((t - (a - ramp)) / (2.0 * ramp)), ease(((b + ramp) - t) / (2.0 * ramp))));
}

}  // namespace

float rainAt(std::uint32_t seed, double totalHours) {
    const auto slot = static_cast<std::int64_t>(std::floor(totalHours / kWeatherSlotHours));
    float rain = 0.0f;
    // A shower can ramp over its slot's edges, so the neighbors count too.
    for (std::int64_t s = slot - 1; s <= slot + 1; ++s) {
        const float peak = slotPeak(seed, s);
        if (peak <= 0.0f) continue;
        const double a = static_cast<double>(s) * kWeatherSlotHours;
        rain = std::max(rain, peak * plateau(totalHours, a, a + kWeatherSlotHours, kRainRampHours));
    }
    return rain;
}

float rainAt(std::uint32_t seed, double totalHours, WeatherMode mode) {
    switch (mode) {
        case WeatherMode::Clear: return 0.0f;
        case WeatherMode::Rain: return 0.85f;
        case WeatherMode::Auto: break;
    }
    return rainAt(seed, totalHours);
}

}  // namespace rpg
