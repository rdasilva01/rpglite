#include <doctest/doctest.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <set>
#include <string>
#include <vector>

#include "engine/core/file.h"
#include "engine/platform/time.h"
#include "engine/math/scalar.h"
#include "game/items/items.h"
#include "game/items/loot.h"
#include "game/world/buildings.h"
#include "game/world/chests.h"
#include "game/world/props.h"
#include "game/world/settlements.h"
#include "game/world/terrain.h"
#include "game/world/world.h"

using namespace rpg;
using engine::Vec2;

namespace {

constexpr std::uint32_t kSeed = 1337;
const TerrainLayers kLayers{0, 1, 2, 3, 4, 5, 6, 7, 8};

// Every settlement within `radius` of the origin.
std::vector<SettlementPtr> settlementsAround(std::uint32_t seed, float radius) {
    return settlementsNear(seed, 0.0f, 0.0f, radius);
}

SettlementPtr firstOfKind(const std::vector<SettlementPtr>& all, SettlementKind kind) {
    for (const SettlementPtr& s : all) {
        if (s->kind == kind) return s;
    }
    return nullptr;
}

bool bigProp(PropKind kind) {
    switch (kind) {
        case PropKind::RoundTree:
        case PropKind::PineTree:
        case PropKind::Bush:
        case PropKind::Boulder:
        case PropKind::Rock:
        case PropKind::Stump:
        case PropKind::Log: return true;
        default: return false;
    }
}

std::ptrdiff_t buildingsOfKind(const Settlement& s, BuildingKind kind) {
    return std::count_if(s.buildings.begin(), s.buildings.end(), [&](const Building& b) { return b.kind == kind; });
}

std::ptrdiff_t propsOfKind(const Settlement& s, PropKind kind) {
    return std::count_if(s.props.begin(), s.props.end(), [&](const SettlementProp& p) { return p.kind == kind; });
}

std::vector<ChunkCoord> chunksOf(const Settlement& s) {
    std::vector<ChunkCoord> out;
    const ChunkCoord lo = chunkAt(s.center.x - s.influence, s.center.y - s.influence);
    const ChunkCoord hi = chunkAt(s.center.x + s.influence, s.center.y + s.influence);
    for (int z = lo.z; z <= hi.z; ++z) {
        for (int x = lo.x; x <= hi.x; ++x) out.push_back({x, z});
    }
    return out;
}

}  // namespace

TEST_CASE("settlements: every kind exists, sites are deterministic, and the cache changes nothing") {
    const std::vector<SettlementPtr> a = settlementsAround(kSeed, 2500.0f);
    REQUIRE(firstOfKind(a, SettlementKind::Hut));
    REQUIRE(firstOfKind(a, SettlementKind::Village));
    REQUIRE(firstOfKind(a, SettlementKind::Town));

    clearSettlementCache();
    const std::vector<SettlementPtr> b = settlementsAround(kSeed, 2500.0f);
    REQUIRE(a.size() == b.size());
    std::set<std::uint64_t> ids;
    for (std::size_t i = 0; i < a.size(); ++i) {
        const Settlement& x = *a[i];
        const Settlement& y = *b[i];
        REQUIRE(x.id == y.id);
        REQUIRE(ids.insert(x.id).second);
        CHECK(x.name == y.name);
        CHECK(x.center.x == y.center.x);
        CHECK(x.center.y == y.center.y);
        CHECK(x.radius == y.radius);
        REQUIRE(x.buildings.size() == y.buildings.size());
        REQUIRE(x.props.size() == y.props.size());
        CHECK(x.chests.size() == y.chests.size());
        CHECK(x.strips.size() == y.strips.size());
        for (std::size_t k = 0; k < x.buildings.size(); ++k) {
            CHECK(x.buildings[k].center.x == y.buildings[k].center.x);
            CHECK(x.buildings[k].baseHeight == y.buildings[k].baseHeight);
            CHECK(x.buildings[k].roofLook == y.buildings[k].roofLook);
        }
        // The id knows its cell.
        const float cell = x.kind == SettlementKind::Hut ? kHutCell : kRegionCell;
        CHECK(x.cellX() == static_cast<int>(std::floor(x.center.x / cell)));
        CHECK(x.cellZ() == static_cast<int>(std::floor(x.center.y / cell)));
    }

    // Another seed, other settlements.
    const std::vector<SettlementPtr> other = settlementsAround(kSeed + 1, 2500.0f);
    REQUIRE(!other.empty());
    CHECK((other.size() != a.size() || other[0]->center.x != a[0]->center.x));
}

