#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>

#include "engine/gfx/texture_array.h"
#include "engine/ui/ui_batch.h"

using namespace engine;

namespace {

constexpr Rgba8 kWhite{255, 255, 255, 255};
constexpr Rgba8 kBlack{0, 0, 0, 255};

// Texture arrays are only used as identities here: nothing is uploaded, so no GL calls.
struct Textures {
    TextureArray glyphs;
    TextureArray icons;
    TextureArray other;
};

}  // namespace

TEST_CASE("ui: the scale is the largest whole number that fits the design area") {
    CHECK(uiScaleToFit(1600, 900, 400, 240) == 3);
    CHECK(uiScaleToFit(1920, 1080, 400, 240) == 4);
    CHECK(uiScaleToFit(2560, 1440, 400, 240) == 6);
    CHECK(uiScaleToFit(3840, 2160, 400, 240) == 9);  // high density: same look, more pixels
    CHECK(uiScaleToFit(1280, 720, 400, 240) == 3);
    CHECK(uiScaleToFit(800, 600, 400, 240) == 2);
    CHECK(uiScaleToFit(300, 200, 400, 240) == 1);    // never below 1
    CHECK(uiScaleToFit(1600, 900, 0, 0) == 1);
}

TEST_CASE("ui: rects contain their own area only") {
    const UiRect r{10, 20, 30, 40};
    CHECK(r.contains(10, 20));
    CHECK(r.contains(39.9f, 59.9f));
    CHECK_FALSE(r.contains(40, 30));
    CHECK_FALSE(r.contains(9.9f, 30));
    const UiRect in = r.inset(2);
    CHECK(in.x == 12);
    CHECK(in.w == 26);
    CHECK(in.bottom() == 58);
}

TEST_CASE("ui: quads keep their order and share a draw until the texture changes") {
    Textures t;
    UiBatch batch;
    batch.setFont(&builtinFont(), &t.glyphs, 16);

    batch.rect({0, 0, 10, 10}, kWhite);
    REQUIRE(batch.draws().size() == 1);
    CHECK(batch.draws()[0].texture == nullptr);
    CHECK(batch.vertices().size() == 4);
    CHECK(batch.indices().size() == 6);

    batch.image(&t.icons, 3, {0, 0, 16, 16});  // a flat-only draw adopts the first texture
    REQUIRE(batch.draws().size() == 1);
    CHECK(batch.draws()[0].texture == &t.icons);

    batch.rect({0, 0, 5, 5}, kBlack);  // flat quads join whatever draw is current
    batch.image(&t.icons, 4, {0, 0, 16, 16});
    REQUIRE(batch.draws().size() == 1);
    CHECK(batch.draws()[0].indexCount == 4 * 6);

    batch.image(&t.other, 0, {0, 0, 16, 16});  // a different texture starts a new draw
    REQUIRE(batch.draws().size() == 2);
    CHECK(batch.draws()[1].texture == &t.other);
    CHECK(batch.draws()[1].firstIndex == 4 * 6);
    CHECK(batch.draws()[1].indexCount == 6);

    // Indices point at each quad's own four vertices.
    for (std::size_t q = 0; q < batch.quadCount(); ++q) {
        for (std::size_t k = 0; k < 6; ++k) {
            const std::uint32_t index = batch.indices()[q * 6 + k];
            CHECK(index >= q * 4);
            CHECK(index < q * 4 + 4);
        }
    }

    batch.clear();
    CHECK(batch.vertices().empty());
    CHECK(batch.draws().empty());
}

TEST_CASE("ui: images carry their layer, rect, uv and tint") {
    Textures t;
    UiBatch batch;
    batch.image(&t.icons, 7, {10, 20, 32, 48}, {255, 255, 255, 128}, {0.0f, 0.0f, 0.5f, 0.25f});
    REQUIRE(batch.vertices().size() == 4);
    const UiVertex& topLeft = batch.vertices()[0];
    const UiVertex& bottomRight = batch.vertices()[2];
    CHECK(topLeft.position.x == 10);
    CHECK(topLeft.position.y == 20);
    CHECK(bottomRight.position.x == 42);
    CHECK(bottomRight.position.y == 68);
    CHECK(bottomRight.uv.x == doctest::Approx(0.5f));
    CHECK(bottomRight.uv.y == doctest::Approx(0.25f));
    CHECK(topLeft.layer == 7.0f);
    CHECK(topLeft.color.a == 128);

    batch.clear();
    batch.rect({0, 0, 10, 10}, kWhite);
    CHECK(batch.vertices()[0].layer < 0.0f);  // flat colors have no layer
}

