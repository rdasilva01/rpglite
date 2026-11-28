#pragma once

namespace engine {

inline constexpr float kPi = 3.14159265358979323846f;
inline constexpr float kTwoPi = 2.0f * kPi;

constexpr float radians(float degrees) {
    return degrees * (kPi / 180.0f);
}

constexpr float clamp(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

constexpr float lerp(float a, float b, float t) {
    return a + (b - a) * t;
}

}  // namespace engine
