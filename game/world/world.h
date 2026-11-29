#pragma once

#include <bitset>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "engine/gfx/mesh.h"
#include "engine/math/frustum.h"
#include "engine/math/vec.h"
#include "game/world/collision.h"
#include "game/world/prop_models.h"
#include "game/world/props.h"
#include "game/world/settlements.h"
#include "game/world/terrain.h"

namespace rpg {

// A prop that can be picked up, as found by World::nearestPickable.
struct Pickable {
    std::uint64_t id = 0;
    PropKind kind = PropKind::Stick;
    std::string_view item;  // item id: "stick", "stone", "flower", "mushroom"...
    engine::Vec3 position;
};

// A set of prop kinds (queries for the kinds a system cares about).
using PropKindSet = std::bitset<kPropKindCount>;

// A prop gathered for a while (a felled tree, a mined rock, picked berries): it's gone, or
// something stands in its place (a stump, a bare bush), until the game clock reaches
// regrowAt. Plain data, so the harvested map can be saved as it is.
struct HarvestedProp {
    double regrowAt = 0.0;                // TimeOfDay::totalHours when it's back
    PropKind standIn = PropKind::Count;   // what stands in its place meanwhile (Count: nothing)
    std::uint8_t standInVariant = 0;
    float standInScale = 1.0f;            // times the prop's own scale
};

// Streams terrain chunks in and out around a focus point (the player, or the fly camera).
// Chunks within viewRadius are loaded nearest first, within a per-frame time budget, and
// chunks beyond viewRadius + 1 are freed. The one-chunk margin stops chunks right on the
// edge from loading and unloading every frame.
//
// Each chunk has, besides its terrain:
//   - its props (placeProps), minus the removed ones, with their colliders;
//   - one merged mesh of its big props (trees, rocks, bushes...), and one of their blob
//     shadows on the ground;
//   - a merged mesh of its small detail props (grass, flowers...), built only while the
//     chunk is within detailDistance of the focus, and drawn only near the camera;
//   - the settlement buildings whose center lies in it (merged into the big-prop mesh, with
//     their colliders), and the paths and plazas painted on its ground (a terrain-format
//     mesh drawn right after the terrain).
class World {
public:
    // Small props sink into the ground between these distances from the camera
    // (lit.vert's uSink), and aren't drawn beyond the end.
    static constexpr float kDetailFadeStart = 85.0f;
    static constexpr float kDetailDistance = 115.0f;
    static constexpr float kDetailSinkDepth = 1.4f;

    // gpu = false: CPU only, for tests. Chunks, props and colliders work the same, but no
    // meshes are built, uploaded or drawn.
    explicit World(bool gpu = true) : gpu_(gpu) {}

    // Called every time a chunk is generated (again after it was unloaded, or after
    // reset), with its ground and every prop placement generates for it, before removed
    // props are taken out. Systems that place their own things per chunk (treasure
    // chests, later settlements) hook in here; their placement must be a pure function
    // of these arguments, and they must expect to see the same chunk many times.
    using ChunkListener = std::function<void(const ChunkGround& ground, std::span<const PropInstance> props)>;
    void addChunkListener(ChunkListener listener) { listeners_.push_back(std::move(listener)); }

    // Drops every chunk; they regenerate with the new seed, material layers or prop models
    // (null: no prop meshes, but props still collide and can be picked). Removed and
    // harvested props stay so, unless the seed changes.
    void reset(std::uint32_t seed, const TerrainLayers& layers, const PropModels* models);
    void update(engine::Vec3 focus, std::uint64_t budgetNs);
    void preload(engine::Vec3 focus);  // loads every chunk in range right away

    // With the terrain shader bound.
    void drawTerrain(const engine::Frustum& frustum);
    // With the terrain shader bound and polygon offset on: settlement paths, plazas and
    // beds painted over the terrain. Draw right after it.
    void drawGroundPaint(const engine::Frustum& frustum);
    // With the unlit shader bound, blending on and depth writes off: blob shadows under
    // trees, bushes and rocks. Draw right after the terrain.
    void drawShadows(const engine::Frustum& frustum);
    // With the lit shader bound (uModel = identity): the big props of every visible chunk.
    void drawProps(const engine::Frustum& frustum);
    // With the lit shader bound: detail props of the visible chunks near `eye`. Set uSink
    // first so they fade out instead of popping.
    void drawDetails(const engine::Frustum& frustum, engine::Vec3 eye);

