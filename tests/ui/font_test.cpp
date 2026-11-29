#include <doctest/doctest.h>

#include <string>
#include <vector>

#include "engine/ui/font.h"

using namespace engine;

TEST_CASE("font: every printable character has a glyph that fits its width") {
    const BitmapFont& font = builtinFont();
    for (int c = BitmapFont::kFirstChar; c <= BitmapFont::kLastChar; ++c) {
        const char ch = static_cast<char>(c);
        const int width = font.width(ch);
        CHECK(width >= 1);
        CHECK(width <= BitmapFont::kMaxWidth);
        bool inked = c == ' ';
        for (int y = 0; y < BitmapFont::kMaxRows; ++y) {
            for (int x = 0; x < BitmapFont::kMaxWidth; ++x) {
                if (!font.pixel(ch, x, y)) continue;
                inked = true;
                REQUIRE(x < width);         // nothing past the advance
                REQUIRE(y < font.height);   // nothing below the descenders
            }
        }
        CHECK(inked);
    }
    CHECK(font.width(' ') == 3);
    CHECK(font.width('i') == 1);   // proportional
    CHECK(font.width('M') == 5);
    // Glyphs are trimmed to their ink: the leftmost column is always used.
    for (const char c : std::string("AiW!.,")) {
        bool left = false;
        for (int y = 0; y < font.height; ++y) left = left || font.pixel(c, 0, y);
        CHECK(left);
    }
}

TEST_CASE("font: unknown characters draw as '?', and descenders sit below the baseline") {
    const BitmapFont& font = builtinFont();
    CHECK(BitmapFont::glyphIndex('\t') == BitmapFont::glyphIndex('?'));
    CHECK(BitmapFont::glyphIndex('\xff') == BitmapFont::glyphIndex('?'));
    CHECK(BitmapFont::glyphIndex('A') == 'A' - BitmapFont::kFirstChar);
    const auto lowestRow = [&](char c) {
        int lowest = -1;
        for (int y = 0; y < font.height; ++y) {
            for (int x = 0; x < BitmapFont::kMaxWidth; ++x) {
                if (font.pixel(c, x, y)) lowest = y;
            }
        }
        return lowest;
    };
    CHECK(lowestRow('A') == font.ascent - 1);  // capitals end on the baseline
    CHECK(lowestRow('a') == font.ascent - 1);
    CHECK(lowestRow('g') > font.ascent - 1);   // descenders
    CHECK(lowestRow('y') > font.ascent - 1);
}

TEST_CASE("font: small digits replace 0-9 only, and are narrower") {
    const std::string small = smallDigits("x12 / 30");
    REQUIRE(small.size() == 8);
    CHECK(small[0] == 'x');
    CHECK(small[1] == static_cast<char>(static_cast<unsigned char>(kSmallDigitZero) + 1));
    CHECK(small[2] == static_cast<char>(static_cast<unsigned char>(kSmallDigitZero) + 2));
    CHECK(small[4] == '/');
    const BitmapFont& font = builtinFont();
    for (int d = 0; d < 10; ++d) {
        const char c = static_cast<char>(static_cast<unsigned char>(kSmallDigitZero) + d);
        CHECK(font.width(c) <= 3);
        bool inked = false;
        for (int y = 0; y < font.height; ++y) {
            for (int x = 0; x < 3; ++x) inked = inked || font.pixel(c, x, y);
        }
        CHECK(inked);
    }
}

TEST_CASE("font: line width adds glyph widths and the spacing between them") {
    const BitmapFont& font = builtinFont();
    CHECK(lineWidth(font, "") == 0);
    CHECK(lineWidth(font, "A") == 5);
    CHECK(lineWidth(font, "AA") == 5 + font.spacing + 5);
    CHECK(lineWidth(font, "A i") == 5 + 1 + 3 + 1 + 1);
}

TEST_CASE("font: measureText handles several lines") {
    const BitmapFont& font = builtinFont();
    CHECK(measureText(font, "").width == 0);
    CHECK(measureText(font, "").height == 0);
    const TextSize one = measureText(font, "Hello");
    CHECK(one.width == lineWidth(font, "Hello"));
    CHECK(one.height == font.height);
    const TextSize two = measureText(font, "Hi\nHello");
    CHECK(two.width == lineWidth(font, "Hello"));
    CHECK(two.height == font.lineHeight + font.height);
}

TEST_CASE("font: wrapText breaks at spaces, keeps every word, and respects the width") {
    const BitmapFont& font = builtinFont();
    const std::string text = "A sturdy stick. The start of many things.";
    const int maxWidth = 60;
    const std::vector<std::string> lines = wrapText(font, text, maxWidth);
    REQUIRE(lines.size() > 1);
    std::string joined;
    for (const std::string& line : lines) {
        CHECK(lineWidth(font, line) <= maxWidth);
        CHECK(!line.empty());
        joined += (joined.empty() ? "" : " ") + line;
    }
    CHECK(joined == text);

    // Lines are as full as they can be: the next word wouldn't have fit.
    for (std::size_t i = 0; i + 1 < lines.size(); ++i) {
        const std::string next = lines[i + 1].substr(0, lines[i + 1].find(' '));
        CHECK(lineWidth(font, lines[i] + " " + next) > maxWidth);
    }

    // A word longer than the width gets its own line; '\n' always breaks.
    const std::vector<std::string> longWord = wrapText(font, "a extraordinarily b", 20);
    CHECK(longWord == std::vector<std::string>{"a", "extraordinarily", "b"});
    CHECK(wrapText(font, "one\ntwo", 500) == std::vector<std::string>{"one", "two"});
    CHECK(wrapText(font, "", 100) == std::vector<std::string>{""});
}

TEST_CASE("font: baked glyph layers are white where the font has ink, clear elsewhere") {
    const BitmapFont& font = builtinFont();
    constexpr int kTile = 16;
    const std::vector<Rgba8> pixels = bakeGlyphs(font, kTile);
    REQUIRE(pixels.size() == static_cast<std::size_t>(kTile * kTile * BitmapFont::kGlyphCount));
    const int layer = BitmapFont::glyphIndex('R');
    for (int y = 0; y < kTile; ++y) {
        for (int x = 0; x < kTile; ++x) {
            const Rgba8 p = pixels[static_cast<std::size_t>(layer * kTile * kTile + y * kTile + x)];
            CHECK(p.r == 255);
            CHECK(p.a == (font.pixel('R', x, y) ? 255 : 0));
        }
    }
}