TEST_CASE("settlements: sizes by kind, and they stay inside their own cell") {
    for (const SettlementPtr& s : settlementsAround(kSeed, 2500.0f)) {
        INFO(s->name);
        const float cell = s->kind == SettlementKind::Hut ? kHutCell : kRegionCell;
        const float x0 = static_cast<float>(s->cellX()) * cell, z0 = static_cast<float>(s->cellZ()) * cell;
        CHECK(s->center.x - s->influence >= x0);
        CHECK(s->center.x + s->influence <= x0 + cell);
        CHECK(s->center.y - s->influence >= z0);
        CHECK(s->center.y + s->influence <= z0 + cell);
        CHECK(s->influence > s->radius);
        switch (s->kind) {
            case SettlementKind::Hut:
                CHECK(s->buildings.size() == 1);
                CHECK(s->buildings[0].kind == BuildingKind::Hut);
                break;
            case SettlementKind::Village:
                CHECK(s->buildings.size() >= 4);
                CHECK(s->buildings.size() <= 12);
                break;
            case SettlementKind::Town: {
                CHECK(s->buildings.size() >= 12);
                CHECK(s->buildings.size() <= 40);
                CHECK(!s->stalls.empty());
                const auto taverns = std::count_if(s->buildings.begin(), s->buildings.end(),
                                                   [](const Building& b) { return b.kind == BuildingKind::Tavern; });
                CHECK(taverns <= 1);
                break;
            }
        }
        // Buildings don't overlap each other.
        for (std::size_t i = 0; i < s->buildings.size(); ++i) {
            for (std::size_t j = i + 1; j < s->buildings.size(); ++j) {
                const Building& a = s->buildings[i];
                const Building& b = s->buildings[j];
                CHECK_FALSE(a.contains(b.center, 0.0f));
                CHECK(a.distance(b.door()) > 0.0f);
            }
        }
    }
}

TEST_CASE("settlements: only on dry land below the mountains, and the ground they shape is gentle") {
    for (const SettlementPtr& s : settlementsAround(kSeed, 2500.0f)) {
        INFO(s->name);
        CHECK(rawTerrainHeight(kSeed, s->center.x, s->center.y) > kSeaLevel + 1.5f);
        CHECK(s->baseHeight < 32.0f);
        for (const Building& b : s->buildings) {
            CHECK(b.baseHeight > kSeaLevel + 0.8f);
            const SurfacePoint door = terrainSurface(kSeed, b.doorFront().x, b.doorFront().y);
            CHECK(door.normal.y > 0.85f);
        }
    }
}

