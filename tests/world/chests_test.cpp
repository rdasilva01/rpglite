#include <doctest/doctest.h>

#include <cmath>
#include <set>
#include <vector>

#include "game/items/items.h"
#include "game/items/loot.h"
#include "game/world/chests.h"
#include "game/world/collision.h"
#include "game/world/props.h"
#include "game/world/terrain.h"
#include "game/world/world.h"

using namespace rpg;
using engine::Vec3;

namespace {

constexpr std::uint32_t kSeed = 1337;
const TerrainLayers kLayers{0, 1, 2, 3, 4, 5, 6, 7, 8};

struct Data {
    ItemDb db;
    LootTables loot;
};

Data testData() {
    Data d;
    for (const char* id : {"coin", "apple", "sword"}) {
        ItemDef def;
        def.id = id;
        def.maxStack = std::string_view(id) == "sword" ? 1 : 20;
        d.db.add(def);
    }
    std::vector<std::string> errors;
    REQUIRE(LootTables::parse("loot box\n  always sword\n  rolls 2-4\n  coin 2 3-9\n  apple 1 1-3\n", d.loot, errors));
    return d;
}

ChestPlacement placement(std::uint64_t id) {
    ChestPlacement p;
    p.id = id;
    p.position = {3.0f, 1.0f, -2.0f};
    p.yaw = 0.4f;
    p.lootTable = "box";
    p.slots = 16;
    return p;
}

}  // namespace

TEST_CASE("chests: ids are stable, distinct and never 0") {
    CHECK(chestId("village", 3, -4, 2) == chestId("village", 3, -4, 2));
    std::set<std::uint64_t> ids;
    for (const char* kind : {"village", "treasure"}) {
        for (int a = -3; a <= 3; ++a) {
            for (int b = -3; b <= 3; ++b) {
                for (std::uint32_t i = 0; i < 3; ++i) ids.insert(chestId(kind, a, b, i));
            }
        }
    }
    CHECK(ids.size() == 2 * 7 * 7 * 3);
    CHECK_FALSE(ids.contains(0));
}

TEST_CASE("chests: contents roll once from the loot table, deterministically, and changes stick") {
    const Data data = testData();
    Chests a, b;
    Chest& ca = a.place(placement(77));
    Chest& cb = b.place(placement(77));
    CHECK_FALSE(ca.filled);
    Container& contents = a.contents(ca, data.db, data.loot, kSeed);
    const Container& same = b.contents(cb, data.db, data.loot, kSeed);
    REQUIRE(contents.size() == 16);
    CHECK(contents.count("sword") == 1);
    for (int i = 0; i < contents.size(); ++i) {
        CHECK(contents[i].item == same[i].item);  // same world seed and id: same chest
        CHECK(contents[i].count == same[i].count);
    }
    // Take everything: it stays taken, even when the chest is placed again (a chunk reloading).
    contents.clear();
    a.place(placement(77));
    CHECK(a.contents(*a.find(77), data.db, data.loot, kSeed).empty());
    CHECK(a.size() == 1);

    // Another world seed or chest id rolls something else (most of the time).
    int differs = 0;
    for (std::uint64_t id = 100; id < 120; ++id) {
        Chests c;
        Chest& one = c.place(placement(id));
        Chest& two = c.place(placement(id + 1000));
        const Container& x = c.contents(one, data.db, data.loot, kSeed);
        const Container& y = c.contents(two, data.db, data.loot, kSeed);
        bool same2 = true;
        for (int i = 0; i < x.size(); ++i) same2 = same2 && x[i].item == y[i].item && x[i].count == y[i].count;
        differs += same2 ? 0 : 1;
    }
    CHECK(differs > 15);

    // No loot table: starts empty.
    Chests empty;
    ChestPlacement bare = placement(5);
    bare.lootTable.clear();
    CHECK(empty.contents(empty.place(bare), data.db, data.loot, kSeed).empty());
}

TEST_CASE("chests: lids swing open while open, and shut again") {
    Chests chests;
    chests.place(placement(1));
    chests.setOpen(1, true);
    const float dt = 1.0f / 60.0f;
    chests.tick(dt);
    CHECK(chests.find(1)->lid == doctest::Approx(Chests::kLidSpeed * dt));
    CHECK(chests.find(1)->prevLid == 0.0f);
    for (int i = 0; i < 60; ++i) chests.tick(dt);
    CHECK(chests.find(1)->lid == 1.0f);
    chests.setOpen(1, false);
    for (int i = 0; i < 60; ++i) chests.tick(dt);
    CHECK(chests.find(1)->lid == 0.0f);
}

