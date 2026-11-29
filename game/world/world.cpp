#include "game/world/world.h"

#include <algorithm>
#include <vector>

#include "engine/platform/time.h"

namespace rpg {
namespace {

// Chunks whose center is within `radius` chunks of `center`, nearest first.
std::vector<ChunkCoord> chunksInRange(ChunkCoord center, int radius) {
    std::vector<std::pair<int, ChunkCoord>> ranked;
    for (int dz = -radius; dz <= radius; ++dz) {
        for (int dx = -radius; dx <= radius; ++dx) {
            const int d2 = dx * dx + dz * dz;
            if (d2 <= radius * radius) {
                ranked.push_back({d2, {center.x + dx, center.z + dz}});
            }
        }
    }
    std::sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<ChunkCoord> coords;
    coords.reserve(ranked.size());
    for (const auto& entry : ranked) coords.push_back(entry.second);
    return coords;
}

}  // namespace

void World::reset(std::uint32_t seed, const TerrainLayers& layers) {
    seed_ = seed;
    layers_ = layers;
    chunks_.clear();
}

void World::load(ChunkCoord coord) {
    const std::uint64_t start = engine::nowNs();
    const ChunkMeshData data = generateChunk(seed_, coord, layers_);
    generateNs_ += static_cast<double>(engine::nowNs() - start);
    ++generated_;

    Chunk chunk;
    chunk.mesh.upload(data.vertices.data(), data.vertices.size(), terrainVertexLayout(), data.indices);
    chunk.boundsMin = data.boundsMin;
    chunk.boundsMax = data.boundsMax;
    chunks_[key(coord)] = std::move(chunk);
}

void World::unloadFar(ChunkCoord center) {
    const int keep = viewRadius_ + 1;
    std::erase_if(chunks_, [&](const auto& entry) {
        const int x = static_cast<int>(static_cast<std::int32_t>(entry.first >> 32));
        const int z = static_cast<int>(static_cast<std::int32_t>(entry.first & 0xffffffffu));
        const int dx = x - center.x, dz = z - center.z;
        return dx * dx + dz * dz > keep * keep;
    });
}

void World::update(engine::Vec3 focus, std::uint64_t budgetNs) {
    const ChunkCoord center = chunkAt(focus.x, focus.z);
    unloadFar(center);
    const std::uint64_t start = engine::nowNs();
    for (const ChunkCoord coord : chunksInRange(center, viewRadius_)) {
        if (chunks_.contains(key(coord))) continue;
        load(coord);  // always at least one per frame, then stop when over budget
        if (engine::nowNs() - start > budgetNs) break;
    }
}

void World::preload(engine::Vec3 focus) {
    const ChunkCoord center = chunkAt(focus.x, focus.z);
    unloadFar(center);
    for (const ChunkCoord coord : chunksInRange(center, viewRadius_)) {
        if (!chunks_.contains(key(coord))) load(coord);
    }
}

void World::draw(const engine::Frustum& frustum) {
    drawnChunks_ = 0;
    for (const auto& [k, chunk] : chunks_) {
        if (frustum.intersectsBox(chunk.boundsMin, chunk.boundsMax)) {
            chunk.mesh.draw();
            ++drawnChunks_;
        }
    }
}

}  // namespace rpg
