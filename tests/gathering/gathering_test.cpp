#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <string>
#include <vector>

#include "engine/core/file.h"
#include "engine/gfx/particles.h"
#include "engine/math/scalar.h"
#include "game/gathering/gathering.h"
#include "game/gathering/resources.h"
#include "game/items/items.h"
#include "game/items/loot.h"
#include "game/skills/skills.h"
#include "game/world/prop_models.h"
#include "game/world/props.h"
#include "game/world/settlements.h"
#include "game/world/world.h"

using namespace rpg;
using engine::Vec2;
using engine::Vec3;

namespace {

constexpr std::uint32_t kSeed = 1337;
constexpr float kDt = 1.0f / 60.0f;
const TerrainLayers kLayers{0, 1, 2, 3, 4, 5, 6, 7, 8};

// Small data for the rules, so tuning the game's files doesn't break these tests.
const char* kTestResources = R"(
resource oak
  name Oak
  prop round_tree
  tool axe 1
  skill chopping 1
  health 30
  xp 20
  loot oak
  leaves stump 0.8
  regrow 2
  fall topple
  chips Bark Moss
  top 1.9

resource pine
  name Pine
  prop pine_tree
  tool axe 2
  skill chopping 5
  health 30
  loot oak
  fall topple

resource rock
  name Rock
  prop rock boulder
  tool pickaxe
  skill digging 3
  health 20
  xp 10
  loot rocky
  regrow 1

resource berries
  name Berry Bush
  prop bush:1
  skill picking
  xp 5
  loot berries
  leaves bush:0
  regrow 1
  fall vanish

resource stick
  prop stick
  skill picking
  xp 2
  regrow 3
  fall vanish
)";

const char* kTestSkills = R"(
curve 10 1.5 20
skill chopping
  name Chopping
  gather 0.1
skill digging
  name Digging
skill picking
  name Picking
)";

const char* kTestLoot = R"(
loot oak
  always log 3
loot rocky
  always stone 2
loot berries
  always berries 2
)";

struct Data {
    ResourceDb resources;
    SkillDb skills;
    LootTables loot;
    Data() {
        std::vector<std::string> errors;
        REQUIRE(ResourceDb::parse(kTestResources, resources, errors));
        REQUIRE(SkillDb::parse(kTestSkills, skills, errors));
        REQUIRE(LootTables::parse(kTestLoot, loot, errors));
    }
};

ToolStats axe(int tier = 1, float power = 10.0f) {
    return {"axe", tier, power};
}

// One cleave: a wide arc in front, 2 m, at the weapon's damage.
AttackDef swingDef() {
    AttackDef a;
    a.shape.kind = HitShape::Kind::Arc;
    a.shape.angle = 1.2f;
    a.shape.reach = 2.0f;
    return a;
}

// A loaded CPU-only world around a point, and the first prop matching `pick` near it.
template <typename Pick>
std::optional<PropInstance> findProp(World& world, Vec3 around, Pick pick) {
    std::vector<PropInstance> props;
    PropKindSet all;
    all.set();
    world.propsNear(around, 200.0f, all, props);
    for (const PropInstance& p : props) {
        if (pick(p)) return p;
    }
    return std::nullopt;
}

// Where to stand to swing at a prop: `distance` from its center, on the side toward the
// origin, facing it.
GatherInput standBy(const PropInstance& prop, float distance, const World& world) {
    Vec2 dir{-prop.position.x, -prop.position.z};
    dir = engine::length(dir) > 0.01f ? engine::normalize(dir) : Vec2{0.0f, 1.0f};
    GatherInput in;
    const Vec2 p{prop.position.x + dir.x * distance, prop.position.z + dir.y * distance};
    in.position = {p.x, world.surfaceHeight(p.x, p.y), p.y};
    in.facing = std::atan2(dir.x, dir.y);  // facing -dir: toward the prop
    return in;
}

struct Fixture {
    Data data;
    World world{false};
    PropModels models;
    engine::ParticleSystem particles{2048};
    PlayerSkills skills;
    Gathering gathering;
    double hours = 10.0;
    Fixture() {
        world.setViewRadius(2);
        world.reset(kSeed, kLayers, nullptr);
        world.preload({40.0f, 0.0f, 40.0f});
        models.build([](std::string_view) { return -1; });
        gathering.setData(&data.resources);
    }
    GatherWorld w() {
        GatherWorld g;
        g.world = &world;
        g.particles = &particles;
        g.models = &models;
        g.loot = &data.loot;
        g.skills = &data.skills;
        g.playerSkills = &skills;
        g.seed = kSeed;
        g.hours = hours;
        return g;
    }
    // Swings once (a whole swing's ticks in the active phase) and collects the events.
    GatherEvents swing(GatherInput in, const AttackDef& attack, std::uint32_t id) {
        GatherEvents all;
        in.attack = &attack;
        in.swing = id;
        for (int i = 0; i < 6; ++i) {
            GatherEvents out;
            in.active = i >= 2;
            gathering.tick(kDt, in, w(), out);
            all.drops.insert(all.drops.end(), out.drops.begin(), out.drops.end());
            all.xp.insert(all.xp.end(), out.xp.begin(), out.xp.end());
            all.messages.insert(all.messages.end(), out.messages.begin(), out.messages.end());
            all.hitstop = std::max(all.hitstop, out.hitstop);
        }
        return all;
    }
};

}  // namespace

