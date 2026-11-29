#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <vector>

#include "engine/app/app.h"
#include "engine/core/file.h"
#include "engine/math/scalar.h"
#include "game/crafting/crafting.h"
#include "game/crafting/placement.h"
#include "game/crafting/recipes.h"
#include "game/gathering/resources.h"
#include "game/items/items.h"
#include "game/items/loot.h"
#include "game/npc/villagers.h"
#include "game/play/eating.h"
#include "game/skills/skills.h"
#include "game/start_options.h"
#include "game/ui/crafting_panel.h"
#include "game/world/settlements.h"
#include "game/world/world.h"

using namespace rpg;
using engine::Vec2;
using engine::Vec3;

namespace {

constexpr std::uint32_t kSeed = 1337;
const TerrainLayers kLayers{0, 1, 2, 3, 4, 5, 6, 7, 8};

// A tiny item file: one shape drawn once, a few things to make.
const char* kItems = R"(
color T Stone
color x Slate
item ore
  stack 64
  desc Rock.
  icon
    ................
    ................
    ................
    ................
    .....TTTTTT.....
    ....TTTTTTTT....
    ....TTTTTTxx....
    ....TTTTTxxx....
    .....xxxxxx.....
    ................
    ................
    ................
    ................
    ................
    ................
    ................
item log
  stack 16
  desc Wood.
  icon_from ore
  recolor T=Bark x=Umber
item ingot
  stack 32
  tier 2
  desc A bar.
  icon_from log
  recolor T=Peach
item blade
  category weapon
  weapon sword
  tier 2
  look metal=metal_copper trim=metal_iron
  desc Sharp.
  icon_from ingot
item stew
  category food
  stack 8
  food heal=40 stamina=10
  desc Warm.
  icon_from ore
item bench
  places workbench
  desc A bench.
  icon_from ore
)";

const char* kSkills = R"(
skill smithing
  name Smithing
  group Crafting
skill cooking
  name Cooking
  group Crafting
)";

const char* kRecipes = R"(
recipe ingot
  needs ore 2
  needs log
  station furnace
  skill smithing 1
  xp 8
  group Smelting

recipe blade
  makes blade
  needs ingot 3
  station anvil
  skill smithing 10
  xp 30
  group Weapons

recipe stew
  makes stew 2
  needs ore
  station campfire
  group Food

recipe bench
  needs log 4
)";

struct Data {
    ItemDb items;
    SkillDb skills;
    RecipeDb recipes;
    Data() {
        std::vector<std::string> errors;
        REQUIRE(ItemDb::parse(kItems, items, errors));
        REQUIRE(SkillDb::parse(kSkills, skills, errors));
        REQUIRE(RecipeDb::parse(kRecipes, recipes, errors));
        for (const std::string& e : errors) INFO(e);
        REQUIRE(recipes.validate(items, skills, errors));
    }
};

engine::Rgba8 pixel(const ItemDef& item, int x, int y) {
    return item.icon[static_cast<std::size_t>(y * kIconSize + x)];
}

bool sameColor(engine::Rgba8 a, Pal p) {
    const engine::Rgba8 b = engine::toRgba8(color(p));
    return a.r == b.r && a.g == b.g && a.b == b.b && a.a == 255;
}

}  // namespace

