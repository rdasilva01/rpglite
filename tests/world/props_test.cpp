#include <doctest/doctest.h>

#include <array>
#include <cmath>
#include <unordered_set>
#include <vector>

#include "game/world/prop_models.h"
#include "game/world/props.h"
#include "game/world/terrain.h"
#include "game/world/world.h"

using namespace rpg;

namespace {

constexpr std::uint32_t kSeed = 1337;
const TerrainLayers kLayers{0, 1, 2, 3, 4, 5, 6, 7, 8};

bool isTree(PropKind kind) {
    return kind == PropKind::RoundTree || kind == PropKind::PineTree;
}

}  // namespace

TEST_CASE("props: prop ids round-trip their chunk, including negative and far chunks") {
    for (const ChunkCoord c : {ChunkCoord{0, 0}, ChunkCoord{-1, 5}, ChunkCoord{123, -4567}, ChunkCoord{-8388608, 8388607}}) {
        for (const std::uint32_t slot : {0u, 1u, 4095u, 40000u}) {
            const std::uint64_t id = makePropId(c, slot);
            CHECK(id != 0);
            CHECK(propIdChunk(id) == c);
        }
    }
    CHECK(makePropId({1, 2}, 3) != makePropId({2, 1}, 3));
    CHECK(makePropId({1, 2}, 3) != makePropId({1, 2}, 4));
}

TEST_CASE("props: placement is deterministic, with unique ids inside their own chunk") {
    std::unordered_set<std::uint64_t> ids;
    std::size_t total = 0;
    for (int cz = -3; cz <= 3; ++cz) {
        for (int cx = -3; cx <= 3; ++cx) {
            const ChunkCoord coord{cx, cz};
            const std::vector<PropInstance> a = placeProps(kSeed, coord);
            const std::vector<PropInstance> b = placeProps(kSeed, coord);
            REQUIRE(a.size() == b.size());
            for (std::size_t i = 0; i < a.size(); ++i) {
                const PropInstance& p = a[i];
                REQUIRE(p.id == b[i].id);
                REQUIRE(p.position.x == b[i].position.x);
                REQUIRE(p.position.y == b[i].position.y);
                REQUIRE(p.position.z == b[i].position.z);
                REQUIRE(p.yaw == b[i].yaw);
                REQUIRE(p.variant < propInfo(p.kind).variants);
                REQUIRE(ids.insert(p.id).second);  // unique across all chunks
                REQUIRE(propIdChunk(p.id) == coord);
                REQUIRE(chunkAt(p.position.x, p.position.z) == coord);
            }
            total += a.size();
        }
    }
    CHECK(total > 1000);

    // Another seed, another world.
    const std::vector<PropInstance> other = placeProps(kSeed + 1, {0, 0});
    const std::vector<PropInstance> base = placeProps(kSeed, {0, 0});
    CHECK((other.size() != base.size() || other.empty() || other[0].position.x != base[0].position.x));
}

TEST_CASE("props: everything sits on the ground, and trees only grow on fertile, dry, gentle ground") {
    for (int cz = -2; cz <= 2; ++cz) {
        for (int cx = -2; cx <= 2; ++cx) {
            const ChunkGround ground(kSeed, {cx * 3, cz * 3});
            for (const PropInstance& p : placeProps(ground)) {
                const ChunkGround::Sample s = ground.sample(p.position.x, p.position.z);
                REQUIRE(p.position.y <= s.height + 1e-3f);  // never floating
                REQUIRE(s.height >= kSeaLevel - 0.3f);       // never in deep water
                if (propInfo(p.kind).detail) {
                    REQUIRE(p.position.y > s.height - 0.1f);  // small things sit right on it
                }
                if (isTree(p.kind)) {
                    REQUIRE((s.ground == Ground::Grass || s.ground == Ground::Dirt));
                    REQUIRE(s.normal.y > 0.8f);
                    REQUIRE(s.height > kSeaLevel + 1.0f);
                    REQUIRE(p.position.y > s.height - 1.0f);  // sunk a little, not buried
                }
                REQUIRE(engine::length(p.up) == doctest::Approx(1.0f));
                REQUIRE(p.up.y > 0.5f);
            }
        }
    }
}