// --- data -----------------------------------------------------------------------------------------

TEST_CASE("resources: the data format, lookups by prop, and errors per line") {
    const Data d;
    const ResourceDb& db = d.resources;
    const ResourceDef* oak = db.find(PropKind::RoundTree, 2);
    REQUIRE(oak);
    CHECK(oak->id == "oak");
    CHECK(oak->tool == "axe");
    CHECK(oak->tier == 1);
    CHECK(oak->level == 1);
    CHECK(oak->health == 30.0f);
    CHECK(oak->leaves == PropKind::Stump);
    CHECK(oak->leavesScale == doctest::Approx(0.8f));
    CHECK(oak->fall == ResourceFall::Topple);
    REQUIRE(oak->chips.size() == 2);
    CHECK(oak->chips[0] == Pal::Bark);
    CHECK(db.find(PropKind::Boulder, 0)->id == "rock");
    CHECK(db.find(PropKind::Rock, 2)->level == 3);
    CHECK(db.find(PropKind::Bush, 1)->byHand());
    CHECK(db.find(PropKind::Bush, 0) == nullptr);  // only the berry variant
    CHECK(db.find(PropKind::GrassTuft, 0) == nullptr);
    CHECK(db.find("pine")->tier == 2);
    CHECK(db.toolKinds().test(static_cast<std::size_t>(PropKind::PineTree)));
    CHECK_FALSE(db.toolKinds().test(static_cast<std::size_t>(PropKind::Bush)));
    CHECK(db.handKinds().test(static_cast<std::size_t>(PropKind::Bush)));
    CHECK(db.handKinds().test(static_cast<std::size_t>(PropKind::Stick)));

    ResourceDb bad;
    std::vector<std::string> errors;
    CHECK_FALSE(ResourceDb::parse("name X\nresource a\n  prop tree\n  prop rock:9\n  tool axe 0\n  fall over\n"
                                  "  chips Mauve\n  shine 3\n  skill s\nresource b\n  prop rock\n",
                                  bad, errors));
    REQUIRE(errors.size() == 9);
    CHECK(errors[0].find("line 1:") == 0);
    CHECK(errors[1].find("line 3:") == 0);  // no such prop
    CHECK(errors[2].find("line 4:") == 0);  // no such variant
    CHECK(errors[3].find("line 5:") == 0);  // tier 0
    CHECK(errors[4].find("line 6:") == 0);
    CHECK(errors[5].find("line 7:") == 0);
    CHECK(errors[6].find("line 8:") == 0);
    CHECK(errors[7].find("'a' has no 'prop'") != std::string::npos);  // both its props were wrong
    CHECK(errors[8].find("'b' has no 'skill'") != std::string::npos);
}