TEST_CASE("items: icon_from reuses an icon, recolor repaints it; look, food and places") {
    const Data d;
    const ItemDef* ore = d.items.find("ore");
    const ItemDef* log = d.items.find("log");
    const ItemDef* ingot = d.items.find("ingot");
    REQUIRE(ore);
    REQUIRE(log);
    REQUIRE(ingot);
    CHECK(sameColor(pixel(*ore, 6, 5), Pal::Stone));
    CHECK(sameColor(pixel(*log, 6, 5), Pal::Bark));     // recolored T
    CHECK(sameColor(pixel(*log, 7, 8), Pal::Umber));    // recolored x
    CHECK(sameColor(pixel(*ingot, 6, 5), Pal::Peach));  // a chain: its own recolor wins...
    CHECK(sameColor(pixel(*ingot, 7, 8), Pal::Umber));  // ...over the one it inherits
    CHECK(pixel(*log, 0, 0).a == 0);
    CHECK(sameColor(pixel(*log, 5, 3), Pal::Black));  // outlined like any icon
    const ItemDef* blade = d.items.find("blade");
    REQUIRE(blade);
    CHECK(blade->look.metal == "metal_copper");
    CHECK(blade->look.trim == "metal_iron");
    CHECK(blade->look.wood.empty());
    const ItemDef* stew = d.items.find("stew");
    REQUIRE(stew);
    CHECK(stew->food.edible());
    CHECK(stew->food.heal == 40.0f);
    CHECK(stew->food.stamina == 10.0f);
    CHECK_FALSE(ore->food.edible());
    CHECK(d.items.find("bench")->places == "workbench");

    // Errors name the line.
    const auto errorsFor = [](const char* text) {
        ItemDb db;
        std::vector<std::string> errors;
        ItemDb::parse(text, db, errors);
        return errors;
    };
    CHECK(errorsFor("item a\n  icon_from nowhere\n").front().find("no item 'nowhere'") != std::string::npos);
    CHECK(errorsFor("item a\n  icon_from b\nitem b\n  icon_from a\n").front().find("circle") != std::string::npos);
    CHECK(errorsFor("item a\n  recolor T=Plaid\n").front().find("unknown color") != std::string::npos);
    CHECK(errorsFor("item a\n  recolor TStone\n").front().find("recolor") != std::string::npos);
    CHECK(errorsFor("item a\n  look blade=metal_copper\n").front().find("unknown part") != std::string::npos);
    CHECK(errorsFor("item a\n  food heal=0\n").front().find("food") != std::string::npos);
    CHECK(errorsFor("item a\n  food taste=5\n").front().find("unknown setting") != std::string::npos);
}

TEST_CASE("recipes: the data format, stations, order and errors per line") {
    const Data d;
    const RecipeDef* ingot = d.recipes.find("ingot");
    REQUIRE(ingot);
    CHECK(ingot->output.item == "ingot");  // makes defaults to the item named like the recipe
    CHECK(ingot->output.count == 1);
    REQUIRE(ingot->inputs.size() == 2);
    CHECK(ingot->inputs[0].item == "ore");
    CHECK(ingot->inputs[0].count == 2);
    CHECK(ingot->inputs[1].count == 1);
    CHECK(ingot->station == Station::Furnace);
    CHECK(ingot->skill == "smithing");
    CHECK(ingot->xp == 8.0f);
    CHECK(d.recipes.find("stew")->output.count == 2);
    CHECK(d.recipes.find("bench")->station == Station::Hand);
    CHECK(d.recipes.groups() == std::vector<std::string>{"Smelting", "Weapons", "Food", ""});
    CHECK(d.recipes.at(Station::Anvil, d.items).size() == 1);
    CHECK(d.recipes.at(Station::Workbench, d.items).empty());

    CHECK(stationProp(Station::Anvil) == PropKind::Anvil);
    CHECK(stationOfProp(PropKind::Campfire) == Station::Campfire);
    CHECK_FALSE(stationOfProp(PropKind::Barrel).has_value());
    CHECK(parseStation("furnace") == Station::Furnace);
    CHECK_FALSE(parseStation("oven").has_value());

    const auto errorsFor = [](const char* text) {
        RecipeDb db;
        std::vector<std::string> errors;
        RecipeDb::parse(text, db, errors);
        return errors;
    };
    CHECK(errorsFor("recipe a\n  needs b\n  station oven\n").front().find("line 3") != std::string::npos);
    CHECK(errorsFor("recipe a\n").front().find("needs nothing") != std::string::npos);
    CHECK(errorsFor("recipe a\n  needs b\n  needs b 2\n").front().find("twice") != std::string::npos);
    CHECK(errorsFor("recipe a\n  needs b 0\n").size() == 2);  // a bad count, and then it needs nothing
    CHECK(errorsFor("needs b\n").front().find("expected 'recipe") != std::string::npos);
    CHECK(errorsFor("recipe a\n  needs b\n  smell good\n").front().find("unknown key") != std::string::npos);
    // validate: unknown items and skills, stations that aren't.
    RecipeDb bad;
    std::vector<std::string> errors;
    REQUIRE(RecipeDb::parse("recipe x\n  needs ghost\n  skill alchemy 3\n", bad, errors));
    CHECK_FALSE(bad.validate(d.items, d.skills, errors));
    CHECK(errors.size() == 3);  // makes x, needs ghost, skill alchemy
}

