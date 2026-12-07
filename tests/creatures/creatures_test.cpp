#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <set>
#include <string>
#include <vector>

#include "engine/core/file.h"
#include "engine/math/hash.h"
#include "engine/math/scalar.h"
#include "engine/platform/time.h"
#include "engine/proc/material_library.h"
#include "game/character/character_anim.h"
#include "game/creatures/creature_anim.h"
#include "game/creatures/creature_builder.h"
#include "game/creatures/creature_db.h"
#include "game/creatures/creature_genes.h"
#include "game/creatures/creature_spawn.h"
#include "game/creatures/world_animals.h"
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
  spine 0.16x0.17 0.3 0.18x0.19 0.26 0.14x0.14
  head muzzle=0.1
  legs at=0 length=0.16,0.16
  legs at=1 length=0.16,0.16
  paint body=Cream
  temper skittish
  speed 1 5
  senses alert=12 flee=30
  group herd 5
  roam 15
  loot test_drop

creature hunter
  spine 0.16x0.17 0.3 0.18x0.19 0.26 0.14x0.14
  head muzzle=0.1
  legs at=0 length=0.16,0.16
  legs at=1 length=0.16,0.16
  paint body=Stone
  temper aggressive
  speed 1.5 7
  attack damage=7 range=0.9 cooldown=1.5 windup=0.4 knockback=4
  senses alert=16 leash=40
  group alone 1

creature tusker
  spine 0.16x0.17 0.3 0.18x0.19 0.26 0.14x0.14
  head muzzle=0.1
  legs at=0 length=0.16,0.16
  legs at=1 length=0.16,0.16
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

// What every built creature must be: a mesh on a rig within the bone budget, standing on
// its feet, its triangles facing out.
void checkBuild(const CreatureBuild& b) {
    CHECK_FALSE(b.mesh.vertices.empty());
    CHECK(b.rig.size() <= static_cast<std::size_t>(kMaxCreatureBones));
    CHECK(static_cast<std::size_t>(kMaxCreatureBones) <= static_cast<std::size_t>(kMaxCharacterBones));
    bool bonesOk = true;
    for (const engine::SkinnedVertex& v : b.mesh.vertices) bonesOk = bonesOk && v.bone < b.rig.size();
    CHECK(bonesOk);
    // Standing on its feet, not floating, not sunk.
    CHECK(b.shape.boundsMin.y > -0.02f);
    CHECK(b.shape.boundsMin.y < 0.03f);
    CHECK(b.shape.height > 0.15f);
    CHECK(b.shape.boundsMax.y >= b.shape.height - 0.01f);
    // Counter-clockwise faces are fronts: each triangle's face normal agrees with its
    // vertices' (a mirrored part with its winding left as it was would fail this).
    int inward = 0, counted = 0;
    const auto& idx = b.mesh.indices;
    for (std::size_t i = 0; i + 2 < idx.size(); i += 3) {
        const engine::SkinnedVertex& a = b.mesh.vertices[idx[i]];
        const engine::SkinnedVertex& c = b.mesh.vertices[idx[i + 1]];
        const engine::SkinnedVertex& d = b.mesh.vertices[idx[i + 2]];
        const Vec3 face = engine::cross(c.position - a.position, d.position - a.position);
        if (engine::length(face) < 1e-7f) continue;  // a pole's sliver
        ++counted;
        if (engine::dot(face, a.normal + c.normal + d.normal) < 0.0f) ++inward;
    }
    CHECK(counted > 0);
    CHECK(inward * 100 <= counted);  // (a few slivers at poles and tips may disagree)
}

}  // namespace

// --- data ---------------------------------------------------------------------------------------

