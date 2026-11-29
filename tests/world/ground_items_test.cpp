#include <doctest/doctest.h>

#include <cmath>
#include <vector>

#include "game/items/items.h"
#include "game/world/ground_items.h"
#include "game/world/prop_models.h"
#include "game/world/props.h"

using namespace rpg;
using engine::Vec3;

namespace {

constexpr float kDt = 1.0f / 60.0f;

SurfacePoint flat(float, float) {
    return {2.0f, {0.0f, 1.0f, 0.0f}};
}

// A plane rising 0.5 m per meter along +x.
SurfacePoint slope(float x, float) {
    return {0.5f * x, engine::normalize(Vec3{-0.5f, 1.0f, 0.0f})};
}

int maxStackOf(std::string_view item) {
    return item == "coin" ? 10 : 1;
}

void run(GroundItems& items, const SurfaceFn& ground, int ticks) {
    for (int i = 0; i < ticks; ++i) items.tick(kDt, ground, {}, maxStackOf);
}

}  // namespace

TEST_CASE("ground items: a thrown item arcs, lands, and lies still on the ground") {
    GroundItems items;
    const std::uint32_t id = items.spawn("stick", 1, {0.0f, 3.0f, 0.0f}, {3.0f, 3.0f, 0.0f});
    float highest = 3.0f;
    bool settled = false;
    for (int t = 0; t < 600 && !settled; ++t) {
        items.tick(kDt, flat, {}, maxStackOf);
        const GroundItem& g = *items.find(id);
        REQUIRE(g.position.y >= 2.0f - GroundItems::kSink - 1e-4f);  // never through the ground
        highest = std::max(highest, g.position.y);
        settled = g.settled;
    }
    REQUIRE(settled);
    CHECK(highest > 3.1f);  // it went up first
    const GroundItem rest = *items.find(id);
    CHECK(rest.position.y == doctest::Approx(2.0f - GroundItems::kSink));
    CHECK(rest.position.x > 1.0f);  // carried forward
    CHECK(rest.up.y == doctest::Approx(1.0f));
    run(items, flat, 120);  // and then never moves again: no bobbing, no sliding
    const GroundItem later = *items.find(id);
    CHECK(later.position.x == rest.position.x);
    CHECK(later.position.y == rest.position.y);
    CHECK(later.position.z == rest.position.z);
    CHECK(later.yaw == rest.yaw);
}

TEST_CASE("ground items: on a slope they settle on the surface, tilted to it") {
    GroundItems items;
    const std::uint32_t id = items.spawn("coin", 1, {1.0f, 4.0f, 0.0f}, {});
    run(items, slope, 300);
    const GroundItem& g = *items.find(id);
    REQUIRE(g.settled);
    CHECK(g.position.x == doctest::Approx(1.0f));  // dropped straight down
    CHECK(g.position.y == doctest::Approx(0.5f - GroundItems::kSink));
    CHECK(g.up.x == doctest::Approx(slope(0, 0).normal.x));
    CHECK(g.up.y == doctest::Approx(slope(0, 0).normal.y));
}

TEST_CASE("ground items: stacks of the same item merge when they land together") {
    GroundItems items;
    items.spawn("coin", 4, {0.0f, 2.5f, 0.0f}, {});
    items.spawn("coin", 3, {0.2f, 3.0f, 0.1f}, {});
    items.spawn("stick", 1, {0.1f, 2.8f, 0.0f}, {});  // another item: stays apart
    items.spawn("coin", 2, {5.0f, 2.5f, 0.0f}, {});   // too far away
    run(items, flat, 200);
    REQUIRE(items.size() == 3);
    int coins = 0;
    for (const GroundItem& g : items.items()) {
        if (g.stack.item == "coin" && g.position.x < 1.0f) coins = g.stack.count;
    }
    CHECK(coins == 7);

    // Never past the max stack.
    GroundItems full;
    full.spawn("coin", 8, {0.0f, 2.5f, 0.0f}, {});
    full.spawn("coin", 5, {0.1f, 2.5f, 0.0f}, {});
    run(full, flat, 200);
    CHECK(full.size() == 2);
}

