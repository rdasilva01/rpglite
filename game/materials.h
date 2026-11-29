#pragma once

#include <functional>
#include <string>
#include <string_view>

#include "engine/gfx/texture_array.h"
#include "engine/proc/material_library.h"

namespace rpg {

// Texture-array layer of a material by name, -1 if there's none (Materials::layerOf in
// the game; tests pass a stub). Missing materials fall back to flat palette colors.
using MaterialLookup = std::function<int(std::string_view name)>;

// The game's materials, parsed from data/materials.txt and baked into two texture
// arrays:
//   textures()  one layer per material, used by the world
//   previews()  every pattern (default parameters) on every palette, for the Patterns gallery
class Materials {
public:
    // Loads the file and bakes both arrays. On any error it logs every problem, keeps
    // the previously loaded materials and returns false.
    bool load(const std::string& path);

    int layerOf(std::string_view materialName) const;  // -1 if there's no such material

    const engine::MaterialLibrary& library() const { return library_; }
    const engine::TextureArray& textures() const { return textures_; }
    const engine::TextureArray& previews() const { return previews_; }

    static int previewLayer(int paletteIndex, int patternIndex) {
        return paletteIndex * engine::kPatternKindCount + patternIndex;
    }
    // Recipe for one preview tile: base fill, value < 0.33 on shade, value > 0.67 on
    // highlight, and ink on slot 3.
    static engine::TextureRecipe previewRecipe(const engine::NamedPalette& palette, engine::PatternKind kind);

private:
    engine::MaterialLibrary library_;
    engine::TextureArray textures_;
    engine::TextureArray previews_;
};

}  // namespace rpg