TEST_CASE("crafting: how many, the skill gate first, inputs from anywhere, the output where they were") {
    const Data d;
    const RecipeDef& ingot = *d.recipes.find("ingot");
    Container bag(4);
    bag.add(d.items, "ore", 5);
    bag.add(d.items, "log", 2);
    CHECK(timesCraftable(ingot, bag) == 2);  // 5 ore make 2, 2 logs make 2
    CHECK(checkCraft(ingot, bag, 1).block == CraftBlock::None);
    // Locked recipes stay locked whatever you carry; short ones say so.
    const RecipeDef& blade = *d.recipes.find("blade");
    CHECK(checkCraft(blade, bag, 5).block == CraftBlock::Skill);
    CHECK(checkCraft(blade, bag, 10).block == CraftBlock::Missing);
    CHECK(craftNeedsText(blade, d.skills) == "Needs Smithing 10");

    CraftResult r = craft(ingot, 5, bag, d.items, 1);  // asks for 5, makes what it can
    CHECK(r.times == 2);
    CHECK(r.made.item == "ingot");
    CHECK(r.made.count == 2);
    CHECK(r.leftover == 0);
    CHECK(r.xp == 16.0f);
    CHECK(bag.count("ore") == 1);
    CHECK(bag.count("log") == 0);
    CHECK(bag.count("ingot") == 2);
    r = craft(ingot, 1, bag, d.items, 1);
    CHECK(r.times == 0);  // out of logs: nothing happens
    CHECK(bag.count("ore") == 1);

    // A full bag: the output goes where the inputs were; what still doesn't fit comes back.
    Container full(2);
    full.add(d.items, "ore", 1);
    full.add(d.items, "blade", 1);
    const RecipeDef& stew = *d.recipes.find("stew");
    r = craft(stew, 1, full, d.items, 1);
    CHECK(r.times == 1);
    CHECK(full.count("stew") == 2);  // into the slot the ore left
    CHECK(r.leftover == 0);
    Container tight(1);
    tight.add(d.items, "ore", 2);
    r = craft(stew, 1, tight, d.items, 1);  // one ore stays, so no room for the stew
    CHECK(r.times == 1);
    CHECK(r.leftover == 2);
    CHECK(tight.count("ore") == 1);
}

