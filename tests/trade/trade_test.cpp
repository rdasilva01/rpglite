#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "engine/core/file.h"
#include "game/character/character_db.h"
#include "game/crafting/recipes.h"
#include "game/items/items.h"
#include "game/npc/dialogue.h"
#include "game/npc/residents.h"
#include "game/skills/skills.h"
#include "game/trade/shops.h"
#include "game/trade/trade.h"
#include "game/trade/trading.h"
#include "game/trade/values.h"
#include "game/world/settlements.h"

using namespace rpg;

namespace {

std::string fileText(const char* path) {
    const std::optional<std::string> text = engine::readTextFile(path);
    REQUIRE_MESSAGE(text.has_value(), path);
    return *text;
}

// The real data, parsed once.
struct Data {
    ItemDb items;
    SkillDb skills;
    RecipeDb recipes;
    ShopDb shops;
    CharacterDb characters;
    DialogueDb dialogue;
    ItemValues values;
};

const Data& data() {
    static const Data parsed = [] {
        Data d;
        std::vector<std::string> errors;
        ItemDb::parse(fileText(RPGLITE_ASSET_DIR "/data/items.txt"), d.items, errors);
        SkillDb::parse(fileText(RPGLITE_ASSET_DIR "/data/skills.txt"), d.skills, errors);
        RecipeDb::parse(fileText(RPGLITE_ASSET_DIR "/data/recipes.txt"), d.recipes, errors);
        ShopDb::parse(fileText(RPGLITE_ASSET_DIR "/data/shops.txt"), d.shops, errors);
        CharacterDb::parse(fileText(RPGLITE_ASSET_DIR "/data/characters.txt"), d.characters, errors);
        DialogueDb::parse(fileText(RPGLITE_ASSET_DIR "/data/dialogue.txt"), d.dialogue, errors);
        d.values = ItemValues::compute(d.items, d.recipes, d.shops.valueRules());
        return d;
    }();
    return parsed;
}

ItemDef item(std::string id, float value = 0.0f, int stack = 64) {
    ItemDef def;
    def.id = std::move(id);
    def.name = def.id;
    def.value = value;
    def.maxStack = stack;
    return def;
}

// A shop with simple numbers for the desk tests.
ShopDef testShop() {
    ShopDef shop;
    shop.id = "test";
    shop.name = "Test";
    shop.markup = 1.5f;
    shop.pays = 0.5f;
    shop.purse = {10, 20, 30};
    shop.buys = {*ItemSelector::parse("sword"), *ItemSelector::parse("stick")};
    return shop;
}

ItemDb testItems() {
    ItemDb db;
    db.add(item("sword", 20.0f, 1));
    db.add(item("stick", 0.5f));
    db.add(item("apple", 2.0f, 32));
    db.add(item("coin", 1.0f, 999));
    return db;
}

}  // namespace

TEST_CASE("trade values: data parses, every item is worth something, and crafting pays") {
    const Data& d = data();
    REQUIRE(d.items.size() > 0);
    REQUIRE(!d.recipes.empty());
    REQUIRE(!d.shops.empty());
    std::vector<std::string> errors;
    CHECK(d.shops.validate(d.items, errors));
    for (const std::string& e : errors) MESSAGE(e);

    for (const ItemDef& item : d.items.items()) {
        CHECK_MESSAGE(d.values.of(item.id) > 0.0f, item.id);
        // Its own value wins; otherwise a recipe makes it.
        if (item.value > 0.0f) {
            CHECK(d.values.of(item.id) == item.value);
            CHECK_FALSE(d.values.derived(item.id));
        }
    }
    // Every recipe is worth making: what one craft makes is worth more than what it takes,
    // and sells for at least as much at any trader's share.
    for (const RecipeDef& r : d.recipes.recipes()) {
        float inputs = 0.0f;
        for (const ItemStack& in : r.inputs) inputs += d.values.of(in.item) * static_cast<float>(in.count);
        const float out = d.values.of(r.output.item) * static_cast<float>(r.output.count);
        CHECK_MESSAGE(out > inputs, r.id);
        for (const ShopDef& shop : d.shops.shops()) {
            int sellIn = 0;
            for (const ItemStack& in : r.inputs) {
                sellIn += static_cast<int>(std::floor(d.values.of(in.item) * static_cast<float>(in.count) * shop.pays + 1e-4f));
            }
            const int sellOut = static_cast<int>(std::floor(out * shop.pays + 1e-4f));
            CHECK_MESSAGE(sellOut >= sellIn, r.id << " at " << shop.id);
        }
    }
    // The rough scale: a log is a coin, ores and ingots climb by tier, swords a lot more.
    CHECK(d.values.of("log") == 1.0f);
    const char* tiers[] = {"copper", "iron", "silver", "gold", "moonsteel"};
    float lastIngot = 0.0f, lastSword = 0.0f;
    for (const char* t : tiers) {
        const float ingot = d.values.of(std::string(t) + "_ingot");
        const float sword = d.values.of(std::string(t) + "_sword");
        CHECK(ingot > lastIngot * 1.5f);
        CHECK(sword > lastSword * 1.5f);
        CHECK(sword > ingot * 3.0f);
        lastIngot = ingot;
        lastSword = sword;
    }
    CHECK(d.values.of("copper_ingot") == doctest::Approx(7.0).epsilon(0.15));
    CHECK(d.values.of("copper_sword") == doctest::Approx(30.0).epsilon(0.2));
    CHECK(d.values.of("moonsteel_sword") == doctest::Approx(400.0).epsilon(0.2));
    CHECK(d.values.of("cooked_meat") > d.values.of("raw_meat"));
    CHECK(d.values.of("hearty_stew") < 20.0f);
}

