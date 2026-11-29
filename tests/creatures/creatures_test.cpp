#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <set>
#include <string>
#include <vector>

#include "engine/core/file.h"
#include "engine/math/scalar.h"
#include "engine/platform/time.h"
#include "engine/proc/material_library.h"
#include "game/character/character_anim.h"
#include "game/creatures/creature_anim.h"
#include "game/creatures/creature_builder.h"
#include "game/creatures/creature_db.h"
#include "game/creatures/creature_spawn.h"
#include "game/creatures/creatures.h"
#include "game/items/loot.h"
#include "game/world/settlements.h"

using namespace rpg;
using engine::Vec2;
using engine::Vec3;

namespace {

constexpr float kDt = 1.0f / 60.0f;

const CreatureDb& gameDb() {
    static const CreatureDb parsed = [] {
        CreatureDb out;
        std::vector<std::string> errors;
        const std::optional<std::string> text = engine::readTextFile(RPGLITE_ASSET_DIR "/data/creatures.txt");
        if (text) CreatureDb::parse(*text, out, errors);
        return out;
    }();
    return parsed;
}

// Small species for behaviour tests, so tuning the game's data doesn't break them.
const char* kTestSpecies = R"(
creature grazer
  body quadruped
  paint body=Cream
  temper skittish
  speed 1 5
  senses alert=12 flee=30
  group herd 5
  roam 15
  loot test_drop

creature hunter
  body quadruped
  paint body=Stone
  temper aggressive
  speed 1.5 7
  attack damage=7 range=0.9 cooldown=1.5 windup=0.4 knockback=4
  senses alert=16 leash=40
  group alone 1

creature tusker
  body quadruped
  temper neutral
  speed 1.2 5.5
  attack damage=10 range=0.8 cooldown=1.8 windup=0.5 knockback=6
  senses alert=8 leash=25
  group herd 2
  roam 10
)";

const CreatureDb& testDb() {
    static const CreatureDb parsed = [] {
        CreatureDb out;
        std::vector<std::string> errors;
        CreatureDb::parse(kTestSpecies, out, errors);
        return out;
    }();
    return parsed;
}

const GroundFn kFlat = [](float, float) { return 2.0f; };

CreatureWorld flatWorld() {
    CreatureWorld w;
    w.ground = kFlat;
    return w;
}

CreaturePlayer playerAt(Vec2 p) {
    CreaturePlayer player;
    player.position = {p.x, 2.0f, p.y};
    return player;
}

SpawnGroup groupAt(int species, Vec2 home, int count, std::uint64_t base) {
    SpawnGroup g;
    g.id = base | 0x80u;
    g.species = species;
    g.home = home;
    g.roam = 15.0f;
    for (int i = 0; i < count; ++i) {
        SpawnMember m;
        m.id = base + static_cast<std::uint64_t>(i) + 1;
        const float a = 2.4f * static_cast<float>(i);
        m.position = home + Vec2{std::cos(a), std::sin(a)} * (1.6f * std::sqrt(static_cast<float>(i)));
        g.members.push_back(m);
    }
    return g;
}

std::vector<const Creature*> living(const Creatures& cs) {
    std::vector<const Creature*> out;
    for (const auto& c : cs.all()) {
        if (c->alive()) out.push_back(c.get());
    }
    return out;
}

Vec2 xz(Vec3 p) {
    return {p.x, p.z};
}

float averageDistance(const Creatures& cs, Vec2 from) {
    float sum = 0.0f;
    int n = 0;
    for (const Creature* c : living(cs)) {
        sum += engine::length(xz(c->body.position) - from);
        ++n;
    }
    return n ? sum / static_cast<float>(n) : 0.0f;
}

