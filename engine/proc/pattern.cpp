#include "engine/proc/pattern.h"

#include <algorithm>
#include <cmath>

#include "engine/math/hash.h"
#include "engine/math/noise.h"
#include "engine/math/scalar.h"

namespace engine {
namespace {

// clang-format off
constexpr std::array<PatternInfo, kPatternKindCount> kPatternInfo = {{
    {PatternKind::Solid,   "solid",   {}},
    {PatternKind::Noise,   "noise",   {{{"scale", 4.0f}, {"octaves", 3.0f}, {"threshold", 0.5f}}}},
    {PatternKind::Speckle, "speckle", {{{"density", 0.1f}}}},
    {PatternKind::Checker, "checker", {{{"size", 4.0f}}}},
    {PatternKind::Stripes, "stripes", {{{"period", 8.0f}, {"width", 2.0f}, {"dir", 0.0f}}}},
    {PatternKind::Bricks,  "bricks",  {{{"w", 8.0f}, {"h", 4.0f}, {"mortar", 1.0f}}}},
    {PatternKind::Planks,  "planks",  {{{"h", 4.0f}, {"len", 16.0f}, {"seam", 1.0f}}}},
    {PatternKind::Dots,    "dots",    {{{"spacing", 8.0f}, {"radius", 2.0f}, {"jitter", 0.5f}}}},
    {PatternKind::Cells,   "cells",   {{{"count", 4.0f}, {"edge", 1.0f}}}},
    {PatternKind::Waves,   "waves",   {{{"length", 16.0f}, {"spacing", 8.0f}, {"amp", 1.5f}}}},
    {PatternKind::Scales,  "scales",  {{{"w", 8.0f}, {"h", 4.0f}}}},
    {PatternKind::Strokes, "strokes", {{{"count", 40.0f}, {"len", 3.0f}, {"dir", 1.0f}}}},
    {PatternKind::Border,  "border",  {{{"width", 1.0f}}}},
}};
// clang-format on

int wrap(int v, int m) {
    const int r = v % m;
    return r < 0 ? r + m : r;
}

int atLeast1(float v) {
    return std::max(1, static_cast<int>(v));
}

// How many whole cells of `cell` pixels fit across the tile (at least 1).
int cellsAcross(int size, int cell) {
    return std::max(1, size / cell);
}

float regionValue(int cx, int cy, std::uint32_t seed) {
    return unitFloat(hash2(cx, cy, seed));
}

PatternSample sampleStripes(const Pattern& p, int x, int y, int size, std::uint32_t seed) {
    const int period = atLeast1(p.params[0]);
    const int width = static_cast<int>(p.params[1]);
    const auto dir = static_cast<PatternDir>(static_cast<int>(p.params[2]));
    int t = y;
    switch (dir) {
        case PatternDir::Horizontal: t = y; break;
        case PatternDir::Vertical: t = x; break;
        case PatternDir::Slash: t = wrap(x + y, size); break;
        case PatternDir::Backslash: t = wrap(x - y, size); break;
    }
    const int band = (t / period) % cellsAcross(size, period);
    return {t % period < width, regionValue(band, 0, seed)};
}

PatternSample sampleBricks(const Pattern& p, int x, int y, int size, std::uint32_t seed) {
    const int w = atLeast1(p.params[0]);
    const int h = atLeast1(p.params[1]);
    const int mortar = static_cast<int>(p.params[2]);
    const int row = y / h;
    const int bx = wrap(x + ((row & 1) ? w / 2 : 0), size);
    const bool ink = (y % h) < mortar || (bx % w) < mortar;
    return {ink, regionValue((bx / w) % cellsAcross(size, w), row % cellsAcross(size, h), seed)};
}

PatternSample samplePlanks(const Pattern& p, int x, int y, int size, std::uint32_t seed) {
    const int h = atLeast1(p.params[0]);
    const int len = atLeast1(p.params[1]);
    const int seam = static_cast<int>(p.params[2]);
    const int row = (y / h) % cellsAcross(size, h);
    // Each board row has its own offset, so the end joints don't line up.
    const int offset = static_cast<int>(unitFloat(hash2(row, -1, seed)) * static_cast<float>(len));
    const int bx = wrap(x + offset, size);
    const bool ink = (y % h) < seam || (bx % len) < seam;
    return {ink, regionValue((bx / len) % cellsAcross(size, len), row, seed)};
}

PatternSample sampleDots(const Pattern& p, int x, int y, int size, std::uint32_t seed) {
    const int spacing = atLeast1(p.params[0]);
    const float radius = p.params[1];
    const float jitter = clamp(p.params[2], 0.0f, 1.0f);
    const int n = cellsAcross(size, spacing);
    const int cx = x / spacing;
    const int cy = y / spacing;
    const std::uint32_t h = hash2(cx % n, cy % n, seed);
    // Jitter only as far as keeps the dot inside its own cell, so neighbors never matter.
    const float room = std::max(0.0f, static_cast<float>(spacing) * 0.5f - radius - 0.5f) * jitter;
    const float ox = std::round((unitFloat(hash32(h)) - 0.5f) * 2.0f * room);
    const float oy = std::round((unitFloat(hash32(h ^ 0x68bc21ebU)) - 0.5f) * 2.0f * room);
    const float centerX = static_cast<float>(cx * spacing) + static_cast<float>(spacing) * 0.5f + ox;
    const float centerY = static_cast<float>(cy * spacing) + static_cast<float>(spacing) * 0.5f + oy;
    const float dx = static_cast<float>(x) + 0.5f - centerX;
    const float dy = static_cast<float>(y) + 0.5f - centerY;
    return {dx * dx + dy * dy <= radius * radius, unitFloat(h)};
}

// Voronoi cells (cobbles, stones). Ink is a band of width `edge` around cell borders.
PatternSample sampleCells(const Pattern& p, int x, int y, int size, std::uint32_t seed) {
    const int n = atLeast1(p.params[0]);
    const float edge = p.params[1];
    const float cell = static_cast<float>(size) / static_cast<float>(n);
    const float px = static_cast<float>(x) + 0.5f;
    const float py = static_cast<float>(y) + 0.5f;
    const int cx = static_cast<int>(px / cell);
    const int cy = static_cast<int>(py / cell);

    float best = 1e30f, second = 1e30f;
    float bestX = 0, bestY = 0, secondX = 0, secondY = 0;
    std::uint32_t bestId = 0;
    for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
            const int gx = cx + dx;
            const int gy = cy + dy;
            const std::uint32_t id = hash2(wrap(gx, n), wrap(gy, n), seed);
            const float fx = (static_cast<float>(gx) + 0.15f + 0.7f * unitFloat(id)) * cell;
            const float fy = (static_cast<float>(gy) + 0.15f + 0.7f * unitFloat(hash32(id))) * cell;
            const float d2 = (px - fx) * (px - fx) + (py - fy) * (py - fy);
            if (d2 < best) {
                second = best, secondX = bestX, secondY = bestY;
                best = d2, bestX = fx, bestY = fy, bestId = id;
            } else if (d2 < second) {
                second = d2, secondX = fx, secondY = fy;
            }
        }
    }
    // Distance from the pixel to the border between the two nearest cells.
    const float between = std::sqrt((secondX - bestX) * (secondX - bestX) + (secondY - bestY) * (secondY - bestY));
    const float edgeDistance = between > 0.0f ? (second - best) / (2.0f * between) : 1e30f;
    return {edgeDistance < edge * 0.5f, unitFloat(hash32(bestId ^ 0x5bd1e995U))};
}