TEST_CASE("trade values: own values, recipes shared by count, the cheapest recipe, loops") {
    ItemDb items;
    items.add(item("ore", 2.0f));
    items.add(item("log", 1.0f));
    items.add(item("ingot"));
    items.add(item("nail"));
    items.add(item("set", 50.0f));  // its own value, though a recipe makes it
    items.add(item("loop_a"));
    items.add(item("loop_b"));
    items.add(item("nothing"));
    RecipeDb recipes;
    std::vector<std::string> errors;
    REQUIRE(RecipeDb::parse(R"(
recipe ingot
  needs ore 2
  needs log
  skill smithing 10
recipe ingot_cheap
  makes ingot
  needs ore
  skill smithing 1
recipe nail
  makes nail 4
  needs ingot
recipe set
  needs nail 2
recipe loop_a
  needs loop_b
recipe loop_b
  needs loop_a
  needs log
)",
                            recipes, errors));
    const ValueRules rules{1.5f, 1.0f, 0.5f};
    const ItemValues v = ItemValues::compute(items, recipes, rules);
    CHECK(v.of("ore") == 2.0f);
    // The cheaper of the two ingot recipes: 2 x 1.5 + 1 + 0.5 x 1 = 4.5 (the other: 7.5 + 1 + 5).
    CHECK(v.of("ingot") == doctest::Approx(4.5));
    CHECK(v.derived("ingot"));
    // Four nails from one ingot (no skill: no level premium): (4.5 x 1.5 + 1) / 4.
    CHECK(v.of("nail") == doctest::Approx((4.5 * 1.5 + 1.0) / 4.0));
    CHECK(v.of("set") == 50.0f);
    CHECK_FALSE(v.derived("set"));
    CHECK(v.of("nothing") == 0.0f);
    CHECK(v.of("unknown") == 0.0f);
    // A loop doesn't hang: the side worked out first gets its labor's worth.
    CHECK(v.of("loop_a") + v.of("loop_b") > 0.0f);
}