// The lowest point of a creature's mesh in a pose (model space).
float lowestPoint(const CreatureBuild& b, const engine::Pose& pose) {
    BoneMatrices transforms, skin;
    poseMatrices(b.rig, pose, transforms, skin);
    float low = 1e9f;
    for (const engine::SkinnedVertex& v : b.mesh.vertices) {
        low = std::min(low, engine::transformPoint(skin[v.bone], v.position).y);
    }
    return low;
}

}  // namespace

// --- data ---------------------------------------------------------------------------------------

TEST_CASE("creatures: the data file parses, names real materials and loot, and every species builds") {
    const std::optional<std::string> text = engine::readTextFile(RPGLITE_ASSET_DIR "/data/creatures.txt");
    REQUIRE(text);
    CreatureDb db;
    std::vector<std::string> errors;
    CHECK(CreatureDb::parse(*text, db, errors));
    for (const std::string& e : errors) MESSAGE(e);
    CHECK(db.size() >= 10);
    std::set<CreatureKind> kinds;
    std::set<BodyPlan> plans;
    for (const CreatureDef& def : db.species()) {
        kinds.insert(def.kind);
        plans.insert(def.plan);
    }
    CHECK(kinds.size() == 2);
    CHECK(plans.size() == 4);

    // Materials and loot tables it names exist.
    const std::optional<std::string> materials = engine::readTextFile(RPGLITE_ASSET_DIR "/data/materials.txt");
    REQUIRE(materials);
    engine::MaterialLibrary library;
    std::vector<std::string> materialErrors;
    CHECK(engine::parseMaterialLibrary(*materials, [](std::string_view name) { return findColor(name); }, library,
                                       materialErrors));
    for (const std::string& name : db.materials()) {
        const bool found = std::any_of(library.materials.begin(), library.materials.end(),
                                       [&](const auto& m) { return m.name == name; });
        CHECK_MESSAGE(found, "missing material ", name);
    }
    const std::optional<std::string> lootText = engine::readTextFile(RPGLITE_ASSET_DIR "/data/loot.txt");
    REQUIRE(lootText);
    LootTables loot;
    std::vector<std::string> lootErrors;
    CHECK(LootTables::parse(*lootText, loot, lootErrors));
    for (const CreatureDef& def : db.species()) {
        if (!def.loot.empty()) CHECK_MESSAGE(loot.find(def.loot) != nullptr, def.id, " drops ", def.loot);
    }

    for (const CreatureDef& def : db.species()) {
        INFO(def.id);
        for (const std::uint32_t features : {0u, allFeatures(def)}) {
            for (int look = 0; look < static_cast<int>(def.looks.size()); ++look) {
                const CreatureBuild b = buildCreature(def, look, features, {});
                CHECK_FALSE(b.mesh.vertices.empty());
                CHECK(b.rig.size() <= static_cast<std::size_t>(kMaxCharacterBones));
                for (const engine::SkinnedVertex& v : b.mesh.vertices) CHECK(v.bone < b.rig.size());
                // Standing on its feet, not floating, not sunk.
                CHECK(b.shape.boundsMin.y > -0.02f);
                CHECK(b.shape.boundsMin.y < 0.03f);
                CHECK(b.shape.height > 0.15f);
                CHECK(b.shape.boundsMax.y >= b.shape.height - 0.01f);
            }
        }
        // The shape the simulation uses matches the built one.
        const CreatureShape shape = creatureShape(def);
        const CreatureBuild b = buildCreature(def, 0, allFeatures(def), {});
        CHECK(shape.bones.root == b.shape.bones.root);
        CHECK(shape.bones.head == b.shape.bones.head);
        CHECK(shape.bones.legBR == b.shape.bones.legBR);
        CHECK(shape.bones.tail2 == b.shape.bones.tail2);
        CHECK(shape.height == doctest::Approx(b.shape.height));
        CHECK(shape.radius == doctest::Approx(b.shape.radius));
    }
}