TEST_CASE("creatures: the data file parses, names real materials and loot, and every family builds") {
    const std::optional<std::string> text = engine::readTextFile(RPGLITE_ASSET_DIR "/data/creatures.txt");
    REQUIRE(text);
    CreatureDb db;
    std::vector<std::string> errors;
    CHECK(CreatureDb::parse(*text, db, errors));
    for (const std::string& e : errors) MESSAGE(e);
    CHECK(db.size() >= 15);
    for (const char* id : {"lizard", "snake", "drake"}) CHECK_MESSAGE(db.find(id) != nullptr, "no ", id);
    std::set<CreatureKind> kinds;
    std::set<Manner> manners;
    std::set<int> legPairs;
    std::set<std::uint32_t> keys;
    for (const CreatureDef& def : db.species()) {
        kinds.insert(def.kind);
        manners.insert(creatureShape(def).move.manner);
        legPairs.insert(creatureShape(def).legPairs);
        keys.insert(def.key());
        CHECK(db.indexOfKey(def.key()) == db.indexOf(def.id));
    }
    CHECK(kinds.size() == 2);
    CHECK(manners.size() >= 6);   // walkers, hoppers, waddlers, bouncers, a scuttler and one that winds: each by its body
    CHECK(legPairs.size() == 3);  // none (the slime), two legs and four
    CHECK(keys.size() == db.size());  // no two families share a key

    // Materials and loot tables it names exist; so does every coat in every palette color
    // (an element may recolor any part).
    const std::optional<std::string> materials = engine::readTextFile(RPGLITE_ASSET_DIR "/data/materials.txt");
    REQUIRE(materials);
    engine::MaterialLibrary library;
    std::vector<std::string> materialErrors;
    CHECK(engine::parseMaterialLibrary(*materials, [](std::string_view name) { return findColor(name); }, library,
                                       materialErrors));
    const auto hasMaterial = [&](const std::string& name) {
        return std::any_of(library.materials.begin(), library.materials.end(), [&](const auto& m) { return m.name == name; });
    };
    for (const std::string& name : db.materials()) CHECK_MESSAGE(hasMaterial(name), "missing material ", name);
    for (int c = 0; c < static_cast<int>(Pal::Count); ++c) {
        for (const char* coat : {"fur", "feathers", "scales", "wool"}) {
            const std::string name = coatMaterial(coat, static_cast<Pal>(c));
            CHECK_MESSAGE(hasMaterial(name), "missing material ", name);
        }
    }
    // Few enough layers for one texture array on any GL 3.3 driver.
    CHECK(library.materials.size() <= 256);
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
        // The family's typical member.
        const Genome base = baseGenome(def);
        CHECK(validGenome(base));
        CHECK(base.family == def.key());
        const CreatureBuild b = buildCreature(base, db, {});
        checkBuild(b);
        // The shape the simulation uses is the built one's.
        const CreatureShape shape = creatureShape(meshGenome(base));
        const CreatureBuild drawn = buildCreature(meshGenome(base), db, {});
        CHECK(shape.rootBone == drawn.shape.rootBone);
        CHECK(shape.headBone == drawn.shape.headBone);
        CHECK(shape.spineBones == drawn.shape.spineBones);
        CHECK(shape.spine == drawn.shape.spine);
        CHECK(shape.tailBones == drawn.shape.tailBones);
        CHECK(shape.tail == drawn.shape.tail);
        CHECK(shape.limbCount == drawn.shape.limbCount);
        CHECK(shape.legPairs == drawn.shape.legPairs);
        for (int k = 0; k < shape.limbCount; ++k) {
            CHECK(shape.limbs[static_cast<std::size_t>(k)].right == drawn.shape.limbs[static_cast<std::size_t>(k)].right);
            CHECK(shape.limbs[static_cast<std::size_t>(k)].left == drawn.shape.limbs[static_cast<std::size_t>(k)].left);
        }
        // The ears' bones come after the skeleton's, when it has ears.
        CHECK((drawn.shape.earR < 0 || drawn.shape.earR == drawn.rig.bone("ear_r")));
        CHECK((drawn.shape.earL < 0 || drawn.shape.earL == drawn.rig.bone("ear_l")));
        CHECK(shape.height == doctest::Approx(drawn.shape.height));
        CHECK(shape.radius == doctest::Approx(drawn.shape.radius));
        CHECK(shape.stride == doctest::Approx(drawn.shape.stride));
        // And close to the family's own (spawning spaces groups by it): the genes' steps apart.
        const CreatureShape family = creatureShape(def);
        CHECK(family.move.manner == shape.move.manner);
        CHECK(family.legPairs == shape.legPairs);
        CHECK(family.height == doctest::Approx(shape.height).epsilon(0.1));
        CHECK(family.radius == doctest::Approx(shape.radius).epsilon(0.1));
    }
}

