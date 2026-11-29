#pragma once

#include <array>
#include <cstddef>
#include <functional>
#include <optional>
#include <string_view>
#include <vector>

#include "engine/gfx/mesh_data.h"
#include "game/palette.h"
#include "game/world/collision.h"
#include "game/world/props.h"
#include "game/world/settlements.h"

namespace rpg {

// The surfaces settlement buildings and props are made of: materials from
// data/materials.txt (logs, plaster_*, roof_*, thatch, door_*, glass, awning_*...), or flat
// palette colors where one is missing. Rebuilt after F5, like the prop models.
struct BuildingLook {
    std::array<engine::Surface, static_cast<std::size_t>(WallLook::Count)> walls;
    std::array<engine::Surface, static_cast<std::size_t>(RoofLook::Count)> roofs;
    std::array<Pal, static_cast<std::size_t>(RoofLook::Count)> ridges;  // ridge caps, a shade darker
    std::array<engine::Surface, static_cast<std::size_t>(DoorLook::Count)> doors;
    std::array<engine::Surface, 4> awnings;  // market stalls and shop awnings
    engine::Surface glass, water, staves, crate, planks, thatch, fieldstone, stone, brick, bark;
    engine::Surface lantern;  // lamp post glass: glows at night, like window glass
    engine::Surface embers;   // campfire and furnace embers: glow at night too
    engine::Surface metal;    // anvils and tools (iron)
    engine::Surface beam, trim, stoneTrim, ink, sign;

    // layerOf: a material's texture layer by name, -1 if there's none.
    static BuildingLook make(const std::function<int(std::string_view)>& layerOf);
};

// A building's model in its local space: footprint centered on the origin, the pad at
// y = 0, the front (door) facing -Z. Flat-shaded boxes and prisms: plinth, walls per
// story, timber frame or quoins, door with frame and step, windows with frames, sills,
// shutters and flower boxes, a gabled or hipped roof with overhangs, chimney, porch,
// awnings and signs by kind.
engine::MeshData buildingModel(const Building& b, const BuildingLook& look);
// The same, stamped into `out` in world space.
void appendBuilding(const Building& b, const BuildingLook& look, engine::MeshData& out);
// Its colliders: an oriented box around the walls (the market hall: its columns), porch
// posts as circles.
void appendBuildingColliders(const Building& b, std::vector<Collider>& out);
// The mouth of the building's chimney in the world (where smoke comes out), if it has one.
std::optional<engine::Vec3> chimneyTop(const Building& b);

// The lamp post's lantern: its center above the post's base (prop space, before scale).
inline constexpr float kLanternHeight = 2.52f;

// Models of the settlement prop kinds (barrels, wells, fences, stalls...), in prop space:
// base at the origin, +Y up. Empty for other kinds.
engine::MeshData settlementPropModel(PropKind kind, int variant, const BuildingLook& look);
// The crafting stations' models (workbench, campfire, furnace, anvil: station_models.cpp),
// in prop space with the crafter's side facing -Z. Empty for other kinds.
engine::MeshData stationModel(PropKind kind, const BuildingLook& look);

}  // namespace rpg