TEST_CASE("creatures: bad lines report their line numbers") {
    const char* text = R"(creature ok
  body quadruped length=0.9
  paint body=Cream belly=cloth_cream
  look white weight=2
creature broken
  body tentacles
  paint toes=Cream
  paint body=skin
  feature ears wobbly
  speed 3 1
  group swarm 3
  habitat forest=0.8-0.2
  settlements near
  wings yes
creature ok
creature nobody
  name Nobody
)";
    CreatureDb db;
    std::vector<std::string> errors;
    CHECK_FALSE(CreatureDb::parse(text, db, errors));
    const auto hasLine = [&](int line) {
        const std::string prefix = "line " + std::to_string(line) + ":";
        return std::any_of(errors.begin(), errors.end(), [&](const std::string& e) { return e.starts_with(prefix); });
    };
    for (const int line : {6, 7, 8, 9, 10, 11, 12, 13, 14, 15}) CHECK_MESSAGE(hasLine(line), "line ", line);
    CHECK_FALSE(hasLine(2));
    CHECK_FALSE(hasLine(3));
    CHECK_FALSE(hasLine(4));
    CHECK(std::any_of(errors.begin(), errors.end(), [](const std::string& e) { return e.find("'nobody' has no 'body'") != std::string::npos; }));
    // The good parts are there.
    const CreatureDef* ok = db.find("ok");
    REQUIRE(ok);
    CHECK(ok->body.length == doctest::Approx(0.9f));
    CHECK(ok->paint(CreaturePart::Belly, 0) == Dye::ofMaterial("cloth_cream"));
    CHECK(ok->paint(CreaturePart::Snout, 0) == Dye::ofColor(Pal::Cream));  // snout -> head -> body
    CHECK(ok->looks.size() == 1);
}

// --- spawning -------------------------------------------------------------------------------------

TEST_CASE("creatures: spawning is a pure function of the cell and respects habitats") {
    const CreatureDb& db = gameDb();
    REQUIRE_FALSE(db.empty());
    for (const std::uint32_t seed : {1337u, 42u}) {
        std::set<int> species;
        std::set<std::uint64_t> ids;
        int groups = 0;
        for (int cz = -6; cz < 6; ++cz) {
            for (int cx = -6; cx < 6; ++cx) {
                clearSettlementCache();
                const std::vector<SpawnGroup> a = spawnGroupsInCell(seed, cx, cz, db);
                clearSettlementCache();
                const std::vector<SpawnGroup> b = spawnGroupsInCell(seed, cx, cz, db);
                REQUIRE(a.size() == b.size());
                for (std::size_t i = 0; i < a.size(); ++i) {
                    CHECK(a[i].id == b[i].id);
                    CHECK(a[i].species == b[i].species);
                    REQUIRE(a[i].members.size() == b[i].members.size());
                    for (std::size_t m = 0; m < a[i].members.size(); ++m) {
                        CHECK(a[i].members[m].id == b[i].members[m].id);
                        CHECK(a[i].members[m].position.x == b[i].members[m].position.x);
                        CHECK(a[i].members[m].position.y == b[i].members[m].position.y);
                        CHECK(a[i].members[m].appearance.look == b[i].members[m].appearance.look);
                        CHECK(a[i].members[m].appearance.features == b[i].members[m].appearance.features);
                    }
                }
                for (const SpawnGroup& g : a) {
                    ++groups;
                    species.insert(g.species);
                    const CreatureDef& def = db.species()[static_cast<std::size_t>(g.species)];
                    INFO(def.id, " at ", g.home.x, ", ", g.home.y);
                    CHECK(static_cast<int>(g.members.size()) <= def.groupMax);
                    for (const SpawnMember& m : g.members) {
                        CHECK(ids.insert(m.id).second);  // unique
                        // Dry land, never deep water.
                        CHECK(terrainSurface(seed, m.position.x, m.position.y).height >= kSeaLevel + 0.3f);
                        CHECK(engine::length(m.position - g.home) < 30.0f);
                        // Monsters and wolves stay away from settlements; farm animals stay near.
                        const HabitatSample s = sampleHabitat(seed, m.position.x, m.position.y);
                        if (def.settlements == SettlementRule::Away) {
                            CHECK(s.nearestGap() >= def.settlementDistance * 0.6f - 0.01f);
                        }
                        if (def.settlements == SettlementRule::Near) CHECK(s.nearestGap() <= def.settlementDistance + 30.0f);
                        if (def.kind == CreatureKind::Monster) CHECK(s.nearestGap() > 0.0f);
                    }
                    // The group's home itself fits the species.
                    CHECK(habitatFits(def, sampleHabitat(seed, g.home.x, g.home.y)));
                }
            }
        }
        CHECK(groups >= 20);
        CHECK(species.size() >= 4);
    }
}