PatternSample sampleWaves(const Pattern& p, int x, int y, int size, std::uint32_t seed) {
    const float length = std::max(1.0f, p.params[0]);
    const int spacing = atLeast1(p.params[1]);
    const float amp = p.params[2];
    const float offset = amp * std::sin(kTwoPi * (static_cast<float>(x) + 0.5f) / length);
    const int t = wrap(static_cast<int>(std::floor(static_cast<float>(y) + offset)), size);
    return {t % spacing == 0, regionValue((t / spacing) % cellsAcross(size, spacing), 0, seed)};
}

// Offset rows of hanging arcs, like fish scales or roof shingles.
PatternSample sampleScales(const Pattern& p, int x, int y, int size, std::uint32_t seed) {
    const int w = atLeast1(p.params[0]);
    const int h = atLeast1(p.params[1]);
    const int row = y / h;
    const int bx = wrap(x + ((row & 1) ? w / 2 : 0), size);
    const float r = static_cast<float>(w) * 0.5f;
    const float lx = static_cast<float>(bx % w) + 0.5f - r;
    const float ly = static_cast<float>(y % h) + 0.5f;
    const float d = std::sqrt(lx * lx + ly * ly);
    const bool ink = d >= r - 1.0f && d < r;
    return {ink, regionValue((bx / w) % cellsAcross(size, w), row % cellsAcross(size, h), seed)};
}

