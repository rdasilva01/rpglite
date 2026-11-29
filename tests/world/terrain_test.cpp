#include <doctest/doctest.h>

#include <cmath>

#include "engine/math/hash.h"
#include "game/world/terrain.h"

using namespace rpg;

namespace {

constexpr std::uint32_t kSeed = 1337;
const TerrainLayers kLayers{0, 1, 2, 3, 4, 5, 6, 7, 8};

const TerrainVertex& gridVertex(const ChunkMeshData& chunk, int i, int j) {
    return chunk.vertices[static_cast<std::size_t>(j * (kChunkQuads + 1) + i)];
}

}  // namespace

TEST_CASE("terrainHeight: deterministic per seed, and seeds give different worlds") {
    int differences = 0;
    for (int i = 0; i < 100; ++i) {
        const float x = static_cast<float>(i) * 37.3f - 1800.0f;
        const float z = static_cast<float>(i) * -21.7f + 900.0f;
        REQUIRE(terrainHeight(kSeed, x, z) == terrainHeight(kSeed, x, z));
        differences += terrainHeight(kSeed, x, z) != terrainHeight(kSeed + 1, x, z) ? 1 : 0;
    }
    CHECK(differences > 90);
}

TEST_CASE("terrainHeight: the world has seas, plains and mountains") {
    float lo = 1e9f, hi = -1e9f;
    for (int z = -40; z <= 40; ++z) {
        for (int x = -40; x <= 40; ++x) {
            const float h = terrainHeight(kSeed, static_cast<float>(x) * 50.0f, static_cast<float>(z) * 50.0f);
            lo = std::min(lo, h);
            hi = std::max(hi, h);
        }
    }
    CHECK(lo < kSeaLevel - 5.0f);
    CHECK(hi > 40.0f);
}

TEST_CASE("chunkAt rounds toward negative infinity") {
    CHECK(chunkAt(0.0f, 0.0f) == ChunkCoord{0, 0});
    CHECK(chunkAt(kChunkSize - 0.01f, 5.0f) == ChunkCoord{0, 0});
    CHECK(chunkAt(kChunkSize, -0.01f) == ChunkCoord{1, -1});
    CHECK(chunkAt(-kChunkSize, -kChunkSize - 0.01f) == ChunkCoord{-1, -2});
}

TEST_CASE("generateChunk: neighboring chunks match exactly along their shared edges") {
    const ChunkMeshData center = generateChunk(kSeed, {3, -2}, kLayers);
    const ChunkMeshData east = generateChunk(kSeed, {4, -2}, kLayers);
    const ChunkMeshData south = generateChunk(kSeed, {3, -1}, kLayers);
    for (int k = 0; k <= kChunkQuads; ++k) {
        const TerrainVertex& a = gridVertex(center, kChunkQuads, k);
        const TerrainVertex& b = gridVertex(east, 0, k);
        REQUIRE(a.position.x == b.position.x);
        REQUIRE(a.position.y == b.position.y);
        REQUIRE(a.position.z == b.position.z);
        REQUIRE(a.layer == b.layer);

        const TerrainVertex& c = gridVertex(center, k, kChunkQuads);
        const TerrainVertex& d = gridVertex(south, k, 0);
        REQUIRE(c.position.y == d.position.y);
        REQUIRE(c.layer == d.layer);
    }
}

TEST_CASE("generateChunk: grid size, valid indices, upward triangles and tight bounds") {
    const ChunkMeshData chunk = generateChunk(kSeed, {0, 0}, kLayers);
    const std::size_t gridVertices = (kChunkQuads + 1) * (kChunkQuads + 1);
    CHECK((chunk.vertices.size() == gridVertices || chunk.vertices.size() == gridVertices + 4));  // + water
    CHECK(chunk.indices.size() >= static_cast<std::size_t>(kChunkQuads * kChunkQuads * 6));

    for (std::size_t t = 0; t < chunk.indices.size(); t += 3) {
        REQUIRE(chunk.indices[t] < chunk.vertices.size());
        REQUIRE(chunk.indices[t + 1] < chunk.vertices.size());
        REQUIRE(chunk.indices[t + 2] < chunk.vertices.size());
        const engine::Vec3 a = chunk.vertices[chunk.indices[t]].position;
        const engine::Vec3 b = chunk.vertices[chunk.indices[t + 1]].position;
        const engine::Vec3 c = chunk.vertices[chunk.indices[t + 2]].position;
        // Heightmap triangles must face up (counter-clockwise from above), or they get culled.
        REQUIRE(engine::cross(b - a, c - a).y > 0.0f);
    }
    for (const TerrainVertex& v : chunk.vertices) {
        REQUIRE(v.position.y >= chunk.boundsMin.y);
        REQUIRE(v.position.y <= chunk.boundsMax.y);
        REQUIRE(v.layer >= 0.0f);
        REQUIRE(v.layer <= 5.0f);
    }
}

