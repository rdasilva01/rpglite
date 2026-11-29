#pragma once

#include <cstdint>
#include <functional>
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
// path, cobble and soil paint settlement grounds (appendGroundPaint in settlements.h).
struct TerrainLayers {
    int grass = -1;
    int dirt = -1;
    int sand = -1;
    int rock = -1;
    int snow = -1;
    int water = -1;
    int path = -1;
    int cobble = -1;
    int soil = -1;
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
// It is the raw noise terrain with the settlement grounds flattened in (shapeTerrain).
float terrainHeight(std::uint32_t seed, float x, float z);
// The noise terrain alone, before settlements shape it. Settlement sites and layouts are
// chosen from this, so shaping can't feed back into them.
float rawTerrainHeight(std::uint32_t seed, float x, float z);

// Height of the rendered ground mesh at (x, z): terrainHeight at the four corners of the
// grid quad, interpolated over the triangle the mesh draws there. The mesh can differ from
// terrainHeight by a few decimeters between grid points; anything that must look like it
// touches the ground (props) uses this.
float terrainSurfaceHeight(std::uint32_t seed, float x, float z);

// Height and face normal of the rendered ground triangle at (x, z).
struct SurfacePoint {
    float height = 0.0f;
    engine::Vec3 normal{0.0f, 1.0f, 0.0f};
};
SurfacePoint terrainSurface(std::uint32_t seed, float x, float z);
// The rendered ground at (x, z): World::surfaceAt in the game, synthetic shapes in tests.
using SurfaceFn = std::function<SurfacePoint(float x, float z)>;

// Kinds of ground; the terrain mesh paints each with its TerrainLayers material.
enum class Ground : std::uint8_t { Grass, Dirt, Sand, Rock, Snow };

// The kind of ground at the grid vertex nearest to (x, z), exactly as ChunkGround assigns
// it (height, steepness, noise, settlements keeping their grass). Pure; for habitats.
Ground groundAt(std::uint32_t seed, float x, float z);

// One chunk's ground, exactly as its mesh is built: heights on the grid (with a
// one-vertex border, so slopes work at the edges) and the ground kind of every vertex.
// Props sample it to sit on the rendered triangles without evaluating the noise again.
class ChunkGround {
public:
    ChunkGround(std::uint32_t seed, ChunkCoord coord);

    std::uint32_t seed() const { return seed_; }
    ChunkCoord coord() const { return coord_; }
    float originX() const { return static_cast<float>(coord_.x) * kChunkSize; }  // world x of grid vertex 0
    float originZ() const { return static_cast<float>(coord_.z) * kChunkSize; }

    float height(int i, int j) const;  // grid vertex, i and j in -1..kChunkQuads+1
    Ground ground(int i, int j) const;  // grid vertex, i and j in 0..kChunkQuads
    float minHeight() const { return minHeight_; }  // over the chunk's own vertices
    float maxHeight() const { return maxHeight_; }
    // True when quad (i, j) is split along its v00-v11 diagonal (the one with the smaller
    // height difference, so ridges and valleys follow the terrain).
    bool splitsMainDiagonal(int i, int j) const;

    struct Sample {
        float height = 0.0f;  // on the rendered triangle under the point
        engine::Vec3 normal;  // that triangle's face normal
        Ground ground = Ground::Grass;  // that triangle's material (from its last vertex)
    };
    // The triangle under world point (x, z), which is clamped into the chunk.
    Sample sample(float x, float z) const;

private:
    static constexpr int kGrid = kChunkQuads + 3;
    std::uint32_t seed_;
    ChunkCoord coord_;
    float heights_[kGrid * kGrid];
    Ground grounds_[(kChunkQuads + 1) * (kChunkQuads + 1)];
    float minHeight_ = 0.0f;
    float maxHeight_ = 0.0f;
};

// CPU-side mesh for one chunk: the ground grid, plus a flat water quad at sea level if
// any ground in the chunk is below it. Makes no GL calls.
ChunkMeshData generateChunk(const ChunkGround& ground, const TerrainLayers& layers);
ChunkMeshData generateChunk(std::uint32_t seed, ChunkCoord coord, const TerrainLayers& layers);

}  // namespace rpg
