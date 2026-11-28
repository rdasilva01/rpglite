#include "engine/proc/texture_recipe.h"

#include <algorithm>

namespace engine {

bool PaintRule::matches(const PatternSample& sample) const {
    switch (when) {
        case When::All: return true;
        case When::Ink: return sample.ink;
        case When::Gap: return !sample.ink;
        case When::Below: return sample.value < threshold;
        case When::Above: return sample.value > threshold;
    }
    return false;
}

void bakeTexture(const TextureRecipe& recipe, int size, std::uint32_t seed, Rgba8* out) {
    std::vector<std::uint8_t> slots(static_cast<std::size_t>(size) * static_cast<std::size_t>(size), 0);
    for (const RecipeLayer& layer : recipe.layers) {
        for (int y = 0; y < size; ++y) {
            for (int x = 0; x < size; ++x) {
                const PatternSample sample = samplePattern(layer.pattern, x, y, size, seed);
                std::uint8_t& slot = slots[static_cast<std::size_t>(y * size + x)];
                for (const PaintRule& rule : layer.rules) {
                    if (rule.matches(sample)) {
                        slot = rule.slot;
                    }
                }
            }
        }
    }

    const std::size_t paletteSize = recipe.palette.size();
    for (std::size_t i = 0; i < slots.size(); ++i) {
        out[i] = paletteSize == 0 ? Rgba8{} : toRgba8(recipe.palette[std::min<std::size_t>(slots[i], paletteSize - 1)]);
    }
}

std::vector<Rgba8> bakeTexture(const TextureRecipe& recipe, int size, std::uint32_t seed) {
    std::vector<Rgba8> pixels(static_cast<std::size_t>(size) * static_cast<std::size_t>(size));
    bakeTexture(recipe, size, seed, pixels.data());
    return pixels;
}

}  // namespace engine