TEST_CASE("resources: data/resources.txt parses and fits the items, loot tables and skills") {
    const auto read = [](const char* path) {
        const std::optional<std::string> text = engine::readTextFile(path);
        REQUIRE(text);
        return *text;
    };
    std::vector<std::string> errors;
    ItemDb items;
    LootTables loot;
    SkillDb skills;
    ResourceDb db;
    REQUIRE(ItemDb::parse(read(RPGLITE_ASSET_DIR "/data/items.txt"), items, errors));
    REQUIRE(LootTables::parse(read(RPGLITE_ASSET_DIR "/data/loot.txt"), loot, errors));
    REQUIRE(SkillDb::parse(read(RPGLITE_ASSET_DIR "/data/skills.txt"), skills, errors));
    const bool ok = ResourceDb::parse(read(RPGLITE_ASSET_DIR "/data/resources.txt"), db, errors) &&
                    db.validate(items, loot, skills, errors);
    for (const std::string& e : errors) INFO(e);
    REQUIRE(ok);
    CHECK(loot.validate(items, errors));

    // Every tree topples, gathered with an axe; rocks and ore with a pickaxe.
    for (int v = 0; v < propInfo(PropKind::RoundTree).variants; ++v) {
        const ResourceDef* r = db.find(PropKind::RoundTree, v);
        REQUIRE(r);
        CHECK(r->tool == "axe");
        CHECK(r->fall == ResourceFall::Topple);
        CHECK(r->leaves == PropKind::Stump);
        CHECK(r->skill == "woodcutting");
    }
    REQUIRE(db.find(PropKind::PineTree, 0));
    CHECK(db.find(PropKind::Rock, 0)->tool == "pickaxe");
    CHECK(db.find(PropKind::Boulder, 0)->skill == "mining");
    // Each ore tier needs a better pickaxe and more Mining than the one below, and pays more.
    const ResourceDef* below = nullptr;
    for (int tier = 1; tier <= kOreTiers; ++tier) {
        const ResourceDef* r = db.find(PropKind::OreDeposit, tier - 1);
        REQUIRE(r);
        CHECK(r->tool == "pickaxe");
        CHECK(r->tier == tier);
        CHECK(r->skill == "mining");
        if (below) {
            CHECK(r->level > below->level);
            CHECK(r->xp > below->xp);
            CHECK(r->health > below->health);
        }
        below = r;
    }
    // Every pickable prop is foraged; the starter chest has an axe and a pickaxe.
    for (const PropKind k : {PropKind::Stick, PropKind::Stone, PropKind::Flower, PropKind::Mushroom}) {
        REQUIRE(db.find(k, 0));
        CHECK(db.find(k, 0)->byHand());
        CHECK(db.find(k, 0)->skill == "foraging");
    }
    const LootTable* starter = loot.find("starter_chest");
    REQUIRE(starter);
    bool axeIn = false, pickIn = false;
    for (const LootEntry& e : starter->always) {
        const ItemDef* item = items.find(e.item);
        axeIn = axeIn || (item && item->tool == "axe");
        pickIn = pickIn || (item && item->tool == "pickaxe");
    }
    CHECK(axeIn);
    CHECK(pickIn);
}

TEST_CASE("items: tool lines") {
    ItemDb db;
    std::vector<std::string> errors;
    const char* text = R"(
color a Sand
item pick
  weapon pickaxe
  tier 2
  tool pickaxe power=12
  icon
    aaaaaaaaaaaaaaaa
    aaaaaaaaaaaaaaaa
    aaaaaaaaaaaaaaaa
    aaaaaaaaaaaaaaaa
    aaaaaaaaaaaaaaaa
    aaaaaaaaaaaaaaaa
    aaaaaaaaaaaaaaaa
    aaaaaaaaaaaaaaaa
    aaaaaaaaaaaaaaaa
    aaaaaaaaaaaaaaaa
    aaaaaaaaaaaaaaaa
    aaaaaaaaaaaaaaaa
    aaaaaaaaaaaaaaaa
    aaaaaaaaaaaaaaaa
    aaaaaaaaaaaaaaaa
    aaaaaaaaaaaaaaaa
)";
    REQUIRE(ItemDb::parse(text, db, errors));
    const ItemDef* pick = db.find("pick");
    REQUIRE(pick);
    CHECK(pick->weapon == WeaponClass::Pickaxe);
    CHECK(pick->tool == "pickaxe");
    CHECK(pick->toolTier == 2);  // the item's tier
    CHECK(pick->toolPower == 12.0f);
    const ToolStats t = toolStats(pick);
    CHECK(t.kind == "pickaxe");
    CHECK(t.tier == 2);
    CHECK(toolStats(nullptr).kind.empty());

    ItemDb bad;
    CHECK_FALSE(ItemDb::parse("item x\n  tool\n  tool axe tier=0\n  tool axe power=-1\n  tool axe sharp=1\n", bad, errors));
}

// --- gates ----------------------------------------------------------------------------------------

TEST_CASE("gathering: gates check the tool kind, its tier and the skill level, and say why") {
    const Data d;
    const ResourceDef& pine = *d.resources.find("pine");
    CHECK(checkGate(pine, axe(2), 5) == Gate::Ok);
    CHECK(checkGate(pine, axe(3), 9) == Gate::Ok);
    CHECK(checkGate(pine, {}, 9) == Gate::WrongTool);
    CHECK(checkGate(pine, {"pickaxe", 5, 10.0f}, 9) == Gate::WrongTool);
    CHECK(checkGate(pine, axe(1), 9) == Gate::LowTier);
    CHECK(checkGate(pine, axe(2), 4) == Gate::LowSkill);
    CHECK(checkGate(pine, axe(1), 1) == Gate::LowTier);  // the tool comes first
    CHECK(gateMessage(Gate::WrongTool, pine, d.skills) == "Needs an axe");
    CHECK(gateMessage(Gate::LowTier, pine, d.skills) == "Needs a tier 2 axe");
    CHECK(gateMessage(Gate::LowSkill, pine, d.skills) == "Needs Chopping 5");
    CHECK(gateMessage(Gate::WrongTool, *d.resources.find("rock"), d.skills) == "Needs a pickaxe");
    CHECK(gateMessage(Gate::Ok, pine, d.skills).empty());
    // By hand: any tool (or none) will do; only the level counts.
    const ResourceDef& berries = *d.resources.find("berries");
    CHECK(checkGate(berries, {}, 1) == Gate::Ok);
    CHECK(checkGate(berries, axe(), 1) == Gate::Ok);
    CHECK(gatherPower(axe(1, 10.0f), 1.5f, 2.0f, 1.1f) == doctest::Approx(33.0f));
}

