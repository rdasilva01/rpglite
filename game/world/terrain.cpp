#include "game/world/terrain.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

#include "engine/math/hash.h"
#include "engine/math/noise.h"
#include "engine/math/scalar.h"
#include "game/world/settlements.h"

namespace rpg {
namespace {

using engine::Vec3;

constexpr engine::VertexAttrib kTerrainAttribs[] = {
    {0, 3, gl::FLOAT, false, offsetof(TerrainVertex, position)},
    {1, 1, gl::FLOAT, false, offsetof(TerrainVertex, layer)},
};
const engine::VertexLayout kTerrainLayout{static_cast<GLsizei>(sizeof(TerrainVertex)), kTerrainAttribs};

// Noise channels, so each feature gets independent noise from one world seed.
enum Channel : std::uint32_t { kContinent = 1, kHills, kRidges, kVariation, kSnowLine, kBumps };

float smoothstep(float edge0, float edge1, float x) {
    const float t = engine::clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

float noiseAt(std::uint32_t seed, Channel channel, float x, float z, float scale, int octaves) {
    return engine::fbm(x / scale, z / scale, engine::hashCombine(seed, channel), octaves);
}

// Picks the kind of ground for one vertex from its height, steepness and some noise.
Ground chooseGround(std::uint32_t seed, float x, float z, float height, float up) {
    const float variation = noiseAt(seed, kVariation, x, z, 24.0f, 2);
    const float snowLine = 34.0f + (noiseAt(seed, kSnowLine, x, z, 60.0f, 2) - 0.5f) * 16.0f;
    const float beach = kSeaLevel + 1.0f + (variation - 0.5f) * 1.5f;

    if (height < beach) return Ground::Sand;
    if (up < 0.70f) return Ground::Rock;  // cliffs
    if (height > snowLine) return up < 0.80f ? Ground::Rock : Ground::Snow;
    if (height > snowLine - 10.0f && up < 0.86f) return Ground::Rock;  // bare alpine slopes
    if (variation > 0.66f) return Ground::Dirt;
    return Ground::Grass;
}

int layerFor(Ground ground, const TerrainLayers& layers) {
    switch (ground) {
        case Ground::Grass: return layers.grass;
        case Ground::Dirt: return layers.dirt;
        case Ground::Sand: return layers.sand;
        case Ground::Rock: return layers.rock;
        case Ground::Snow: return layers.snow;
    }
    return layers.grass;
}

// The mesh splits each quad along the diagonal with the smaller height difference.
bool mainDiagonal(float h00, float h10, float h01, float h11) {
    return std::fabs(h00 - h11) <= std::fabs(h10 - h01);
}

// Height and slope on the triangle under (fx, fz) in 0..1 of a quad, with the corner
// heights h<x><z>. `corner` gets the triangle's last (provoking) vertex as 0..3 =
// 00, 10, 01, 11. Matches the triangles generateChunk emits.
struct QuadPoint {
    float height;
    float slopeX;  // height change per quad, along x
    float slopeZ;
    int corner;
};
QuadPoint pointInQuad(float h00, float h10, float h01, float h11, float fx, float fz) {
    if (mainDiagonal(h00, h10, h01, h11)) {
        if (fz >= fx) {  // {v00, v01, v11}
            const float sx = h11 - h01, sz = h01 - h00;
            return {h00 + sx * fx + sz * fz, sx, sz, 3};
        }
        const float sx = h10 - h00, sz = h11 - h10;  // {v00, v11, v10}
        return {h00 + sx * fx + sz * fz, sx, sz, 1};
    }
    if (fx + fz <= 1.0f) {  // {v00, v01, v10}
        const float sx = h10 - h00, sz = h01 - h00;
        return {h00 + sx * fx + sz * fz, sx, sz, 1};
    }
    const float sx = h11 - h01, sz = h11 - h10;  // {v10, v01, v11}
    return {h11 + sx * (fx - 1.0f) + sz * (fz - 1.0f), sx, sz, 3};
}

}  // namespace

ChunkCoord chunkAt(float worldX, float worldZ) {
    return {static_cast<int>(std::floor(worldX / kChunkSize)), static_cast<int>(std::floor(worldZ / kChunkSize))};
}

const engine::VertexLayout& terrainVertexLayout() {
    return kTerrainLayout;
}

float terrainHeight(std::uint32_t seed, float x, float z) {
    return shapeTerrain(seed, x, z, rawTerrainHeight(seed, x, z));
}

float rawTerrainHeight(std::uint32_t seed, float x, float z) {
    // Very low frequency: oceans vs land, and where the mountain ranges go.
    const float continent = noiseAt(seed, kContinent, x, z, 700.0f, 4);
    // Rolling hills everywhere.
    const float hills = noiseAt(seed, kHills, x, z, 120.0f, 4);
    // Ridged noise: sharp crests where the smooth noise crosses its midpoint.
    const float ridges = 1.0f - std::fabs(2.0f * noiseAt(seed, kRidges, x, z, 260.0f, 4) - 1.0f);

    float height = (continent - 0.42f) * 90.0f;
    height += (hills - 0.5f) * 22.0f;
    const float mountains = smoothstep(0.52f, 0.68f, continent);
    height += ridges * ridges * 85.0f * mountains;
    // Bumps a few quads wide, so the flat-shaded facets catch the light.
    height += (noiseAt(seed, kBumps, x, z, 22.0f, 2) - 0.5f) * 6.0f;
    return height;
}

float terrainSurfaceHeight(std::uint32_t seed, float x, float z) {
    return terrainSurface(seed, x, z).height;
}

SurfacePoint terrainSurface(std::uint32_t seed, float x, float z) {
    const float gx = std::floor(x / kQuadSize), gz = std::floor(z / kQuadSize);
    const float x0 = gx * kQuadSize, z0 = gz * kQuadSize;
    const float x1 = x0 + kQuadSize, z1 = z0 + kQuadSize;
    const QuadPoint p = pointInQuad(terrainHeight(seed, x0, z0), terrainHeight(seed, x1, z0), terrainHeight(seed, x0, z1),
                                    terrainHeight(seed, x1, z1), (x - x0) / kQuadSize, (z - z0) / kQuadSize);
    return {p.height, engine::normalize(engine::Vec3{-p.slopeX, kQuadSize, -p.slopeZ})};
}

ChunkGround::ChunkGround(std::uint32_t seed, ChunkCoord coord) : seed_(seed), coord_(coord) {
    constexpr int n = kChunkQuads;
    const float x0 = originX(), z0 = originZ();
    for (int j = -1; j <= n + 1; ++j) {
        for (int i = -1; i <= n + 1; ++i) {
            heights_[(j + 1) * kGrid + (i + 1)] = terrainHeight(seed, x0 + static_cast<float>(i) * kQuadSize,
                                                                 z0 + static_cast<float>(j) * kQuadSize);
        }
    }
    minHeight_ = maxHeight_ = height(0, 0);
    for (int j = 0; j <= n; ++j) {
        for (int i = 0; i <= n; ++i) {
            const float h = height(i, j);
            const float dx = (height(i + 1, j) - height(i - 1, j)) / (2.0f * kQuadSize);
            const float dz = (height(i, j + 1) - height(i, j - 1)) / (2.0f * kQuadSize);
            const float up = 1.0f / std::sqrt(dx * dx + dz * dz + 1.0f);  // normal.y
            grounds_[j * (n + 1) + i] = chooseGround(seed, x0 + static_cast<float>(i) * kQuadSize,
                                                     z0 + static_cast<float>(j) * kQuadSize, h, up);
            minHeight_ = std::min(minHeight_, h);
            maxHeight_ = std::max(maxHeight_, h);
        }
    }
    // Settled ground is kept: bare dirt patches turn to grass (paths are painted on top).
    for (const SettlementPtr& settlement : settlementsInChunk(seed, coord)) {
        for (int j = 0; j <= n; ++j) {
            for (int i = 0; i <= n; ++i) {
                Ground& g = grounds_[j * (n + 1) + i];
                const engine::Vec2 p{x0 + static_cast<float>(i) * kQuadSize, z0 + static_cast<float>(j) * kQuadSize};
                if (g == Ground::Dirt && settlement->contains(p, 6.0f)) g = Ground::Grass;
            }
        }
    }
}

Ground groundAt(std::uint32_t seed, float x, float z) {
    // The nearest grid vertex, and its slope from its neighbors, as ChunkGround does it.
    const float vx = std::round(x / kQuadSize) * kQuadSize, vz = std::round(z / kQuadSize) * kQuadSize;
    const float h = terrainHeight(seed, vx, vz);
    const float dx = (terrainHeight(seed, vx + kQuadSize, vz) - terrainHeight(seed, vx - kQuadSize, vz)) / (2.0f * kQuadSize);
    const float dz = (terrainHeight(seed, vx, vz + kQuadSize) - terrainHeight(seed, vx, vz - kQuadSize)) / (2.0f * kQuadSize);
    const float up = 1.0f / std::sqrt(dx * dx + dz * dz + 1.0f);
    const Ground g = chooseGround(seed, vx, vz, h, up);
    if (g == Ground::Dirt) {
        for (const SettlementPtr& settlement : settlementsInChunk(seed, chunkAt(vx, vz))) {
            if (settlement->contains({vx, vz}, 6.0f)) return Ground::Grass;
        }
    }
    return g;
}

float ChunkGround::height(int i, int j) const {
    return heights_[(j + 1) * kGrid + (i + 1)];
}

Ground ChunkGround::ground(int i, int j) const {
    return grounds_[j * (kChunkQuads + 1) + i];
}

bool ChunkGround::splitsMainDiagonal(int i, int j) const {
    return mainDiagonal(height(i, j), height(i + 1, j), height(i, j + 1), height(i + 1, j + 1));
}

ChunkGround::Sample ChunkGround::sample(float x, float z) const {
    const float lx = engine::clamp((x - originX()) / kQuadSize, 0.0f, static_cast<float>(kChunkQuads));
    const float lz = engine::clamp((z - originZ()) / kQuadSize, 0.0f, static_cast<float>(kChunkQuads));
    const int i = std::min(static_cast<int>(lx), kChunkQuads - 1);
    const int j = std::min(static_cast<int>(lz), kChunkQuads - 1);
    const QuadPoint p = pointInQuad(height(i, j), height(i + 1, j), height(i, j + 1), height(i + 1, j + 1),
                                    lx - static_cast<float>(i), lz - static_cast<float>(j));
    Sample s;
    s.height = p.height;
    s.normal = engine::normalize(engine::Vec3{-p.slopeX, kQuadSize, -p.slopeZ});
    s.ground = ground(i + (p.corner & 1), j + (p.corner >> 1));
    return s;
}

ChunkMeshData generateChunk(std::uint32_t seed, ChunkCoord coord, const TerrainLayers& layers) {
    return generateChunk(ChunkGround(seed, coord), layers);
}

ChunkMeshData generateChunk(const ChunkGround& ground, const TerrainLayers& inputLayers) {
    TerrainLayers layers = inputLayers;
    for (int* layer : {&layers.grass, &layers.dirt, &layers.sand, &layers.rock, &layers.snow, &layers.water}) {
        *layer = std::max(*layer, 0);
    }

    constexpr int n = kChunkQuads;
    const float x0 = ground.originX();
    const float z0 = ground.originZ();
    const auto worldX = [&](int i) { return x0 + static_cast<float>(i) * kQuadSize; };
    const auto worldZ = [&](int j) { return z0 + static_cast<float>(j) * kQuadSize; };

    ChunkMeshData mesh;
    mesh.coord = ground.coord();
    mesh.vertices.reserve(static_cast<std::size_t>((n + 1) * (n + 1) + 4));
    mesh.indices.reserve(static_cast<std::size_t>(n * n * 6 + 6));
    for (int j = 0; j <= n; ++j) {
        for (int i = 0; i <= n; ++i) {
            const int layer = layerFor(ground.ground(i, j), layers);
            mesh.vertices.push_back({{worldX(i), ground.height(i, j), worldZ(j)}, static_cast<float>(layer)});
        }
    }

    const auto index = [&](int i, int j) { return static_cast<std::uint32_t>(j * (n + 1) + i); };
    for (int j = 0; j < n; ++j) {
        for (int i = 0; i < n; ++i) {
            const std::uint32_t v00 = index(i, j), v10 = index(i + 1, j);
            const std::uint32_t v01 = index(i, j + 1), v11 = index(i + 1, j + 1);
            // Both triangles are CCW from above; each takes its material from its last vertex.
            if (ground.splitsMainDiagonal(i, j)) {
                mesh.indices.insert(mesh.indices.end(), {v00, v01, v11, v00, v11, v10});
            } else {
                mesh.indices.insert(mesh.indices.end(), {v00, v01, v10, v10, v01, v11});
            }
        }
    }

    const float minHeight = ground.minHeight();
    const float maxHeight = ground.maxHeight();
    if (minHeight < kSeaLevel) {
        const auto base = static_cast<std::uint32_t>(mesh.vertices.size());
        const auto water = static_cast<float>(layers.water);
        mesh.vertices.push_back({{x0, kSeaLevel, z0}, water});
        mesh.vertices.push_back({{x0, kSeaLevel, z0 + kChunkSize}, water});
        mesh.vertices.push_back({{x0 + kChunkSize, kSeaLevel, z0 + kChunkSize}, water});
        mesh.vertices.push_back({{x0 + kChunkSize, kSeaLevel, z0}, water});
        mesh.indices.insert(mesh.indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
    }

    mesh.boundsMin = {x0, std::min(minHeight, kSeaLevel), z0};
    mesh.boundsMax = {x0 + kChunkSize, std::max(maxHeight, kSeaLevel), z0 + kChunkSize};
    return mesh;
}

}  // namespace rpg
