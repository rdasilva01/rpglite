#include "game/world/terrain.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

#include "engine/math/hash.h"
#include "engine/math/noise.h"
#include "engine/math/scalar.h"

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

// Picks the ground material for one vertex from its height, steepness and some noise.
int chooseLayer(std::uint32_t seed, float x, float z, float height, float up, const TerrainLayers& layers) {
    const float variation = noiseAt(seed, kVariation, x, z, 24.0f, 2);
    const float snowLine = 34.0f + (noiseAt(seed, kSnowLine, x, z, 60.0f, 2) - 0.5f) * 16.0f;
    const float beach = kSeaLevel + 1.0f + (variation - 0.5f) * 1.5f;

    if (height < beach) return layers.sand;
    if (up < 0.70f) return layers.rock;  // cliffs
    if (height > snowLine) return up < 0.80f ? layers.rock : layers.snow;
    if (height > snowLine - 10.0f && up < 0.86f) return layers.rock;  // bare alpine slopes
    if (variation > 0.66f) return layers.dirt;
    return layers.grass;
}

}  // namespace

ChunkCoord chunkAt(float worldX, float worldZ) {
    return {static_cast<int>(std::floor(worldX / kChunkSize)), static_cast<int>(std::floor(worldZ / kChunkSize))};
}

const engine::VertexLayout& terrainVertexLayout() {
    return kTerrainLayout;
}

float terrainHeight(std::uint32_t seed, float x, float z) {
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

ChunkMeshData generateChunk(std::uint32_t seed, ChunkCoord coord, const TerrainLayers& inputLayers) {
    TerrainLayers layers = inputLayers;
    for (int* layer : {&layers.grass, &layers.dirt, &layers.sand, &layers.rock, &layers.snow, &layers.water}) {
        *layer = std::max(*layer, 0);
    }

    constexpr int n = kChunkQuads;
    constexpr int g = n + 3;  // heights for grid indices -1..n+1, so slopes work at the edges
    const float x0 = static_cast<float>(coord.x) * kChunkSize;
    const float z0 = static_cast<float>(coord.z) * kChunkSize;
    const auto worldX = [&](int i) { return x0 + static_cast<float>(i) * kQuadSize; };
    const auto worldZ = [&](int j) { return z0 + static_cast<float>(j) * kQuadSize; };

    std::vector<float> heights(static_cast<std::size_t>(g * g));
    for (int j = -1; j <= n + 1; ++j) {
        for (int i = -1; i <= n + 1; ++i) {
            heights[static_cast<std::size_t>((j + 1) * g + (i + 1))] = terrainHeight(seed, worldX(i), worldZ(j));
        }
    }
    const auto h = [&](int i, int j) { return heights[static_cast<std::size_t>((j + 1) * g + (i + 1))]; };

    ChunkMeshData mesh;
    mesh.coord = coord;
    mesh.vertices.reserve(static_cast<std::size_t>((n + 1) * (n + 1) + 4));
    mesh.indices.reserve(static_cast<std::size_t>(n * n * 6 + 6));
    float minHeight = h(0, 0);
    float maxHeight = minHeight;

    for (int j = 0; j <= n; ++j) {
        for (int i = 0; i <= n; ++i) {
            const float height = h(i, j);
            const float dx = (h(i + 1, j) - h(i - 1, j)) / (2.0f * kQuadSize);
            const float dz = (h(i, j + 1) - h(i, j - 1)) / (2.0f * kQuadSize);
            const float up = 1.0f / std::sqrt(dx * dx + dz * dz + 1.0f);  // normal.y
            const int layer = chooseLayer(seed, worldX(i), worldZ(j), height, up, layers);
            mesh.vertices.push_back({{worldX(i), height, worldZ(j)}, static_cast<float>(layer)});
            minHeight = std::min(minHeight, height);
            maxHeight = std::max(maxHeight, height);
        }
    }

    const auto index = [&](int i, int j) { return static_cast<std::uint32_t>(j * (n + 1) + i); };
    for (int j = 0; j < n; ++j) {
        for (int i = 0; i < n; ++i) {
            const std::uint32_t v00 = index(i, j), v10 = index(i + 1, j);
            const std::uint32_t v01 = index(i, j + 1), v11 = index(i + 1, j + 1);
            // Split each quad along the diagonal with the smaller height difference, so
            // ridges and valleys follow the terrain. Both triangles are CCW from above.
            if (std::fabs(h(i, j) - h(i + 1, j + 1)) <= std::fabs(h(i + 1, j) - h(i, j + 1))) {
                mesh.indices.insert(mesh.indices.end(), {v00, v01, v11, v00, v11, v10});
            } else {
                mesh.indices.insert(mesh.indices.end(), {v00, v01, v10, v10, v01, v11});
            }
        }
    }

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
