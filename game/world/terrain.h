#pragma once

#include <cstdint>
#include <vector>

#include "engine/gfx/mesh.h"
#include "engine/math/vec.h"

namespace rpg {

// The world is a heightmap split into square chunks of kChunkQuads x kChunkQuads quads.
inline constexpr int kChunkQuads = 16;
inline constexpr float kQuadSize = 4.0f;  // world units per quad; big enough that facets show
inline constexpr float kChunkSize = static_cast<float>(kChunkQuads) * kQuadSize;
inline constexpr float kSeaLevel = 0.0f;

struct ChunkCoord {
    int x = 0;
    int z = 0;
    bool operator==(const ChunkCoord&) const = default;
};

ChunkCoord chunkAt(float worldX, float worldZ);

// Texture-array layers for each kind of ground. A layer below 0 falls back to layer 0.
struct TerrainLayers {
    int grass = -1;
    int dirt = -1;
    int sand = -1;
    int rock = -1;
    int snow = -1;
    int water = -1;
};

// 16 bytes. Vertices are shared between triangles, so the shader computes the flat face
// normal from screen-space derivatives. Each triangle takes its material from its last
// vertex (the GL provoking vertex, via `flat`).
struct TerrainVertex {
    engine::Vec3 position;
    float layer;
};

const engine::VertexLayout& terrainVertexLayout();  // 0 = position, 1 = layer

struct ChunkMeshData {
    ChunkCoord coord;
    std::vector<TerrainVertex> vertices;
    std::vector<std::uint32_t> indices;
    engine::Vec3 boundsMin;
    engine::Vec3 boundsMax;
};

// Ground height at any world position. A pure function of (seed, x, z): chunks generated
// at different times, or by different threads, always agree exactly at their borders.
float terrainHeight(std::uint32_t seed, float x, float z);

// CPU-side mesh for one chunk: the ground grid, plus a flat water quad at sea level if
// any ground in the chunk is below it. Makes no GL calls.
ChunkMeshData generateChunk(std::uint32_t seed, ChunkCoord coord, const TerrainLayers& layers);

}  // namespace rpg