TEST_CASE("shops: the parser reads every key and reports bad lines") {
    ShopDb db;
    std::vector<std::string> errors;
    REQUIRE(ShopDb::parse(R"(
values craft=1.4 labor=1 level=0.1
shop smith
  name Smithy
  goods tools and blades
  runs shop stall:2,3 hut:hermit
  weight 2
  markup 1.4
  pays 0.6
  purse village=50 town=300
  tiers village=2 town=4
  sells copper_ingot 2-5
  sells weapon:sword 1 40% town
  buys category:material tool:pickaxe weapon:axe iron_ore
)",
                          db, errors));
    CHECK(errors.empty());
    CHECK(db.valueRules().craft == doctest::Approx(1.4f));
    CHECK(db.valueRules().labor == doctest::Approx(1.0f));
    const ShopDef* smith = db.find("smith");
    REQUIRE(smith);
    CHECK(smith->name == "Smithy");
    CHECK(smith->goods == "tools and blades");
    CHECK(smith->weight == 2.0f);
    CHECK(smith->markup == doctest::Approx(1.4f));
    CHECK(smith->pays == doctest::Approx(0.6f));
    CHECK(smith->purseAt(SettlementKind::Hut) == 20);  // the default stays
    CHECK(smith->purseAt(SettlementKind::Town) == 300);
    CHECK(smith->tierAt(SettlementKind::Village) == 2);
    REQUIRE(smith->sells.size() == 2);
    CHECK(smith->sells[0].min == 2);
    CHECK(smith->sells[0].max == 5);
    CHECK(smith->sells[0].where == 0b111);
    CHECK(smith->sells[1].chance == doctest::Approx(0.4f));
    CHECK(smith->sells[1].where == 0b100);
    CHECK(smith->sells[1].what.kind == ItemSelector::Kind::Weapon);
    CHECK(smith->runsAt("shop"));
    CHECK(smith->runsAt("stall:3"));
    CHECK_FALSE(smith->runsAt("stall:0"));
    CHECK(smith->runsAt("hut:hermit"));
    CHECK_FALSE(smith->runsAt("hut:woodcutter"));
    CHECK_FALSE(smith->runsAt("tavern"));

    ItemDef ore = item("iron_ore", 4.0f);
    ore.category = ItemCategory::Material;
    ItemDef pick = item("copper_pickaxe");
    pick.category = ItemCategory::Tool;
    pick.tool = "pickaxe";
    ItemDef sword = item("copper_sword");
    sword.category = ItemCategory::Weapon;
    sword.weapon = WeaponClass::Sword;
    CHECK(smith->buysItem(ore));
    CHECK(smith->buysItem(pick));
    CHECK_FALSE(smith->buysItem(sword));

    // Bad lines, one message each.
    errors.clear();
    ShopDb bad;
    CHECK_FALSE(ShopDb::parse(R"(
name Nobody
shop a
  runs moon
  markup -1
  purse city=4
  sells sword
  sells sword many
  sells category:junk 1
  buys
  colour red
shop b
  runs shop
  markup 1
  pays 1
shop a
values craft=x
)",
                              bad, errors));
    CHECK(errors.size() == 13);
    // Shops are checked against the items.
    ShopDb unknown;
    errors.clear();
    REQUIRE(ShopDb::parse("shop x\n  runs shop\n  sells no_such_item 1\n  buys weapon:staff\n", unknown, errors));
    CHECK_FALSE(unknown.validate(testItems(), errors));
    CHECK(errors.size() == 2);
}

TEST_CASE("shops: posts match patterns; a post's shop is a weighted pick") {
    CHECK(knownPost("stall"));
    CHECK(knownPost("stall:0,1"));
    CHECK(knownPost("hut:hermit"));
    CHECK_FALSE(knownPost("stall:"));
    CHECK_FALSE(knownPost("castle"));
    CHECK(postMatches("stall", "stall:2"));
    CHECK(postMatches("stall:0,2", "stall:2"));
    CHECK_FALSE(postMatches("stall:0,1", "stall:2"));
    CHECK_FALSE(postMatches("shop", "stall:2"));
    CHECK_FALSE(postMatches("hut:hermit", "hut"));

    ShopDb db;
    std::vector<std::string> errors;
    REQUIRE(ShopDb::parse("shop a\n  runs shop\n  weight 3\nshop b\n  runs shop tavern\n", db, errors));
    CHECK(db.pick("shop", 0.0f)->id == "a");
    CHECK(db.pick("shop", 0.74f)->id == "a");
    CHECK(db.pick("shop", 0.76f)->id == "b");
    CHECK(db.pick("shop", 1.0f)->id == "b");
    CHECK(db.pick("tavern", 0.1f)->id == "b");
    CHECK(db.pick("village", 0.5f) == nullptr);
}