// --- the world's harvested props ---------------------------------------------------------------

TEST_CASE("world: harvested props give way to their stand-ins, survive streaming and grow back in time") {
    World world(false);
    world.setViewRadius(1);
    world.reset(kSeed, kLayers, nullptr);
    const Vec3 home{40.0f, 0.0f, 40.0f};
    world.preload(home);
    const std::optional<PropInstance> tree =
        findProp(world, home, [](const PropInstance& p) { return p.kind == PropKind::RoundTree; });
    REQUIRE(tree);
    const std::uint64_t id = tree->id;

    HarvestedProp state;
    state.regrowAt = 50.0;
    state.standIn = PropKind::Stump;
    state.standInScale = 0.8f;
    CHECK(world.harvestProp(id, state));
    CHECK_FALSE(world.harvestProp(id, state));  // already
    CHECK(world.isHarvested(id));
    const PropInstance* stump = world.findProp(id);
    REQUIRE(stump);  // the same id, now a stump, in the same spot
    CHECK(stump->kind == PropKind::Stump);
    CHECK(stump->position.x == tree->position.x);
    CHECK(stump->scale == doctest::Approx(tree->scale * 0.8f));
    std::vector<Collider> near;
    world.collidersNear(tree->position.x, tree->position.z, 0.1f, near);
    bool stumpCollides = false;
    for (const Collider& c : near) stumpCollides = stumpCollides || (c.propId == id && c.top < tree->position.y + 1.0f);
    CHECK(stumpCollides);  // a stump's collider is low

    // Far away and back: still a stump.
    world.preload({5000.0f, 0.0f, 5000.0f});
    world.preload(home);
    REQUIRE(world.findProp(id));
    CHECK(world.findProp(id)->kind == PropKind::Stump);

    // Not yet; then not while the player stands right there; then back.
    CHECK(world.regrow(49.0, {1e4f, 0.0f, 1e4f}, 20.0f) == 0);
    CHECK(world.regrow(51.0, tree->position, 20.0f) == 0);
    CHECK(world.findProp(id)->kind == PropKind::Stump);
    CHECK(world.regrow(51.5, {1e4f, 0.0f, 1e4f}, 20.0f) == 1);
    CHECK_FALSE(world.isHarvested(id));
    REQUIRE(world.findProp(id));
    CHECK(world.findProp(id)->kind == tree->kind);
    CHECK(world.findProp(id)->scale == tree->scale);

    // Without a stand-in it's just gone, also after regenerating; regrowing while it isn't
    // loaded simply forgets it.
    state.standIn = PropKind::Count;
    CHECK(world.harvestProp(id, state));
    CHECK(world.findProp(id) == nullptr);
    world.reset(kSeed, kLayers, nullptr);  // same seed: kept
    world.preload(home);
    CHECK(world.findProp(id) == nullptr);
    world.preload({5000.0f, 0.0f, 5000.0f});
    CHECK(world.regrow(100.0, {5000.0f, 0.0f, 5000.0f}, 20.0f) == 1);
    world.preload(home);
    REQUIRE(world.findProp(id));
    CHECK(world.harvestedProps().empty());

    // A new seed forgets everything.
    CHECK(world.harvestProp(id, state));
    world.reset(kSeed + 1, kLayers, nullptr);
    CHECK(world.harvestedProps().empty());
}

// --- ore deposits ---------------------------------------------------------------------------------

