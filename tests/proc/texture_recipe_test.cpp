#include <doctest/doctest.h>

#include "engine/proc/texture_recipe.h"

using namespace engine;
using When = PaintRule::When;

namespace {

constexpr Rgb8 kA{10, 0, 0}, kB{20, 0, 0}, kC{30, 0, 0};

bool same(Rgba8 pixel, Rgb8 color) {
    return pixel.r == color.r && pixel.g == color.g && pixel.b == color.b && pixel.a == 255;
}

TextureRecipe brickRecipe() {
    TextureRecipe r;
    r.name = "test";
    r.palette = {kA, kB, kC};
    RecipeLayer fill;
    fill.pattern = defaultPattern(PatternKind::Solid);
    fill.rules = {{When::All, 0.0f, 0}};
    RecipeLayer bricks;
    bricks.pattern = defaultPattern(PatternKind::Bricks);
    bricks.rules = {{When::Below, 0.5f, 1}, {When::Ink, 0.0f, 2}};
    r.layers = {fill, bricks};
    return r;
}

}  // namespace

TEST_CASE("bake: deterministic for the same seed, and different for another seed") {
    const TextureRecipe r = brickRecipe();
    CHECK(bakeTexture(r, 32, 7).size() == 32u * 32u);
    const auto a = bakeTexture(r, 32, 7);
    const auto b = bakeTexture(r, 32, 7);
    const auto c = bakeTexture(r, 32, 8);
    bool identical = true, differs = false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        identical = identical && a[i].r == b[i].r;
        differs = differs || a[i].r != c[i].r;
    }
    CHECK(identical);
    CHECK(differs);
}

TEST_CASE("bake: later rules and layers paint over earlier ones") {
    const auto pixels = bakeTexture(brickRecipe(), 32, 7);
    // (0, 0) is mortar: the ink rule comes last, so slot 2 wins over value rules.
    CHECK(same(pixels[0], kC));
    // Brick faces are slot 0 or 1 depending on their value, never the ink color.
    const Rgba8 face = pixels[2 * 32 + 3];
    CHECK((same(face, kA) || same(face, kB)));
}

TEST_CASE("bake: a slot past the end of the palette uses its last color") {
    TextureRecipe r;
    r.palette = {kA, kB};
    RecipeLayer layer;
    layer.pattern = defaultPattern(PatternKind::Solid);
    layer.rules = {{When::All, 0.0f, 5}};
    r.layers = {layer};
    const auto pixels = bakeTexture(r, 8, 0);
    CHECK(same(pixels[0], kB));
    CHECK(same(pixels[63], kB));
}