TEST_CASE("traders: who trades is pure, leaves residents alone, and covers vendors, innkeepers and villages") {
    const Data& d = data();
    std::set<std::string> stallKinds;
    int towns = 0, villages = 0, huts = 0, mixedTowns = 0;
    for (const std::uint32_t seed : {1337u, 42u, 7u}) {
        for (const SettlementPtr& s : settlementsNear(seed, 0.0f, 0.0f, 2500.0f)) {
            const std::vector<Resident> residents = residentsOf(seed, *s, d.characters);
            std::vector<const Resident*> pointers;
            for (const Resident& r : residents) pointers.push_back(&r);
            const std::vector<Trader> traders = tradersOf(seed, *s, pointers, d.shops);
            // Pure, and independent of the residents' order.
            std::vector<const Resident*> reversed(pointers.rbegin(), pointers.rend());
            const std::vector<Trader> again = tradersOf(seed, *s, reversed, d.shops);
            REQUIRE(traders.size() == again.size());
            std::map<std::uint64_t, std::string> byId, byIdAgain;
            for (const Trader& t : traders) byId[t.resident] = t.shop->id;
            for (const Trader& t : again) byIdAgain[t.resident] = t.shop->id;
            CHECK(byId == byIdAgain);
            // The residents are as residentsOf makes them, every time.
            const std::vector<Resident> twice = residentsOf(seed, *s, d.characters);
            REQUIRE(twice.size() == residents.size());
            for (std::size_t i = 0; i < residents.size(); ++i) {
                CHECK(twice[i].id == residents[i].id);
                CHECK(twice[i].name == residents[i].name);
                CHECK(twice[i].role == residents[i].role);
            }
            for (const Trader& t : traders) {
                REQUIRE(t.shop);
                CHECK(t.shop->runsAt(t.post));
                CHECK(std::any_of(residents.begin(), residents.end(), [&](const Resident& r) { return r.id == t.resident; }));
            }
            switch (s->kind) {
                case SettlementKind::Town: {
                    ++towns;
                    std::set<std::string> kinds;
                    for (const Resident& r : residents) {
                        if (r.role != "vendor" && r.role != "innkeeper") continue;
                        CHECK_MESSAGE(byId.contains(r.id), r.name << " (" << r.role << ") in " << s->name);
                        if (r.stall >= 0 && byId.contains(r.id)) {
                            kinds.insert(byId[r.id]);
                            stallKinds.insert(byId[r.id]);
                        }
                        if (r.role == "innkeeper") CHECK(byId[r.id] == "tavern");
                    }
                    if (kinds.size() >= 2) ++mixedTowns;
                    break;
                }
                case SettlementKind::Village: {
                    ++villages;
                    const auto count = std::count_if(traders.begin(), traders.end(), [](const Trader& t) { return t.post == "village"; });
                    CHECK(count == 1);
                    break;
                }
                case SettlementKind::Hut:
                    ++huts;
                    CHECK(traders.size() <= 1);
                    break;
            }
        }
    }
    CHECK(towns > 0);
    CHECK(villages > 0);
    CHECK(huts > 0);
    CHECK(mixedTowns > 0);          // a town's stalls sell different things
    CHECK(stallKinds.size() >= 4);  // and across towns, many kinds
}

TEST_CASE("trade stock: a pure function of (seed, trader, day), within the tiers of where it is") {
    const Data& d = data();
    const ShopDef* smith = d.shops.find("smith");
    REQUIRE(smith);
    const std::vector<ItemStack> a = dailyStock(*smith, SettlementKind::Town, d.items, d.values, 1337, 0xabcdef, 10);
    const std::vector<ItemStack> b = dailyStock(*smith, SettlementKind::Town, d.items, d.values, 1337, 0xabcdef, 10);
    REQUIRE(a.size() == b.size());
    for (std::size_t i = 0; i < a.size(); ++i) {
        CHECK(a[i].item == b[i].item);
        CHECK(a[i].count == b[i].count);
    }
    CHECK_FALSE(a.empty());
    // Other days (and other traders) stock differently, sometime.
    bool differs = false;
    for (std::int64_t day = 11; day < 20 && !differs; ++day) {
        const std::vector<ItemStack> c = dailyStock(*smith, SettlementKind::Town, d.items, d.values, 1337, 0xabcdef, day);
        differs = c.size() != a.size();
        for (std::size_t i = 0; i < c.size() && !differs; ++i) differs = c[i].item != a[i].item || c[i].count != a[i].count;
    }
    CHECK(differs);
    // Towns get higher tiers than villages; nothing past the tier limit, nothing worthless.
    for (std::int64_t day = 0; day < 30; ++day) {
        for (const SettlementKind where : {SettlementKind::Village, SettlementKind::Town}) {
            for (const ItemStack& s : dailyStock(*smith, where, d.items, d.values, 7, 99, day)) {
                const ItemDef* def = d.items.find(s.item);
                REQUIRE(def);
                CHECK(def->tier <= smith->tierAt(where));
                CHECK(d.values.of(s.item) > 0.0f);
                CHECK(s.count > 0);
            }
        }
    }
    // A line for towns only stays out of villages.
    const ShopDef* general = d.shops.find("general");
    REQUIRE(general);
    for (std::int64_t day = 0; day < 30; ++day) {
        for (const ItemStack& s : dailyStock(*general, SettlementKind::Village, d.items, d.values, 7, 5, day)) {
            CHECK(s.item != "copper_pickaxe");
        }
    }
    // Every shop has something to sell on most days.
    for (const ShopDef& shop : d.shops.shops()) {
        for (const SettlementKind where : {SettlementKind::Hut, SettlementKind::Village, SettlementKind::Town}) {
            const bool runsThere = std::any_of(shop.runs.begin(), shop.runs.end(), [&](const std::string& post) {
                const bool hut = post.starts_with("hut"), village = post == "village" || post == "farm";
                return where == SettlementKind::Hut ? hut : (where == SettlementKind::Village ? village : !hut && !village);
            });
            if (!runsThere) continue;
            int stocked = 0;
            for (std::int64_t day = 0; day < 10; ++day) stocked += dailyStock(shop, where, d.items, d.values, 1, 2, day).empty() ? 0 : 1;
            CHECK_MESSAGE(stocked >= 8, shop.id);
        }
    }
}

