#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>

#include "engine/gfx/texture_array.h"
#include "engine/ui/ui_batch.h"
#include "game/ui/forged_silhouette.h"
#include "game/ui/ui_style.h"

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


TEST_CASE("tooltips: up and left of the cursor's tip, flipped where the screen ends, on the UI grid") {
    const rpg::ui::Canvas canvas{3, 1600, 900};
    const float u = 3.0f, gap = u * rpg::ui::kTooltipGap;
    const float w = 120.0f * u, h = 50.0f * u;
    // In the middle: its bottom-right corner just up and left of the tip.
    engine::UiRect r = rpg::ui::tooltipRect(canvas, {800.0f, 450.0f}, w, h);
    CHECK(r.right() <= 800.0f - gap);
    CHECK(r.right() > 800.0f - gap - u);
    CHECK(r.bottom() <= 450.0f - gap);
    CHECK(r.bottom() > 450.0f - gap - u);
    CHECK(r.w == w);
    CHECK(r.h == h);
    // It follows the mouse, snapped to whole UI pixels.
    r = rpg::ui::tooltipRect(canvas, {801.4f, 452.2f}, w, h);
    CHECK(std::fmod(r.x, u) == doctest::Approx(0.0f));
    CHECK(std::fmod(r.y, u) == doctest::Approx(0.0f));
    CHECK(r.right() <= 801.4f - gap);
    CHECK(r.right() > 801.4f - gap - u);
    // Near the left edge: to the right of the tip, still above it (the arrow hangs below).
    r = rpg::ui::tooltipRect(canvas, {100.0f, 450.0f}, w, h);
    CHECK(r.x >= 100.0f + gap);
    CHECK(r.x < 100.0f + gap + u);
    CHECK(r.bottom() <= 450.0f - gap);
    // Near the top: below the tip, still to the left (clear of the arrow).
    r = rpg::ui::tooltipRect(canvas, {800.0f, 60.0f}, w, h);
    CHECK(r.y >= 60.0f + gap);
    CHECK(r.right() <= 800.0f - gap);
    // In the top-left corner: down and right, under the arrow.
    const float arrowH = static_cast<float>(rpg::ui::cursorScale(canvas) * rpg::ui::kCursorArtHeight);
    r = rpg::ui::tooltipRect(canvas, {30.0f, 30.0f}, w, h);
    CHECK(r.y >= 30.0f + arrowH);
    CHECK(r.x >= 30.0f);
    // Bigger than the screen allows: kept on it.
    r = rpg::ui::tooltipRect(canvas, {1590.0f, 890.0f}, 1500.0f, 850.0f);
    CHECK(r.x >= 0.0f);
    CHECK(r.y >= 0.0f);
    CHECK(r.right() <= 1600.0f);
    CHECK(r.bottom() <= 900.0f);
    CHECK(rpg::ui::cursorScale(canvas) == 2);
    CHECK(rpg::ui::cursorScale({5, 2560, 1440}) == 4);
}

TEST_CASE("forged silhouettes: a cell per forge cell, cropped to the rows the piece covers") {
    using rpg::ui::Silhouette;
    CHECK(rpg::ui::silhouetteOf(rpg::ForgedShape{}).empty());
    // A bar 4 cells thick, 20 columns long, beveled along its second half.
    rpg::ForgedShape bar;
    bar.length = 20;
    bar.thick.fill(64);
    bar.center.fill(112);
    for (int k = rpg::kShapeColumns / 2; k < rpg::kShapeColumns; ++k) bar.edge[static_cast<std::size_t>(k)] = 255;
    const Silhouette s = rpg::ui::silhouetteOf(bar);
    CHECK(s.width == 20);
    CHECK(s.height == 4);
    CHECK(s.at(0, 0) == Silhouette::Lit);     // its top row, lit
    CHECK(s.at(0, 1) == Silhouette::Metal);
    CHECK(s.at(0, 3) == Silhouette::Shade);   // its bottom row, shaded
    CHECK(s.at(19, 0) == Silhouette::Glint);  // a beveled edge glints
    CHECK(s.at(19, 3) == Silhouette::Glint);
    CHECK(s.at(20, 0) == Silhouette::Empty);  // outside
    CHECK(s.at(-1, 0) == Silhouette::Empty);
    // A bend shows: the far end lower, the box taller.
    rpg::ForgedShape bent = bar;
    for (int k = 18; k < rpg::kShapeColumns; ++k) bent.center[static_cast<std::size_t>(k)] = 112 + 48;
    const Silhouette b = rpg::ui::silhouetteOf(bent);
    CHECK(b.height == 7);
    CHECK(b.at(0, 0) != Silhouette::Empty);
    CHECK(b.at(19, 0) == Silhouette::Empty);
    CHECK(b.at(19, 6) != Silhouette::Empty);
    // Its box: the piece at two UI pixels a cell, two pixels of room and a border around.
    const engine::Vec2 box = rpg::ui::silhouetteBox({3, 1600, 900}, s);
    CHECK(box.x == doctest::Approx(3.0f * (2 * 20 + 6)));
    CHECK(box.y == doctest::Approx(3.0f * (2 * 4 + 6)));
    CHECK(rpg::ui::metalTones("metal_gold").body == rpg::Pal::Yellow);
    CHECK(rpg::ui::metalTones("anything").body == rpg::Pal::Stone);
}
