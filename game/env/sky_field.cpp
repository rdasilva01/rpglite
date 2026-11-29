#include "game/env/sky_field.h"

#include <algorithm>
#include <cmath>

#include "engine/math/hash.h"
#include "engine/math/scalar.h"
#include "game/palette.h"

namespace rpg {
namespace {

using engine::Vec2;
using engine::Vec3;

constexpr std::uint32_t kStarSalt = 0x57a75u;
constexpr std::uint32_t kCloudSalt = 0xc10d5u;
constexpr int kCloudCells = 8;  // the tile is cut in 8 x 8 cells, at most one cloud in each

// Seeded dice: the n-th number of a stream.
struct Dice {
    std::uint32_t seed;
    std::uint32_t n = 0;
    float next() { return engine::unitFloat(engine::hashCombine(seed, n++)); }
    float range(float lo, float hi) { return lo + (hi - lo) * next(); }
};

}  // namespace

std::vector<Star> starField(std::uint32_t seed, int count) {
    static constexpr Pal kColors[] = {Pal::Cream, Pal::Cream, Pal::Cream, Pal::Butter, Pal::SkyLight, Pal::PinkLight,
                                      Pal::LavenderLight};
    std::vector<Star> stars;
    stars.reserve(static_cast<std::size_t>(std::max(count, 0)));
    for (int i = 0; i < count; ++i) {
        Dice d{engine::hashCombine(seed ^ kStarSalt, static_cast<std::uint32_t>(i))};
        // Uniform over the sphere: the frame turns, so stars below the horizon rise later.
        const float y = d.range(-1.0f, 1.0f);
        const float a = d.range(0.0f, engine::kTwoPi);
        const float r = std::sqrt(std::max(0.0f, 1.0f - y * y));
        Star s;
        s.direction = {r * std::cos(a), y, r * std::sin(a)};
        const float b = d.next();
        s.brightness = 0.5f + 0.5f * b * b;
        s.size = d.next() < 0.2f ? 2.0f : 1.0f;
        s.twinkle = 5 + static_cast<int>(d.next() * 14.0f);
        s.phase = d.next();
        s.color = color(kColors[static_cast<std::size_t>(d.next() * static_cast<float>(std::size(kColors))) % std::size(kColors)]);
        stars.push_back(s);
    }
    return stars;
}

Vec3 starPole() {
    return engine::normalize(Vec3{0.0f, 0.78f, -0.62f});  // the pole star sits low in the north (-Z)
}

std::vector<Cloud> cloudField(std::uint32_t seed) {
    std::vector<Cloud> clouds;
    constexpr float kCell = kCloudTile / kCloudCells;
    for (int cz = 0; cz < kCloudCells; ++cz) {
        for (int cx = 0; cx < kCloudCells; ++cx) {
            Dice d{engine::hash2(cx, cz, seed ^ kCloudSalt)};
            if (d.next() < 0.12f) continue;  // a few gaps
            Cloud c;
            c.center = {(static_cast<float>(cx) + d.range(0.2f, 0.8f)) * kCell,
                        (static_cast<float>(cz) + d.range(0.2f, 0.8f)) * kCell};
            c.altitude = d.range(kCloudMinAltitude, kCloudMaxAltitude);
            c.rank = d.next();
            c.seed = engine::hash32(d.seed);
            // A row of puffs along a random heading: big in the middle, smaller at the ends,
            // each squashed flat-bottomed by sitting half below the cloud's base.
            const float length = d.range(55.0f, 130.0f);
            const float heading = d.range(0.0f, engine::kPi);
            const Vec2 along{std::cos(heading), std::sin(heading)};
            const Vec2 across{-along.y, along.x};
            const int n = 3 + static_cast<int>(d.next() * 4.0f);
            for (int i = 0; i < n; ++i) {
                const float u = n > 1 ? static_cast<float>(i) / static_cast<float>(n - 1) * 2.0f - 1.0f : 0.0f;
                const float big = 1.0f - 0.55f * u * u;
                const float radius = length * 0.32f * big * d.range(0.8f, 1.15f);
                const Vec2 p = along * (u * length * 0.5f) + across * d.range(-0.25f, 0.25f) * radius;
                CloudPuff puff;
                puff.radii = {radius, radius * d.range(0.5f, 0.68f), radius * d.range(0.8f, 1.0f)};
                puff.offset = {p.x, puff.radii.y * d.range(0.05f, 0.35f), p.y};
                c.puffs.push_back(puff);
            }
            // A flat, wide base under the middle.
            CloudPuff base;
            base.radii = {length * 0.55f, length * 0.09f, length * 0.22f};
            base.offset = {0.0f, 0.0f, 0.0f};
            c.puffs.push_back(base);
            clouds.push_back(std::move(c));
        }
    }
    return clouds;
}

Vec2 wrapCloud(Vec2 tilePoint, Vec2 wind, Vec2 camera) {
    const auto wrap = [](float v) {
        float r = std::fmod(v + 0.5f * kCloudTile, kCloudTile);
        if (r < 0.0f) r += kCloudTile;
        return r - 0.5f * kCloudTile;
    };
    const Vec2 p = tilePoint + wind;
    return {camera.x + wrap(p.x - camera.x), camera.y + wrap(p.y - camera.y)};
}

Vec2 cloudDrift(double seconds) {
    const double distance = std::fmod(seconds * static_cast<double>(kCloudSpeed), static_cast<double>(kCloudTile) * 5.0);
    // The wind direction is (0.8, 0.6): 5 tiles along it are a whole number of tiles on
    // both axes (4 and 3), so folding the distance there never jumps.
    const Vec2 d = kCloudWind * static_cast<float>(distance);
    return {std::fmod(d.x, kCloudTile), std::fmod(d.y, kCloudTile)};
}

}  // namespace rpg
