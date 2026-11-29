#include "game/items/forged_shape.h"

#include <algorithm>
#include <cmath>

namespace rpg {
namespace {

constexpr std::uint8_t kShapeVersion = 1;
constexpr std::size_t kShapeBytes = 2 + 3 * kShapeColumns;  // version, length, then the columns
constexpr char kHex[] = "0123456789abcdef";

int hexDigit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

}  // namespace

float ForgedShape::thickness(int column) const {
    return static_cast<float>(thick[static_cast<std::size_t>(std::clamp(column, 0, kShapeColumns - 1))]) / kShapeUnit;
}

float ForgedShape::middle(int column) const {
    return static_cast<float>(center[static_cast<std::size_t>(std::clamp(column, 0, kShapeColumns - 1))]) / kShapeUnit;
}

float ForgedShape::bevel(int column) const {
    return static_cast<float>(edge[static_cast<std::size_t>(std::clamp(column, 0, kShapeColumns - 1))]) / 255.0f;
}

ForgedShape::Sample ForgedShape::at(float u) const {
    const float x = std::clamp(u, 0.0f, 1.0f) * static_cast<float>(kShapeColumns) - 0.5f;
    const int a = std::clamp(static_cast<int>(std::floor(x)), 0, kShapeColumns - 1);
    const int b = std::min(a + 1, kShapeColumns - 1);
    const float t = std::clamp(x - static_cast<float>(a), 0.0f, 1.0f);
    const auto mix = [t](float p, float q) { return p + (q - p) * t; };
    return {mix(thickness(a), thickness(b)), mix(middle(a), middle(b)), mix(bevel(a), bevel(b))};
}

float ForgedShape::mass() const {
    float m = 0.0f;
    for (int i = 0; i < kShapeColumns; ++i) m += thickness(i);
    return m * static_cast<float>(length) / static_cast<float>(kShapeColumns);
}

std::string encodeShape(const ForgedShape& shape) {
    if (shape.empty()) return {};
    std::string out;
    out.reserve(kShapeBytes * 2);
    const auto put = [&](std::uint8_t b) {
        out.push_back(kHex[b >> 4]);
        out.push_back(kHex[b & 15]);
    };
    put(kShapeVersion);
    put(shape.length);
    for (const auto* column : {&shape.thick, &shape.center, &shape.edge}) {
        for (const std::uint8_t b : *column) put(b);
    }
    return out;
}

std::optional<ForgedShape> decodeShape(std::string_view text) {
    if (text.size() != kShapeBytes * 2) return std::nullopt;
    std::array<std::uint8_t, kShapeBytes> bytes{};
    for (std::size_t i = 0; i < kShapeBytes; ++i) {
        const int hi = hexDigit(text[2 * i]), lo = hexDigit(text[2 * i + 1]);
        if (hi < 0 || lo < 0) return std::nullopt;
        bytes[i] = static_cast<std::uint8_t>(hi * 16 + lo);
    }
    if (bytes[0] != kShapeVersion || bytes[1] == 0) return std::nullopt;
    ForgedShape shape;
    shape.length = bytes[1];
    std::size_t at = 2;
    for (auto* column : {&shape.thick, &shape.center, &shape.edge}) {
        for (std::uint8_t& b : *column) b = bytes[at++];
    }
    return shape;
}

}  // namespace rpg