TEST_CASE("recipes: data/recipes.txt fits the items and skills, and the tier ladder climbs") {
    const std::optional<std::string> itemsText = engine::readTextFile(RPGLITE_ASSET_DIR "/data/items.txt");
    const std::optional<std::string> skillsText = engine::readTextFile(RPGLITE_ASSET_DIR "/data/skills.txt");
    const std::optional<std::string> recipesText = engine::readTextFile(RPGLITE_ASSET_DIR "/data/recipes.txt");
    const std::optional<std::string> resourcesText = engine::readTextFile(RPGLITE_ASSET_DIR "/data/resources.txt");
    REQUIRE(itemsText);
    REQUIRE(skillsText);
    REQUIRE(recipesText);
    REQUIRE(resourcesText);
    ItemDb items;
    SkillDb skills;
    RecipeDb recipes;
    ResourceDb resources;
    std::vector<std::string> errors;
    REQUIRE(ItemDb::parse(*itemsText, items, errors));
    REQUIRE(SkillDb::parse(*skillsText, skills, errors));
    const bool ok = RecipeDb::parse(*recipesText, recipes, errors) && recipes.validate(items, skills, errors);
    for (const std::string& e : errors) INFO(e);
    REQUIRE(ok);
    REQUIRE(ResourceDb::parse(*resourcesText, resources, errors));

    for (const char* id : {"smithing", "woodworking", "cooking"}) {
        INFO(id);
        REQUIRE(skills.find(id));
        CHECK(skills.find(id)->group == "Crafting");
    }
    // Every station has something to make, and every placeable station can be made.
    for (int s = 0; s < kStationCount; ++s) CHECK_FALSE(recipes.at(static_cast<Station>(s), items).empty());
    for (const ItemDef& item : items.items()) {
        if (item.places.empty()) continue;
        INFO(item.id);
        bool made = false;
        for (const RecipeDef& r : recipes.recipes()) made = made || r.output.item == item.id;
        CHECK(made);
    }
    // Each tier: an ingot from its ore at the furnace, then tools and weapons, needing more
    // Smithing tier by tier, as Mining needs for their ores; a tier's pickaxe mines the next ore.
    const char* metals[] = {"copper", "iron", "silver", "gold", "moonsteel"};
    const int levels[] = {1, 10, 20, 30, 40};
    const char* deposits[] = {"iron_deposit", "silver_deposit", "gold_deposit", "moonstone_deposit"};
    int lastSword = 0;
    float lastDamage = 0.0f;
    for (int t = 0; t < 5; ++t) {
        const std::string metal = metals[t];
        INFO(metal);
        const RecipeDef* ingot = recipes.find(metal + "_ingot");
        REQUIRE(ingot);
        CHECK(ingot->station == Station::Furnace);
        CHECK(ingot->skill == "smithing");
        CHECK(ingot->level == levels[t]);
        for (const char* cls : {"sword", "axe", "pickaxe", "spear", "dagger", "hammer", "bow", "staff"}) {
            INFO(cls);
            const ItemDef* item = items.find(metal + "_" + cls);
            REQUIRE(item);
            CHECK(item->tier == t + 2);
            CHECK(weaponClassName(item->weapon) == cls);
            const RecipeDef* r = recipes.find(item->id);
            REQUIRE(r);
            CHECK(r->level >= levels[t]);
            CHECK(r->level < levels[t] + 10);
            const bool hasIngot = std::any_of(r->inputs.begin(), r->inputs.end(),
                                              [&](const ItemStack& in) { return in.item == metal + "_ingot"; });
            CHECK(hasIngot);
        }
        const ItemDef* pick = items.find(metal + "_pickaxe");
        CHECK(pick->tool == "pickaxe");
        CHECK(pick->toolTier == t + 2);
        if (t < 4) {
            const ResourceDef* deposit = resources.find(deposits[t]);
            REQUIRE(deposit);
            CHECK(checkGate(*deposit, toolStats(pick), deposit->level) == Gate::Ok);
            CHECK(checkGate(*deposit, toolStats(items.find("stone_pickaxe")), deposit->level) == Gate::LowTier);
        }
        const RecipeDef* sword = recipes.find(metal + "_sword");
        CHECK(sword->level > lastSword);
        lastSword = sword->level;
        CHECK(items.find(metal + "_sword")->damage > lastDamage);
        lastDamage = items.find(metal + "_sword")->damage;
        // Each tier looks different: its own icon colors and model metal.
        if (t > 0) {
            const IconPixels& now = items.find(metal + "_sword")->icon;
            const IconPixels& before = items.find(std::string(metals[t - 1]) + "_sword")->icon;
            bool differs = false;
            for (std::size_t i = 0; i < now.size(); ++i) {
                differs = differs || now[i].r != before[i].r || now[i].g != before[i].g || now[i].b != before[i].b;
            }
            CHECK(differs);
            CHECK(items.find(metal + "_sword")->look.metal != items.find(std::string(metals[t - 1]) + "_sword")->look.metal);
        }
    }
    // Cooked food heals more than the raw food it's made from.
    for (const RecipeDef* r : recipes.at(Station::Campfire, items)) {
        INFO(r->id);
        const ItemDef* out = items.find(r->output.item);
        REQUIRE(out);
        CHECK(out->food.edible());
        for (const ItemStack& in : r->inputs) {
            const ItemDef* raw = items.find(in.item);
            if (raw->food.edible()) CHECK(out->food.heal > raw->food.heal);
        }
    }
}