TEST_CASE("trade days start at dawn") {
    CHECK(tradeDay(6.0) == 0);
    CHECK(tradeDay(29.9) == 0);
    CHECK(tradeDay(30.0) == 1);
    CHECK(tradeDay(5.9) == -1);
    CHECK(tradeDay(10.0 + 24.0 * 5) == 5);
}

TEST_CASE("trade desk: buying pays from the wallet, takes from the stock, and stops at what runs out") {
    const ItemDb items = testItems();
    const ShopDef shop = testShop();
    RecipeDb recipes;
    const ItemValues values = ItemValues::compute(items, recipes, {});
    VendorState state;
    TradeDesk desk(shop, SettlementKind::Town, items, values, {{"apple", 4}, {"sword", 1}}, state);
    CHECK(desk.buyPrice("apple") == 3);   // 2 x 1.5
    CHECK(desk.buyPrice("sword") == 30);
    CHECK(desk.buyPrice("stick") == 1);   // never below a coin
    CHECK(desk.purse() == 30);

    Container bag(4);
    int wallet = 10;
    TradeResult r = desk.buy("apple", 5, wallet, bag);  // 4 in stock, 3 affordable
    CHECK(r.ok());
    CHECK(r.count == 3);
    CHECK(r.coins == 9);
    CHECK(r.block == TradeBlock::NoCoins);
    CHECK(wallet == 1);
    CHECK(bag.count("apple") == 3);
    CHECK(desk.stockOf("apple") == 1);
    CHECK(desk.purse() == 39);  // what the player paid fills the purse
    CHECK(state.bought.at("apple") == 3);

    r = desk.buy("sword", 1, wallet, bag);
    CHECK_FALSE(r.ok());
    CHECK(r.block == TradeBlock::NoCoins);
    wallet = 100;
    r = desk.buy("sword", 1, wallet, bag);
    CHECK(r.count == 1);
    CHECK(wallet == 70);
    r = desk.buy("sword", 1, wallet, bag);
    CHECK(r.block == TradeBlock::SoldOut);
    CHECK(desk.stockOf("sword") == 0);
    // The stock lists what's left only.
    const std::vector<ItemStack> left = desk.stock();
    REQUIRE(left.size() == 1);
    CHECK(left[0].item == "apple");
    // A full inventory.
    Container full(1);
    full[0] = {"stick", 64};
    r = desk.buy("apple", 1, wallet, full);
    CHECK(r.block == TradeBlock::NoRoom);
    CHECK(wallet == 70);
}

