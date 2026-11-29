#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

#include "engine/math/mat4.h"
#include "engine/math/vec.h"
#include "game/world/collision.h"
#include "game/world/terrain.h"

namespace rpg {

// Model sizes that collision also needs (model units, before the instance's scale).
inline constexpr float kLogLength = 2.4f;  // along the model's x axis, centered on the origin
inline constexpr float kLogRadius = 0.28f;

// Everything placed on the terrain: trees, rocks, plants and small pickable things.
enum class PropKind : std::uint8_t {
    RoundTree,  // deciduous; variants 0-2 green shapes, 3 blossom (pink)
    PineTree,   // conifers, at altitude and in cold areas
    Bush,       // variant 1 has berries
    Boulder,    // big rocks, mostly on rocky ground
    Rock,       // knee-high rocks
    Stump,
    Log,        // fallen trunk
    GrassTuft,
    Flower,     // variant = petal color
    Mushroom,   // variant 0 red cap, 1 brown cap
    Stick,
    Stone,      // pebble
    Reeds,      // at the water's edge
    // Placed only by settlements (settlements.h), never in the wild:
    Barrel,       // variant 1 has a lid
    Crate,        // 0 single, 1 a stack of two, 2 open with apples
    Well,         // variant = roof color
    Fountain,     // town plazas
    LampPost,
    Bench,        // sits facing -Z
    Signpost,
    Fence,        // a 2 m section along x: 0 rails, 1 white pickets
    MarketStall,  // counter facing -Z; variant = awning color and goods
    CropRow,      // a 1.5 m row along x: 0 cabbages, 1 wheat, 2 flowers, 3 leafy greens
    Woodpile,     // along x
    Haystack,
    Planter,      // flower box
    // Wild again (appended, so every kind above keeps its number and its props their looks):
    OreDeposit,   // a rock studded with ore crystals; variant = ore tier - 1 (see kOreTiers)
    // Crafting stations (game/crafting): settlements stand them in a pass of their own after
    // their layout (Settlement::stations), and the player places them (World::placeProp):
    Workbench,    // a plank table on legs; its front (where the crafter stands) faces -Z
    Campfire,     // a ring of stones around crossed logs and glowing embers
    Furnace,      // a squat brick kiln with a glowing mouth in front (-Z) and a chimney
    Anvil,        // an iron anvil on a stump, its horn along x
    Count
};
inline constexpr std::size_t kPropKindCount = static_cast<std::size_t>(PropKind::Count);

inline constexpr PropKind kFirstStationKind = PropKind::Workbench;

// Ore deposits: one variant per tier, from copper (1) to moonstone (5). Higher tiers grow
// higher up, in colder and remoter places, and are rarer (placeProps' ore pass).
inline constexpr int kOreTiers = 5;

struct PropInfo {
    std::string_view name;
    int variants = 1;
    // Small things drawn only near the camera, from each chunk's separate detail mesh.
    bool detail = false;
    // Non-empty: the prop can be picked up and gives this item.
    std::string_view item;
    // Casts a soft blob shadow on the ground under it (sized from its model).
    bool shadow = false;
    // Only settlements place it (wells, fences, stalls...), from their layouts.
    bool settlement = false;
};
const PropInfo& propInfo(PropKind kind);

// One placed prop. Its model (PropModels) is built in local space with its base at the
// origin and +Y up; propTransform puts it in the world.
struct PropInstance {
    // Stable id: the same prop gets the same id every time its chunk is generated, so it
    // can be removed for good (picked up, chopped down). See makePropId.
    std::uint64_t id = 0;
    PropKind kind = PropKind::GrassTuft;
    std::uint8_t variant = 0;
    engine::Vec3 position;          // base point, on the ground (trees sunk in a little)
    engine::Vec3 up{0.0f, 1.0f, 0.0f};  // where the model's +Y points: the ground normal for small props
    float yaw = 0.0f;               // radians about `up`
    float scale = 1.0f;
};

// translation(position) * (+Y turned to up) * rotationY(yaw) * scaling(scale)
engine::Mat4 propTransform(const PropInstance& prop);

// The prop's collider, if it blocks movement (trunks, boulders, rocks, stumps, logs, and
// most settlement props). Plants, sticks and stones don't collide.
std::optional<Collider> propCollider(const PropInstance& prop);

// Prop ids pack the chunk and a slot: bits 63-40 chunk x, 39-16 chunk z (24-bit two's
// complement each), 15-0 the slot + 1 (so no id is 0, which means "none"). Slots are
// layer * 4096 + index, where the layer is the placement pass (trees, rocks, grass...) and
// the index a cell of that pass's grid or a child of a parent prop, so a prop's id doesn't
// depend on what else got placed. Ids stay stable as long as the placement rules don't
// change.
std::uint64_t makePropId(ChunkCoord chunk, std::uint32_t slot);
ChunkCoord propIdChunk(std::uint64_t id);

// Every prop of one chunk, as a pure function of (seed, chunk): the same call always
// returns the same props in the same order. Every prop's position lies inside the chunk.
// Settlements (settlements.h) keep trees, rocks and bushes off their buildings, paths and
// plazas, and add their own props (wells, fences, stalls...) in the last pass.
std::vector<PropInstance> placeProps(const ChunkGround& ground);
std::vector<PropInstance> placeProps(std::uint32_t seed, ChunkCoord coord);

// The ore tier a deposit gets, as a pure function of where it is and a roll in [0, 1):
// its height above the sea, the cold field (NatureFields::cold), and how far it is
// outside the nearest settlement (meters). Every tier needs more height and remoteness
// than the one below and is picked less often; copper grows anywhere rocky.
int oreTierAt(float height, float cold, float settlementGap, float roll);

// How much (x, z) lies in forest land, 0 open .. 1 deep forest: the low-frequency field
// that places trees, without the clearings punched into it (a clearing in a forest
// still counts as forest). For placing things "in the woods".
float forestRegion(std::uint32_t seed, float x, float z);

// The low-frequency fields that drive prop placement, at one point (placeProps samples
// the same noise on a coarse grid and interpolates). Pure; habitats use them too.
struct NatureFields {
    float forest = 0.0f;        // 0 open land .. 1 dense forest, clearings punched in
    float forestRegion = 0.0f;  // the same without the clearings (forestRegion)
    float meadow = 0.0f;        // flower patches where high
    float cold = 0.0f;          // pines where high (with altitude)
    float blossom = 0.0f;       // blossom groves where high
    float shore = 0.0f;         // reed beds where high
};
NatureFields natureFieldsAt(std::uint32_t seed, float x, float z);

}  // namespace rpg