TEST_CASE("creatures: ids pack the cell, attempt and member") {
    CHECK(creatureId(0, 0, 0, 0) != 0);
    CHECK(creatureGroupId(0, 0, 0) != 0);
    CHECK(creatureId(-3, 7, 2, 4) != creatureId(-3, 7, 2, 5));
    CHECK(creatureId(-3, 7, 2, 4) != creatureId(-3, 7, 3, 4));
    CHECK(creatureId(-3, 7, 2, 4) != creatureId(3, 7, 2, 4));
    CHECK(creatureGroupId(-3, 7, 2) != creatureId(-3, 7, 2, 0));
    CHECK(spawnCellOf(-0.5f) == -1);
    CHECK(spawnCellOf(kSpawnCell * 2.5f) == 2);
}

// --- behaviour ------------------------------------------------------------------------------------

TEST_CASE("creatures: a herd stays together, apart, and wanders") {
    Creatures cs;
    cs.spawnGroup(groupAt(0, {0.0f, 0.0f}, 5, 0x1000), testDb(), kFlat);
    REQUIRE(cs.size() == 5);
    const CreaturePlayer player = playerAt({70.0f, 0.0f});  // in range to simulate, too far to notice
    const CreatureWorld world = flatWorld();
    CreatureEvents events;
    Vec3 leaderStart = cs.all().front()->body.position;
    float leaderMoved = 0.0f;
    for (int i = 0; i < 60 * 90; ++i) {
        cs.tick(kDt, player, world, events);
        if (i % 300 == 299) {
            const std::vector<const Creature*> herd = living(cs);
            const Creature* leader = herd.front();
            leaderMoved = std::max(leaderMoved, engine::length(leader->body.position - leaderStart));
            for (const Creature* c : herd) {
                CHECK(engine::length(xz(c->body.position)) < 15.0f + 10.0f);                  // near home
                CHECK(engine::length(c->body.position - leader->body.position) < 12.0f);      // with the leader
                CHECK(c->body.position.y == doctest::Approx(2.0f).epsilon(0.01));             // on the ground
            }
        }
    }
    CHECK(events.attacks.empty());
    CHECK(leaderMoved > 2.0f);  // it went somewhere
    // Nobody stands inside anybody.
    const std::vector<const Creature*> herd = living(cs);
    for (std::size_t i = 0; i < herd.size(); ++i) {
        for (std::size_t j = i + 1; j < herd.size(); ++j) {
            CHECK(engine::length(xz(herd[i]->body.position) - xz(herd[j]->body.position)) > 0.4f);
        }
    }
}