TEST_CASE("generateChunk: a chunk below sea level gets a water quad") {
    // Search a few chunks for one that dips below the sea.
    for (int x = -20; x <= 20; ++x) {
        const ChunkMeshData chunk = generateChunk(kSeed, {x * 7, x * 3}, kLayers);
        if (chunk.boundsMin.y < kSeaLevel) {
            const TerrainVertex& last = chunk.vertices.back();
            CHECK(last.position.y == kSeaLevel);
            CHECK(last.layer == static_cast<float>(kLayers.water));
            return;
        }
    }
    FAIL("no chunk below sea level found; the terrain shape changed");
}

TEST_CASE("ChunkGround: samples the rendered triangles, heights and materials alike") {
    const ChunkCoord coord{2, -3};
    const ChunkGround ground(kSeed, coord);
    const ChunkMeshData mesh = generateChunk(ground, kLayers);
    const int layerOf[] = {kLayers.grass, kLayers.dirt, kLayers.sand, kLayers.rock, kLayers.snow};

    for (int k = 0; k < 400; ++k) {
        const float x = ground.originX() + kChunkSize * engine::unitFloat(engine::hash2(k, 1, 7));
        const float z = ground.originZ() + kChunkSize * engine::unitFloat(engine::hash2(k, 2, 7));
        const ChunkGround::Sample s = ground.sample(x, z);
        REQUIRE(s.height == doctest::Approx(terrainSurfaceHeight(kSeed, x, z)).epsilon(1e-4));
        REQUIRE(s.normal.y > 0.0f);

        // Find the mesh triangle under (x, z): same height, and its last vertex's material.
        bool found = false;
        for (std::size_t t = 0; t + 2 < static_cast<std::size_t>(kChunkQuads * kChunkQuads * 6); t += 3) {
            const engine::Vec3 a = mesh.vertices[mesh.indices[t]].position;
            const engine::Vec3 b = mesh.vertices[mesh.indices[t + 1]].position;
            const engine::Vec3 c = mesh.vertices[mesh.indices[t + 2]].position;
            const float d = (b.z - c.z) * (a.x - c.x) + (c.x - b.x) * (a.z - c.z);
            const float wa = ((b.z - c.z) * (x - c.x) + (c.x - b.x) * (z - c.z)) / d;
            const float wb = ((c.z - a.z) * (x - c.x) + (a.x - c.x) * (z - c.z)) / d;
            const float wc = 1.0f - wa - wb;
            if (wa < -1e-5f || wb < -1e-5f || wc < -1e-5f) continue;
            REQUIRE(s.height == doctest::Approx(wa * a.y + wb * b.y + wc * c.y).epsilon(1e-4));
            REQUIRE(static_cast<float>(layerOf[static_cast<int>(s.ground)]) ==
                    mesh.vertices[mesh.indices[t + 2]].layer);
            found = true;
            break;
        }
        REQUIRE(found);
    }

    // Grid vertices are terrainHeight exactly.
    CHECK(ground.height(5, 7) == terrainHeight(kSeed, ground.originX() + 20.0f, ground.originZ() + 28.0f));
    CHECK(ground.sample(ground.originX() + 20.0f, ground.originZ() + 28.0f).height == doctest::Approx(ground.height(5, 7)));
}

TEST_CASE("terrainSurface: matches the chunk's rendered triangles, height and normal") {
    for (const ChunkCoord coord : {ChunkCoord{0, 0}, ChunkCoord{-2, 3}}) {
        const ChunkGround ground(kSeed, coord);
        for (int k = 0; k < 40; ++k) {
            const float x = ground.originX() + 0.37f + static_cast<float>(k) * 1.53f;
            const float z = ground.originZ() + 63.0f - static_cast<float>(k) * 1.41f;
            const ChunkGround::Sample s = ground.sample(x, z);
            const SurfacePoint p = terrainSurface(kSeed, x, z);
            CHECK(p.height == doctest::Approx(s.height).epsilon(1e-4));
            CHECK(p.normal.x == doctest::Approx(s.normal.x).epsilon(1e-3));
            CHECK(p.normal.y == doctest::Approx(s.normal.y).epsilon(1e-3));
            CHECK(p.normal.z == doctest::Approx(s.normal.z).epsilon(1e-3));
            CHECK(terrainSurfaceHeight(kSeed, x, z) == p.height);
        }
    }
}
