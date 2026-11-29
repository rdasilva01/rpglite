#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "engine/gfx/gl.h"
#include "engine/gfx/mesh.h"
#include "engine/gfx/mesh_data.h"
#include "engine/math/vec.h"
#include "game/items/inventory.h"
#include "game/world/collision.h"
#include "game/world/prop_models.h"
#include "game/world/props.h"
#include "game/world/terrain.h"

namespace rpg {

class ItemDb;
class LootTables;

// Chest size in meters (local space: base at the origin, the front with the lock faces -Z).
inline constexpr float kChestHalfWidth = 0.42f;
inline constexpr float kChestHalfDepth = 0.28f;
inline constexpr float kChestBodyHeight = 0.4f;  // the lid's hinge is at the back of the body's top
inline constexpr float kChestHeight = 0.64f;     // with the lid closed
inline constexpr float kChestLidOpenAngle = 1.9f;  // radians, fully open

// Where a chest goes and what it holds. Settlements, dungeons and the procedural
// treasure pass all register chests through Chests::place.
struct ChestPlacement {
    std::uint64_t id = 0;   // stable and unique: chestId()
    engine::Vec3 position;  // base center, on the ground
    float yaw = 0.0f;       // radians (engine::rotationY); the front faces -Z at yaw 0
    std::string lootTable;  // data/loot.txt table rolled on first open; empty = starts empty
    std::string name = "Chest";
    int slots = 24;  // 8 per row in the chest window
    // Placed once by the game rather than by chunk generation (the starter chest): saves
    // keep it even unopened, since nothing would place it again.
    bool once = false;
};

// A stable chest id from a kind ("treasure", "village"...), two coordinates (usually a
// chunk) and an index. Chest ids and prop ids are separate namespaces.
std::uint64_t chestId(std::string_view kind, std::int32_t a, std::int32_t b, std::uint32_t index);

struct Chest {
    ChestPlacement placement;
    Container contents;
    bool filled = false;  // the loot table has been rolled into contents
    bool open = false;    // shown in the chest window: the lid opens
    float lid = 0.0f;     // 0 closed .. 1 open, animated toward `open`
    float prevLid = 0.0f;
};

// Every chest the world has placed so far. They stay in memory (with their contents)
// when their chunk unloads, so loot taken stays taken.
class Chests {
public:
    static constexpr float kLidSpeed = 4.0f;  // lid openings per second

    // Registers a chest. If one with this id exists it is returned unchanged: chunk-based
    // placement can call this every time the chunk generates, and the contents persist.
    Chest& place(const ChestPlacement& placement);
    Chest* find(std::uint64_t id);
    const Chest* find(std::uint64_t id) const;
    std::size_t size() const { return chests_.size(); }

    // The chest's contents, filled from its loot table the first time: a pure function of
    // (world seed, chest id), with the stacks scattered over the slots.
    Container& contents(Chest& chest, const ItemDb& db, const LootTables& loot, std::uint32_t worldSeed);

    void setOpen(std::uint64_t id, bool open);
    void tick(float dt);  // animates the lids

    // --- saves ------------------------------------------------------------------------
    // Forgets every chest (before a save loads; chunk generation places its chests again).
    void clear() { chests_.clear(); }
    // A saved chest, as saved: placed, with its contents (also when its chunk placed it already).
    Chest& restore(const ChestPlacement& placement, Container contents, bool filled);
    // Chests within `radius` of `point` (horizontal distance).
    void near(engine::Vec3 point, float radius, std::vector<const Chest*>& out) const;
    // Fits ColliderQuery, like World::collidersNear.
    void collidersNear(float x, float z, float radius, std::vector<Collider>& out) const;

    template <typename Fn>
    void forEach(Fn fn) const {
        for (const auto& [id, chest] : chests_) fn(chest);
    }

private:
    std::unordered_map<std::uint64_t, Chest> chests_;
};

// A chest's collider: a box around the body, as tall as the closed chest.
Collider chestCollider(const ChestPlacement& placement);

// The chest base height for a spot: the lowest rendered ground under its corners, so no
// corner floats on a slope (the chest stays upright).
float chestBaseHeight(const SurfaceFn& ground, engine::Vec2 center, float yaw);

// The procedural treasure chest of a chunk, if it has one: rare, only in forest land
// (forests and their clearings), on dry, gentle grass or dirt, clear of trunks, rocks
// and bushes, and away from settlements. A pure function of the chunk's ground and the props generated for it.
std::optional<ChestPlacement> treasureChestFor(const ChunkGround& ground, std::span<const PropInstance> props);

// The chests settlements keep beside their houses (SettlementChest), for those standing in
// this chunk: ids from chestId(<settlement kind>, cell x, cell z, index), on the chunk's
// ground. Pure, like treasureChestFor.
std::vector<ChestPlacement> settlementChestsFor(const ChunkGround& ground);

// The chest's low-poly model: a plank box with dark corner trim and a lock, and a lid
// that swings open on a hinge along its back edge.
class ChestModel {
public:
    // Call again after the materials reload.
    void build(const MaterialLookup& layerOf);
    // With the lit shader bound: every chest within maxDistance of `eye`, lids blended
    // between ticks by alpha.
    void draw(GLint modelLocation, const Chests& chests, float alpha, engine::Vec3 eye, float maxDistance) const;

    // Local-space parts (CPU only, for tests): the body with its base at the origin, and
    // the lid with its hinge (the back bottom edge) at the origin.
    static engine::MeshData bodyMesh(const MaterialLookup& layerOf);
    static engine::MeshData lidMesh(const MaterialLookup& layerOf);

private:
    engine::Mesh body_;
    engine::Mesh lid_;
};

}  // namespace rpg
