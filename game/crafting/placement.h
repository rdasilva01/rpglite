#pragma once

#include <cstdint>
#include <string_view>

#include "engine/math/vec.h"
#include "game/crafting/recipes.h"
#include "game/world/collision.h"
#include "game/world/props.h"
#include "game/world/terrain.h"

namespace rpg {

// --- placing a station ------------------------------------------------------------------------
//
// With a station's item in hand (`places` in data/items.txt) the player sees where it would
// go: a step in front of them, its front (where the crafter stands) facing them, turned
// further by `turn` (RMB turns it). It fits on dry ground that isn't too steep, clear of
// every collider (trees, rocks, buildings, chests, other stations, villagers...). Pure.

enum class PlaceBlock : std::uint8_t {
    None,     // it fits
    Steep,    // the ground under it slopes or steps too much
    Water,    // it would stand in water
    Blocked,  // something is in the way
};
// "Too steep here", "Not in the water", "Something's in the way" ("" for None).
std::string_view placeBlockText(PlaceBlock block);

struct Placement {
    Station station = Station::Workbench;
    engine::Vec3 position;  // base center, on the lowest ground under its footprint
    float yaw = 0.0f;
    PlaceBlock block = PlaceBlock::None;
    bool ok() const { return block == PlaceBlock::None; }
    // The prop it becomes (id 0: World::placeProp gives it one).
    PropInstance prop() const;
};

inline constexpr float kPlaceSteepness = 0.86f;  // the ground's normal.y must reach this (about 30 degrees)
inline constexpr float kPlaceMaxStep = 0.35f;    // most the ground may rise or fall under the footprint

// Where `station` goes for a player standing at `feet` facing `facing` (0 faces -Z), and
// whether it fits there.
Placement placeStation(Station station, engine::Vec3 feet, float facing, float turn, const SurfaceFn& surface,
                       const ColliderQuery& colliders);

}  // namespace rpg
