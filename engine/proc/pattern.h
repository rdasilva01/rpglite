#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

namespace engine {

// Simple-shape patterns that procedural textures are built from. Each one works on
// integer pixel coordinates, so the result is crisp pixel art.
enum class PatternKind : std::uint8_t {
    Solid,
    Noise,
    Speckle,
    Checker,
    Stripes,
    Bricks,
    Planks,
    Dots,
    Cells,
    Waves,
    Scales,
    Strokes,
    Border,
    Count
};

inline constexpr int kPatternKindCount = static_cast<int>(PatternKind::Count);
inline constexpr int kMaxPatternParams = 4;

// Values for "dir" parameters.
enum class PatternDir : int { Horizontal = 0, Vertical = 1, Slash = 2, Backslash = 3 };

struct Pattern {
    PatternKind kind = PatternKind::Solid;
    std::array<float, kMaxPatternParams> params{};  // meaning per kind: see patternInfo()
    std::uint32_t seed = 0;
};

struct PatternParam {
    const char* name = nullptr;  // nullptr marks an unused slot
    float defaultValue = 0.0f;
};

struct PatternInfo {
    PatternKind kind;
    const char* name;
    std::array<PatternParam, kMaxPatternParams> params;
};

const PatternInfo& patternInfo(PatternKind kind);
std::optional<PatternKind> findPattern(std::string_view name);
Pattern defaultPattern(PatternKind kind);

// What a pattern says about one pixel.
struct PatternSample {
    // The pattern's marks: mortar, seams, cell edges, dots, stripes, blades, wave lines...
    bool ink = false;
    // 0..1. Random per region (one brick, cell, plank, dot...), or the noise value.
    float value = 0.0f;
};

// x and y wrap, so every pattern repeats every `size` pixels. Sizes and spacings that
// divide `size` (and brick/scale row counts that are even) tile seamlessly.
PatternSample samplePattern(const Pattern& pattern, int x, int y, int size, std::uint32_t seed);

}  // namespace engine