TEST_CASE("ui: empty or invisible quads are skipped") {
    UiBatch batch;
    batch.rect({0, 0, 0, 10}, kWhite);
    batch.rect({0, 0, 10, -1}, kWhite);
    batch.rect({0, 0, 10, 10}, {255, 255, 255, 0});
    CHECK(batch.quadCount() == 0);
    CHECK(batch.draws().empty());
}

TEST_CASE("ui: panels are a fill plus four border edges inside the rect") {
    UiBatch batch;
    batch.panel({0, 0, 100, 50}, kWhite, kBlack, 3);
    CHECK(batch.quadCount() == 5);
    float minX = 1e9f, maxX = -1e9f, minY = 1e9f, maxY = -1e9f;
    for (const UiVertex& v : batch.vertices()) {
        minX = std::min(minX, v.position.x), maxX = std::max(maxX, v.position.x);
        minY = std::min(minY, v.position.y), maxY = std::max(maxY, v.position.y);
    }
    CHECK(minX == 0);
    CHECK(maxX == 100);
    CHECK(minY == 0);
    CHECK(maxY == 50);
}

TEST_CASE("ui: text makes one glyph quad per visible character, at whole pixels") {
    Textures t;
    UiBatch batch;
    batch.setFont(&builtinFont(), &t.glyphs, 16);
    const BitmapFont& font = builtinFont();
    const float width = batch.text(10.4f, 20.6f, "Hi there", 3, kBlack);
    CHECK(width == doctest::Approx(3.0f * static_cast<float>(lineWidth(font, "Hi there"))));
    CHECK(batch.quadCount() == 7);  // the space draws nothing
    REQUIRE(batch.draws().size() == 1);
    CHECK(batch.draws()[0].texture == &t.glyphs);

    // The first glyph starts at the rounded position and is as big as the glyph at 3x.
    const UiVertex& a = batch.vertices()[0];
    const UiVertex& c = batch.vertices()[2];
    CHECK(a.position.x == 10.0f);
    CHECK(a.position.y == 21.0f);
    CHECK(c.position.x - a.position.x == 3.0f * static_cast<float>(font.width('H')));
    CHECK(c.position.y - a.position.y == 3.0f * static_cast<float>(font.height));
    CHECK(a.layer == static_cast<float>(BitmapFont::glyphIndex('H')));
    // Its uv covers just the glyph's corner of the 16 px layer.
    CHECK(c.uv.x == doctest::Approx(static_cast<float>(font.width('H')) / 16.0f));
    CHECK(c.uv.y == doctest::Approx(static_cast<float>(font.height) / 16.0f));

    // Glyphs advance by width + spacing, scaled.
    const UiVertex& i = batch.vertices()[4];
    CHECK(i.position.x == 10.0f + 3.0f * static_cast<float>(font.width('H') + font.spacing));

    CHECK(batch.textWidth("Hi there", 2) == 2.0f * static_cast<float>(lineWidth(font, "Hi there")));
    CHECK(batch.textHeight("a\nb", 2) == 2.0f * static_cast<float>(font.lineHeight + font.height));
}

TEST_CASE("ui: new lines go back to the left edge, one line height down") {
    Textures t;
    UiBatch batch;
    batch.setFont(&builtinFont(), &t.glyphs, 16);
    batch.text(5, 5, "A\nB", 2, kBlack);
    REQUIRE(batch.quadCount() == 2);
    CHECK(batch.vertices()[4].position.x == 5.0f);
    CHECK(batch.vertices()[4].position.y == 5.0f + 2.0f * static_cast<float>(builtinFont().lineHeight));
}

TEST_CASE("ui: outlined text draws the outline in 8 directions under the text") {
    Textures t;
    UiBatch batch;
    batch.setFont(&builtinFont(), &t.glyphs, 16);
    batch.textOutlined(100, 100, "ok", 2, kWhite, kBlack);
    CHECK(batch.quadCount() == 9 * 2);
    // The last two quads are the text itself, on top.
    const UiVertex& last = batch.vertices()[batch.vertices().size() - 4];
    CHECK(last.color.r == 255);
    CHECK(batch.vertices()[0].color.r == 0);
    CHECK(batch.draws().size() == 1);
}
