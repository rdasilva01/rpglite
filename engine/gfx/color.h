#pragma once

#include <cstdint>

#include "engine/math/vec.h"

namespace engine {

// 8-bit sRGB color, the form palette entries are written in.
struct Rgb8 {
    std::uint8_t r = 0;
    std::uint8_t g = 0;
    std::uint8_t b = 0;
};

// 4-byte color for vertex data (sRGB, alpha unused by the opaque shaders).
struct Rgba8 {
    std::uint8_t r = 0;
    std::uint8_t g = 0;
    std::uint8_t b = 0;
    std::uint8_t a = 255;
};

// rgbHex(0xAFD8F2) -> {0xAF, 0xD8, 0xF2}
constexpr Rgb8 rgbHex(std::uint32_t hex) {
    return {static_cast<std::uint8_t>(hex >> 16), static_cast<std::uint8_t>(hex >> 8),
            static_cast<std::uint8_t>(hex)};
}

constexpr Rgba8 toRgba8(Rgb8 c) {
    return {c.r, c.g, c.b, 255};
}

// 0..1 floats, still sRGB-encoded.
constexpr Vec3 toVec3(Rgb8 c) {
    return {c.r / 255.0f, c.g / 255.0f, c.b / 255.0f};
}

}  // namespace engine