TEST_CASE("settlements: flat pads under buildings, blending into the land without steps") {
    const std::vector<SettlementPtr> all = settlementsAround(kSeed, 2000.0f);
    int checked = 0;
    for (const SettlementPtr& s : all) {
        INFO(s->name);
        for (const Building& b : s->buildings) {
            // The smooth height is the pad's under the walls...
            for (const Vec2 l : {Vec2{0, 0}, Vec2{-1, -1}, Vec2{1, -1}, Vec2{1, 1}, Vec2{-1, 1}}) {
                const Vec2 p = b.center + Vec2{std::cos(b.yaw) * l.x * b.halfSize.x + std::sin(b.yaw) * l.y * b.halfSize.y,
                                               -std::sin(b.yaw) * l.x * b.halfSize.x + std::cos(b.yaw) * l.y * b.halfSize.y};
                CHECK(std::fabs(terrainHeight(kSeed, p.x, p.y) - b.baseHeight) < (l.x == 0.0f ? 0.1f : 0.3f));
                // ...and the rendered mesh stays within the plinth (1.6 m deep) and the floor.
                const float surface = terrainSurfaceHeight(kSeed, p.x, p.y);
                CHECK(surface < b.floorHeight() + 0.05f);
                CHECK(surface > b.baseHeight - 0.8f);
            }
            ++checked;
        }
        // No cliffs: walk out from the center past the shaped area in small steps.
        for (int ray = 0; ray < 12; ++ray) {
            const float a = engine::kTwoPi * static_cast<float>(ray) / 12.0f;
            const Vec2 d{std::cos(a), std::sin(a)};
            float previous = terrainHeight(kSeed, s->center.x, s->center.y);
            for (float r = 0.25f; r < s->influence + 1.0f; r += 0.25f) {
                const Vec2 p = s->center + d * r;
                const float h = terrainHeight(kSeed, p.x, p.y);
                REQUIRE(std::fabs(h - previous) < 0.3f);  // no cliffs
                previous = h;
            }
            // Past the influence, the terrain is the raw terrain.
            const Vec2 out = s->center + d * (s->influence + 0.5f);
            CHECK(terrainHeight(kSeed, out.x, out.y) == rawTerrainHeight(kSeed, out.x, out.y));
        }
        // The rendered grid (4 m) inside the settled area has no cliffs either.
        for (const ChunkCoord c : chunksOf(*s)) {
            const ChunkGround ground(kSeed, c);
            for (int j = 0; j < kChunkQuads; ++j) {
                for (int i = 0; i < kChunkQuads; ++i) {
                    const Vec2 p{ground.originX() + static_cast<float>(i) * kQuadSize,
                                 ground.originZ() + static_cast<float>(j) * kQuadSize};
                    if (!s->contains(p)) continue;
                    CHECK(std::fabs(ground.height(i + 1, j) - ground.height(i, j)) < 2.5f);
                    CHECK(std::fabs(ground.height(i, j + 1) - ground.height(i, j)) < 2.5f);
                }
            }
        }
    }
    CHECK(checked > 20);
}

TEST_CASE("settlements: chunks across a town still match exactly at their edges") {
    const SettlementPtr town = firstOfKind(settlementsAround(kSeed, 2500.0f), SettlementKind::Town);
    REQUIRE(town);
    const ChunkCoord c = chunkAt(town->center.x, town->center.y);
    const ChunkMeshData center = generateChunk(kSeed, c, kLayers);
    const ChunkMeshData east = generateChunk(kSeed, {c.x + 1, c.z}, kLayers);
    const ChunkMeshData south = generateChunk(kSeed, {c.x, c.z + 1}, kLayers);
    const auto vertex = [](const ChunkMeshData& m, int i, int j) {
        return m.vertices[static_cast<std::size_t>(j * (kChunkQuads + 1) + i)];
    };
    for (int k = 0; k <= kChunkQuads; ++k) {
        REQUIRE(vertex(center, kChunkQuads, k).position.y == vertex(east, 0, k).position.y);
        REQUIRE(vertex(center, k, kChunkQuads).position.y == vertex(south, k, 0).position.y);
    }
}