TEST_CASE("trade desk: selling fetches coins from the purse, cheap things go in lots, the trader sells them on") {
    const ItemDb items = testItems();
    const ShopDef shop = testShop();
    RecipeDb recipes;
    const ItemValues values = ItemValues::compute(items, recipes, {});
    VendorState state;
    TradeDesk desk(shop, SettlementKind::Village, items, values, {}, state);  // purse 20
    CHECK(desk.sellRate("sword") == doctest::Approx(10.0f));
    CHECK(desk.sellLot("sword") == 1);
    CHECK(desk.sellLot("stick") == 4);  // 0.25 a stick: four make a coin
    CHECK(desk.sellTotal("stick", 10) == 2);
    CHECK_FALSE(desk.buys("apple"));
    CHECK_FALSE(desk.buys("coin"));

    int wallet = 0;
    ItemStack apples{"apple", 5};
    TradeResult r = desk.sell(apples, false, wallet);
    CHECK(r.block == TradeBlock::WontBuy);
    CHECK(apples.count == 5);

    ItemStack sticks{"stick", 3};
    r = desk.sell(sticks, false, wallet);
    CHECK(r.block == TradeBlock::TooFew);
    sticks.count = 10;
    r = desk.sell(sticks, false, wallet);  // one lot
    CHECK(r.count == 4);
    CHECK(r.coins == 1);
    CHECK(sticks.count == 6);
    r = desk.sell(sticks, true, wallet);  // the stack, in whole lots: 4 of the 6
    CHECK(r.count == 4);
    CHECK(r.coins == 1);
    CHECK(sticks.count == 2);
    CHECK(wallet == 2);
    CHECK(desk.purse() == 18);

    // Two swords at 10 each against a purse of 18: one goes, then it can't afford more.
    Container bag(2);
    bag[0] = {"sword", 1};
    bag[1] = {"sword", 1};
    r = desk.sell(bag[0], false, wallet);
    CHECK(r.coins == 10);
    CHECK(bag[0].empty());
    r = desk.sell(bag[1], false, wallet);
    CHECK(r.block == TradeBlock::Broke);
    CHECK(bag[1].count == 1);
    CHECK(wallet == 12);
    CHECK(desk.purse() == 8);
    // What the player sold is for sale now, at the trader's price; buying it back costs more.
    CHECK(desk.stockOf("sword") == 1);
    CHECK(desk.stockOf("stick") == 8);
    REQUIRE(desk.stock().size() == 2);
    CHECK(desk.buyPrice("sword") > 10);
    wallet = 100;
    Container back(2);
    r = desk.buy("sword", 1, wallet, back);
    CHECK(r.ok());
    CHECK(desk.stockOf("sword") == 0);
    CHECK(desk.purse() == 38);
    // A stack bigger than the purse sells as much as it covers.
    VendorState fresh;
    TradeDesk poor(shop, SettlementKind::Hut, items, values, {}, fresh);  // purse 10
    ItemStack many{"stick", 64};
    wallet = 0;
    r = poor.sell(many, true, wallet);
    CHECK(r.block == TradeBlock::Broke);
    CHECK(r.coins == 10);
    CHECK(r.count == 40);
    CHECK(many.count == 24);
    CHECK(poor.purse() == 0);
    r = poor.sell(many, true, wallet);
    CHECK(r.block == TradeBlock::Broke);
    CHECK_FALSE(r.ok());
}

TEST_CASE("trade desk: nothing bought and sold back ever pays, at every shop and item") {
    const Data& d = data();
    for (const ShopDef& shop : d.shops.shops()) {
        VendorState state;
        TradeDesk desk(shop, SettlementKind::Town, d.items, d.values, {}, state);
        for (const ItemDef& item : d.items.items()) {
            if (!desk.buys(item.id)) continue;
            const int lot = desk.sellLot(item.id);
            CHECK_MESSAGE(desk.sellTotal(item.id, lot) <= desk.buyPrice(item.id) * lot, shop.id << " " << item.id);
        }
    }
}

TEST_CASE("trading: the wallet is clamped, and a save keeps only today's changes") {
    Trading trading;
    CHECK(trading.addCoins(50) == 50);
    CHECK(trading.addCoins(-80) == -50);
    CHECK(trading.coins() == 0);
    CHECK(trading.addCoins(kMaxCoins + 5) == kMaxCoins);
    TradeState s;
    s.coins = 123;
    VendorState today;
    today.day = tradeDay(30.5);
    today.coins = -12;
    today.sold["iron_sword"] = 1;
    VendorState yesterday;
    yesterday.day = today.day - 1;
    yesterday.bought["apple"] = 3;
    VendorState untouched;
    untouched.day = today.day;
    s.vendors[1] = today;
    s.vendors[2] = yesterday;
    s.vendors[3] = untouched;
    trading.restore(s);
    CHECK(trading.coins() == 123);
    const TradeState saved = trading.state(30.5);
    CHECK(saved.coins == 123);
    REQUIRE(saved.vendors.size() == 1);
    CHECK(saved.vendors.at(1).coins == -12);
    CHECK(saved.vendors.at(1).sold.at("iron_sword") == 1);
    // The next morning, nothing of today's.
    CHECK(trading.state(30.5 + 24.0).vendors.empty());
}

