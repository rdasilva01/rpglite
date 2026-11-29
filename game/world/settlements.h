#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "engine/math/vec.h"
#include "game/palette.h"
#include "game/world/props.h"
#include "game/world/terrain.h"

namespace rpg {

// --- what a settlement is -----------------------------------------------------------------
//
// Settlements are procedural, like everything else: a pure function of (world seed, grid
// cell). Two coarse grids pick the sites from the *raw* terrain (rawTerrainHeight), so
// shaping the terrain around them can't feed back into where they go:
//   - region cells (kRegionCell) hold at most one village or town,
//   - hut cells (kHutCell) hold at most one lone hut, at a forest edge, away from villages.
// A settlement stays inside its own cell (its influence never crosses the cell border),
// so a point only ever needs the settlement of its own region and hut cells.

inline constexpr float kRegionCell = 512.0f;
inline constexpr float kHutCell = 192.0f;

enum class SettlementKind : std::uint8_t { Hut, Village, Town };
std::string_view settlementKindName(SettlementKind kind);  // "hut", "village", "town"

enum class BuildingKind : std::uint8_t {
    Hut,         // small log or plank cabin, thatched
    Cottage,     // one-story village house
    House,       // two-story village house
    TownHouse,   // two or three stories, narrow and deep
    Shop,        // a town house with an awning and goods by the door
    Tavern,      // big, two stories, hip roof, a hanging sign
    MarketHall,  // open ground floor on columns, an upper floor above
    // Not buildings, but built the same way (Settlement::walls): one straight run of a
    // town's wall or fence, halfSize.x long each way and halfSize.y thick.
    TownWall,
    TownFence,
};
std::string_view buildingKindName(BuildingKind kind);

// Building looks: data/materials.txt names are in buildings.cpp.
enum class WallLook : std::uint8_t {
    Logs, Planks, PlasterCream, PlasterPeach, PlasterButter, PlasterPink, PlasterMint, PlasterSky,
    PlasterLavender, Stone, Brick, Fieldstone, Count
};
enum class RoofLook : std::uint8_t {
    Thatch, Shingles, TilePink, TileSky, TileMint, TileLavender, TilePeach, TileButter, TileClay, TileSlate, Count
};
enum class DoorLook : std::uint8_t { Wood, Sky, Mint, Rose, Count };
enum class RoofShape : std::uint8_t { Gable, Hip };

// One building. Local space: the footprint is centered on the origin, x runs along the
// front, and the front (with the door) faces -Z; rotationY(yaw) turns it into the world,
// like props and chests. Solid: no interior yet.
struct Building {
    BuildingKind kind = BuildingKind::Cottage;
    engine::Vec2 center;           // footprint center, world (x, z)
    engine::Vec2 halfSize;         // half the wall footprint: x along the front, y = local z (depth)
    float yaw = 0.0f;
    float baseHeight = 0.0f;       // world y of the flattened pad it stands on
    int stories = 1;
    float storyHeight = 2.6f;
    RoofShape roof = RoofShape::Gable;
    bool ridgeAlongDepth = false;  // the gable end faces the street (narrow town houses)
    WallLook wall = WallLook::PlasterCream;
    WallLook upperWall = WallLook::PlasterCream;  // stories above the first
    RoofLook roofLook = RoofLook::TilePink;
    DoorLook doorLook = DoorLook::Wood;
    Pal shutters = Pal::Sky;       // shutter paint
    bool hasShutters = false;
    bool timberFrame = false;      // dark beams over plaster
    bool flowerBoxes = false;
    bool chimney = false;
    bool porch = false;            // a little roof over the door, on two posts
    float jetty = 0.0f;            // upper stories overhang the front by this much
    float doorOffset = 0.0f;       // door center along local x
    std::uint32_t detail = 0;      // seed for small details

    static constexpr float kFloor = 0.3f;  // floor (door threshold) above baseHeight

