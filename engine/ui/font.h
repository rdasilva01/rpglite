#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "engine/gfx/color.h"

namespace engine {

// A one-bit pixel font with proportional widths, for printable ASCII (32..126), a heart
// at 127 (kHeartChar), small 3x5 digits at 128..137 (smallDigits()) for item counts, and
// HUD icons at 138.. (kStaminaChar, kManaChar).
// Glyphs are up to 8 pixels wide and `height` rows tall:
// `ascent` rows from the top down to and including the baseline row, then the
// descenders of g, j, p, q, y. Draw it at whole-number scales so it stays crisp.
// Characters outside the range show as '?'.
struct BitmapFont {
    static constexpr int kFirstChar = 32;
    static constexpr int kLastChar = 139;
    static constexpr int kGlyphCount = kLastChar - kFirstChar + 1;
    static constexpr int kMaxRows = 12;
    static constexpr int kMaxWidth = 8;

    int height = 9;       // rows of every glyph: ascent + descent
    int ascent = 7;       // capital height; the baseline is row ascent - 1
    int lineHeight = 11;  // baseline to baseline
    int spacing = 1;      // empty columns between neighboring glyphs
    std::array<std::uint8_t, kGlyphCount> widths{};
    // rows[glyph][y]: bit x set = pixel at column x (bit 0 is the leftmost column).
    std::array<std::array<std::uint8_t, kMaxRows>, kGlyphCount> rows{};

    // Index into widths/rows (and the glyph texture's layers). Unknown characters map to '?'.
    static int glyphIndex(char c);
    int width(char c) const { return widths[static_cast<std::size_t>(glyphIndex(c))]; }
    bool pixel(char c, int x, int y) const;
};

inline constexpr char kHeartChar = '\x7f';
inline constexpr char kSmallDigitZero = '\x80';  // '\x80' + d is the small digit d
inline constexpr char kStaminaChar = '\x8a';     // a lightning bolt (HUD)
inline constexpr char kManaChar = '\x8b';        // a four-pointed star (HUD)

// The text with every 0-9 swapped for its small 3x5 digit.
std::string smallDigits(std::string_view text);

// The built-in font: 5x7 capitals and digits, lowercase with descenders, a few narrow
// glyphs (i, l, punctuation).
const BitmapFont& builtinFont();

// Width of one line in font pixels: glyph widths plus `spacing` between neighbors.
// '\n' is not special here; see measureText.
int lineWidth(const BitmapFont& font, std::string_view line);

struct TextSize {
    int width = 0;
    int height = 0;
};
// Size of a block of '\n'-separated lines in font pixels: the widest line, and
// (lines - 1) * lineHeight + height. Empty text is 0 x 0.
TextSize measureText(const BitmapFont& font, std::string_view text);

// Breaks text into lines no wider than maxWidth font pixels, at spaces and at '\n'.
// A single word wider than maxWidth gets a line of its own (and overflows it).
std::vector<std::string> wrapText(const BitmapFont& font, std::string_view text, int maxWidth);

// Glyph images for a texture array: one tile x tile layer per glyph in glyphIndex order,
// the glyph in white at the top-left, transparent elsewhere. tile >= max(kMaxWidth, height).
std::vector<Rgba8> bakeGlyphs(const BitmapFont& font, int tile);

}  // namespace engine