TEST_CASE("creatures: skittish ones watch the player, then flee together") {
    Creatures cs;
    cs.spawnGroup(groupAt(0, {0.0f, 0.0f}, 5, 0x2000), testDb(), kFlat);
    const CreatureWorld world = flatWorld();
    CreatureEvents events;
    const Vec2 p{9.0f, 0.0f};
    const float before = averageDistance(cs, p);
    bool watched = false, fled = false;
    for (int i = 0; i < 60 * 8; ++i) {
        cs.tick(kDt, playerAt(p), world, events);
        for (const Creature* c : living(cs)) {
            watched = watched || c->state == Creature::State::Watch;
            fled = fled || c->state == Creature::State::Flee;
        }
    }
    CHECK(watched);
    CHECK(fled);
    const float after = averageDistance(cs, p);
    CHECK(after > before + 10.0f);
    CHECK(after > 12.0f);
    // Standing still farther than half the alert radius goes unnoticed.
    Creatures calm;
    calm.spawnGroup(groupAt(0, {0.0f, 0.0f}, 3, 0x2100), testDb(), kFlat);
    CreaturePlayer still = playerAt({9.5f, 0.0f});
    still.moving = false;
    for (int i = 0; i < 60 * 4; ++i) calm.tick(kDt, still, world, events);
    for (const Creature* c : living(calm)) CHECK(c->state != Creature::State::Flee);
}

TEST_CASE("creatures: an aggressive one approaches, winds up and attacks on its cooldown") {
    Creatures cs;
    cs.spawnGroup(groupAt(1, {0.0f, 0.0f}, 1, 0x3000), testDb(), kFlat);
    const CreatureDef& def = testDb().species()[1];
    const CreatureWorld world = flatWorld();
    const Vec2 p{10.0f, 0.0f};
    CreatureEvents events;
    std::vector<float> times;
    float firstInRange = -1.0f;
    for (int i = 0; i < 60 * 12; ++i) {
        events.clear();
        cs.tick(kDt, playerAt(p), world, events);
        const float t = static_cast<float>(i + 1) * kDt;
        const Creature* c = cs.all().front().get();
        const float reach = def.attack.range + c->radius + 0.3f;
        if (firstInRange < 0.0f && engine::length(xz(c->body.position) - p) <= reach) firstInRange = t;
        for (const CreatureAttack& a : events.attacks) {
            times.push_back(t);
            CHECK(a.damage == doctest::Approx(def.attack.damage));
            CHECK(a.knockback == doctest::Approx(def.attack.knockback));
            const Vec2 toPlayer = engine::normalize(p - xz(a.from));
            CHECK(a.direction.x * toPlayer.x + a.direction.z * toPlayer.y > 0.9f);
        }
    }
    REQUIRE(times.size() >= 3);
    REQUIRE(firstInRange > 0.0f);
    CHECK(firstInRange < 4.0f);                           // it ran over
    CHECK(times.front() >= firstInRange + def.attack.windup);  // wound up first
    for (std::size_t i = 1; i < times.size(); ++i) CHECK(times[i] - times[i - 1] >= def.attack.cooldown);
    CHECK(static_cast<float>(times.size()) <= 12.0f / def.attack.cooldown + 1.0f);
    // A knocked-out player is left alone.
    CreaturePlayer down = playerAt(p);
    down.targetable = false;
    events.clear();
    for (int i = 0; i < 60 * 4; ++i) cs.tick(kDt, down, world, events);
    CHECK(events.attacks.empty());
    CHECK_FALSE(cs.all().front()->hostile);
}