TEST_CASE("settlements: nature keeps off buildings, paths and plazas; their own props come in") {
    const std::vector<SettlementPtr> all = settlementsAround(kSeed, 1800.0f);
    for (const SettlementKind kind : {SettlementKind::Hut, SettlementKind::Village, SettlementKind::Town}) {
        const SettlementPtr s = firstOfKind(all, kind);
        REQUIRE(s);
        INFO(s->name);
        std::vector<int> found(kPropKindCount, 0);
        const auto planted = [&](const PropInstance& p) {  // one of the settlement's own (trees, stumps...)
            return std::any_of(s->props.begin(), s->props.end(), [&](const SettlementProp& sp) {
                return sp.kind == p.kind && std::fabs(sp.position.x - p.position.x) < 1e-3f &&
                       std::fabs(sp.position.y - p.position.z) < 1e-3f;
            });
        };
        for (const ChunkCoord coord : chunksOf(*s)) {
            for (const PropInstance& p : placeProps(kSeed, coord)) {
                const Vec2 at{p.position.x, p.position.z};
                if (planted(p)) {
                    ++found[static_cast<std::size_t>(p.kind)];
                    continue;
                }
                for (const Building& b : s->buildings) {
                    REQUIRE(b.distance(at) > (bigProp(p.kind) ? 3.0f : 0.3f));
                }
                for (const GroundStrip& strip : s->strips) {
                    const Vec2 ab = strip.b - strip.a;
                    const float t = std::clamp(engine::dot(at - strip.a, ab) / std::max(engine::dot(ab, ab), 1e-6f), 0.0f, 1.0f);
                    const float half = strip.halfWidthA + (strip.halfWidthB - strip.halfWidthA) * t;
                    REQUIRE(engine::length(at - (strip.a + ab * t)) > half - 0.05f);
                }
                INFO(propInfo(p.kind).name << " at " << at.x << ", " << at.y << ", " << engine::length(at - s->center)
                                           << " from the center, radius " << s->radius);
                if (bigProp(p.kind) && kind == SettlementKind::Town) REQUIRE_FALSE(s->contains(at));
            }
        }
        // The settlement's own props are all there.
        std::vector<int> expected(kPropKindCount, 0);
        for (const SettlementProp& p : s->props) ++expected[static_cast<std::size_t>(p.kind)];
        for (std::size_t k = 0; k < kPropKindCount; ++k) CHECK(found[k] == expected[k]);
    }
    // Settlement props never show up in the wild.
    for (int cz = -3; cz <= 3; ++cz) {
        for (int cx = -3; cx <= 3; ++cx) {
            for (const PropInstance& p : placeProps(kSeed, {cx * 5, cz * 5})) {
                if (propInfo(p.kind).settlement) CHECK(settlementAt(kSeed, p.position.x, p.position.z, 30.0f));
            }
        }
    }
}

TEST_CASE("settlements: buildings and walls collide, and you can walk out of every door") {
    const std::vector<SettlementPtr> all = settlementsAround(kSeed, 2500.0f);
    const SettlementPtr town = firstOfKind(all, SettlementKind::Town);
    REQUIRE(town);
    World world(false);
    world.reset(kSeed, kLayers, nullptr);
    world.preload({town->center.x, 0.0f, town->center.y});
    int boxes = 0;
    for (const Building& b : town->buildings) {
        std::vector<Collider> near;
        world.collidersNear(b.center.x, b.center.y, 0.5f, near);
        const bool blocked = std::any_of(near.begin(), near.end(), [&](const Collider& c) {
            Vec2 p = b.center;
            return c.top > b.baseHeight + 1.0f && pushOut(p, 0.3f, c);
        });
        if (b.kind != BuildingKind::MarketHall) {
            CHECK(blocked);
            ++boxes;
        }
        // The spot in front of the door is free.
        std::vector<Collider> atDoor;
        const Vec2 front = b.doorFront();
        world.collidersNear(front.x, front.y, 0.3f, atDoor);
        for (const Collider& c : atDoor) {
            Vec2 p = front;
            CHECK_FALSE(pushOut(p, 0.25f, c));
        }
    }
    CHECK(boxes > 10);
    // Model and colliders exist for every building.
    const BuildingLook look = BuildingLook::make([](std::string_view) { return -1; });
    for (const Building& b : town->buildings) {
        const engine::MeshData m = buildingModel(b, look);
        CHECK(m.vertices.size() > 100);
        CHECK(m.indices.size() % 3 == 0);
        std::vector<Collider> colliders;
        appendBuildingColliders(b, colliders);
        CHECK(!colliders.empty());
    }
}

