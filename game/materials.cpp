#include "game/materials.h"

#include <optional>
#include <vector>

#include "engine/core/file.h"
#include "engine/core/log.h"
#include "engine/math/hash.h"
#include "engine/platform/time.h"
#include "engine/proc/texture_recipe.h"
#include "game/palette.h"

namespace rpg {
namespace {

// Previews share one seed, so a pattern looks the same on every palette.
constexpr std::uint32_t kPreviewSeed = 0x9e11a5edU;

}  // namespace

engine::TextureRecipe Materials::previewRecipe(const engine::NamedPalette& palette, engine::PatternKind kind) {
    using When = engine::PaintRule::When;
    engine::TextureRecipe recipe;
    recipe.name = palette.name;
    recipe.paletteName = palette.name;
    recipe.palette = palette.colors;

    engine::RecipeLayer layer;
    layer.pattern = engine::defaultPattern(kind);
    layer.rules.push_back({When::All, 0.0f, 0});
    if (kind != engine::PatternKind::Solid) {
        layer.rules.push_back({When::Below, 0.33f, 1});
        layer.rules.push_back({When::Above, 0.67f, 2});
        layer.rules.push_back({When::Ink, 0.0f, 3});
    }
    recipe.layers.push_back(std::move(layer));
    return recipe;
}

bool Materials::load(const std::string& path) {
    const std::optional<std::string> text = engine::readTextFile(path);
    if (!text) {
        return false;
    }

    engine::MaterialLibrary library;
    std::vector<std::string> errors;
    const auto resolve = [](std::string_view name) { return findColor(name); };
    if (!engine::parseMaterialLibrary(*text, resolve, library, errors)) {
        for (const std::string& error : errors) {
            engine::logError("%s %s", path.c_str(), error.c_str());
        }
        engine::logError("materials not reloaded: fix the errors above and press F5");
        return false;
    }
    if (library.materials.empty() || library.palettes.empty()) {
        engine::logError("%s defines no materials or no palettes", path.c_str());
        return false;
    }

    const std::uint64_t startNs = engine::nowNs();
    const int size = library.tileSize;
    const std::size_t tilePixels = static_cast<std::size_t>(size) * static_cast<std::size_t>(size);

    std::vector<engine::Rgba8> pixels(tilePixels * library.materials.size());
    for (std::size_t i = 0; i < library.materials.size(); ++i) {
        const engine::TextureRecipe& recipe = library.materials[i];
        engine::bakeTexture(recipe, size, engine::hashString(recipe.name), pixels.data() + i * tilePixels);
    }
    textures_.upload(size, static_cast<int>(library.materials.size()), pixels.data());

    const int previewCount = static_cast<int>(library.palettes.size()) * engine::kPatternKindCount;
    pixels.assign(tilePixels * static_cast<std::size_t>(previewCount), engine::Rgba8{});
    for (std::size_t p = 0; p < library.palettes.size(); ++p) {
        for (int k = 0; k < engine::kPatternKindCount; ++k) {
            const engine::TextureRecipe recipe = previewRecipe(library.palettes[p], static_cast<engine::PatternKind>(k));
            const auto layer = static_cast<std::size_t>(previewLayer(static_cast<int>(p), k));
            engine::bakeTexture(recipe, size, kPreviewSeed, pixels.data() + layer * tilePixels);
        }
    }
    previews_.upload(size, previewCount, pixels.data());

    engine::logInfo("materials: %d materials, %d palettes, %dpx tiles, baked in %.1f ms",
                    static_cast<int>(library.materials.size()), static_cast<int>(library.palettes.size()), size,
                    static_cast<double>(engine::nowNs() - startNs) * 1e-6);
    library_ = std::move(library);
    return true;
}

int Materials::layerOf(std::string_view materialName) const {
    for (std::size_t i = 0; i < library_.materials.size(); ++i) {
        if (library_.materials[i].name == materialName) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

}  // namespace rpg