TEST_CASE("placement: a step in front, facing the player; steep, wet and blocked spots don't fit") {
    const SurfaceFn flat = [](float, float) { return SurfacePoint{2.0f, {0.0f, 1.0f, 0.0f}}; };
    const Vec3 feet{0.0f, 2.0f, 0.0f};
    Placement p = placeStation(Station::Workbench, feet, 0.0f, 0.0f, flat, {});
    CHECK(p.ok());
    CHECK(p.position.z < -0.8f);  // facing 0 looks down -Z
    CHECK(std::fabs(p.position.x) < 1e-4f);
    CHECK(p.position.y == doctest::Approx(1.97f));
    CHECK(p.yaw == doctest::Approx(engine::kPi));  // its front toward the player
    CHECK(p.prop().kind == PropKind::Workbench);
    const Placement turned = placeStation(Station::Workbench, feet, 0.0f, 0.5f * engine::kPi, flat, {});
    CHECK(turned.position.z < p.position.z);  // turned sideways it reaches farther: it still clears the player

    const SurfaceFn steep = [](float x, float) {
        const Vec3 n = engine::normalize(Vec3{-0.8f, 1.0f, 0.0f});
        return SurfacePoint{2.0f + 0.8f * x, n};
    };
    CHECK(placeStation(Station::Campfire, feet, 0.0f, 0.0f, steep, {}).block == PlaceBlock::Steep);
    const SurfaceFn shore = [](float, float z) { return SurfacePoint{z < -0.5f ? -0.4f : 0.5f, {0.0f, 1.0f, 0.0f}}; };
    CHECK(placeStation(Station::Furnace, {0.0f, 0.5f, 0.0f}, 0.0f, 0.0f, shore, {}).block == PlaceBlock::Water);
    // A trunk where it would stand, then one off to the side.
    Collider trunk = Collider::circle({0.3f, p.position.z}, 0.3f);
    ColliderQuery query = [&](float, float, float, std::vector<Collider>& out) { out.push_back(trunk); };
    CHECK(placeStation(Station::Workbench, feet, 0.0f, 0.0f, flat, query).block == PlaceBlock::Blocked);
    trunk.center = {3.0f, 0.0f};
    CHECK(placeStation(Station::Workbench, feet, 0.0f, 0.0f, flat, query).ok());
    // Something low under it (below its base) doesn't count.
    trunk = Collider::circle({0.0f, p.position.z}, 0.3f);
    trunk.top = 1.0f;
    CHECK(placeStation(Station::Workbench, feet, 0.0f, 0.0f, flat, query).ok());
    CHECK(placeBlockText(PlaceBlock::Blocked) == "Something's in the way");
}

TEST_CASE("eating: the bite lands at the end of the active phase; anything before it keeps the food") {
    ItemDef food;
    food.id = "stew";
    food.food.heal = 30.0f;
    AttackDef eat;
    eat.windup = 0.3f;
    eat.active = 0.6f;
    eat.recovery = 0.3f;
    Eating e;
    ItemDef rock;
    rock.id = "rock";
    CHECK_FALSE(e.start(rock, 0, &eat));  // not food
    CHECK_FALSE(e.start(food, 0, nullptr));
    REQUIRE(e.start(food, 2, &eat));
    int bites = 0, ticks = 0;
    while (e.active() && ticks < 200) {
        const Eating::Event ev = e.tick(1.0f / 60.0f, 2, "stew", false);
        if (ev == Eating::Event::Bite) {
            ++bites;
            CHECK(ticks + 1 == doctest::Approx(0.9 * 60).epsilon(0.03));
        }
        ++ticks;
    }
    CHECK(bites == 1);
    CHECK(ticks == doctest::Approx(1.2 * 60).epsilon(0.03));  // the recovery plays out, then it's done
    CHECK(e.weight(1.0f) == 0.0f);
    // Interrupted before the bite: nothing eaten.
    REQUIRE(e.start(food, 2, &eat));
    for (int i = 0; i < 20; ++i) CHECK(e.tick(1.0f / 60.0f, 2, "stew", false) == Eating::Event::None);
    CHECK(e.weight(1.0f) > 0.0f);
    CHECK(e.tick(1.0f / 60.0f, 2, "stew", true) == Eating::Event::Interrupted);
    CHECK_FALSE(e.active());
    // Another slot or another item in hand interrupts it too.
    REQUIRE(e.start(food, 2, &eat));
    CHECK(e.tick(1.0f / 60.0f, 3, "stew", false) == Eating::Event::Interrupted);
    REQUIRE(e.start(food, 2, &eat));
    CHECK(e.tick(1.0f / 60.0f, 2, "apple", false) == Eating::Event::Interrupted);
}

