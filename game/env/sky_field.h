#pragma once

#include <cstdint>
#include <vector>

#include "engine/gfx/color.h"
#include "engine/math/vec.h"

namespace rpg {

// What hangs in the sky, as pure functions of the world seed: the stars and the clouds.
// SkyRenderer turns them into meshes once and draws them.

// --- stars -----------------------------------------------------------------------------------

struct Star {
    engine::Vec3 direction;  // unit, in the star sphere's frame (it turns with the night)
    float brightness = 1.0f;  // 0..1
    float size = 1.0f;        // in sky pixels: 1 or 2
    int twinkle = 0;          // whole twinkles per minute, so it loops with uTime
    float phase = 0.0f;       // 0..1
    engine::Rgb8 color;       // a palette color
};
inline constexpr int kStarCount = 700;
std::vector<Star> starField(std::uint32_t seed, int count = kStarCount);

// The axis the star sphere turns about, once a day (low in the north).
engine::Vec3 starPole();

// --- clouds ----------------------------------------------------------------------------------
//
// Puffy low-poly clouds in one square tile of kCloudTile meters that repeats forever. The
// renderer wraps each cloud around the camera and slides the tile with the wind, so the
// sky is endless like the ground, from one static mesh.

inline constexpr float kCloudTile = 1536.0f;
inline constexpr float kCloudMinAltitude = 270.0f;  // above sea level: well over the mountain tops
inline constexpr float kCloudMaxAltitude = 330.0f;
inline constexpr engine::Vec2 kCloudWind{0.8f, 0.6f};  // same way as the foliage sway (lit.vert)
inline constexpr float kCloudSpeed = 3.5f;             // m/s

struct CloudPuff {
    engine::Vec3 offset;  // from the cloud's center, meters
    engine::Vec3 radii;
};
struct Cloud {
    engine::Vec2 center;  // in the tile: [0, kCloudTile)
    float altitude = 200.0f;
    // 0..1, the order clouds appear in as the cover grows: a cloud shows while its rank
    // is below the sky's cover (SkyState::clouds), so rain fills the sky in.
    float rank = 0.0f;
    std::vector<CloudPuff> puffs;
    std::uint32_t seed = 0;  // facet jitter
};
std::vector<Cloud> cloudField(std::uint32_t seed);

// Wraps a point of the cloud tile (moved by the wind) to the copy nearest to (x, z):
// within half a tile of it on both axes.
engine::Vec2 wrapCloud(engine::Vec2 tilePoint, engine::Vec2 wind, engine::Vec2 camera);

// How far the wind has moved the tile after `seconds`, folded into one tile.
engine::Vec2 cloudDrift(double seconds);

}  // namespace rpg