TEST_CASE("creatures: hits knock back, flash, kill, drop loot and keep the dead away for a while") {
    LootTables loot;
    std::vector<std::string> errors;
    REQUIRE(LootTables::parse("loot test_drop\n  always wool 2\n  always bone 1\n", loot, errors));
    struct Drop {
        std::string item;
        int count;
        Vec3 position, velocity;
    };
    std::vector<Drop> drops;
    Creatures cs;
    cs.setLoot(&loot, [&](std::string_view item, int count, Vec3 position, Vec3 velocity) {
        drops.push_back({std::string(item), count, position, velocity});
    });
    const SpawnGroup herd = groupAt(0, {0.0f, 0.0f}, 3, 0x4000);
    cs.spawnGroup(herd, testDb(), kFlat);
    const CreatureWorld world = flatWorld();
    const CreaturePlayer player = playerAt({60.0f, 0.0f});
    CreatureEvents events;
    const std::uint64_t id = herd.members[1].id;
    const Vec3 start = cs.find(id)->body.position;

    // A blow from the west: pushed east, flashing, hurt, and the herd runs.
    CreatureHit blow;
    blow.damage = 1.0f;
    blow.knockback = 6.0f;
    blow.source = start - Vec3{1.0f, 0.0f, 0.0f};
    const HitResult r = cs.hit(id, blow, &events);
    CHECK(r.hit);
    CHECK_FALSE(r.killed);
    CHECK(r.health == doctest::Approx(testDb().species()[0].health - 1.0f));
    CHECK(cs.find(id)->flash == doctest::Approx(1.0f));
    CHECK(cs.find(id)->state == Creature::State::Hurt);
    for (int i = 0; i < 20; ++i) cs.tick(kDt, player, world, events);
    CHECK(cs.find(id)->body.position.x > start.x + 0.4f);
    CHECK(cs.find(id)->flash < 1.0f);
    CHECK(cs.group(herd.id)->alarm > 0.0f);

    // A killing blow: loot, an event, a kill record.
    blow.damage = 99.0f;
    const HitResult kill = cs.hit(id, blow, &events);
    CHECK(kill.killed);
    CHECK_FALSE(cs.hit(id, blow, &events).hit);  // already dead
    REQUIRE(events.deaths.size() == 1);
    CHECK(events.deaths.front().creature == id);
    int wool = 0, bone = 0;
    for (const Drop& d : drops) {
        if (d.item == "wool") wool += d.count;
        if (d.item == "bone") bone += d.count;
        CHECK(d.velocity.y > 0.0f);
    }
    CHECK(wool == 2);
    CHECK(bone == 1);
    CHECK(cs.waitingToRespawn(id));
    CHECK(cs.respawnTick(id) == cs.ticks() + Creatures::kRespawnTicks);

    // The body lies a while, then goes.
    CHECK(cs.find(id) != nullptr);
    for (int i = 0; i < static_cast<int>(60 * (Creatures::kCorpseSeconds + 0.5f)); ++i) cs.tick(kDt, player, world, events);
    CHECK(cs.find(id) == nullptr);
    CHECK(cs.size() == 2);

    // Respawning the group leaves it out until its time is up.
    cs.despawnGroup(herd.id);
    cs.spawnGroup(herd, testDb(), kFlat);
    CHECK(cs.size() == 2);
    CHECK(cs.find(id) == nullptr);
    cs.despawnGroup(herd.id);
    const std::uint64_t due = cs.respawnTick(id);
    while (cs.ticks() < due) cs.tick(kDt, player, world, events);
    CHECK_FALSE(cs.waitingToRespawn(id));
    cs.spawnGroup(herd, testDb(), kFlat);
    CHECK(cs.size() == 3);
    CHECK(cs.find(id) != nullptr);
}

TEST_CASE("creatures: neutral ones fight back when hit, and give up past their leash") {
    Creatures cs;
    cs.spawnGroup(groupAt(2, {0.0f, 0.0f}, 2, 0x5000), testDb(), kFlat);
    const CreatureWorld world = flatWorld();
    CreatureEvents events;
    Vec2 p{5.0f, 0.0f};
    // Ignored at first.
    for (int i = 0; i < 60 * 3; ++i) cs.tick(kDt, playerAt(p), world, events);
    CHECK(events.attacks.empty());
    for (const Creature* c : living(cs)) CHECK_FALSE(c->hostile);
    // Hit one: both turn on the player.
    CreatureHit blow;
    blow.source = {p.x, 2.0f, p.y};
    cs.hit(cs.all().front()->id, blow, &events);
    for (const Creature* c : living(cs)) CHECK(c->hostile);
    for (int i = 0; i < 60 * 6; ++i) cs.tick(kDt, playerAt(p), world, events);
    CHECK_FALSE(events.attacks.empty());
    // Run far away: they give up and head home.
    p = {80.0f, 0.0f};
    for (int i = 0; i < 60 * 20; ++i) cs.tick(kDt, playerAt(p), world, events);
    for (const Creature* c : living(cs)) {
        CHECK_FALSE(c->hostile);
        CHECK(engine::length(xz(c->body.position)) < 25.0f);
    }
}

