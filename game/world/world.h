#pragma once

#include <cstdint>
#include <unordered_map>

#include "engine/gfx/mesh.h"
#include "engine/math/frustum.h"
#include "engine/math/vec.h"
#include "game/world/terrain.h"

namespace rpg {

// Streams terrain chunks in and out around a focus point (the camera, later the player).
// Chunks within viewRadius are loaded nearest first, within a per-frame time budget, and
// chunks beyond viewRadius + 1 are freed. The one-chunk margin stops chunks right on the
// edge from loading and unloading every frame.
class World {
public:
    // Drops every chunk; they regenerate with the new seed or material layers.
    void reset(std::uint32_t seed, const TerrainLayers& layers);
    void update(engine::Vec3 focus, std::uint64_t budgetNs);
    void preload(engine::Vec3 focus);  // loads every chunk in range right away
    void draw(const engine::Frustum& frustum);

    std::uint32_t seed() const { return seed_; }
    int viewRadius() const { return viewRadius_; }
    float viewDistance() const { return static_cast<float>(viewRadius_) * kChunkSize; }

    std::size_t loadedChunks() const { return chunks_.size(); }
    int drawnChunks() const { return drawnChunks_; }
    double averageGenerateMs() const { return generated_ ? generateNs_ * 1e-6 / static_cast<double>(generated_) : 0.0; }

private:
    struct Chunk {
        engine::Mesh mesh;
        engine::Vec3 boundsMin;
        engine::Vec3 boundsMax;
    };

    static std::uint64_t key(ChunkCoord c) {
        return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(c.x)) << 32) | static_cast<std::uint32_t>(c.z);
    }
    void load(ChunkCoord coord);
    void unloadFar(ChunkCoord center);

    std::uint32_t seed_ = 0;
    TerrainLayers layers_;
    int viewRadius_ = 6;  // chunks
    std::unordered_map<std::uint64_t, Chunk> chunks_;
    int drawnChunks_ = 0;
    double generateNs_ = 0.0;
    std::uint64_t generated_ = 0;
};

}  // namespace rpg