TEST_CASE("ore: tiers need height, cold and remoteness, and higher ones come up less") {
    for (float roll = 0.0f; roll < 1.0f; roll += 0.05f) {
        CHECK(oreTierAt(5.0f, 0.9f, 1e4f, roll) == 1);    // low ground: copper only
        CHECK(oreTierAt(100.0f, 0.9f, 30.0f, roll) == 1);  // right by a settlement: copper only
        CHECK(oreTierAt(30.0f, 0.2f, 1e4f, roll) <= 3);
        CHECK(oreTierAt(60.0f, 0.2f, 1e4f, roll) <= 4);    // moonstone needs the cold too
        CHECK(oreTierAt(60.0f, 0.9f, 300.0f, roll) <= 3);  // gold and moonstone need remoteness
    }
    std::array<int, kOreTiers> counts{};
    for (int i = 0; i < 1000; ++i) ++counts[static_cast<std::size_t>(oreTierAt(70.0f, 0.9f, 1e4f, (static_cast<float>(i) + 0.5f) / 1000.0f) - 1)];
    for (int t = 0; t < kOreTiers; ++t) CHECK(counts[static_cast<std::size_t>(t)] > 0);
    // Even up high, each tier is rarer than the one below.
    for (int t = 1; t < kOreTiers; ++t) CHECK(counts[static_cast<std::size_t>(t)] < counts[static_cast<std::size_t>(t - 1)]);
    // Lower down, copper is the most common.
    counts = {};
    for (int i = 0; i < 1000; ++i) ++counts[static_cast<std::size_t>(oreTierAt(26.0f, 0.5f, 1e4f, (static_cast<float>(i) + 0.5f) / 1000.0f) - 1)];
    CHECK(counts[0] > counts[1]);
    CHECK(counts[1] > counts[2]);
    CHECK(counts[3] == 0);
}

TEST_CASE("ore: deposits grow on rocky ground out of settlements, deterministically, higher tiers higher up") {
    std::array<int, kOreTiers> counts{};
    std::array<float, kOreTiers> heights{};
    std::array<float, kOreTiers> lowest;
    lowest.fill(1e9f);
    int total = 0;
    for (const std::uint32_t seed : {1337u, 42u}) {
        for (int cz = -10; cz < 10; ++cz) {
            for (int cx = -10; cx < 10; ++cx) {
                const ChunkCoord coord{cx * 3, cz * 3};
                const ChunkGround ground(seed, coord);
                const std::vector<PropInstance> props = placeProps(ground);
                for (const PropInstance& p : props) {
                    if (p.kind != PropKind::OreDeposit) continue;
                    ++total;
                    const ChunkGround::Sample s = ground.sample(p.position.x, p.position.z);
                    CHECK(s.ground != Ground::Sand);
                    CHECK(s.height > kSeaLevel + 2.5f);
                    CHECK(p.position.y <= s.height);
                    CHECK(p.variant < kOreTiers);
                    CHECK(settlementGroundAt(seed, p.position.x, p.position.z) == SettlementGround::Wild);
                    CHECK(propIdChunk(p.id) == coord);
                    CHECK(propCollider(p).has_value());
                    ++counts[p.variant];
                    heights[p.variant] += s.height;
                    lowest[p.variant] = std::min(lowest[p.variant], s.height);
                    // Nothing big right on top of it.
                    float clearance = 1e9f;
                    for (const PropInstance& q : props) {
                        if (q.id == p.id || propInfo(q.kind).detail) continue;
                        clearance = std::min(clearance, std::hypot(q.position.x - p.position.x, q.position.z - p.position.z));
                    }
                    CHECK(clearance > 2.0f);
                }
            }
        }
    }
    INFO("deposits: " << total << " (" << counts[0] << " " << counts[1] << " " << counts[2] << " " << counts[3] << " "
                      << counts[4] << ")");
    CHECK(total > 40);
    for (int t = 1; t < kOreTiers; ++t) CHECK(counts[static_cast<std::size_t>(t)] < counts[static_cast<std::size_t>(t - 1)]);
    CHECK(counts[1] > 0);
    // Higher tiers only grow higher up (the deposit sits a little below the sampled spot's
    // grid height at most), and sit higher than copper on average.
    const float floors[kOreTiers] = {0.0f, 8.0f, 24.0f, 34.0f, 46.0f};
    for (int t = 1; t < kOreTiers; ++t) {
        const auto k = static_cast<std::size_t>(t);
        if (counts[k] == 0) continue;
        CHECK(lowest[k] > floors[k] - 0.5f);
        CHECK(heights[k] / static_cast<float>(counts[k]) > heights[0] / static_cast<float>(counts[0]));
    }
}

// --- swings, felling and picking ----------------------------------------------------------------