TEST_CASE("creatures: arc, segment and near queries") {
    Creatures cs;
    SpawnGroup g = groupAt(0, {0.0f, 0.0f}, 3, 0x6000);
    g.members[0].position = {0.0f, -3.0f};  // straight ahead of the origin facing -Z
    g.members[1].position = {3.0f, 0.0f};   // to the right
    g.members[2].position = {0.0f, -6.0f};  // farther ahead
    cs.spawnGroup(g, testDb(), kFlat);
    std::vector<CreatureTarget> out;
    cs.inArc({0.0f, 2.5f, 0.0f}, 0.0f, 0.5f, 4.0f, out);
    REQUIRE(out.size() == 1);
    CHECK(out[0].id == g.members[0].id);
    out.clear();
    cs.inArc({0.0f, 2.5f, 0.0f}, 0.0f, 0.5f, 8.0f, out);
    REQUIRE(out.size() == 2);
    CHECK(out[0].distance < out[1].distance);
    out.clear();
    cs.inArc({0.0f, 2.5f, 0.0f}, -engine::kPi * 0.5f, 0.4f, 4.0f, out);  // facing +X
    REQUIRE(out.size() == 1);
    CHECK(out[0].id == g.members[1].id);
    out.clear();
    cs.alongSegment({0.0f, 2.3f, 1.0f}, {0.0f, 2.3f, -10.0f}, 0.1f, out);
    REQUIRE(out.size() == 2);
    CHECK(out[0].id == g.members[0].id);
    CHECK(out[1].id == g.members[2].id);
    out.clear();
    cs.alongSegment({0.0f, 9.0f, 1.0f}, {0.0f, 9.0f, -10.0f}, 0.1f, out);  // passes over them
    CHECK(out.empty());
    out.clear();
    cs.near({2.5f, 2.5f, 0.0f}, 1.0f, out);
    REQUIRE(out.size() == 1);
    CHECK(out[0].id == g.members[1].id);
    // Solid ones block, as circles.
    std::vector<Collider> colliders;
    cs.collidersNear(0.0f, -3.0f, 1.0f, colliders);
    for (const Collider& c : colliders) CHECK(c.shape == Collider::Shape::Circle);
}

TEST_CASE("creatures: poses keep feet on the ground, and the dead lie on it") {
    const CreatureDb& db = gameDb();
    for (const CreatureDef& def : db.species()) {
        INFO(def.id);
        const CreatureBuild b = buildCreature(def, 0, allFeatures(def), {});
        engine::Pose pose;
        CreatureMotion idle;
        idle.time = 3.0f;
        animateCreature(b.shape, b.rig, idle, pose);
        CHECK(std::fabs(lowestPoint(b, pose)) < 0.04f + 0.03f * b.shape.height);
        // Walking and running: something always touches down, nothing digs in.
        for (const float run : {0.0f, 1.0f}) {
            for (int k = 0; k < 8; ++k) {
                CreatureMotion m;
                m.walkPhase = engine::kTwoPi * static_cast<float>(k) / 8.0f;
                m.walkAmount = 1.0f;
                m.run = run;
                animateCreature(b.shape, b.rig, m, pose);
                CHECK(lowestPoint(b, pose) > -0.08f * b.shape.height - 0.02f);
            }
        }
        // Grazing reaches down toward the grass without going through it.
        CreatureMotion graze;
        graze.graze = 1.0f;
        animateCreature(b.shape, b.rig, graze, pose);
        CHECK(lowestPoint(b, pose) > -0.06f);
        // Dead: down on its side (or splatted), resting on the ground.
        CreatureMotion dead;
        dead.dead = 1.0f;
        animateCreature(b.shape, b.rig, dead, pose);
        const float low = lowestPoint(b, pose);
        CHECK(low > -0.2f * b.shape.height);
        CHECK(low < 0.1f * b.shape.height + 0.02f);
        for (const engine::Vec3& r : pose.rotation) CHECK(std::isfinite(r.x + r.y + r.z));
    }
}