TEST_CASE("creatures: bad lines report their line numbers") {
    const char* text = R"(creature ok
  spine 0.2x0.21 0.3/10 0.22x0.2 0.25 0.15x0.16
  paint body=Cream|Sand belly=element.light
  look white weight=2
  feature ears long|floppy size=0.8-1.2
  rare horns single chance=0.01
  legs at=1 length=0.2,0.18,0.05 thick=0.06,0.04 bend=30,-40 foot=1.2
  tail 2 length=0.3 raise=20 thick=0.04,0.03,0.01
creature broken
  spine 0.2x0.2
  paint toes=Cream
  paint body=fur_fox
  feature ears wobbly
  speed 3 1
  group swarm 3
  habitat forest=0.8-0.2
  settlements near
  wings yes
  spine 0.2x0.2 9 0.2x0.2
  rare horns nubs
  feature tail puff size=5
  affinity nothing=2
  elemental 3
  legs at=0 length=0.1,0.1,0.1,0.1
  tail 7
  head ears=2
  spine 0.2 0.3 0.2x0.2
  legs at=0
  body quadruped
creature ok
creature nobody
  name Nobody
creature a.b
)";
    CreatureDb db;
    std::vector<std::string> errors;
    CHECK_FALSE(CreatureDb::parse(text, db, errors));
    const auto hasLine = [&](int line) {
        const std::string prefix = "line " + std::to_string(line) + ":";
        return std::any_of(errors.begin(), errors.end(), [&](const std::string& e) { return e.starts_with(prefix); });
    };
    for (int line = 10; line <= 30; ++line) CHECK_MESSAGE(hasLine(line), "line ", line);
    CHECK(hasLine(33));
    for (const int line : {1, 2, 3, 4, 5, 6, 7, 8, 9, 31, 32}) CHECK_FALSE(hasLine(line));
    CHECK(std::any_of(errors.begin(), errors.end(), [](const std::string& e) { return e.find("'nobody' has no 'spine'") != std::string::npos; }));
    // The good parts are there.
    const CreatureDef* ok = db.find("ok");
    REQUIRE(ok);
    CHECK(ok->hasBody);
    const SkeletonPlan& sk = ok->skeleton;
    CHECK(sk.spine == 2);
    CHECK(sk.rumpWidth == doctest::Approx(0.2f));
    CHECK(sk.rumpHeight == doctest::Approx(0.21f));
    CHECK(sk.bones[0].length == doctest::Approx(0.3f));
    CHECK(sk.bones[0].bend == doctest::Approx(10.0f));
    CHECK(sk.bones[1].width == doctest::Approx(0.15f));
    CHECK(sk.bones[4].length == doctest::Approx(0.25f));  // the bones it doesn't have lie dormant as copies of its last
    REQUIRE(sk.limbs == 1);
    CHECK(sk.limb[0].kind == LimbKind::Leg);
    CHECK(sk.limb[0].at == 1);
    CHECK(sk.limb[0].segments == 3);
    CHECK(sk.limb[0].length[1] == doctest::Approx(0.18f));
    CHECK(sk.limb[0].thick[1] == doctest::Approx(0.04f));
    CHECK(sk.limb[0].thick[3] == doctest::Approx(0.04f));  // the last given goes on
    CHECK(sk.limb[0].bend[1] == doctest::Approx(-40.0f));
    CHECK(sk.limb[0].foot == doctest::Approx(1.2f));
    CHECK(sk.tail == 2);
    CHECK(sk.tailRaise == doctest::Approx(20.0f));
    CHECK(sk.tailThick[2] == doctest::Approx(0.01f));
    CHECK(ok->colors(CreatureColor::Body, 0) == ColorPicks{static_cast<std::uint8_t>(Pal::Cream), static_cast<std::uint8_t>(Pal::Sand)});
    CHECK(ok->colors(CreatureColor::Belly, 0) == ColorPicks{static_cast<std::uint8_t>(kElementColor + 1)});
    CHECK(ok->colors(CreatureColor::Snout, 0) == ok->colors(CreatureColor::Body, 0));  // snout -> head -> body
    CHECK(ok->colorSource(CreatureColor::Snout, 0) == CreatureColor::Body);
    CHECK(ok->looks.size() == 1);
    REQUIRE(ok->part(CreaturePartKind::Ears));
    CHECK(ok->part(CreaturePartKind::Ears)->styles.size() == 2);
    CHECK(ok->part(CreaturePartKind::Horns) == nullptr);  // the rare one isn't its regular part
    CHECK(ok->parts.size() == 2);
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
                        CHECK(a[i].members[m].genome == b[i].members[m].genome);
                        CHECK(a[i].members[m].genome.family == db.species()[static_cast<std::size_t>(a[i].species)].key());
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