TEST_CASE("gathering: an axe chips at a tree once per swing, fells it, and it topples and drops its loot") {
    Fixture f;
    const std::optional<PropInstance> tree = findProp(f.world, {40.0f, 0.0f, 40.0f}, [](const PropInstance& p) {
        return p.kind == PropKind::RoundTree;
    });
    REQUIRE(tree);
    GatherInput in = standBy(*tree, 1.2f, f.world);
    in.tool = axe(1, 10.0f);
    const AttackDef cleave = swingDef();

    // The hint shows what's in front, and the swing turns toward it (aim assist's fallback).
    {
        GatherEvents out;
        f.gathering.tick(kDt, in, f.w(), out);
        REQUIRE(f.gathering.focus());
        CHECK(f.gathering.focus()->id == tree->id);
        CHECK(f.gathering.focus()->name == "Oak");
        CHECK(f.gathering.focus()->message.empty());
        CHECK(f.gathering.targetInFront(f.world, in.position, in.facing, 2.6f, 1.0f, "axe")->prop.id == tree->id);
        CHECK_FALSE(f.gathering.targetInFront(f.world, in.position, in.facing, 2.6f, 1.0f, "pickaxe"));
    }
    // One swing: 10 of 30, however many ticks it's active.
    GatherEvents out = f.swing(in, cleave, 1);
    CHECK(f.gathering.damage(tree->id) == doctest::Approx(10.0f));
    CHECK(out.hitstop > 0.0f);
    CHECK(f.particles.size() > 0);
    REQUIRE(f.gathering.bars().size() == 1);
    CHECK(f.gathering.bars()[0].health == doctest::Approx(2.0f / 3.0f));
    f.swing(in, cleave, 1);  // the same swing again: nothing more
    CHECK(f.gathering.damage(tree->id) == doctest::Approx(10.0f));
    f.swing(in, cleave, 2);
    CHECK_FALSE(f.world.isHarvested(tree->id));
    out = f.swing(in, cleave, 3);
    CHECK(f.world.isHarvested(tree->id));
    CHECK(f.world.findProp(tree->id)->kind == PropKind::Stump);
    REQUIRE(out.xp.size() == 1);
    CHECK(out.xp[0].skill == "chopping");
    CHECK(out.xp[0].xp == 20.0f);
    CHECK(out.drops.empty());  // not yet: it's falling
    REQUIRE(f.gathering.falling().size() == 1);
    const FallingProp& fall = f.gathering.falling()[0];
    CHECK(fall.endAngle > 0.8f);
    CHECK(fall.endAngle < 1.6f);
    // It falls away from the player.
    CHECK(engine::dot(Vec2{fall.direction.x, fall.direction.z},
                      Vec2{tree->position.x - in.position.x, tree->position.z - in.position.z}) > 0.0f);
    CHECK(f.gathering.timesGathered(tree->id) == 1);

    // It lands: the loot drops along the trunk, then it sinks away and is gone.
    in.attack = nullptr;
    GatherEvents landing;
    for (int i = 0; i < static_cast<int>(FallingProp::kFallSeconds / kDt) + 2; ++i) {
        GatherEvents tick;
        f.gathering.tick(kDt, in, f.w(), tick);
        landing.drops.insert(landing.drops.end(), tick.drops.begin(), tick.drops.end());
    }
    REQUIRE(landing.drops.size() == 3);  // 3 logs, one by one along the trunk
    for (const GatherDrop& d : landing.drops) {
        CHECK(d.item == "log");
        CHECK(d.count == 1);
    }
    CHECK(engine::length(landing.drops[0].position - landing.drops[2].position) > 1.0f);
    for (int i = 0; i < static_cast<int>(FallingProp::kLife / kDt) + 2; ++i) {
        GatherEvents tick;
        f.gathering.tick(kDt, in, f.w(), tick);
    }
    CHECK(f.gathering.falling().empty());

    // The stump isn't a resource: no hint, no hits.
    GatherEvents after;
    f.gathering.tick(kDt, in, f.w(), after);
    CHECK((!f.gathering.focus() || f.gathering.focus()->id != tree->id));

    // It grows back when its time comes (2 days), not before.
    CHECK(f.world.regrow(f.hours + 47.0, {1e5f, 0.0f, 1e5f}, 10.0f) == 0);
    CHECK(f.world.regrow(f.hours + 48.5, {1e5f, 0.0f, 1e5f}, 10.0f) == 1);
    CHECK(f.world.findProp(tree->id)->kind == PropKind::RoundTree);
}