    // Derived: where the door is and which way it opens, for villagers and doors later.
    engine::Vec2 door() const;     // center of the door's threshold, world (x, z)
    engine::Vec2 facing() const;   // unit vector out of the front
    engine::Vec2 doorFront(float distance = 1.3f) const { return door() + facing() * distance; }
    float floorHeight() const { return baseHeight + kFloor; }
    float wallHeight() const { return static_cast<float>(stories) * storyHeight; }
    // Whether world (x, z) lies inside the walls, grown by `margin`.
    bool contains(engine::Vec2 p, float margin = 0.0f) const;
    // Signed distance from world (x, z) to the wall footprint (negative inside).
    float distance(engine::Vec2 p) const;
};

// Ground paint laid on the terrain (see appendGroundPaint).
enum class Paint : std::uint8_t { Cobble, Path, Soil };

// A straight piece of path or street, tapering from halfWidthA at `a` to halfWidthB at `b`.
struct GroundStrip {
    engine::Vec2 a, b;
    float halfWidthA = 1.0f;
    float halfWidthB = 1.0f;
    Paint paint = Paint::Path;
    bool ragged = true;  // slightly uneven edges (dirt paths); streets are straight
};

// A paved or trodden area: a rectangle with its corners cut by `chamfer` (an octagon when
// chamfer > 0): plazas, village greens, hut yards, garden beds and fields.
struct GroundPatch {
    engine::Vec2 center;
    engine::Vec2 halfSize;
    float yaw = 0.0f;
    float chamfer = 0.0f;
    Paint paint = Paint::Path;
};

// A market stall: the counter faces -Z (local) toward the customers.
struct MarketStall {
    engine::Vec2 position;
    float yaw = 0.0f;
    engine::Vec2 vendor;    // behind the counter, facing the customers
    engine::Vec2 customer;  // in front of the counter, facing the vendor
    int variant = 0;        // the MarketStall prop variant (awning color and goods)
};

// Places where people can stand: villagers spawn and wander between them.
enum class SpotKind : std::uint8_t {
    Plaza,   // open ground on the plaza, green or yard
    Door,    // in front of a building's door, facing out
    Vendor,  // behind a market stall's counter
    Well,    // around the well or fountain
    Bench,   // in front of a bench, facing away from it (sit down later)
    Street,  // along streets and paths
};
struct SettlementSpot {
    SpotKind kind = SpotKind::Plaza;
    engine::Vec2 position;
    float yaw = 0.0f;   // facing, same convention as the player
    int building = -1;  // index into Settlement::buildings for Door spots
};

// A chest the settlement places (see settlementChestsFor in chests.h).
struct SettlementChest {
    engine::Vec2 position;
    float yaw = 0.0f;
    std::string lootTable;  // data/loot.txt: hut_chest, village_chest, town_chest
    std::string name;
};

// Something placeProps puts in the world for the settlement (wells, fences, stalls...).
struct SettlementProp {
    PropKind kind = PropKind::Barrel;
    std::uint8_t variant = 0;
    engine::Vec2 position;
    float yaw = 0.0f;
    float scale = 1.0f;
};

// A flattened area: the terrain inside it is set to `height`, blending back to the
// surrounding (already gentled) ground over `blend` meters.
struct GroundPad {
    engine::Vec2 center;
    engine::Vec2 halfSize;  // rectangle, before the margin
    float yaw = 0.0f;
    float height = 0.0f;
    float margin = 0.0f;    // flat this far past the rectangle
    float blend = 5.0f;
    float reach = 0.0f;     // bounding radius of the whole pad, blend included
};

struct Settlement {
    std::uint64_t id = 0;  // stable and unique in the world (grid and cell)
    SettlementKind kind = SettlementKind::Village;
    std::string name;
    engine::Vec2 center;
    float radius = 0.0f;     // the settled area: buildings, paths and the welcome toast
    float influence = 0.0f;  // the terrain is shaped out to here, and nothing reaches farther
    // The ground the settlement sits on: a gentle plane fitted to the raw terrain.
    float baseHeight = 0.0f;  // at the center
    engine::Vec2 baseSlope;   // rise per meter along x and z
    float keep = 0.3f;        // how much of the raw bumps survive inside the radius

    // The open middle where people gather (plaza, green, yard): wander inside it.
    engine::Vec2 heart;
    float heartRadius = 0.0f;
    // Where the main road comes in: a place to arrive from and look in.
    engine::Vec2 approach;

    std::vector<Building> buildings;
    std::vector<Building> walls;  // the town wall or fence, run by run (TownWall, TownFence)
    std::vector<GroundStrip> strips;
    std::vector<GroundPatch> patches;
    std::vector<GroundPad> pads;
    std::vector<MarketStall> stalls;
    std::vector<SettlementSpot> spots;
    std::vector<SettlementChest> chests;
    std::vector<SettlementProp> props;
    // Crafting stations (workbench, campfire, furnace, anvil), from a pass of their own run
    // after the layout: placed clear of everything above and of the villagers' walks, so the
    // rest of the settlement is the same with or without them. placeProps puts them in the
    // world in its last layer.
    std::vector<SettlementProp> stations;