TEST_CASE("trade dialogue: traders have lines with their goods, and react to trades") {
    const Data& d = data();
    const DialogueVars vars{"Mara", "Oakton", "town", "Vendor", "pots and pans"};
    for (const char* role : {"trade_buy", "trade_sell", "trade_short", "trade_broke", "trade_refuse"}) {
        const RoleLines* lines = d.dialogue.role(role);
        REQUIRE_MESSAGE(lines, role);
        CHECK(lines->lines.size() >= 2);
        const std::string a = d.dialogue.pick(role, 1, vars);
        CHECK_FALSE(a.empty());
        CHECK(a.find('{') == std::string::npos);
        CHECK(a == d.dialogue.pick(role, 1, vars));  // pure
    }
    CHECK(d.dialogue.pick("no_such_role", 1, vars).empty());
    // Vendors talk about what they sell.
    const RoleLines* vendor = d.dialogue.role("vendor");
    REQUIRE(vendor);
    CHECK(std::count_if(vendor->lines.begin(), vendor->lines.end(),
                        [](const std::string& l) { return l.find("{goods}") != std::string::npos; }) >= 2);
    // Every shop names its goods.
    for (const ShopDef& shop : d.shops.shops()) CHECK_MESSAGE(!shop.goods.empty(), shop.id);
}

// For tuning: rpglite_tests -tc="trade: dump" --no-skip lists every item's value (its own,
// or from its recipe), then a day's stock of every shop with its prices.
TEST_CASE("trade: dump" * doctest::skip()) {
    const Data& d = data();
    std::printf("%-20s %8s  %s\n", "item", "value", "from");
    for (const ItemDef& item : d.items.items()) {
        std::printf("%-20s %8.2f  %s\n", item.id.c_str(), static_cast<double>(d.values.of(item.id)),
                    d.values.derived(item.id) ? "recipe" : "own");
    }
    for (const ShopDef& shop : d.shops.shops()) {
        VendorState state;
        const std::string& post = shop.runs.front();
        const SettlementKind where = post.starts_with("hut")                    ? SettlementKind::Hut
                                     : post == "village" || post == "farm" ? SettlementKind::Village
                                                                           : SettlementKind::Town;
        TradeDesk desk(shop, where, d.items, d.values, dailyStock(shop, where, d.items, d.values, 1337, 7, 3), state);
        std::printf("\n%s (%s, purse %d):", shop.id.c_str(), std::string(settlementKindName(where)).c_str(), desk.purse());
        for (const ItemStack& s : desk.stock()) std::printf(" %s x%d @%d", s.item.c_str(), s.count, desk.buyPrice(s.item));
        std::printf("\n");
    }
}

TEST_CASE("trade desk: prices follow quality; the trader sells on what they bought at its quality") {
    const ItemDb items = testItems();  // the default quality table: Fine x1.5, Superior x2.5, Flawed x0.5
    ShopDef shop = testShop();
    shop.purse = {100, 200, 300};
    RecipeDb recipes;
    const ItemValues values = ItemValues::compute(items, recipes, {});
    VendorState state;
    TradeDesk desk(shop, SettlementKind::Town, items, values, {{"sword", 1}}, state);
    CHECK(desk.worth("sword", 0) == doctest::Approx(20.0f));
    CHECK(desk.worth("sword", 2) == doctest::Approx(50.0f));
    CHECK(desk.buyPrice("sword", 0) == 30);
    CHECK(desk.buyPrice("sword", 1) == 45);
    CHECK(desk.buyPrice("sword", -1) == 15);
    CHECK(desk.sellRate("sword", 2) == doctest::Approx(25.0f));

    int wallet = 0;
    Container bag(3);
    bag[0] = {"sword", 1, 2};
    bag[1] = {"sword", 1, -1};
    TradeResult r = desk.sell(bag[0], false, wallet);
    CHECK(r.coins == 25);
    CHECK(r.quality == 2);
    r = desk.sell(bag[1], false, wallet);
    CHECK(r.coins == 5);
    CHECK(wallet == 30);
    // The stock: the day's Common sword, then the two sold, each at its quality.
    const std::vector<ItemStack> stock = desk.stock();
    REQUIRE(stock.size() == 3);
    CHECK(stock[0].quality == 0);
    CHECK(desk.stockOf("sword", 0) == 1);
    CHECK(desk.stockOf("sword", 2) == 1);
    CHECK(desk.stockOf("sword", -1) == 1);
    CHECK(desk.stockOf("sword", 1) == 0);
    // Buying the Superior one back costs more than it fetched, and it comes back Superior.
    wallet = 200;
    r = desk.buy("sword", 1, wallet, bag, 2);
    REQUIRE(r.ok());
    CHECK(r.coins == desk.buyPrice("sword", 2));
    CHECK(r.coins > 25);
    CHECK(bag.count("sword", 2) == 1);
    CHECK(desk.stockOf("sword", 2) == 0);
    r = desk.buy("sword", 1, wallet, bag, 1);  // none of that quality
    CHECK(r.block == TradeBlock::SoldOut);

    // Stock keys.
    CHECK(stockKey("sword", 0) == "sword");
    CHECK(stockKey("sword", -1) == "sword@-1");
    const ItemStack back = stockEntry("sword@3", 2);
    CHECK(back.item == "sword");
    CHECK(back.quality == 3);
    CHECK(back.count == 2);
    CHECK(stockEntry("sword@x", 1).quality == 0);
}