TEST_CASE("settlements: queries find what they should") {
    const std::vector<SettlementPtr> all = settlementsAround(kSeed, 2500.0f);
    for (const SettlementPtr& s : all) {
        INFO(s->name);
        const SettlementPtr at = settlementAt(kSeed, s->center.x, s->center.y);
        REQUIRE(at);
        CHECK(at->id == s->id);
        const std::vector<SettlementPtr> inChunk = settlementsInChunk(kSeed, chunkAt(s->center.x, s->center.y));
        CHECK(std::any_of(inChunk.begin(), inChunk.end(), [&](const SettlementPtr& o) { return o->id == s->id; }));
        std::size_t buildings = 0;
        std::size_t walls = 0;
        for (const ChunkCoord c : chunksOf(*s)) {
            for (const BuildingRef& ref : buildingsInChunk(kSeed, c)) {
                if (ref.settlement->id != s->id) continue;
                (ref.wall ? walls : buildings) += 1;
                CHECK(&ref.building() == &(ref.wall ? s->walls : s->buildings)[static_cast<std::size_t>(ref.index)]);
            }
        }
        CHECK(buildings == s->buildings.size());
        CHECK(walls == s->walls.size());
        CHECK((s->kind == SettlementKind::Town) == !s->walls.empty());
        CHECK(settlementGroundAt(kSeed, s->buildings[0].center.x, s->buildings[0].center.y) == SettlementGround::Paved);
        // Spots: every building has its door spot; towns have vendors at their stalls.
        const std::ptrdiff_t doors =
            std::count_if(s->spots.begin(), s->spots.end(), [](const SettlementSpot& p) { return p.kind == SpotKind::Door; });
        const std::ptrdiff_t halls = std::count_if(s->buildings.begin(), s->buildings.end(),
                                                   [](const Building& b) { return b.kind == BuildingKind::MarketHall; });
        CHECK(doors == static_cast<std::ptrdiff_t>(s->buildings.size()) - halls);
        const std::ptrdiff_t vendors =
            std::count_if(s->spots.begin(), s->spots.end(), [](const SettlementSpot& p) { return p.kind == SpotKind::Vendor; });
        CHECK(vendors == static_cast<std::ptrdiff_t>(s->stalls.size()));
        CHECK(engine::length(s->heart - s->center) < s->radius);
    }
    const SettlementPtr town = nearestSettlement(kSeed, 0.0f, 0.0f, SettlementKind::Town, 4000.0f);
    REQUIRE(town);
    CHECK(town->kind == SettlementKind::Town);
    const SettlementPtr hut = nearestSettlement(kSeed, 0.0f, 0.0f, SettlementKind::Hut, 4000.0f);
    REQUIRE(hut);
    CHECK(hut->kind == SettlementKind::Hut);
}

TEST_CASE("settlements: names are pleasant, varied and stable") {
    std::set<std::string> names;
    for (std::uint32_t h = 0; h < 300; ++h) {
        for (const SettlementKind kind : {SettlementKind::Hut, SettlementKind::Village, SettlementKind::Town}) {
            const std::string name = settlementName(h, kind);
            INFO(name);
            REQUIRE(name == settlementName(h, kind));
            REQUIRE(name.size() >= 4);
            REQUIRE(name.size() <= 28);
            REQUIRE(std::isupper(static_cast<unsigned char>(name[0])));
            for (const char c : name) REQUIRE((std::isalpha(static_cast<unsigned char>(c)) || c == ' ' || c == '\''));
            names.insert(name);
        }
    }
    CHECK(names.size() > 550);
    // Pinned, like noise_test pins hashes: if these change, every world's names changed.
    CHECK(settlementName(7, SettlementKind::Village) == "Little Ferncott");
    CHECK(settlementName(7, SettlementKind::Town) == "Old Fernkeep");
    CHECK(settlementName(7, SettlementKind::Hut) == "Odo's Lodge");
    const SettlementPtr town = firstOfKind(settlementsAround(kSeed, 2500.0f), SettlementKind::Town);
    REQUIRE(town);
    clearSettlementCache();
    CHECK(firstOfKind(settlementsAround(kSeed, 2500.0f), SettlementKind::Town)->name == town->name);
}