    // --- collision -----------------------------------------------------------------
    // Appends the colliders of loaded chunks that may touch a circle of `radius` around
    // (x, z). Fits ColliderQuery: [&](float x, float z, float r, auto& out) { world.collidersNear(x, z, r, out); }
    void collidersNear(float x, float z, float radius, std::vector<Collider>& out) const;

    // --- ground ----------------------------------------------------------------------
    // The rendered ground at (x, z): height and face normal, from the loaded chunk's
    // ChunkGround (or terrainSurface when the chunk isn't loaded). Anything that must sit
    // exactly on the drawn mesh (the player, dropped items, chests) uses this.
    SurfacePoint surfaceAt(float x, float z) const;
    float surfaceHeight(float x, float z) const { return surfaceAt(x, z).height; }
    // The material of the rendered triangle at (x, z) (grass when its chunk isn't loaded).
    Ground groundAt(float x, float z) const;

    // --- props near a point (ambient effects: trees shedding leaves, lamps, fountains) ---
    // Appends copies of the loaded props of `kind` within `radius` (horizontally) of `point`.
    void propsNear(engine::Vec3 point, float radius, PropKind kind, std::vector<PropInstance>& out) const;
    // The same for every kind in `kinds`.
    void propsNear(engine::Vec3 point, float radius, const PropKindSet& kinds, std::vector<PropInstance>& out) const;

    // --- props and pickables ----------------------------------------------------------
    // The pickable prop nearest to `point` within `radius` (3D distance to its base).
    std::optional<Pickable> nearestPickable(engine::Vec3 point, float radius) const;
    // Appends every pickable prop within `radius` of `point` (3D distance to its base).
    void pickablesNear(engine::Vec3 point, float radius, std::vector<Pickable>& out) const;
    // A loaded prop by id, or null.
    const PropInstance* findProp(std::uint64_t id) const;
    // Removes a prop for good: its id goes into the removed set, which survives chunk
    // unloading (generation skips removed ids), and its chunk's meshes are rebuilt on the
    // next update(). Returns false if it was already removed.
    bool removeProp(std::uint64_t id);
    bool isPropRemoved(std::uint64_t id) const { return removed_.contains(id); }
    const std::unordered_set<std::uint64_t>& removedProps() const { return removed_; }

    // --- harvesting (gathering) -----------------------------------------------------------
    // Takes a prop away for a while: it's replaced by its stand-in (or nothing) until
    // regrow() brings it back. Like removals, this survives chunk unloading (generation
    // applies the harvested map) and rebuilds the chunk's colliders and meshes. Returns
    // false if it's already harvested (or removed).
    bool harvestProp(std::uint64_t id, const HarvestedProp& state);
    bool isHarvested(std::uint64_t id) const { return harvested_.contains(id); }
    // Brings back every harvested prop whose time has come (TimeOfDay::totalHours), except
    // loaded ones within `keepClear` of `focus` (nothing grows back under the player's
    // feet; they wait until the player has gone). Returns how many came back.
    int regrow(double nowHours, engine::Vec3 focus, float keepClear);
    const std::unordered_map<std::uint64_t, HarvestedProp>& harvestedProps() const { return harvested_; }

    // --- placed props (the player's: crafting stations) -------------------------------------
    // Puts a prop in the world until it's taken back: it joins the chunk under it like a
    // generated one (drawn in its mesh, collides, casts its shadow, found by propsNear), and
    // survives chunk streaming. Its id is makePropId(chunk, a slot of kPlacedLayer): unique,
    // and free again once taken. Returns the id, or 0 when the chunk has no slot left.
    static constexpr std::uint32_t kPlacedLayer = 15;  // generation's layers come before it
    std::uint64_t placeProp(PropInstance prop);
    // Takes a placed prop away (its chunk rebuilds); false if `id` isn't a placed prop.
    bool takePlacedProp(std::uint64_t id);
    bool isPlaced(std::uint64_t id) const { return placed_.contains(id); }
    // Every placed prop by id: the plain list a save needs.
    const std::unordered_map<std::uint64_t, PropInstance>& placedProps() const { return placed_; }