TEST_CASE("world: placed props join their chunk, collide, outlive streaming, and can be taken back") {
    World world(false);
    world.setViewRadius(2);
    world.reset(kSeed, kLayers, nullptr);
    const Vec3 at{200.0f, 0.0f, 200.0f};
    world.preload(at);
    PropInstance bench;
    bench.kind = PropKind::Workbench;
    bench.position = {at.x, world.surfaceHeight(at.x, at.z), at.z};
    const std::uint64_t id = world.placeProp(bench);
    REQUIRE(id != 0);
    CHECK(world.isPlaced(id));
    CHECK(propIdChunk(id) == chunkAt(at.x, at.z));
    const std::uint64_t second = world.placeProp(bench);
    CHECK(second != id);  // every placed prop gets its own slot
    REQUIRE(world.findProp(id));
    CHECK(world.findProp(id)->kind == PropKind::Workbench);
    std::vector<Collider> near;
    world.collidersNear(at.x, at.z, 0.5f, near);
    CHECK(std::any_of(near.begin(), near.end(), [&](const Collider& c) { return c.propId == id; }));
    std::vector<PropInstance> found;
    world.propsNear(at, 2.0f, PropKind::Workbench, found);
    CHECK(found.size() == 2);
    // Gone far away and back: still there.
    world.preload({5000.0f, 0.0f, 5000.0f});
    CHECK_FALSE(world.findProp(id));
    world.preload(at);
    REQUIRE(world.findProp(id));
    // Taken back: gone, and its slot free again.
    CHECK(world.takePlacedProp(id));
    CHECK_FALSE(world.takePlacedProp(id));
    CHECK_FALSE(world.findProp(id));
    CHECK_FALSE(world.isPlaced(id));
    near.clear();
    world.collidersNear(at.x, at.z, 0.5f, near);
    CHECK(std::none_of(near.begin(), near.end(), [&](const Collider& c) { return c.propId == id; }));
    CHECK(world.placeProp(bench) == id);
    CHECK(world.placedProps().size() == 2);
}

TEST_CASE("settlements: crafting stations stand clear and never cut a villagers' walk") {
    int towns = 0, smithies = 0, villages = 0, benches = 0;
    for (const SettlementPtr& s : settlementsNear(kSeed, 0.0f, 0.0f, 2500.0f)) {
        INFO(s->name);
        if (s->kind == SettlementKind::Town) {
            ++towns;
            const bool furnace = std::any_of(s->stations.begin(), s->stations.end(),
                                             [](const SettlementProp& p) { return p.kind == PropKind::Furnace; });
            const bool anvil = std::any_of(s->stations.begin(), s->stations.end(),
                                           [](const SettlementProp& p) { return p.kind == PropKind::Anvil; });
            smithies += furnace && anvil;
        } else if (s->kind == SettlementKind::Village) {
            ++villages;
            benches += std::count_if(s->stations.begin(), s->stations.end(),
                                     [](const SettlementProp& p) { return p.kind == PropKind::Workbench; }) > 0;
        } else {
            CHECK(s->stations.empty());
        }
        for (const SettlementProp& st : s->stations) {
            CHECK(stationOfProp(st.kind).has_value());
            for (const Building& b : s->buildings) CHECK(b.distance(st.position) > 0.4f);
            for (const Building& w : s->walls) CHECK(w.distance(st.position) > 0.8f);
        }
        if (s->stations.empty()) continue;
        // The villagers' walks are the same with and without the stations.
        Settlement without = *s;
        without.stations.clear();
        const WalkGraph a = buildWalkGraph(*s), b = buildWalkGraph(without);
        CHECK(a.links == b.links);
    }
    CHECK(towns > 0);
    CHECK(smithies == towns);
    CHECK(villages > 0);
    CHECK(benches == villages);
    // And they come into the world as props of their own layer, after everything else.
    for (const SettlementPtr& s : settlementsNear(kSeed, 0.0f, 0.0f, 2500.0f)) {
        if (s->kind != SettlementKind::Town || s->stations.empty()) continue;
        const SettlementProp& st = s->stations.front();
        const ChunkCoord c = chunkAt(st.position.x, st.position.y);
        const std::vector<PropInstance> props = placeProps(kSeed, c);
        const auto it = std::find_if(props.begin(), props.end(), [&](const PropInstance& p) { return p.kind == st.kind; });
        REQUIRE(it != props.end());
        CHECK(it->position.x == doctest::Approx(st.position.x));
        CHECK(it->position.z == doctest::Approx(st.position.y));
        CHECK(std::all_of(it, props.end(), [](const PropInstance& p) { return stationOfProp(p.kind).has_value(); }));
        break;
    }
}