TEST_CASE("ground items: settleAll, find, near and remove") {
    GroundItems items;
    const std::uint32_t a = items.spawn("stick", 1, {0.0f, 6.0f, 0.0f}, {1.0f, 2.0f, 0.0f});
    const std::uint32_t b = items.spawn("coin", 2, {3.0f, 6.0f, 0.0f}, {});
    CHECK(a != b);
    items.settleAll(kDt, flat, {});
    for (const GroundItem& g : items.items()) {
        CHECK(g.settled);
        CHECK(g.prevPosition.y == g.position.y);  // no blending left over
    }
    std::vector<const GroundItem*> found;
    items.near({3.0f, 2.0f, 0.0f}, 0.5f, found);
    REQUIRE(found.size() == 1);
    CHECK(found[0]->id == b);
    CHECK(items.remove(b));
    CHECK_FALSE(items.remove(b));
    CHECK(items.find(b) == nullptr);
    CHECK(items.find(a) != nullptr);
}

TEST_CASE("ground items: they bounce off colliders instead of flying into them") {
    GroundItems items;
    const std::uint32_t id = items.spawn("stick", 1, {0.0f, 2.5f, 0.0f}, {6.0f, 1.0f, 0.0f});
    Collider wall = Collider::box({1.5f, 0.0f}, {0.2f, 5.0f}, 0.0f);
    const ColliderQuery colliders = [&](float, float, float, std::vector<Collider>& out) { out.push_back(wall); };
    for (int t = 0; t < 300; ++t) items.tick(kDt, flat, colliders, {});
    const GroundItem& g = *items.find(id);
    CHECK(g.settled);
    CHECK(g.position.x < 1.3f - GroundItems::kRadius + 0.01f);
}

TEST_CASE("ground items: an icon extrudes into a slab lying flat on y = 0") {
    IconPixels icon = clearIcon();
    for (engine::Rgba8& p : icon) p = {200, 100, 50, 255};  // one color, all opaque
    const engine::MeshData full = extrudeIcon(icon, 0.8f, 0.05f);
    // Merged runs: one top and one bottom quad per row, and only the outer sides.
    CHECK(full.vertices.size() == (16 + 16 + 4 * 16) * 4);
    float lo = 1e9f, hi = -1e9f, minX = 1e9f, maxX = -1e9f;
    for (const engine::LitVertex& v : full.vertices) {
        lo = std::min(lo, v.position.y), hi = std::max(hi, v.position.y);
        minX = std::min(minX, v.position.x), maxX = std::max(maxX, v.position.x);
        CHECK(v.color.a == 0);  // no wind sway
        CHECK(engine::length(v.normal) == doctest::Approx(1.0f));
    }
    CHECK(lo == doctest::Approx(0.0f));
    CHECK(hi == doctest::Approx(0.05f));
    CHECK(minX == doctest::Approx(-0.4f));
    CHECK(maxX == doctest::Approx(0.4f));

    // Faces point outward: every top-face normal is +Y.
    std::size_t up = 0;
    for (const engine::LitVertex& v : full.vertices) up += v.position.y > 0.04f && v.normal.y > 0.99f ? 1 : 0;
    CHECK(up == 16 * 4);

    const IconPixels empty = clearIcon();
    CHECK(extrudeIcon(empty, 1.0f, 0.1f).vertices.empty());
}

