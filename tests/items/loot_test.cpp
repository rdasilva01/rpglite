#include <doctest/doctest.h>

#include <optional>
#include <set>
#include <string>
#include <vector>

#include "engine/core/file.h"
#include "game/items/items.h"
#include "game/items/loot.h"

using namespace rpg;

namespace {

ItemDb testDb() {
    ItemDb db;
    for (const auto& [id, stack] : std::vector<std::pair<const char*, int>>{{"coin", 99}, {"apple", 5}, {"sword", 1}}) {
        ItemDef def;
        def.id = id;
        def.maxStack = stack;
        db.add(def);
    }
    return db;
}

LootTables parseOk(const char* text) {
    LootTables tables;
    std::vector<std::string> errors;
    const bool ok = LootTables::parse(text, tables, errors);
    for (const std::string& e : errors) INFO(e);
    REQUIRE(ok);
    return tables;
}

}  // namespace

TEST_CASE("loot: parses tables, rolls, always and weighted entries") {
    const LootTables tables = parseOk(R"(
# comment
loot chest
  rolls 2-4
  always sword
  always coin 3-5
  apple 3 1-2   # weighted
  coin 1
loot empty
)");
    REQUIRE(tables.size() == 2);
    const LootTable* chest = tables.find("chest");
    REQUIRE(chest != nullptr);
    CHECK(chest->minRolls == 2);
    CHECK(chest->maxRolls == 4);
    REQUIRE(chest->always.size() == 2);
    CHECK(chest->always[1].item == "coin");
    CHECK(chest->always[1].minCount == 3);
    CHECK(chest->always[1].maxCount == 5);
    REQUIRE(chest->weighted.size() == 2);
    CHECK(chest->weighted[0].weight == 3);
    CHECK(chest->weighted[1].minCount == 1);
    CHECK(tables.find("nope") == nullptr);
    std::vector<std::string> errors;
    CHECK(tables.validate(testDb(), errors));
}

TEST_CASE("loot: errors name the line, and validate finds unknown items") {
    LootTables tables;
    std::vector<std::string> errors;
    CHECK_FALSE(LootTables::parse("apple 1\nloot a\n  rolls x\n  apple 0\n  always\nloot a\n", tables, errors));
    REQUIRE(errors.size() == 5);
    CHECK(errors[0].rfind("line 1:", 0) == 0);
    CHECK(errors[1].rfind("line 3:", 0) == 0);
    CHECK(errors[2].rfind("line 4:", 0) == 0);
    CHECK(errors[3].rfind("line 5:", 0) == 0);
    CHECK(errors[4].rfind("line 6:", 0) == 0);

    const LootTables unknown = parseOk("loot t\n  gem 1\n");
    std::vector<std::string> validation;
    CHECK_FALSE(unknown.validate(testDb(), validation));
    CHECK(validation.size() == 1);
}

TEST_CASE("loot: rolls are deterministic, in range, and vary with the seed") {
    const LootTables tables = parseOk("loot t\n  rolls 1-3\n  always sword\n  apple 1 1-2\n  coin 1 5-9\n");
    const LootTable& table = *tables.find("t");
    std::set<int> totals;
    for (std::uint32_t seed = 0; seed < 200; ++seed) {
        const std::vector<ItemStack> a = rollLoot(table, seed);
        const std::vector<ItemStack> b = rollLoot(table, seed);
        REQUIRE(a.size() == b.size());
        int total = 0;
        bool sword = false;
        for (std::size_t i = 0; i < a.size(); ++i) {
            REQUIRE(a[i].item == b[i].item);
            REQUIRE(a[i].count == b[i].count);
            for (std::size_t j = i + 1; j < a.size(); ++j) REQUIRE(a[i].item != a[j].item);  // merged
            sword = sword || (a[i].item == "sword" && a[i].count == 1);
            if (a[i].item == "apple") CHECK(a[i].count <= 3 * 2);
            if (a[i].item == "coin") CHECK(a[i].count >= 5);
            total += a[i].count;
        }
        CHECK(sword);
        totals.insert(total);
    }
    CHECK(totals.size() > 5);  // different seeds, different loot
}

TEST_CASE("loot: scatterInto spreads stacks over empty slots, split by max stack") {
    const ItemDb db = testDb();
    const std::vector<ItemStack> stacks{{"apple", 12}, {"sword", 2}, {"coin", 7}};
    Container a(10), b(10);
    CHECK(scatterInto(a, stacks, db, 42) == 0);
    CHECK(scatterInto(b, stacks, db, 42) == 0);
    int used = 0;
    for (int i = 0; i < a.size(); ++i) {
        CHECK(a[i].item == b[i].item);  // deterministic
        CHECK(a[i].count == b[i].count);
        if (!a[i].empty()) {
            ++used;
            CHECK(a[i].count <= db.maxStack(a[i].item));
        }
    }
    CHECK(used == 3 + 2 + 1);  // apples 5+5+2, two swords, one coin stack
    CHECK(a.count("apple") == 12);

    Container small(2);
    CHECK(scatterInto(small, stacks, db, 1) == 12 + 2 + 7 - 10);  // two apple stacks fit
}

TEST_CASE("loot: data/loot.txt parses and names only items from data/items.txt") {
    const std::optional<std::string> itemsText = engine::readTextFile(RPGLITE_ASSET_DIR "/data/items.txt");
    const std::optional<std::string> lootText = engine::readTextFile(RPGLITE_ASSET_DIR "/data/loot.txt");
    REQUIRE(itemsText);
    REQUIRE(lootText);
    ItemDb db;
    LootTables loot;
    std::vector<std::string> errors;
    REQUIRE(ItemDb::parse(*itemsText, db, errors));
    CHECK(LootTables::parse(*lootText, loot, errors));
    CHECK(loot.validate(db, errors));
    for (const std::string& e : errors) INFO(e);
    CHECK(errors.empty());
    for (const char* table : {"starter_chest", "treasure_chest", "player_start", "hut_chest", "village_chest", "town_chest"}) {
        CHECK_MESSAGE(loot.find(table) != nullptr, table);
    }
}