TEST_CASE("gathering: gates clank without damage, skills add power, untouched work heals") {
    Fixture f;
    const std::optional<PropInstance> pine = findProp(f.world, {40.0f, 0.0f, 40.0f}, [](const PropInstance& p) {
        return p.kind == PropKind::PineTree;
    });
    const std::optional<PropInstance> oak = findProp(f.world, {40.0f, 0.0f, 40.0f}, [](const PropInstance& p) {
        return p.kind == PropKind::RoundTree;
    });
    REQUIRE(oak);
    const AttackDef cleave = swingDef();
    REQUIRE(pine);
    {
        GatherInput in = standBy(*pine, 1.2f, f.world);
        in.tool = axe(1);
        GatherEvents out = f.swing(in, cleave, 1);
        CHECK(f.gathering.damage(pine->id) == 0.0f);
        REQUIRE(out.messages.size() == 1);
        CHECK(out.messages[0].text == "Needs a tier 2 axe");
        CHECK(out.hitstop > 0.0f);  // still a jolt
        in.tool = axe(2);
        out = f.swing(in, cleave, 2);
        CHECK(f.gathering.damage(pine->id) == 0.0f);
        CHECK(out.messages.empty());  // messages wait a moment between them
        for (int i = 0; i < 90; ++i) f.gathering.tick(kDt, {}, f.w(), out);
        out = f.swing(in, cleave, 3);
        REQUIRE(out.messages.size() == 1);
        CHECK(out.messages[0].text == "Needs Chopping 5");
        f.skills.setLevel(f.data.skills, "chopping", 5);
        f.swing(in, cleave, 4);
        CHECK(f.gathering.damage(pine->id) == doctest::Approx(10.0f * 1.4f));  // +10% a level above 1
    }
    // The wrong tool at an oak.
    GatherInput in = standBy(*oak, 1.2f, f.world);
    in.tool = {"pickaxe", 1, 10.0f};
    for (int i = 0; i < 90; ++i) {
        GatherEvents out;
        f.gathering.tick(kDt, {}, f.w(), out);
    }
    GatherEvents out = f.swing(in, cleave, 10);
    CHECK(f.gathering.damage(oak->id) == 0.0f);
    REQUIRE(out.messages.size() == 1);
    CHECK(out.messages[0].text == "Needs an axe");
    // A creature hit by the same swing: no message.
    for (int i = 0; i < 90; ++i) f.gathering.tick(kDt, {}, f.w(), out);
    in.hitCreature = true;
    out = f.swing(in, cleave, 11);
    CHECK(out.messages.empty());

    // A chipped oak heals after a while without hits.
    in.hitCreature = false;
    in.tool = axe(1);
    f.skills = {};
    f.swing(in, cleave, 12);
    const float chipped = f.gathering.damage(oak->id);
    CHECK(chipped > 0.0f);
    for (int i = 0; i < static_cast<int>((Gathering::kHealDelay + 8.0f) / kDt); ++i) {
        GatherEvents tick;
        f.gathering.tick(kDt, {}, f.w(), tick);
    }
    CHECK(f.gathering.damage(oak->id) == 0.0f);
}

TEST_CASE("gathering: picking by hand gives the item and XP, and it grows back") {
    Fixture f;
    const std::optional<PropInstance> stick = findProp(f.world, {40.0f, 0.0f, 40.0f}, [](const PropInstance& p) {
        return p.kind == PropKind::Stick;
    });
    REQUIRE(stick);
    GatherEvents out;
    const auto noRoom = [](const std::vector<ItemStack>&) { return false; };
    CHECK(f.gathering.pick(stick->id, f.w(), noRoom, out) == Gathering::Pick::Full);
    CHECK(f.world.findProp(stick->id));  // still there
    CHECK(f.gathering.pick(stick->id, f.w(), {}, out) == Gathering::Pick::Picked);
    REQUIRE(out.picked.size() == 1);
    CHECK(out.picked[0].item == "stick");
    REQUIRE(out.xp.size() == 1);
    CHECK(out.xp[0].skill == "picking");
    CHECK(f.world.findProp(stick->id) == nullptr);
    CHECK(f.world.isHarvested(stick->id));
    CHECK(f.gathering.pick(stick->id, f.w(), {}, out) == Gathering::Pick::Nothing);
    CHECK(f.world.regrow(f.hours + 3.0 * 24.0 + 0.1, {1e5f, 0.0f, 1e5f}, 10.0f) == 1);
    CHECK(f.world.findProp(stick->id));

    // A berry bush: berries from its loot table, and a bare bush in its place.
    const std::optional<PropInstance> bush = findProp(f.world, {40.0f, 0.0f, 40.0f}, [](const PropInstance& p) {
        return p.kind == PropKind::Bush && p.variant == 1;
    });
    REQUIRE(bush);
    {
        GatherEvents picked;
        CHECK(f.gathering.pick(bush->id, f.w(), {}, picked) == Gathering::Pick::Picked);
        REQUIRE(picked.picked.size() == 1);
        CHECK(picked.picked[0].item == "berries");
        CHECK(picked.picked[0].count == 2);
        REQUIRE(f.world.findProp(bush->id));
        CHECK(f.world.findProp(bush->id)->variant == 0);
    }
    // Trees aren't picked by hand.
    const std::optional<PropInstance> tree = findProp(f.world, {40.0f, 0.0f, 40.0f}, [](const PropInstance& p) {
        return p.kind == PropKind::RoundTree;
    });
    REQUIRE(tree);
    GatherEvents none;
    CHECK(f.gathering.pick(tree->id, f.w(), {}, none) == Gathering::Pick::Nothing);
}