TEST_CASE("ground items: pickable props' items reuse the prop model, resting on y = 0") {
    PropModels props;
    props.build({});
    for (const char* id : {"stick", "stone", "flower", "mushroom"}) {
        ItemDef item;
        item.id = id;
        const engine::MeshData m = groundItemModel(item, &props);
        REQUIRE(!m.vertices.empty());
        float lo = 1e9f, hi = -1e9f, minX = 1e9f, maxX = -1e9f, minZ = 1e9f, maxZ = -1e9f;
        for (const engine::LitVertex& v : m.vertices) {
            lo = std::min(lo, v.position.y), hi = std::max(hi, v.position.y);
            minX = std::min(minX, v.position.x), maxX = std::max(maxX, v.position.x);
            minZ = std::min(minZ, v.position.z), maxZ = std::max(maxZ, v.position.z);
            CHECK(v.color.a == 0);
        }
        CHECK_MESSAGE(lo == doctest::Approx(0.0f).epsilon(1e-4), id);
        CHECK(0.5f * (minX + maxX) == doctest::Approx(0.0f).epsilon(1e-3));
        CHECK(0.5f * (minZ + maxZ) == doctest::Approx(0.0f).epsilon(1e-3));
        // Lying down: never taller than it is long (the flower lies on its side).
        CHECK_MESSAGE(hi - lo <= std::max(maxX - minX, maxZ - minZ), id);
    }
    // Other items use their icon, sized by category.
    ItemDef sword;
    sword.id = "sword";
    sword.category = ItemCategory::Weapon;
    for (engine::Rgba8& p : sword.icon) p = {1, 2, 3, 255};
    const engine::MeshData m = groundItemModel(sword, &props);
    float maxX = -1e9f;
    for (const engine::LitVertex& v : m.vertices) maxX = std::max(maxX, v.position.x);
    CHECK(2.0f * maxX == doctest::Approx(sword.groundSize()));
}

TEST_CASE("ground items: only stacks of the same quality merge; the quality stays with the stack") {
    GroundItems items;
    items.spawn("coin", 4, {0.0f, 2.5f, 0.0f}, {}, 0);
    items.spawn("coin", 3, {0.2f, 3.0f, 0.1f}, {}, 2);  // another quality: stays apart
    items.spawn("coin", 1, {0.1f, 2.8f, 0.0f}, {}, 2);  // ...but meets its own
    items.spawn("coin", 1, {0.1f, 2.6f, 0.1f}, {}, 9);  // clamped to the best there is
    run(items, flat, 200);
    REQUIRE(items.size() == 3);
    for (const GroundItem& g : items.items()) {
        if (g.stack.quality == 0) CHECK(g.stack.count == 4);
        if (g.stack.quality == 2) CHECK(g.stack.count == 4);
        if (g.stack.quality == kMaxQuality) CHECK(g.stack.count == 1);
    }
}

TEST_CASE("ground items: a forged piece keeps its shape; other shapes don't merge with it") {
    ForgedShape a;
    a.length = 30;
    a.thick.fill(64);
    a.center.fill(112);
    ForgedShape b = a;
    b.thick[0] = 20;
    GroundItems items;
    items.spawn(ItemStack{"coin", 2, 1, a}, {0.0f, 2.5f, 0.0f}, {});
    items.spawn(ItemStack{"coin", 2, 1, b}, {0.1f, 2.7f, 0.0f}, {});  // another shape: stays apart
    items.spawn(ItemStack{"coin", 1, 1, a}, {0.0f, 2.9f, 0.1f}, {});  // ...but meets its own
    run(items, flat, 200);
    REQUIRE(items.size() == 2);
    for (const GroundItem& g : items.items()) {
        CHECK(g.stack.quality == 1);
        if (g.stack.shape == a) CHECK(g.stack.count == 3);
        if (g.stack.shape == b) CHECK(g.stack.count == 2);
    }
    // Forged weapons are drawn as their weapon model; anything else as before.
    ItemDef sword;
    sword.id = "sword";
    sword.weapon = WeaponClass::Sword;
    ItemDef bow = sword;
    bow.weapon = WeaponClass::Bow;
    CHECK(forgedOnGround(ItemStack{"sword", 1, 1, a}, &sword));
    CHECK_FALSE(forgedOnGround(ItemStack{"sword", 1, 1}, &sword));
    CHECK_FALSE(forgedOnGround(ItemStack{"bow", 1, 1, a}, &bow));
    CHECK_FALSE(forgedOnGround(ItemStack{"sword", 1, 1, a}, nullptr));
}