// Run with: rpglite_tests -tc="creatures: timing" --no-skip (use a Release build).
TEST_CASE("creatures: timing" * doctest::skip()) {
    Creatures cs;
    for (int g = 0; g < 20; ++g) {
        const float a = engine::kTwoPi * static_cast<float>(g) / 20.0f;
        const Vec2 home = Vec2{std::cos(a), std::sin(a)} * (20.0f + 2.0f * static_cast<float>(g));
        cs.spawnGroup(groupAt(g % 3, home, 5, 0x10000u * static_cast<std::uint64_t>(g + 1)), testDb(), kFlat);
    }
    const CreatureWorld world = flatWorld();
    CreatureEvents events;
    const std::uint64_t start = engine::nowNs();
    const int ticks = 60 * 20;
    for (int i = 0; i < ticks; ++i) {
        events.clear();
        const float t = static_cast<float>(i) * kDt;
        cs.tick(kDt, playerAt({30.0f * std::cos(t * 0.2f), 30.0f * std::sin(t * 0.2f)}), world, events);
    }
    const double ms = static_cast<double>(engine::nowNs() - start) * 1e-6 / ticks;
    MESSAGE(cs.alive(), " creatures: ", ms, " ms per tick");

    // Spawn cells, as update() meets them walking into new land.
    clearSettlementCache();
    const std::uint64_t cellsStart = engine::nowNs();
    int groups = 0;
    for (int cz = 0; cz < 10; ++cz) {
        for (int cx = 0; cx < 10; ++cx) groups += static_cast<int>(spawnGroupsInCell(1337, cx + 40, cz - 20, gameDb()).size());
    }
    MESSAGE(groups, " groups in 100 spawn cells: ", static_cast<double>(engine::nowNs() - cellsStart) * 1e-6 / 100.0,
            " ms per cell");
}

TEST_CASE("creatures: swimmers flee onto the water and float; walkers stop at the shore") {
    CreatureDb db;
    std::vector<std::string> errors;
    REQUIRE(CreatureDb::parse(R"(creature paddler
  body bird
  temper skittish
  senses alert=12 flee=30
  speed 0.8 3
  swims yes
creature walker
  body quadruped
  temper skittish
  senses alert=12 flee=30
  speed 1 5
)",
                              db, errors));
    // Land west of x = 0, a deep lake east of it.
    const GroundFn shore = [](float x, float) { return x < 0.0f ? 1.0f : -3.0f; };
    CreatureWorld world;
    world.ground = shore;
    for (const int species : {0, 1}) {
        Creatures cs;
        SpawnGroup g = groupAt(species, {-2.0f, 0.0f}, 1, 0x7000);
        cs.spawnGroup(g, db, shore);
        CreatureEvents events;
        CreaturePlayer player;
        player.position = {-9.0f, 1.0f, 0.0f};
        for (int i = 0; i < 60 * 8; ++i) cs.tick(kDt, player, world, events);
        const Creature& c = *cs.all().front();
        if (species == 0) {
            CHECK(c.body.position.x > 2.0f);
            CHECK(c.body.position.y == doctest::Approx(kSeaLevel - 0.3f * c.height));
            CHECK(c.motion.swim > 0.9f);
        } else {
            CHECK(c.body.position.x < 0.5f);
            CHECK(c.body.position.y == doctest::Approx(1.0f));
        }
    }
}