TEST_CASE("settlements: chests sit in their chunk, outside the buildings, with real loot tables") {
    const std::optional<std::string> itemsText = engine::readTextFile(RPGLITE_ASSET_DIR "/data/items.txt");
    const std::optional<std::string> lootText = engine::readTextFile(RPGLITE_ASSET_DIR "/data/loot.txt");
    REQUIRE(itemsText);
    REQUIRE(lootText);
    ItemDb db;
    LootTables loot;
    std::vector<std::string> errors;
    REQUIRE(ItemDb::parse(*itemsText, db, errors));
    REQUIRE(LootTables::parse(*lootText, loot, errors));

    int chests = 0;
    std::set<std::uint64_t> ids;
    for (const SettlementPtr& s : settlementsAround(kSeed, 1500.0f)) {
        for (const ChunkCoord c : chunksOf(*s)) {
            const ChunkGround ground(kSeed, c);
            const std::vector<ChestPlacement> a = settlementChestsFor(ground);
            const std::vector<ChestPlacement> b = settlementChestsFor(ground);
            REQUIRE(a.size() == b.size());
            for (std::size_t i = 0; i < a.size(); ++i) {
                const ChestPlacement& p = a[i];
                CHECK(p.id == b[i].id);
                CHECK(chunkAt(p.position.x, p.position.z) == c);
                CHECK(loot.find(p.lootTable) != nullptr);
                ids.insert(p.id);
                for (const Building& building : s->buildings) CHECK(building.distance({p.position.x, p.position.z}) > 0.3f);
                ++chests;
            }
        }
    }
    CHECK(chests > 3);
    CHECK(ids.size() == static_cast<std::size_t>(chests));
}

TEST_CASE("settlements: ground paint lies on the rendered ground and faces up") {
    const SettlementPtr town = firstOfKind(settlementsAround(kSeed, 2500.0f), SettlementKind::Town);
    REQUIRE(town);
    const ChunkGround ground(kSeed, chunkAt(town->center.x, town->center.y));
    std::vector<TerrainVertex> vertices;
    std::vector<std::uint32_t> indices;
    appendGroundPaint(ground, kLayers, vertices, indices);
    REQUIRE(!vertices.empty());
    REQUIRE(indices.size() % 3 == 0);
    for (const TerrainVertex& v : vertices) {
        const float h = ground.sample(v.position.x, v.position.z).height;
        REQUIRE(v.position.y - h > 0.02f);
        REQUIRE(v.position.y - h < 0.06f);
        REQUIRE((v.layer == 6.0f || v.layer == 7.0f || v.layer == 8.0f));
    }
    for (std::size_t t = 0; t < indices.size(); t += 3) {
        const engine::Vec3 a = vertices[indices[t]].position, b = vertices[indices[t + 1]].position,
                           c = vertices[indices[t + 2]].position;
        REQUIRE(engine::cross(b - a, c - a).y > 0.0f);
    }
}

