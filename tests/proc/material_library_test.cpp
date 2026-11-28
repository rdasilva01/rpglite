#include <doctest/doctest.h>

#include <string>
#include <vector>

#include "engine/proc/material_library.h"

using namespace engine;

namespace {

std::optional<Rgb8> testColors(std::string_view name) {
    if (name == "Red") return Rgb8{255, 0, 0};
    if (name == "Green") return Rgb8{0, 255, 0};
    if (name == "Black") return Rgb8{0, 0, 0};
    return std::nullopt;
}

struct Parsed {
    bool ok;
    MaterialLibrary library;
    std::vector<std::string> errors;
};

Parsed parse(const char* text) {
    Parsed p;
    p.ok = parseMaterialLibrary(text, testColors, p.library, p.errors);
    return p;
}

}  // namespace

TEST_CASE("parser: reads size, palettes, materials, params and rules") {
    const Parsed p = parse(R"(
# comment
size 16
palette warm Red Green Black   # trailing comment
material wall warm
  fill 0
  bricks w=4 h=2 mortar=1 seed=3 | v<0.25:1 v>0.8:1 ink:2
  stripes dir=/ period=4 | gap:0
)");
    for (const auto& e : p.errors) MESSAGE(e);
    REQUIRE(p.ok);
    CHECK(p.library.tileSize == 16);
    REQUIRE(p.library.palettes.size() == 1);
    CHECK(p.library.palettes[0].colors.size() == 3);
    REQUIRE(p.library.materials.size() == 1);

    const TextureRecipe& wall = p.library.materials[0];
    CHECK(wall.name == "wall");
    CHECK(wall.paletteName == "warm");
    REQUIRE(wall.layers.size() == 3);
    CHECK(wall.layers[0].pattern.kind == PatternKind::Solid);

    const RecipeLayer& bricks = wall.layers[1];
    CHECK(bricks.pattern.kind == PatternKind::Bricks);
    CHECK(bricks.pattern.params[0] == 4.0f);
    CHECK(bricks.pattern.params[1] == 2.0f);
    CHECK(bricks.pattern.seed == 3u);
    REQUIRE(bricks.rules.size() == 3);
    CHECK(bricks.rules[0].when == PaintRule::When::Below);
    CHECK(bricks.rules[0].threshold == doctest::Approx(0.25f));
    CHECK(bricks.rules[1].when == PaintRule::When::Above);
    CHECK(bricks.rules[2].when == PaintRule::When::Ink);
    CHECK(bricks.rules[2].slot == 2);

    const RecipeLayer& stripes = wall.layers[2];
    CHECK(stripes.pattern.params[2] == static_cast<float>(PatternDir::Slash));
    CHECK(stripes.pattern.params[1] == 2.0f);  // width keeps its default
}

TEST_CASE("parser: reports each bad line with its line number") {
    const Parsed p = parse(
        "palette p Red Purple\n"         // 1: unknown color
        "palette q Red Black\n"          // 2
        "material m q\n"                 // 3
        "  brikcs | ink:1\n"             // 4: unknown pattern
        "  bricks size=3 | ink:1\n"      // 5: unknown parameter
        "  dots | ink:9\n"               // 6: slot out of range
        "  cells count=4\n"              // 7: missing rules
        "  noise | v=0.5:1\n"            // 8: bad rule
        "material n missing\n");         // 9: unknown palette
    CHECK_FALSE(p.ok);
    REQUIRE(p.errors.size() == 7);
    CHECK(p.errors[0].rfind("line 1:", 0) == 0);
    CHECK(p.errors[1].rfind("line 4:", 0) == 0);
    CHECK(p.errors[2].rfind("line 5:", 0) == 0);
    CHECK(p.errors[3].rfind("line 6:", 0) == 0);
    CHECK(p.errors[4].rfind("line 7:", 0) == 0);
    CHECK(p.errors[5].rfind("line 8:", 0) == 0);
    CHECK(p.errors[6].rfind("line 9:", 0) == 0);
}

TEST_CASE("parser: layer lines need a material") {
    const Parsed p = parse("bricks | ink:0\n");
    CHECK_FALSE(p.ok);
    REQUIRE(p.errors.size() == 1);
}

TEST_CASE("describePattern shows every parameter with its value") {
    Pattern p = defaultPattern(PatternKind::Stripes);
    p.params[2] = static_cast<float>(PatternDir::Backslash);
    CHECK(describePattern(p) == "stripes period=8 width=2 dir=\\");
}