    // The terrain height at (x, z), given the raw height there.
    float shapeHeight(float x, float z, float raw) const;
    bool contains(engine::Vec2 p, float margin = 0.0f) const {
        return engine::length(p - center) <= radius + margin;
    }
    // The cell coordinates the id was made from (for chest ids).
    std::int32_t cellX() const;
    std::int32_t cellZ() const;
};
using SettlementPtr = std::shared_ptr<const Settlement>;

// --- queries ---------------------------------------------------------------------------------
// All of these are pure functions of the seed and the arguments. Settlements are generated
// on first use and kept in a small per-thread cache, so repeated queries are cheap.

// Every settlement whose influence reaches within `radius` of (x, z), nearest first.
std::vector<SettlementPtr> settlementsNear(std::uint32_t seed, float x, float z, float radius);
// The settlement whose settled area (radius + margin) contains (x, z), if any.
SettlementPtr settlementAt(std::uint32_t seed, float x, float z, float margin = 0.0f);
// The nearest settlement of a kind, searching grid cells out to maxDistance.
SettlementPtr nearestSettlement(std::uint32_t seed, float x, float z, SettlementKind kind, float maxDistance);
// Settlements whose influence overlaps a chunk.
std::vector<SettlementPtr> settlementsInChunk(std::uint32_t seed, ChunkCoord coord);

// The terrain pipeline's settlement step: `raw` (rawTerrainHeight at x, z) with the
// settlement grounds flattened in. terrainHeight calls this.
float shapeTerrain(std::uint32_t seed, float x, float z, float raw);

// A building or wall run, by the settlement that owns it. They are drawn and collide with
// the chunk their center lies in.
struct BuildingRef {
    SettlementPtr settlement;
    int index = 0;
    bool wall = false;  // index into Settlement::walls instead of buildings
    const Building& building() const {
        return (wall ? settlement->walls : settlement->buildings)[static_cast<std::size_t>(index)];
    }
};
std::vector<BuildingRef> buildingsInChunk(std::uint32_t seed, ChunkCoord coord);

// How a point relates to the settlements, for keeping nature out of the way.
enum class SettlementGround : std::uint8_t {
    Wild,     // outside every settlement
    Grounds,  // inside a settled area: towns have no trees, villages fewer
    Clear,    // near buildings, paths, plazas and settlement props: no trees, rocks or bushes
    Paved,    // on paths, plazas, beds and under buildings: nothing grows
};
SettlementGround settlementGroundAt(std::uint32_t seed, float x, float z);

// The same answers for a whole chunk at once, rasterized at 0.5 m (what props.cpp uses).
// Paved is grown by half a cell, so nothing placed in a cell that's clear of it touches it.
class SettlementMask {
public:
    SettlementMask(std::uint32_t seed, ChunkCoord coord);
    bool empty() const { return settlements_.empty(); }
    SettlementGround at(float x, float z) const;
    // Kind of the settlement whose grounds cover (x, z) (valid when at() >= Grounds).
    SettlementKind kindAt(float x, float z) const;
    const std::vector<SettlementPtr>& settlements() const { return settlements_; }

private:
    static constexpr int kCells = 128;  // 0.5 m
    static constexpr float kCell = kChunkSize / kCells;
    std::vector<SettlementPtr> settlements_;
    float x0_ = 0.0f, z0_ = 0.0f;
    std::vector<std::uint8_t> cells_;  // SettlementGround | kind << 4
};

// Paths, streets, plazas and garden beds of the settlements touching this chunk, as
// terrain-format triangles lying on the chunk's rendered ground (clipped to its grid
// triangles, a few centimeters up). Drawn with the terrain shader and polygon offset.
void appendGroundPaint(const ChunkGround& ground, const TerrainLayers& layers, std::vector<TerrainVertex>& vertices,
                       std::vector<std::uint32_t>& indices);

// A pleasant, syllable-built name: "Brindlemoor", "Ashford", "Mara's Hut". Pure.
std::string settlementName(std::uint32_t hash, SettlementKind kind);

// Drops the per-thread settlement cache (tests use it to check that generation is pure).
void clearSettlementCache();

}  // namespace rpg
