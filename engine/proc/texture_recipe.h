#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "engine/gfx/color.h"
#include "engine/proc/pattern.h"

namespace engine {

// Paints a palette slot on the pixels where a pattern sample matches.
struct PaintRule {
    enum class When : std::uint8_t {
        All,    // every pixel
        Ink,    // the pattern's marks
        Gap,    // everything that isn't ink
        Below,  // value < threshold
        Above,  // value > threshold
    };
    When when = When::All;
    float threshold = 0.0f;
    std::uint8_t slot = 0;

    bool matches(const PatternSample& sample) const;
};

struct RecipeLayer {
    Pattern pattern;
    std::vector<PaintRule> rules;  // applied in order; later rules overwrite earlier ones
};

// A texture recipe: palette slots plus pattern layers. Layers apply in order, so later
// layers paint over earlier ones. Pixels start on slot 0.
struct TextureRecipe {
    std::string name;
    std::string paletteName;
    std::vector<Rgb8> palette;  // slot -> color
    std::vector<RecipeLayer> layers;
};

// Bakes size*size pixels into `out`, row 0 at the top. A slot past the end of the
// palette uses its last color. The same recipe, size and seed always give the same pixels.
void bakeTexture(const TextureRecipe& recipe, int size, std::uint32_t seed, Rgba8* out);
std::vector<Rgba8> bakeTexture(const TextureRecipe& recipe, int size, std::uint32_t seed);

}  // namespace engine