TEST_CASE("props: a stretch of land has every kind of prop") {
    std::array<int, kPropKindCount> counts{};
    for (int cz = -8; cz < 8; ++cz) {
        for (int cx = -8; cx < 8; ++cx) {
            for (const PropInstance& p : placeProps(kSeed, {cx * 2, cz * 2})) ++counts[static_cast<std::size_t>(p.kind)];
        }
    }
    for (std::size_t k = 0; k < kPropKindCount; ++k) {
        INFO(propInfo(static_cast<PropKind>(k)).name);
        if (propInfo(static_cast<PropKind>(k)).settlement) continue;  // settlements_test.cpp covers these
        CHECK(counts[k] > 0);
    }
    // Lots of grass, fewer trees than tufts, flowers rarer than grass.
    CHECK(counts[static_cast<std::size_t>(PropKind::GrassTuft)] > counts[static_cast<std::size_t>(PropKind::RoundTree)]);
    CHECK(counts[static_cast<std::size_t>(PropKind::GrassTuft)] > counts[static_cast<std::size_t>(PropKind::Flower)]);
}

TEST_CASE("props: pickables, colliders and the prop transform") {
    CHECK(propInfo(PropKind::Stick).item == "stick");
    CHECK(propInfo(PropKind::Stone).item == "stone");
    CHECK(propInfo(PropKind::Flower).item == "flower");
    CHECK(propInfo(PropKind::Mushroom).item == "mushroom");
    CHECK(propInfo(PropKind::RoundTree).item.empty());
    CHECK(propInfo(PropKind::GrassTuft).detail);
    CHECK_FALSE(propInfo(PropKind::Boulder).detail);

    PropInstance tree;
    tree.kind = PropKind::RoundTree;
    tree.position = {10, 3, -4};
    tree.scale = 1.2f;
    tree.id = 42;
    const std::optional<Collider> trunk = propCollider(tree);
    REQUIRE(trunk);
    CHECK(trunk->shape == Collider::Shape::Circle);
    CHECK(trunk->center.x == 10.0f);
    CHECK(trunk->center.y == -4.0f);
    CHECK(trunk->propId == 42u);

    PropInstance log = tree;
    log.kind = PropKind::Log;
    log.yaw = 0.5f;
    const std::optional<Collider> box = propCollider(log);
    REQUIRE(box);
    CHECK(box->shape == Collider::Shape::Box);
    CHECK(box->halfExtents.x == doctest::Approx(0.5f * kLogLength * 1.2f));
    CHECK(box->yaw == 0.5f);

    PropInstance flower = tree;
    flower.kind = PropKind::Flower;
    CHECK_FALSE(propCollider(flower));

    // Tilted to a slope: the model's up axis follows `up`, its base stays at `position`.
    PropInstance tuft;
    tuft.position = {1, 2, 3};
    tuft.up = engine::normalize(engine::Vec3{0.3f, 1.0f, 0.0f});
    tuft.yaw = 1.0f;
    const engine::Mat4 m = propTransform(tuft);
    const engine::Vec3 base = engine::transformPoint(m, {0, 0, 0});
    const engine::Vec3 up = engine::normalize(engine::transformDir(m, {0, 1, 0}));
    CHECK(base.x == doctest::Approx(1.0f));
    CHECK(base.y == doctest::Approx(2.0f));
    CHECK(up.x == doctest::Approx(tuft.up.x));
    CHECK(up.y == doctest::Approx(tuft.up.y));

    // It equals the plain matrix product it stands for.
    tuft.scale = 1.3f;
    const engine::Vec3 axis = engine::cross({0, 1, 0}, tuft.up);
    const engine::Mat4 expected = engine::translation(tuft.position) *
                                  engine::rotationAxis(axis, std::acos(tuft.up.y)) * engine::rotationY(tuft.yaw) *
                                  engine::scaling({1.3f, 1.3f, 1.3f});
    const engine::Mat4 actual = propTransform(tuft);
    for (int i = 0; i < 16; ++i) CHECK(actual.m[i] == doctest::Approx(expected.m[i]).epsilon(1e-5));
}

TEST_CASE("prop models: every kind and variant has a model; foliage sways, rocks and wood don't") {
    PropModels models;
    models.build([](std::string_view) { return -1; });  // no materials: flat palette colors
    for (std::size_t k = 0; k < kPropKindCount; ++k) {
        const auto kind = static_cast<PropKind>(k);
        INFO(propInfo(kind).name);
        REQUIRE(models.variants(kind) == propInfo(kind).variants);
        for (int v = 0; v < propInfo(kind).variants; ++v) {
            const engine::MeshData& m = models.model(kind, v);
            REQUIRE(!m.vertices.empty());
            REQUIRE(m.indices.size() % 3 == 0);
            int swaying = 0;
            for (const engine::LitVertex& vertex : m.vertices) {
                swaying += vertex.color.a > 0 ? 1 : 0;
                if (vertex.position.y <= 0.0f) REQUIRE(vertex.color.a == 0);  // rooted
            }
            const bool rigid = kind == PropKind::Boulder || kind == PropKind::Rock || kind == PropKind::Stump ||
                               kind == PropKind::OreDeposit ||
                               kind == PropKind::Log || kind == PropKind::Stick || kind == PropKind::Stone ||
                               kind == PropKind::Mushroom || (propInfo(kind).settlement && kind != PropKind::CropRow);
            if (rigid) {
                CHECK(swaying == 0);
            } else {
                CHECK(swaying > 0);
            }
        }
    }

    // Stamping a chunk's props: detail and big props go to separate meshes.
    const std::vector<PropInstance> props = placeProps(kSeed, {1, 1});
    engine::MeshData big, detail;
    const int bigCount = appendProps(props, models, false, big);
    const int detailCount = appendProps(props, models, true, detail);
    CHECK(bigCount + detailCount == static_cast<int>(props.size()));
}