TEST_CASE("gathering: rocks shatter and throw their loot out at once; loot rolls are deterministic") {
    Fixture f;
    const std::optional<PropInstance> rock = findProp(f.world, {40.0f, 0.0f, 40.0f}, [](const PropInstance& p) {
        return p.kind == PropKind::Rock || p.kind == PropKind::Boulder;
    });
    REQUIRE(rock);
    GatherInput in = standBy(*rock, 1.4f, f.world);
    in.tool = {"pickaxe", 1, 25.0f};
    f.skills.setLevel(f.data.skills, "digging", 3);
    const AttackDef pick = swingDef();
    const GatherEvents out = f.swing(in, pick, 1);
    CHECK(f.world.isHarvested(rock->id));
    CHECK(f.world.findProp(rock->id) == nullptr);  // nothing left in its place
    REQUIRE(out.drops.size() == 1);
    CHECK(out.drops[0].item == "stone");
    CHECK(out.drops[0].velocity.y > 0.0f);
    CHECK(f.gathering.falling().empty());
}

TEST_CASE("gathering: a fall eases over, bounces, lies, then sinks") {
    const float end = 1.3f;
    CHECK(fallPose(0.0f, end, 3.0f).angle == 0.0f);
    CHECK(fallPose(0.3f, end, 3.0f).angle < 0.1f * end);  // slow to start
    CHECK(fallPose(FallingProp::kFallSeconds * 0.999f, end, 3.0f).angle == doctest::Approx(end).epsilon(0.01));
    CHECK(fallPose(FallingProp::kFallSeconds + 0.2f, end, 3.0f).angle < end);  // the bounce
    CHECK(fallPose(FallingProp::kFallSeconds + 1.0f, end, 3.0f).angle == end);
    CHECK(fallPose(FallingProp::kFallSeconds + 1.0f, end, 3.0f).sink == 0.0f);
    CHECK(fallPose(FallingProp::kLife, end, 3.0f).sink == doctest::Approx(3.0f));
    // On flat ground a crown 4 m up, 1.5 m round, lands when it's half sunk in: at about
    // acos(0.75 / 4) from upright.
    const GroundFn flat = [](float, float) { return 0.0f; };
    const float a = fallEndAngle({0, 0, 0}, {1, 0, 0}, 4.0f, 1.5f, flat);
    CHECK(a == doctest::Approx(std::acos(0.75f / 4.0f)).epsilon(0.03));
    // Uphill it lands sooner, downhill later.
    const GroundFn up = [](float x, float) { return 0.6f * x; };
    const GroundFn down = [](float x, float) { return -0.6f * x; };
    CHECK(fallEndAngle({0, 0, 0}, {1, 0, 0}, 4.0f, 1.5f, up) < a);
    CHECK(fallEndAngle({0, 0, 0}, {1, 0, 0}, 4.0f, 1.5f, down) > a);
    // The transform keeps the base in place and tips the top toward the fall.
    FallingProp f;
    f.prop.position = {2.0f, 1.0f, 3.0f};
    f.direction = {0.0f, 0.0f, -1.0f};
    const engine::Mat4 m = fallTransform(f, {engine::kPi * 0.5f, 0.0f});
    const Vec3 base = engine::transformPoint(m, {0.0f, 0.0f, 0.0f});
    const Vec3 top = engine::transformPoint(m, {0.0f, 1.0f, 0.0f});
    CHECK(base.x == doctest::Approx(2.0f));
    CHECK(base.y == doctest::Approx(1.0f));
    CHECK(top.z == doctest::Approx(2.0f));
    CHECK(top.y == doctest::Approx(1.0f));
}

TEST_CASE("gathering: a weapon that isn't a tool thuds on a tree, quietly; tools still say what they need") {
    Fixture f;
    const std::optional<PropInstance> oak = findProp(f.world, {40.0f, 0.0f, 40.0f}, [](const PropInstance& p) {
        return p.kind == PropKind::RoundTree;
    });
    REQUIRE(oak);
    const AttackDef cleave = swingDef();
    GatherInput in = standBy(*oak, 1.2f, f.world);
    in.tool = {};  // a sword: no tool kind
    const std::size_t particlesBefore = f.particles.size();
    for (std::uint32_t swing = 1; swing <= 4; ++swing) {
        for (int i = 0; i < 90; ++i) {  // past the wait between messages
            GatherEvents out;
            f.gathering.tick(kDt, {}, f.w(), out);
        }
        const GatherEvents out = f.swing(in, cleave, swing);
        CHECK(out.messages.empty());
        CHECK(f.gathering.damage(oak->id) == 0.0f);
    }
    CHECK(f.particles.size() > particlesBefore);  // a few chips
    // A tool of the wrong kind still says why.
    for (int i = 0; i < 90; ++i) {
        GatherEvents out;
        f.gathering.tick(kDt, {}, f.w(), out);
    }
    in.tool = {"pickaxe", 1, 10.0f};
    const GatherEvents out = f.swing(in, cleave, 9);
    REQUIRE(out.messages.size() == 1);
    CHECK(out.messages[0].text == "Needs an axe");
}