TEST_CASE("crafting panel: groups, tier lines in groups that span tiers, and scrolling") {
    const Data d;
    // Four recipes: hand, then the anvil's tier lines.
    ItemDb items = d.items;
    std::vector<std::string> errors;
    RecipeDb recipes;
    REQUIRE(RecipeDb::parse("recipe ingot\n  needs ore\n  group Metal\nrecipe blade\n  needs ingot\n  group Metal\n"
                            "recipe log\n  needs ore\n  group Wood\n",
                            recipes, errors));
    const std::vector<const RecipeDef*> list = recipes.at(Station::Hand, items);
    REQUIRE(list.size() == 3);
    const ui::Canvas canvas{2, 800, 600};
    const engine::UiRect tall{0.0f, 0.0f, 400.0f, 500.0f};
    CraftingPanel::Layout l = CraftingPanel::layout(canvas, tall, list, items, 0);
    // Metal (tier 2 ingot, tier 2 blade: one tier, no tier line), Wood.
    REQUIRE(l.entries.size() == 5);
    CHECK(l.entries[0].heading == "Metal");
    CHECK(l.entries[1].recipe == 0);
    CHECK(l.entries[3].heading == "Wood");
    CHECK(l.maxScroll == 0);
    CHECK(l.visible.size() == 5);
    CHECK(l.button.right() <= tall.right());
    // Groups that span tiers get a line per tier.
    RecipeDb mixed;
    REQUIRE(RecipeDb::parse("recipe ingot\n  needs ore\nrecipe log\n  needs ore\n", mixed, errors));
    const std::vector<const RecipeDef*> two = mixed.at(Station::Hand, items);
    l = CraftingPanel::layout(canvas, tall, two, items, 0);
    REQUIRE(l.entries.size() == 5);
    CHECK(l.entries[1].tier);
    CHECK(l.entries[1].heading == "Basic");  // the log has no tier
    CHECK(l.entries[3].heading == "Tier 2");
    // A short panel scrolls, and never past the end.
    const engine::UiRect shortPanel{0.0f, 0.0f, 300.0f, 2.0f * (6 + 11 + 30 + 6 + 3 * 17 + 13 + 14 + 6)};
    l = CraftingPanel::layout(canvas, shortPanel, two, items, 0);
    CHECK(l.maxScroll > 0);
    const CraftingPanel::Layout end = CraftingPanel::layout(canvas, shortPanel, two, items, 99);
    CHECK(end.visible.back().entry == static_cast<int>(end.entries.size()) - 1);
}

TEST_CASE("start options: the command line, old options and new") {
    const auto parse = [](std::vector<const char*> args, RpgOptions& options, engine::AppConfig& config) {
        args.insert(args.begin(), "rpglite");
        std::vector<char*> argv;
        for (const char* a : args) argv.push_back(const_cast<char*>(a));
        return parseStartOptions(static_cast<int>(argv.size()), argv.data(), config, options);
    };
    RpgOptions o;
    engine::AppConfig c;
    REQUIRE(parse({"--seed", "42", "--spawn", "30,10", "--ui", "crafting:anvil:iron_sword", "--spawn-at", "smithy",
                   "--give", "log:3,stone", "--place", "workbench,campfire", "--eat", "--screenshot", "x.png"},
                  o, c));
    CHECK(o.seed == 42);
    REQUIRE(o.spawn);
    CHECK(o.spawn->x == 30.0f);
    CHECK(o.window == StartWindow::Crafting);
    CHECK(o.craftingStation == "anvil");
    CHECK(o.craftingRecipe == "iron_sword");
    CHECK(o.spawnAt == SettlementKind::Town);
    CHECK(o.spawnAtSmithy);
    CHECK(o.give == "log:3,stone");
    CHECK(o.place == "workbench,campfire");
    CHECK(o.eat);
    CHECK(c.quitAfterFrames == 60);  // a screenshot quits after 60 frames by default
    RpgOptions hand;
    REQUIRE(parse({"--ui", "crafting"}, hand, c));
    CHECK(hand.window == StartWindow::Crafting);
    CHECK(hand.craftingStation.empty());
    RpgOptions bad;
    CHECK_FALSE(parse({"--ui", "cooking"}, bad, c));
    CHECK_FALSE(parse({"--spawn-at", "castle"}, bad, c));
    CHECK_FALSE(parse({"--frobnicate"}, bad, c));
}