TEST_CASE("chests: their box collider blocks the player and is found nearby") {
    Chests chests;
    chests.place(placement(1));
    std::vector<Collider> found;
    chests.collidersNear(3.5f, -2.0f, 0.3f, found);
    REQUIRE(found.size() == 1);
    CHECK(found[0].shape == Collider::Shape::Box);
    CHECK(found[0].top == doctest::Approx(1.0f + kChestHeight));
    // A player standing in the chest's middle is pushed out of its footprint.
    const engine::Vec2 out = resolveCollisions({3.0f, -2.0f}, 0.3f, 1.0f, 1.45f, found);
    CHECK(std::hypot(out.x - 3.0f, out.y + 2.0f) >= kChestHalfDepth + 0.3f - 1e-3f);
    found.clear();
    chests.collidersNear(20.0f, 20.0f, 0.3f, found);
    CHECK(found.empty());

    std::vector<const Chest*> near;
    chests.near({3.0f, 0.0f, -1.0f}, 2.0f, near);
    CHECK(near.size() == 1);
}

TEST_CASE("chests: the base height keeps every corner on or under the ground") {
    const SurfaceFn slope = [](float x, float) { return SurfacePoint{0.4f * x, engine::normalize(Vec3{-0.4f, 1, 0})}; };
    const float base = chestBaseHeight(slope, {2.0f, 0.0f}, 0.7f);
    CHECK(base < 0.4f * (2.0f - kChestHalfWidth));
    CHECK(base > 0.4f * (2.0f - 0.6f) - 0.1f);
}

TEST_CASE("chests: treasure chests are rare, deterministic, on clear forest ground inside their chunk") {
    int found = 0, chunks = 0;
    for (int cz = -9; cz <= 9; ++cz) {
        for (int cx = -9; cx <= 9; ++cx) {
            const ChunkGround ground(kSeed, {cx, cz});
            const std::vector<PropInstance> props = placeProps(ground);
            const std::optional<ChestPlacement> a = treasureChestFor(ground, props);
            const std::optional<ChestPlacement> b = treasureChestFor(ground, props);
            ++chunks;
            REQUIRE(a.has_value() == b.has_value());
            if (!a) continue;
            ++found;
            CHECK(a->id == b->id);
            CHECK(a->position.x == b->position.x);
            CHECK(a->id == chestId("treasure", cx, cz, 0));
            CHECK(chunkAt(a->position.x, a->position.z) == ChunkCoord{cx, cz});
            CHECK(forestRegion(kSeed, a->position.x, a->position.z) >= 0.5f);
            CHECK(!a->lootTable.empty());
            const ChunkGround::Sample s = ground.sample(a->position.x, a->position.z);
            CHECK(a->position.y <= s.height);         // never floating
            CHECK(a->position.y > s.height - 0.5f);   // nor buried
            CHECK(s.height > kSeaLevel);
            // Nothing solid inside or right next to it.
            for (const PropInstance& p : props) {
                if (const std::optional<Collider> c = propCollider(p)) {
                    CHECK(std::hypot(p.position.x - a->position.x, p.position.z - a->position.z) > kChestHalfWidth + 0.5f);
                }
            }
        }
    }
    CHECK(found > 0);
    CHECK(found < chunks / 6);  // rare
}

TEST_CASE("chests: chunk listeners see every generated chunk and its props") {
    World world(false);
    int calls = 0;
    std::size_t props = 0;
    world.addChunkListener([&](const ChunkGround& ground, std::span<const PropInstance> list) {
        ++calls;
        props += list.size();
        for (const PropInstance& p : list) REQUIRE(propIdChunk(p.id) == ground.coord());
    });
    world.reset(kSeed, kLayers, nullptr);
    world.setViewRadius(1);
    world.preload({0.0f, 0.0f, 0.0f});
    CHECK(calls == static_cast<int>(world.loadedChunks()));
    CHECK(props > 0);
}

TEST_CASE("chests: the model's body sits on its base, and the lid hinges at its back edge") {
    const engine::MeshData body = ChestModel::bodyMesh({});
    const engine::MeshData lid = ChestModel::lidMesh({});
    REQUIRE(!body.vertices.empty());
    REQUIRE(!lid.vertices.empty());
    float bodyLow = 1e9f, bodyHigh = -1e9f;
    for (const engine::LitVertex& v : body.vertices) {
        bodyLow = std::min(bodyLow, v.position.y);
        bodyHigh = std::max(bodyHigh, v.position.y);
    }
    CHECK(bodyLow == doctest::Approx(0.0f).epsilon(1e-4));
    CHECK(bodyHigh == doctest::Approx(kChestBodyHeight).epsilon(0.01));
    float lidLow = 1e9f, lidHigh = -1e9f, lidBack = -1e9f;
    for (const engine::LitVertex& v : lid.vertices) {
        lidLow = std::min(lidLow, v.position.y);
        lidHigh = std::max(lidHigh, v.position.y);
        lidBack = std::max(lidBack, v.position.z);
        CHECK(engine::length(v.normal) == doctest::Approx(1.0f));
    }
    CHECK(lidLow > -0.05f);  // the hasp hangs a little over the body
    CHECK(lidHigh < kChestHeight - kChestBodyHeight + 0.02f);
    CHECK(lidBack < 0.02f);  // the hinge is at z = 0 and the lid reaches toward -Z (the front)
}
