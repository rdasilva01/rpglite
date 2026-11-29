#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "game/items/inventory.h"

namespace rpg {

class ItemDb;

struct LootEntry {
    std::string item;
    int weight = 1;  // relative chance among a table's weighted entries
    int minCount = 1;
    int maxCount = 1;
};

// What a container (a chest) starts with: every `always` entry, then `rolls` picks
// (between minRolls and maxRolls) among the weighted entries.
struct LootTable {
    std::string name;
    int minRolls = 1;
    int maxRolls = 1;
    std::vector<LootEntry> always;
    std::vector<LootEntry> weighted;
};

// Every loot table, from data/loot.txt (format documented in that file's header).
class LootTables {
public:
    // Each bad line adds one "line N: ..." message to `errors`; false if there were any.
    static bool parse(std::string_view text, LootTables& out, std::vector<std::string>& errors);
    // Adds an error for every entry naming an item the database doesn't have.
    bool validate(const ItemDb& db, std::vector<std::string>& errors) const;

    const LootTable* find(std::string_view name) const;
    std::size_t size() const { return tables_.size(); }
    void add(LootTable table) { tables_.push_back(std::move(table)); }

private:
    std::vector<LootTable> tables_;
    std::vector<int> lines_;  // where each table starts, for validate()'s messages
};

// The stacks a table gives, as a pure function of (table, seed): the same seed always
// gives the same loot. Seed it from the world seed and the container's id. Stacks of
// the same item are merged; nothing is split by max stack yet (Container::add does that).
std::vector<ItemStack> rollLoot(const LootTable& table, std::uint32_t seed);

// Puts stacks into a container's empty slots, scattered at random (deterministic in
// `seed`) the way a looted chest looks. Splits stacks larger than the item's max stack.
// Returns how many items didn't fit.
int scatterInto(Container& container, const std::vector<ItemStack>& stacks, const ItemDb& db, std::uint32_t seed);

}  // namespace rpg