    // --- saves ----------------------------------------------------------------------------
    // Replaces the removed, harvested and placed props with a loaded save's, and drops every
    // chunk, so they come back (next update or preload) as the save left them. Chunk
    // listeners see them generate again.
    void restore(std::unordered_set<std::uint64_t> removed, std::unordered_map<std::uint64_t, HarvestedProp> harvested,
                 std::unordered_map<std::uint64_t, PropInstance> placed);

    std::uint32_t seed() const { return seed_; }
    int viewRadius() const { return viewRadius_; }
    void setViewRadius(int chunks) { viewRadius_ = chunks; }
    float viewDistance() const { return static_cast<float>(viewRadius_) * kChunkSize; }

    std::size_t loadedChunks() const { return chunks_.size(); }
    int drawnChunks() const { return drawnChunks_; }
    int drawnDetailChunks() const { return drawnDetailChunks_; }
    // Main-thread time per chunk (generation and upload): terrain, props, big-prop and
    // shadow meshes; and per detail mesh.
    double averageGenerateMs() const { return generated_ ? generateNs_ * 1e-6 / static_cast<double>(generated_) : 0.0; }
    double averageDetailMs() const { return detailed_ ? detailNs_ * 1e-6 / static_cast<double>(detailed_) : 0.0; }

private:
    struct Chunk {
        ChunkCoord coord;
        std::optional<ChunkGround> ground;  // kept to rebuild shadows after a removal
        engine::Mesh terrain;
        engine::Vec3 boundsMin;
        engine::Vec3 boundsMax;
        std::vector<PropInstance> props;
        std::vector<PropInstance> dormant;  // harvested props as generated (props holds their stand-ins)
        std::vector<Collider> colliders;
        engine::Mesh propMesh;
        engine::Vec3 propMin, propMax;
        engine::Mesh shadowMesh;
        engine::Vec3 shadowMin, shadowMax;
        engine::Mesh detailMesh;
        engine::Vec3 detailMin, detailMax;
        std::vector<BuildingRef> buildings;  // settlement buildings centered in this chunk
        engine::Mesh paintMesh;              // settlement ground paint (terrain vertices)
        engine::Vec3 paintMin, paintMax;
        bool detailBuilt = false;
        bool propsDirty = false;   // rebuild the big-prop mesh (a prop was removed)
        bool detailDirty = false;  // rebuild the detail mesh
    };

    static std::uint64_t key(ChunkCoord c) {
        return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(c.x)) << 32) | static_cast<std::uint32_t>(c.z);
    }
    void load(ChunkCoord coord);
    void buildPropMesh(Chunk& chunk);
    void buildDetailMesh(Chunk& chunk);
    void rebuildColliders(Chunk& chunk);
    // Keeps a generated prop in `dormant` and turns it into its stand-in. Returns false
    // if nothing stands in for it (drop it from `props`).
    static bool applyHarvest(Chunk& chunk, PropInstance& prop, const HarvestedProp& state);
    static void markDirty(Chunk& chunk, PropKind kind);
    void unloadFar(ChunkCoord center);
    bool wantsDetail(const Chunk& chunk, engine::Vec3 focus, float margin) const;
    template <typename Fn>
    void forChunksNear(float x, float z, float radius, Fn fn) const;

    bool gpu_ = true;
    std::uint32_t seed_ = 0;
    TerrainLayers layers_;
    const PropModels* models_ = nullptr;
    int viewRadius_ = 6;  // chunks
    std::unordered_map<std::uint64_t, Chunk> chunks_;
    std::unordered_set<std::uint64_t> removed_;
    std::unordered_map<std::uint64_t, HarvestedProp> harvested_;
    std::unordered_map<std::uint64_t, PropInstance> placed_;
    double nextRegrow_ = 1e300;  // no regrowAt in harvested_ is earlier: regrow() does nothing before it
    std::vector<ChunkListener> listeners_;
    int drawnChunks_ = 0;
    int drawnDetailChunks_ = 0;
    double generateNs_ = 0.0;
    std::uint64_t generated_ = 0;
    double detailNs_ = 0.0;
    std::uint64_t detailed_ = 0;
};

}  // namespace rpg