TEST_CASE("creatures: a snake keeps to itself, bites back when struck and bends through its turns") {
    const CreatureDb& db = gameDb();
    const int snake = db.indexOf("snake");
    REQUIRE(snake >= 0);
    Creatures cs;
    cs.spawnGroup(groupAt(snake, {0.0f, 0.0f}, 1, 0x9000), db, kFlat);
    REQUIRE(cs.size() == 1);
    const Creature* c = cs.all().front().get();
    // A long thin body: it winds, blocks nobody, and what a blade or an arrow must find is
    // low and narrow (its health bar sits just over it).
    CHECK(c->move.manner == Manner::Slither);
    CHECK_FALSE(c->solid);
    CHECK(c->radius > 0.1f);
    CHECK(c->radius < 0.3f);
    CHECK(c->height < 0.3f);
    CHECK(c->length > 2.0f * c->radius);
    std::vector<Collider> colliders;
    cs.collidersNear(0.0f, 0.0f, 3.0f, colliders);
    CHECK(colliders.empty());
    std::vector<CreatureTarget> targets;
    cs.alongSegment({-2.0f, 2.1f, 0.0f}, {2.0f, 2.1f, 0.0f}, 0.05f, targets);  // a thrust at ankle height
    CHECK(targets.size() == 1);
    targets.clear();
    cs.alongSegment({-2.0f, 2.7f, 0.0f}, {2.0f, 2.7f, 0.0f}, 0.05f, targets);  // ...and one at the waist passes over it
    CHECK(targets.empty());

    // Left alone it ignores the player beside it.
    const CreatureWorld world = flatWorld();
    CreatureEvents events;
    Vec2 p{1.5f, 0.0f};
    for (int i = 0; i < 60 * 3; ++i) cs.tick(kDt, playerAt(p), world, events);
    CHECK(events.attacks.empty());
    CHECK_FALSE(c->hostile);
    // Struck, it turns on the player, rears and darts; chasing one who circles it, it bends.
    CreatureHit blow;
    blow.damage = 1.0f;
    blow.source = {p.x, 2.0f, p.y};
    cs.hit(c->id, blow, &events);
    CHECK(c->hostile);
    float bent = 0.0f, reared = 0.0f, darted = 0.0f;
    for (int i = 0; i < 60 * 8; ++i) {
        const float a = 0.02f * static_cast<float>(i);
        p = xz(c->body.position) + Vec2{std::cos(a), std::sin(a)} * 2.2f;
        cs.tick(kDt, playerAt(p), world, events);
        bent = std::max(bent, std::fabs(c->motion.bend));
        reared = std::max(reared, c->motion.windup);
        darted = std::max(darted, c->motion.strike);
        CHECK(std::fabs(c->motion.bend) <= 1.0f);
    }
    CHECK(bent > 0.05f);
    // Standing still within its reach, the player is bitten.
    for (int i = 0; i < 60 * 6 && events.attacks.empty(); ++i) {
        cs.tick(kDt, playerAt(p), world, events);
        reared = std::max(reared, c->motion.windup);
        darted = std::max(darted, c->motion.strike);
    }
    REQUIRE_FALSE(events.attacks.empty());
    CHECK(events.attacks.front().damage > 0.0f);
    for (int i = 0; i < 20; ++i) {  // (the bite lands mid-dart)
        cs.tick(kDt, playerAt(p), world, events);
        darted = std::max(darted, c->motion.strike);
    }
    CHECK(reared > 0.9f);
    CHECK(darted > 0.9f);
    // Killed, it lies where it was.
    blow.damage = 999.0f;
    CHECK(cs.hit(c->id, blow, &events).killed);
    for (int i = 0; i < 90; ++i) cs.tick(kDt, playerAt(p), world, events);
    CHECK(c->motion.dead > 0.9f);
}

