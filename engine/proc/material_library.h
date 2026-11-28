#pragma once

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "engine/gfx/color.h"
#include "engine/proc/texture_recipe.h"

namespace engine {

struct NamedPalette {
    std::string name;
    std::vector<std::string> colorNames;
    std::vector<Rgb8> colors;
};

// Everything in a materials file: tile size, named palettes and material recipes.
struct MaterialLibrary {
    int tileSize = 32;
    std::vector<NamedPalette> palettes;
    std::vector<TextureRecipe> materials;
};

// Turns a color name (as written in the file) into a color. The game supplies this,
// so the engine doesn't know the game's palette.
using ColorResolver = std::function<std::optional<Rgb8>(std::string_view name)>;

// Parses the materials text format (documented at the top of data/materials.txt).
// Each bad line adds one message to `errors` ("line 12: ..."), and the result is false
// if there were any. On failure, `out` is incomplete and shouldn't be used.
bool parseMaterialLibrary(std::string_view text, const ColorResolver& resolveColor, MaterialLibrary& out,
                          std::vector<std::string>& errors);

// "w=8 h=4 mortar=1": a pattern's parameters as written in the file, for display.
std::string describePattern(const Pattern& pattern);

}  // namespace engine
