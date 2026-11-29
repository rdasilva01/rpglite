#include "engine/ui/font.h"

#include <algorithm>

namespace engine {
namespace {

// The built-in font, one glyph per line: rows top to bottom separated by '|', '#' = ink.
// Rows 0-6 are the capital height (row 6 is the baseline), rows 7-8 the descenders.
// Glyphs are trimmed to their inked columns, so narrow ones (i, l, punctuation) take
// less room. Space has a fixed width.
struct GlyphSource {
    char c;
    const char* rows;
};

constexpr GlyphSource kGlyphs[] = {
    {'!', "#|#|#|#|#|.|#"},
    {'"', "#.#|#.#"},
    {'#', ".#.#.|.#.#.|#####|.#.#.|#####|.#.#.|.#.#."},
    {'$', "..#..|.####|#.#..|.###.|..#.#|####.|..#.."},
    {'%', "##..#|##..#|...#.|..#..|.#...|#..##|#..##"},
    {'&', ".##..|#..#.|#.#..|.#...|#.#.#|#..#.|.##.#"},
    {'\'', "#|#"},
    {'(', "..#|.#.|#..|#..|#..|.#.|..#"},
    {')', "#..|.#.|..#|..#|..#|.#.|#.."},
    {'*', ".....|..#..|#.#.#|.###.|#.#.#|..#..|....."},
    {'+', ".....|..#..|..#..|#####|..#..|..#..|....."},
    {',', "..|..|..|..|..|.#|.#|#."},
    {'-', "....|....|....|####"},
    {'.', ".|.|.|.|.|.|#"},
    {'/', "....#|....#|...#.|..#..|.#...|#....|#...."},
    {'0', ".###.|#...#|#..##|#.#.#|##..#|#...#|.###."},
    {'1', "..#..|.##..|..#..|..#..|..#..|..#..|.###."},
    {'2', ".###.|#...#|....#|...#.|..#..|.#...|#####"},
    {'3', ".###.|#...#|....#|..##.|....#|#...#|.###."},
    {'4', "...#.|..##.|.#.#.|#..#.|#####|...#.|...#."},
    {'5', "#####|#....|####.|....#|....#|#...#|.###."},
    {'6', "..##.|.#...|#....|####.|#...#|#...#|.###."},
    {'7', "#####|....#|...#.|..#..|.#...|.#...|.#..."},
    {'8', ".###.|#...#|#...#|.###.|#...#|#...#|.###."},
    {'9', ".###.|#...#|#...#|.####|....#|...#.|.##.."},
    {':', ".|.|#|.|.|#|."},
    {';', "..|..|.#|..|..|.#|.#|#."},
    {'<', "...#|..#.|.#..|#...|.#..|..#.|...#"},
    {'=', "....|....|####|....|####"},
    {'>', "#...|.#..|..#.|...#|..#.|.#..|#..."},
    {'?', ".###.|#...#|....#|...#.|..#..|.....|..#.."},
    {'@', ".###.|#...#|#.###|#.#.#|#.###|#....|.###."},
    {'A', ".###.|#...#|#...#|#####|#...#|#...#|#...#"},
    {'B', "####.|#...#|#...#|####.|#...#|#...#|####."},
    {'C', ".###.|#...#|#....|#....|#....|#...#|.###."},
    {'D', "####.|#...#|#...#|#...#|#...#|#...#|####."},
    {'E', "#####|#....|#....|####.|#....|#....|#####"},
    {'F', "#####|#....|#....|####.|#....|#....|#...."},
    {'G', ".###.|#...#|#....|#.###|#...#|#...#|.####"},
    {'H', "#...#|#...#|#...#|#####|#...#|#...#|#...#"},
    {'I', "###|.#.|.#.|.#.|.#.|.#.|###"},
    {'J', "..###|...#.|...#.|...#.|...#.|#..#.|.##.."},
    {'K', "#...#|#..#.|#.#..|##...|#.#..|#..#.|#...#"},
    {'L', "#....|#....|#....|#....|#....|#....|#####"},
    {'M', "#...#|##.##|#.#.#|#.#.#|#...#|#...#|#...#"},
    {'N', "#...#|#...#|##..#|#.#.#|#..##|#...#|#...#"},
    {'O', ".###.|#...#|#...#|#...#|#...#|#...#|.###."},
    {'P', "####.|#...#|#...#|####.|#....|#....|#...."},
    {'Q', ".###.|#...#|#...#|#...#|#.#.#|#..#.|.##.#"},
    {'R', "####.|#...#|#...#|####.|#.#..|#..#.|#...#"},
    {'S', ".###.|#...#|#....|.###.|....#|#...#|.###."},
    {'T', "#####|..#..|..#..|..#..|..#..|..#..|..#.."},
    {'U', "#...#|#...#|#...#|#...#|#...#|#...#|.###."},
    {'V', "#...#|#...#|#...#|#...#|#...#|.#.#.|..#.."},
    {'W', "#...#|#...#|#...#|#.#.#|#.#.#|#.#.#|.#.#."},
    {'X', "#...#|#...#|.#.#.|..#..|.#.#.|#...#|#...#"},
    {'Y', "#...#|#...#|.#.#.|..#..|..#..|..#..|..#.."},
    {'Z', "#####|....#|...#.|..#..|.#...|#....|#####"},
    {'[', "##|#.|#.|#.|#.|#.|##"},
    {'\\', "#....|#....|.#...|..#..|...#.|....#|....#"},
    {']', "##|.#|.#|.#|.#|.#|##"},
    {'^', "..#..|.#.#.|#...#"},
    {'_', ".....|.....|.....|.....|.....|.....|.....|#####"},
    {'`', "#.|.#"},
    {'a', ".....|.....|.###.|....#|.####|#...#|.####"},
    {'b', "#....|#....|####.|#...#|#...#|#...#|####."},
    {'c', "....|....|.###|#...|#...|#...|.###"},
    {'d', "....#|....#|.####|#...#|#...#|#...#|.####"},
    {'e', ".....|.....|.###.|#...#|#####|#....|.###."},
    {'f', ".##|#..|###|#..|#..|#..|#.."},
    {'g', ".....|.....|.####|#...#|#...#|#...#|.####|....#|.###."},
    {'h', "#....|#....|####.|#...#|#...#|#...#|#...#"},
    {'i', "#|.|#|#|#|#|#"},
    {'j', "..#|...|..#|..#|..#|..#|..#|..#|##."},
    {'k', "#...|#...|#..#|#.#.|##..|#.#.|#..#"},
    {'l', "#.|#.|#.|#.|#.|#.|.#"},
    {'m', ".....|.....|##.#.|#.#.#|#.#.#|#.#.#|#.#.#"},
    {'n', ".....|.....|####.|#...#|#...#|#...#|#...#"},
    {'o', ".....|.....|.###.|#...#|#...#|#...#|.###."},
    {'p', ".....|.....|####.|#...#|#...#|#...#|####.|#....|#...."},
    {'q', ".....|.....|.####|#...#|#...#|#...#|.####|....#|....#"},
    {'r', "....|....|#.##|##..|#...|#...|#..."},
    {'s', ".....|.....|.####|#....|.###.|....#|####."},
    {'t', ".#..|.#..|####|.#..|.#..|.#..|..##"},
    {'u', ".....|.....|#...#|#...#|#...#|#...#|.####"},
    {'v', ".....|.....|#...#|#...#|#...#|.#.#.|..#.."},
    {'w', ".....|.....|#...#|#...#|#.#.#|#.#.#|.#.#."},
    {'x', ".....|.....|#...#|.#.#.|..#..|.#.#.|#...#"},
    {'y', ".....|.....|#...#|#...#|#...#|#...#|.####|....#|.###."},
    {'z', ".....|.....|#####|...#.|..#..|.#...|#####"},
    {'{', "..#|.#.|.#.|#..|.#.|.#.|..#"},
    {'|', "#|#|#|#|#|#|#|#"},
    {'}', "#..|.#.|.#.|..#|.#.|.#.|#.."},
    {'~', ".....|.....|.....|.##.#|#..#."},
    {kHeartChar, ".......|.##.##.|#######|#######|.#####.|..###..|...#..."},
    // Small digits for counts, sitting on the baseline (rows 2-6).
    {'\x80', "...|...|###|#.#|#.#|#.#|###"},
    {'\x81', "...|...|.#.|##.|.#.|.#.|###"},
    {'\x82', "...|...|###|..#|###|#..|###"},
    {'\x83', "...|...|###|..#|.##|..#|###"},
    {'\x84', "...|...|#.#|#.#|###|..#|..#"},
    {'\x85', "...|...|###|#..|###|..#|###"},
    {'\x86', "...|...|###|#..|###|#.#|###"},
    {'\x87', "...|...|###|..#|..#|.#.|.#."},
    {'\x88', "...|...|###|#.#|###|#.#|###"},
    {'\x89', "...|...|###|#.#|###|..#|###"},
    // HUD icons.
    {kStaminaChar, "..##.|.##..|##...|#####|...##|..##.|.##.."},
    {kManaChar, "...#...|...#...|..###..|#######|..###..|...#...|...#..."},
};

constexpr int kSpaceWidth = 3;

BitmapFont buildFont() {
    BitmapFont font;
    bool defined[BitmapFont::kGlyphCount] = {};
    for (const GlyphSource& source : kGlyphs) {
        const auto index = static_cast<std::size_t>(BitmapFont::glyphIndex(source.c));
        // Parse rows, remembering the inked column range.
        std::array<std::uint8_t, BitmapFont::kMaxRows> rows{};
        int y = 0, x = 0, minX = BitmapFont::kMaxWidth, maxX = -1;
        for (const char* p = source.rows; *p; ++p) {
            if (*p == '|') {
                ++y, x = 0;
                continue;
            }
            if (*p == '#' && x < BitmapFont::kMaxWidth && y < BitmapFont::kMaxRows) {
                rows[static_cast<std::size_t>(y)] |= static_cast<std::uint8_t>(1u << x);
                minX = std::min(minX, x);
                maxX = std::max(maxX, x);
            }
            ++x;
        }
        if (maxX < 0) continue;
        for (std::uint8_t& row : rows) row = static_cast<std::uint8_t>(row >> minX);
        font.rows[index] = rows;
        font.widths[index] = static_cast<std::uint8_t>(maxX - minX + 1);
        defined[index] = true;
    }
    font.widths[0] = kSpaceWidth;  // ' '
    defined[0] = true;
    const auto question = static_cast<std::size_t>(BitmapFont::glyphIndex('?'));
    for (std::size_t i = 0; i < static_cast<std::size_t>(BitmapFont::kGlyphCount); ++i) {
        if (!defined[i]) {
            font.rows[i] = font.rows[question];
            font.widths[i] = font.widths[question];
        }
    }
    return font;
}

}  // namespace

int BitmapFont::glyphIndex(char c) {
    const int code = static_cast<unsigned char>(c);
    if (code < kFirstChar || code > kLastChar) return '?' - kFirstChar;
    return code - kFirstChar;
}

bool BitmapFont::pixel(char c, int x, int y) const {
    if (x < 0 || y < 0 || x >= kMaxWidth || y >= kMaxRows) return false;
    return (rows[static_cast<std::size_t>(glyphIndex(c))][static_cast<std::size_t>(y)] >> x) & 1u;
}

const BitmapFont& builtinFont() {
    static const BitmapFont font = buildFont();
    return font;
}

std::string smallDigits(std::string_view text) {
    std::string out(text);
    for (char& c : out) {
        if (c >= '0' && c <= '9') c = static_cast<char>(static_cast<unsigned char>(kSmallDigitZero) + (c - '0'));
    }
    return out;
}

int lineWidth(const BitmapFont& font, std::string_view line) {
    int width = 0;
    for (const char c : line) width += font.width(c) + font.spacing;
    return line.empty() ? 0 : width - font.spacing;
}

TextSize measureText(const BitmapFont& font, std::string_view text) {
    if (text.empty()) return {};
    TextSize size;
    int lines = 0;
    std::size_t start = 0;
    while (start <= text.size()) {
        std::size_t end = text.find('\n', start);
        if (end == std::string_view::npos) end = text.size();
        size.width = std::max(size.width, lineWidth(font, text.substr(start, end - start)));
        ++lines;
        start = end + 1;
    }
    size.height = (lines - 1) * font.lineHeight + font.height;
    return size;
}

std::vector<std::string> wrapText(const BitmapFont& font, std::string_view text, int maxWidth) {
    std::vector<std::string> lines;
    std::size_t start = 0;
    while (start <= text.size()) {
        std::size_t end = text.find('\n', start);
        if (end == std::string_view::npos) end = text.size();
        const std::string_view paragraph = text.substr(start, end - start);
        std::string line;
        std::size_t i = 0;
        bool any = false;
        while (i < paragraph.size()) {
            while (i < paragraph.size() && paragraph[i] == ' ') ++i;
            const std::size_t wordStart = i;
            while (i < paragraph.size() && paragraph[i] != ' ') ++i;
            if (i == wordStart) break;
            const std::string_view word = paragraph.substr(wordStart, i - wordStart);
            if (line.empty()) {
                line = word;
            } else if (lineWidth(font, line) + font.width(' ') + font.spacing * 2 + lineWidth(font, word) <=
                       maxWidth) {
                line += ' ';
                line += word;
            } else {
                lines.push_back(std::move(line));
                line = word;
            }
            any = true;
        }
        if (any || paragraph.empty()) lines.push_back(std::move(line));
        start = end + 1;
    }
    return lines;
}

std::vector<Rgba8> bakeGlyphs(const BitmapFont& font, int tile) {
    const auto tilePixels = static_cast<std::size_t>(tile * tile);
    std::vector<Rgba8> pixels(tilePixels * static_cast<std::size_t>(BitmapFont::kGlyphCount), Rgba8{255, 255, 255, 0});
    for (int g = 0; g < BitmapFont::kGlyphCount; ++g) {
        const char c = static_cast<char>(BitmapFont::kFirstChar + g);
        for (int y = 0; y < std::min(tile, BitmapFont::kMaxRows); ++y) {
            for (int x = 0; x < std::min(tile, BitmapFont::kMaxWidth); ++x) {
                if (font.pixel(c, x, y)) {
                    pixels[static_cast<std::size_t>(g) * tilePixels + static_cast<std::size_t>(y * tile + x)].a = 255;
                }
            }
        }
    }
    return pixels;
}

}  // namespace engine