TEST_CASE("master smiths: a town's smith is a Master Smith and sells books of the craft; villages' don't") {
    const Data& d = data();
    const ShopDef* smith = d.shops.find("smith");
    REQUIRE(smith);
    CHECK(smith->nameAt(SettlementKind::Town) == "Master Smith");
    CHECK(smith->nameAt(SettlementKind::Village) == smith->name);
    std::set<std::string> books;
    for (std::int64_t day = 0; day < 40; ++day) {
        for (const ItemStack& s : dailyStock(*smith, SettlementKind::Town, d.items, d.values, 1337, 0x51, day)) {
            const ItemDef* def = d.items.find(s.item);
            REQUIRE(def);
            if (!def->teaches.empty()) books.insert(def->id);
        }
        for (const ItemStack& s : dailyStock(*smith, SettlementKind::Village, d.items, d.values, 1337, 0x51, day)) {
            CHECK(d.items.find(s.item)->teaches.empty());
        }
    }
    // Every book turns up in a town's smithy within a few weeks.
    for (const ItemDef& item : d.items.items()) {
        if (!item.teaches.empty()) CHECK_MESSAGE(books.contains(item.id), item.id);
    }
    // ...and `named` parses (and fails) like the other keys.
    ShopDb db;
    std::vector<std::string> errors;
    CHECK(ShopDb::parse("shop s\n  name Plain\n  named village Fancy Name\n  runs shop\n", db, errors));
    REQUIRE(db.find("s"));
    CHECK(db.find("s")->nameAt(SettlementKind::Village) == "Fancy Name");
    CHECK(db.find("s")->nameAt(SettlementKind::Town) == "Plain");
    errors.clear();
    CHECK_FALSE(ShopDb::parse("shop s\n  named castle Keep\n", db, errors));
}

TEST_CASE("trade desk: a forged piece sold is the very piece the trader sells on, shape and all") {
    const ItemDb items = testItems();
    ShopDef shop = testShop();
    shop.purse = {100, 200, 300};
    RecipeDb recipes;
    const ItemValues values = ItemValues::compute(items, recipes, {});
    VendorState state;
    TradeDesk desk(shop, SettlementKind::Town, items, values, {}, state);

    ForgedShape lumpy;
    lumpy.length = 30;
    lumpy.thick.fill(90);
    lumpy.center.fill(112);
    ForgedShape keen = lumpy;
    keen.thick.fill(60);
    Container bag(4);
    bag[0] = {"sword", 1, 2, lumpy};
    bag[1] = {"sword", 1, 2, keen};
    int wallet = 0;
    CHECK(desk.sell(bag[0], false, wallet).ok());
    CHECK(state.sold.at(stockKey("sword", 2, lumpy)) == 1);
    CHECK(desk.stockOf("sword", 2, lumpy) == 1);
    CHECK(desk.stockOf("sword", 2, keen) == 0);
    CHECK(desk.stockOf("sword", 2) == 0);  // no plain Superior sword either
    const std::vector<ItemStack> stock = desk.stock();
    REQUIRE(stock.size() == 1);
    CHECK(stock[0].shape == lumpy);
    CHECK(stock[0].quality == 2);
    // Buying it back gets that piece; another shape isn't for sale.
    wallet = 1000;
    CHECK_FALSE(desk.buy("sword", 1, wallet, bag, 2, keen).ok());
    const TradeResult back = desk.buy("sword", 1, wallet, bag, 2, lumpy);
    CHECK(back.ok());
    CHECK(bag[0].shape == lumpy);
    CHECK(desk.stock().empty());
    // Keys read back, shape and all; a bad shape reads as none.
    const ItemStack entry = stockEntry(stockKey("sword", 2, lumpy), 3);
    CHECK(entry.item == "sword");
    CHECK(entry.quality == 2);
    CHECK(entry.count == 3);
    CHECK(entry.shape == lumpy);
    CHECK(stockKey("sword", 0, lumpy) != stockKey("sword", 0));
    CHECK(stockEntry("sword@1#nonsense", 1).shape.empty());
    CHECK(stockEntry("sword@1#nonsense", 1).quality == 1);
}