TEST_CASE("creatures: a drake leaves the player alone and answers a blow") {
    const CreatureDb& db = gameDb();
    const int drake = db.indexOf("drake");
    REQUIRE(drake >= 0);
    const CreatureDef& def = db.species()[static_cast<std::size_t>(drake)];
    CHECK(def.temper == Temper::Neutral);
    CHECK(def.groupMax <= 2);
    Creatures cs;
    cs.spawnGroup(groupAt(drake, {0.0f, 0.0f}, 1, 0xA000), db, kFlat);
    REQUIRE(cs.size() == 1);
    const Creature* c = cs.all().front().get();
    // Wolf- to cow-sized, solid, with a big animal's health and a hard bite.
    CHECK(c->solid);
    CHECK(c->maxHealth == doctest::Approx(150.0f).epsilon(0.2));
    CHECK(c->stats.damage == doctest::Approx(14.0f).epsilon(0.2));
    const CreatureShape wolf = creatureShape(*db.find("wolf")), cow = creatureShape(*db.find("cow")), own = creatureShape(def);
    CHECK(own.length > 0.9f * wolf.length);
    CHECK(own.length < 1.3f * cow.length);
    CHECK(own.height > wolf.height);
    // Its wings: spread, a span well over its body's length (the built model knows it).
    CHECK(buildCreature(baseGenome(def), db, {}, 600.0f).shape.wingSpan * 2.0f > 1.5f * own.length);
    const CreatureWorld world = flatWorld();
    CreatureEvents events;
    const Vec2 p{3.0f, 0.0f};
    for (int i = 0; i < 60 * 4; ++i) cs.tick(kDt, playerAt(p), world, events);
    CHECK(events.attacks.empty());
    CHECK_FALSE(c->hostile);
    CreatureHit blow;
    blow.damage = 1.0f;
    blow.source = {p.x, 2.0f, p.y};
    cs.hit(c->id, blow, &events);
    CHECK(c->hostile);
    for (int i = 0; i < 60 * 8 && events.attacks.empty(); ++i) cs.tick(kDt, playerAt(p), world, events);
    REQUIRE_FALSE(events.attacks.empty());
    CHECK(events.attacks.front().damage > 10.0f);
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
        // The typical member, and one with every part the family may have, rare ones included.
        Genome full = baseGenome(def);
        for (const FamilyPart& p : def.parts) {
            full[partStyleGene(p.kind)] = p.styles.front();
            full.set(partSizeGene(p.kind), p.size.hi);
        }
      for (const Genome& genome : {baseGenome(def), full}) {
        const CreatureBuild b = buildCreature(genome, db, {});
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
}

TEST_CASE("creatures: a low body keeps its ink line, and a winding one's shadow lies under it") {
    const CreatureDb& db = gameDb();
    std::string list;
    for (const CreatureDef& def : db.species()) {
        INFO(def.id);
        const CreatureShape shape = creatureShape(baseGenome(def));
        const float back = creatureInkBack(shape, 1.0f);
        list += " " + def.id + " " + std::to_string(static_cast<int>(std::lround(back * 1000.0f)));
        CHECK(back > 0.002f);
        CHECK(back <= kCreatureInkBack);
        // It follows the individual's size, up to the most it is.
        CHECK(creatureInkBack(shape, 0.5f) <= back);
        CHECK(creatureInkBack(shape, 4.0f) >= back);
        if (back < kCreatureInkBack - 1e-5f) CHECK(creatureInkBack(shape, 0.5f) == doctest::Approx(0.5f * back));
        // Never further back than its belly is off the ground plus its thinnest section: the
        // line of a body lying on the ground stays above it.
        float thin = 1e9f;
        for (int i = 0; i <= shape.spineBones; ++i) thin = std::min(thin, shape.girth[static_cast<std::size_t>(i)]);
        CHECK(back <= shape.clearance + thin + 1e-5f);
    }
    MESSAGE("ink pushed back, mm:" << list);
    const auto inkOf = [&](const char* id) {
        const CreatureDef* def = db.find(id);
        REQUIRE(def);
        return creatureInkBack(creatureShape(baseGenome(*def)), 1.0f);
    };
    CHECK(inkOf("snake") < 0.02f);  // (it lies on the ground; a lizard stands clear of it on its legs)
    CHECK(inkOf("lizard") > inkOf("snake"));
    for (const char* id : {"cow", "wolf", "deer", "drake", "sheep"}) CHECK(inkOf(id) == doctest::Approx(kCreatureInkBack));

    // Shadows: every family's lie under its body, as wide as it; a snake winding along has
    // more than one, end to end, none much wider than the snake.
    for (const CreatureDef& def : db.species()) {
        INFO(def.id);
        const CreatureBuild b = buildCreature(meshGenome(baseGenome(def)), db, {}, 1300.0f);
        const CreatureShadow whole = creatureShadow(b.shape);
        CHECK(whole.halfWidth > 0.0f);
        CHECK(whole.halfLength >= whole.halfWidth * 0.5f);
        for (const float amount : {0.0f, 1.0f}) {
            CreatureMotion m;
            m.walkAmount = amount, m.walkPhase = 1.3f, m.time = 2.0f;
            std::array<CreatureShadow, kMaxCreatureShadows> pieces;
            const int count = creatureShadows(b.shape, b.rig, m, pieces);
            REQUIRE(count >= 1);
            REQUIRE(count <= kMaxCreatureShadows);
            float length = 0.0f;
            for (int i = 0; i < count; ++i) {
                const CreatureShadow& s = pieces[static_cast<std::size_t>(i)];
                CHECK(std::isfinite(s.halfWidth + s.halfLength + s.center + s.aside + s.turn));
                CHECK(s.halfWidth > 0.0f);
                CHECK(s.halfLength > 0.0f);
                CHECK(s.halfWidth <= whole.halfWidth * 1.6f + 0.02f);
                length += 2.0f * s.halfLength;
            }
            // In all they are about as long as the body, however it is cut.
            CHECK(length > 0.6f * 2.0f * whole.halfLength);
            CHECK(length < 1.8f * 2.0f * whole.halfLength);
            if (b.shape.legPairs > 0 || b.shape.move.slither <= 0.5f) CHECK(count == 1);
        }
    }
    {
        const CreatureDef* snake = db.find("snake");
        REQUIRE(snake);
        const CreatureBuild b = buildCreature(meshGenome(baseGenome(*snake)), db, {}, 1300.0f);
        int most = 0;
        for (int k = 0; k < 16; ++k) {
            CreatureMotion m;
            m.walkAmount = 1.0f, m.walkPhase = engine::kTwoPi * static_cast<float>(k) / 16.0f;
            std::array<CreatureShadow, kMaxCreatureShadows> pieces;
            most = std::max(most, creatureShadows(b.shape, b.rig, m, pieces));
        }
        CHECK(most >= 2);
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

    // A world's own animals: its roster (made once per seed and kept), and cells far from
    // the spawn, where most groups are its animals.
    const std::uint64_t rosterStart = engine::nowNs();
    std::size_t animals = 0;
    for (std::uint32_t seed = 0; seed < 20; ++seed) animals += makeWorldAnimals(100 + seed, gameDb()).animals.size();
    MESSAGE("makeWorldAnimals: ", static_cast<double>(engine::nowNs() - rosterStart) * 1e-6 / 20.0, " ms per world (", animals / 20,
            " animals)");
    const std::uint64_t farStart = engine::nowNs();
    int farGroups = 0, farOwn = 0;
    for (int cz = 0; cz < 10; ++cz) {
        for (int cx = 0; cx < 10; ++cx) {
            for (const SpawnGroup& g : spawnGroupsInCell(1337, cx + 70, cz - 20, gameDb())) {
                ++farGroups;
                if (g.animal >= 0) ++farOwn;
            }
        }
    }
    MESSAGE(farGroups, " groups (", farOwn, " of the world's own animals) in 100 spawn cells 7 km out: ",
            static_cast<double>(engine::nowNs() - farStart) * 1e-6 / 100.0, " ms per cell");

    // Genomes, shapes and models, per individual.
    const CreatureDb& db = gameDb();
    std::vector<Genome> genomes;
    const std::uint64_t genomeStart = engine::nowNs();
    for (int i = 0; i < 6000; ++i) {
        const int family = i % static_cast<int>(db.size());
        genomes.push_back(wildGenome(db, family, 1337, creatureId(i / 40, i % 40, i % 5, i % 9), WildSpot{i / 400, i % 7, 1 + i % 15}));
    }
    MESSAGE("wildGenome: ", static_cast<double>(engine::nowNs() - genomeStart) * 1e-3 / 6000.0, " us each");
    const std::uint64_t shapeStart = engine::nowNs();
    float heights = 0.0f;
    for (const Genome& g : genomes) heights += creatureShape(meshGenome(g)).height;
    MESSAGE("meshGenome + creatureShape: ", static_cast<double>(engine::nowNs() - shapeStart) * 1e-3 / 6000.0, " us each (",
            heights / 6000.0f, " m tall on average)");
    std::set<std::string> meshes, exact;
    for (const Genome& g : genomes) {
        meshes.insert(encodeGenes(meshGenome(g)) + std::to_string(g.family));
        exact.insert(encodeGenes(meshGenome(g, 1)) + std::to_string(g.family));
    }
    MESSAGE("6000 individuals: ", meshes.size(), " distinct meshes at step ", kMeshStep, ", ", exact.size(), " at step 1");
    const std::uint64_t buildStart = engine::nowNs();
    std::size_t vertices = 0, most = 0, bones = 0;
    for (int i = 0; i < 600; ++i) {
        const CreatureBuild b = buildCreature(meshGenome(genomes[static_cast<std::size_t>(i)]), db, {});
        vertices += b.mesh.vertices.size();
        most = std::max(most, b.mesh.vertices.size());
        bones = std::max(bones, b.rig.size());
    }
    MESSAGE("buildCreature: ", static_cast<double>(engine::nowNs() - buildStart) * 1e-6 / 600.0, " ms each; ",
            vertices / 600, " vertices on average (", vertices / 600 * sizeof(engine::SkinnedVertex) / 1024, " KB), ", most,
            " at most; ", bones, " bones at most");
    // Posing: a frame's pose and its matrices, walking and standing by turns.
    engine::Pose pose;
    BoneMatrices transforms, skin;
    for (const CreatureDef& def : db.species()) {
        const CreatureBuild b = buildCreature(baseGenome(def), db, {});
        const int frames = 20000;
        const std::uint64_t animStart = engine::nowNs();
        for (int i = 0; i < frames; ++i) {
            CreatureMotion m;
            m.time = static_cast<float>(i) * 0.016f;
            m.walkPhase = static_cast<float>(i) * 0.11f;
            m.walkAmount = i % 400 < 300 ? 1.0f : 0.0f;
            m.run = i % 400 < 150 ? 0.0f : 0.8f;
            animateCreature(b.shape, b.rig, m, pose);
        }
        const std::uint64_t matrixStart = engine::nowNs();
        for (int i = 0; i < frames; ++i) poseMatrices(b.rig, pose, transforms, skin);
        MESSAGE("  ", def.id, ": ", b.mesh.vertices.size(), " vertices, ", b.rig.size(), " bones; ",
                static_cast<double>(matrixStart - animStart) * 1e-3 / frames, " us to pose, ",
                static_cast<double>(engine::nowNs() - matrixStart) * 1e-3 / frames, " us for its matrices");
    }
}

TEST_CASE("creatures: swimmers flee onto the water and float; walkers stop at the shore") {
    CreatureDb db;
    std::vector<std::string> errors;
    REQUIRE(CreatureDb::parse(R"(creature paddler
  spine 0.1x0.1 0.14 0.11x0.11 0.1/60 0.07x0.07
  head bend=-60 muzzle=0
  legs at=0 length=0.08
  temper skittish
  senses alert=12 flee=30
  speed 0.8 3
  swims yes
creature walker
  spine 0.16x0.17 0.3 0.18x0.19 0.26 0.14x0.14
  legs at=0 length=0.16,0.16
  legs at=1 length=0.16,0.16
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

// The spawn digests: which groups, which ids, and where every member stands and faces.
// Genomes changed what an individual is, not who spawns: a group's attempt in its cell, its
// home and its members' ids follow from the seed alone. Which family takes an attempt
// follows from the families whose habitat fits there, by weight, so a new wild family
// changes it: these are the digests with the reptiles (lizards and snakes share the land
// from the spawn on; drakes live past their range, outside these cells). If the families'
// habitats, weights, group sizes or typical bodies change on purpose, these change too:
// print the new ones (the message below) and say so.
TEST_CASE("creatures: who spawns where is unchanged by genomes") {
    // With the families alone (the data without its `world` block) every creature stands
    // where it always did. A world's own animals take some groups over: the same groups of
    // the same families with the same ids, their members spread by their own size.
    static const CreatureDb plain = [] {
        CreatureDb out;
        std::vector<std::string> errors;
        std::string text = engine::readTextFile(RPGLITE_ASSET_DIR "/data/creatures.txt").value_or("");
        std::erase(text, '\r');  // a checkout may have turned the line ends
        const std::size_t from = text.find("\nworld\n");
        REQUIRE(from != std::string::npos);
        std::size_t to = from + 7;
        while (to < text.size() && text[to] == ' ') to = text.find('\n', to) + 1;  // its indented lines
        text.erase(from + 1, to - from - 1);
        CreatureDb::parse(text, out, errors);
        return out;
    }();
    REQUIRE(plain.size() == gameDb().size());
    REQUIRE(plain.world().bands.empty());
    REQUIRE_FALSE(gameDb().world().bands.empty());
    struct Golden {
        std::uint32_t seed;
        int groups, members;
        std::uint32_t ids, places;
    };
    for (const Golden& golden : {Golden{1337u, 174, 464, 0x80dbd089u, 0x66b085c7u}, Golden{42u, 243, 684, 0x412a7cb6u, 0x443abc9cu},
                                 Golden{7u, 208, 525, 0x80f60e64u, 0x806f3aceu}}) {
      for (const CreatureDb* dbp : {&plain, &gameDb()}) {
        const CreatureDb& db = *dbp;
        std::uint32_t idDigest = 0x1234567u, placeDigest = 0x89abcdeu;
        int groups = 0, members = 0;
        for (int cz = -8; cz < 8; ++cz) {
            for (int cx = -8; cx < 8; ++cx) {
                for (const SpawnGroup& g : spawnGroupsInCell(golden.seed, cx, cz, db)) {
                    ++groups;
                    idDigest = engine::hashCombine(idDigest, static_cast<std::uint32_t>(g.id));
                    idDigest = engine::hashCombine(idDigest, static_cast<std::uint32_t>(g.id >> 32));
                    idDigest = engine::hashCombine(idDigest, engine::hashString(db.species()[static_cast<std::size_t>(g.species)].id));
                    for (const SpawnMember& m : g.members) {
                        ++members;
                        idDigest = engine::hashCombine(idDigest, static_cast<std::uint32_t>(m.id));
                        idDigest = engine::hashCombine(idDigest, static_cast<std::uint32_t>(m.id >> 32));
                        std::uint32_t bits[3];
                        std::memcpy(&bits[0], &m.position.x, 4);
                        std::memcpy(&bits[1], &m.position.y, 4);
                        std::memcpy(&bits[2], &m.yaw, 4);
                        for (const std::uint32_t b : bits) placeDigest = engine::hashCombine(placeDigest, b);
                    }
                }
            }
        }
        INFO("seed ", golden.seed, ": groups ", groups, " members ", members, " ids ", idDigest, " places ", placeDigest);
        CHECK(groups == golden.groups);
        CHECK(members == golden.members);
        CHECK(idDigest == golden.ids);
        if (dbp == &plain) CHECK(placeDigest == golden.places);
      }
    }
    const CreatureDb& db = gameDb();
    // And one group by hand: the first fox of cell (2, -4) of seed 1337.
    const std::vector<SpawnGroup> cell = spawnGroupsInCell(1337, 2, -4, db);
    REQUIRE(cell.size() >= 1);
    CHECK(cell[0].id == 0x2fffffc0080ULL);
    CHECK(db.species()[static_cast<std::size_t>(cell[0].species)].id == "fox");
    CHECK(cell[0].home.x == doctest::Approx(259.271393f));
    CHECK(cell[0].home.y == doctest::Approx(-309.783905f));
    CHECK(cell[0].members[0].yaw == doctest::Approx(1.90199029f));
}
