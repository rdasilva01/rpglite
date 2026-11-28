#pragma once

#include <cstdint>

namespace engine {

struct Rgb8 {
    std::uint8_t r = 0;
    std::uint8_t g = 0;
    std::uint8_t b = 0;
};

// rgbHex(0xAFD8F2) -> {0xAF, 0xD8, 0xF2}
constexpr Rgb8 rgbHex(std::uint32_t hex) {
    return {static_cast<std::uint8_t>(hex >> 16), static_cast<std::uint8_t>(hex >> 8),
            static_cast<std::uint8_t>(hex)};
}

}  // namespace engine