// Short random lines (grass blades, bark grain). Each starts at a random pixel.
PatternSample sampleStrokes(const Pattern& p, int x, int y, int size, std::uint32_t seed) {
    const int count = std::clamp(static_cast<int>(p.params[0]), 0, 4096);
    const int len = atLeast1(p.params[1]);
    const auto dir = static_cast<PatternDir>(static_cast<int>(p.params[2]));
    for (int i = 0; i < count; ++i) {
        const std::uint32_t h = hash2(i, 0, seed);
        const int sx = static_cast<int>(h % static_cast<std::uint32_t>(size));
        const int sy = static_cast<int>(hash32(h) % static_cast<std::uint32_t>(size));
        const int up = wrap(sy - y, size);  // steps upward from the stroke's base
        bool on = false;
        switch (dir) {
            case PatternDir::Horizontal: on = y == sy && wrap(x - sx, size) < len; break;
            case PatternDir::Vertical: on = x == sx && up < len; break;
            case PatternDir::Slash: on = up < len && wrap(x - sx, size) == up; break;
            case PatternDir::Backslash: on = up < len && wrap(sx - x, size) == up; break;
        }
        if (on) {
            return {true, unitFloat(hash32(h ^ 0xa511e9b3U))};
        }
    }
    return {false, 0.5f};
}

}  // namespace

const PatternInfo& patternInfo(PatternKind kind) {
    return kPatternInfo[static_cast<std::size_t>(kind)];
}

std::optional<PatternKind> findPattern(std::string_view name) {
    for (const PatternInfo& info : kPatternInfo) {
        if (name == info.name) {
            return info.kind;
        }
    }
    return std::nullopt;
}

Pattern defaultPattern(PatternKind kind) {
    Pattern pattern;
    pattern.kind = kind;
    const PatternInfo& info = patternInfo(kind);
    for (int i = 0; i < kMaxPatternParams; ++i) {
        pattern.params[i] = info.params[i].defaultValue;
    }
    return pattern;
}

PatternSample samplePattern(const Pattern& pattern, int x, int y, int size, std::uint32_t seed) {
    size = std::max(size, 1);
    x = wrap(x, size);
    y = wrap(y, size);
    const std::uint32_t s = hashCombine(seed, pattern.seed);
    const auto& p = pattern.params;

    switch (pattern.kind) {
        case PatternKind::Solid:
            return {true, 0.5f};
        case PatternKind::Noise: {
            const int scale = atLeast1(p[0]);
            const int octaves = std::clamp(static_cast<int>(p[1]), 1, 8);
            const float k = static_cast<float>(scale) / static_cast<float>(size);
            const float v = fbm((static_cast<float>(x) + 0.5f) * k, (static_cast<float>(y) + 0.5f) * k, s, octaves,
                                scale);
            return {v > p[2], v};
        }
        case PatternKind::Speckle: {
            const float v = unitFloat(hash2(x, y, s));
            return {v < p[0], v};
        }
        case PatternKind::Checker: {
            const int c = atLeast1(p[0]);
            const int n = cellsAcross(size, c);
            const int cx = x / c;
            const int cy = y / c;
            return {((cx + cy) & 1) != 0, regionValue(cx % n, cy % n, s)};
        }
        case PatternKind::Stripes: return sampleStripes(pattern, x, y, size, s);
        case PatternKind::Bricks: return sampleBricks(pattern, x, y, size, s);
        case PatternKind::Planks: return samplePlanks(pattern, x, y, size, s);
        case PatternKind::Dots: return sampleDots(pattern, x, y, size, s);
        case PatternKind::Cells: return sampleCells(pattern, x, y, size, s);
        case PatternKind::Waves: return sampleWaves(pattern, x, y, size, s);
        case PatternKind::Scales: return sampleScales(pattern, x, y, size, s);
        case PatternKind::Strokes: return sampleStrokes(pattern, x, y, size, s);
        case PatternKind::Border: {
            const int width = static_cast<int>(p[0]);
            const int d = std::min(std::min(x, y), std::min(size - 1 - x, size - 1 - y));
            return {d < width, static_cast<float>(d) / (static_cast<float>(size) * 0.5f)};
        }
        case PatternKind::Count:
            break;
    }
    return {};
}

}  // namespace engine