TEST_CASE("world: colliders and pickables near a point, and removed props stay removed") {
    World world(false);  // CPU only
    world.setViewRadius(1);
    world.reset(kSeed, kLayers, nullptr);
    const engine::Vec3 home{40.0f, 0.0f, 40.0f};
    world.preload(home);

    const std::optional<Pickable> pick = world.nearestPickable(home, 1e3f);
    REQUIRE(pick);
    const PropInstance* prop = world.findProp(pick->id);
    REQUIRE(prop);
    CHECK(pick->item == propInfo(prop->kind).item);
    const engine::Vec3 where = prop->position;
    CHECK(world.nearestPickable(where, 0.01f)->id == pick->id);

    CHECK(world.removeProp(pick->id));
    CHECK_FALSE(world.removeProp(pick->id));  // already gone
    CHECK(world.findProp(pick->id) == nullptr);
    const std::optional<Pickable> after = world.nearestPickable(where, 0.01f);
    CHECK((!after || after->id != pick->id));

    // Walk far away (the chunk unloads), come back (it regenerates): still gone.
    world.preload({5000.0f, 0.0f, 5000.0f});
    CHECK(world.findProp(pick->id) == nullptr);
    world.preload(home);
    CHECK(world.findProp(pick->id) == nullptr);
    CHECK(world.isPropRemoved(pick->id));

    // Resetting with the same seed (a material reload) keeps removals; a new seed doesn't.
    world.reset(kSeed, kLayers, nullptr);
    world.preload(home);
    CHECK(world.findProp(pick->id) == nullptr);
    world.reset(kSeed + 1, kLayers, nullptr);
    CHECK(world.removedProps().empty());

    // Colliders: every tree in range is found by a query at its trunk.
    world.reset(kSeed, kLayers, nullptr);
    world.preload(home);
    int trees = 0;
    for (const ChunkCoord c : {chunkAt(home.x, home.z)}) {
        for (const PropInstance& p : placeProps(kSeed, c)) {
            if (!isTree(p.kind)) continue;
            std::vector<Collider> found;
            world.collidersNear(p.position.x + 0.5f, p.position.z, 0.3f, found);
            bool hit = false;
            for (const Collider& collider : found) hit = hit || collider.propId == p.id;
            CHECK(hit);
            ++trees;
        }
    }
    INFO("trees checked: " << trees);
}

TEST_CASE("World::surfaceAt: the loaded chunk's ground, or terrainSurface elsewhere") {
    World world(false);
    world.reset(kSeed, kLayers, nullptr);
    world.setViewRadius(1);
    world.preload({0.0f, 0.0f, 0.0f});
    for (const float x : {3.3f, 40.1f, -20.7f, 500.5f}) {  // the last isn't loaded
        const float z = 0.5f * x + 1.1f;
        const SurfacePoint p = world.surfaceAt(x, z);
        const SurfacePoint expected = terrainSurface(kSeed, x, z);
        CHECK(p.height == doctest::Approx(expected.height).epsilon(1e-4));
        CHECK(p.normal.y == doctest::Approx(expected.normal.y).epsilon(1e-3));
        CHECK(world.surfaceHeight(x, z) == p.height);
    }
}

TEST_CASE("World::pickablesNear finds every pickable prop in range") {
    World world(false);
    world.reset(kSeed, kLayers, nullptr);
    world.setViewRadius(2);
    world.preload({0.0f, 0.0f, 0.0f});
    std::vector<Pickable> all;
    world.pickablesNear({0.0f, 0.0f, 0.0f}, 60.0f, all);
    REQUIRE(!all.empty());
    const Pickable& one = all.front();
    std::vector<Pickable> near;
    world.pickablesNear(one.position, 0.01f, near);
    REQUIRE(near.size() >= 1);
    CHECK(near[0].id == one.id);
    CHECK(!near[0].item.empty());
    CHECK(world.nearestPickable(one.position, 0.01f)->id == one.id);
}