// Stats for tuning; run with: rpglite_tests -tc="settlements: dump*" --no-skip
TEST_CASE("settlements: dump" * doctest::skip()) {
    for (const std::uint32_t seed : {1337u, 42u, 7u}) {
        int huts = 0, villages = 0, towns = 0, buildings = 0;
        const std::vector<SettlementPtr> all = settlementsAround(seed, 3000.0f);
        for (const SettlementPtr& s : all) {
            huts += s->kind == SettlementKind::Hut;
            villages += s->kind == SettlementKind::Village;
            towns += s->kind == SettlementKind::Town;
            buildings += static_cast<int>(s->buildings.size());
            if (s->kind != SettlementKind::Hut) {
                MESSAGE(s->name << " " << settlementKindName(s->kind) << " at " << s->center.x << "," << s->center.y
                                << " r " << s->radius << " infl " << s->influence << " buildings " << s->buildings.size()
                                << " props " << s->props.size() << " chests " << s->chests.size() << " stalls "
                                << s->stalls.size() << " walls " << s->walls.size() << " taverns "
                                << buildingsOfKind(*s, BuildingKind::Tavern) << " halls "
                                << buildingsOfKind(*s, BuildingKind::MarketHall) << " crops "
                                << propsOfKind(*s, PropKind::CropRow) << " fences " << propsOfKind(*s, PropKind::Fence)
                                << " barrels " << propsOfKind(*s, PropKind::Barrel));
            }
        }
        MESSAGE("seed " << seed << ": " << huts << " huts, " << villages << " villages, " << towns << " towns, "
                        << buildings << " buildings in 6x6 km");
    }
}

// Timing for tuning (meaningful in Release): rpglite_tests -tc="settlements: timing" --no-skip
TEST_CASE("settlements: timing" * doctest::skip()) {
    const auto ms = [](std::uint64_t a, std::uint64_t b) { return static_cast<double>(b - a) * 1e-6; };
    clearSettlementCache();
    std::uint64_t t0 = engine::nowNs();
    const SettlementPtr town = nearestSettlement(kSeed, -668.0f, -1341.0f, SettlementKind::Town, 600.0f);
    std::uint64_t t1 = engine::nowNs();
    REQUIRE(town);
    MESSAGE("layout of " << town->name << " (" << town->buildings.size() << " buildings) and its cell neighbors: "
                         << ms(t0, t1) << " ms");
    const BuildingLook look = BuildingLook::make([](std::string_view) { return 0; });
    t0 = engine::nowNs();
    std::size_t vertices = 0;
    for (const Building& b : town->buildings) vertices += buildingModel(b, look).vertices.size();
    for (const Building& b : town->walls) vertices += buildingModel(b, look).vertices.size();
    t1 = engine::nowNs();
    MESSAGE("models: " << ms(t0, t1) << " ms, " << vertices << " vertices");
    double ground = 0.0, props = 0.0, paint = 0.0, plain = 0.0;
    int chunks = 0;
    for (const ChunkCoord c : chunksOf(*town)) {
        t0 = engine::nowNs();
        const ChunkGround g(kSeed, c);
        t1 = engine::nowNs();
        ground += ms(t0, t1);
        t0 = engine::nowNs();
        const std::vector<PropInstance> p = placeProps(g);
        t1 = engine::nowNs();
        props += ms(t0, t1);
        std::vector<TerrainVertex> v;
        std::vector<std::uint32_t> i;
        t0 = engine::nowNs();
        appendGroundPaint(g, kLayers, v, i);
        t1 = engine::nowNs();
        paint += ms(t0, t1);
        ++chunks;
    }
    for (int k = 0; k < 20; ++k) {
        t0 = engine::nowNs();
        const ChunkGround g(kSeed, {100 + k, 300});
        const std::vector<PropInstance> p = placeProps(g);
        t1 = engine::nowNs();
        plain += ms(t0, t1);
    }
    MESSAGE("per town chunk: ground " << ground / chunks << " ms, props " << props / chunks << " ms, paint " << paint / chunks
                                      << " ms; a wild chunk (ground + props): " << plain / 20 << " ms");
}
