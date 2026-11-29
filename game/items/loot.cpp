#include "game/items/loot.h"

#include <algorithm>
#include <optional>

#include "engine/core/text.h"
#include "engine/math/hash.h"
#include "game/items/items.h"

namespace rpg {
namespace {

// A short stream of random numbers from one seed (stateless hashes only).
struct Dice {
    std::uint32_t state;
    std::uint32_t next() {
        state = engine::hash32(state + 0x9e3779b9U);
        return state;
    }
    int between(int lo, int hi) {  // inclusive
        return hi <= lo ? lo : lo + static_cast<int>(next() % static_cast<std::uint32_t>(hi - lo + 1));
    }
};

void addMerged(std::vector<ItemStack>& stacks, const std::string& item, int count) {
    if (count <= 0) return;
    for (ItemStack& s : stacks) {
        if (s.item == item) {
            s.count += count;
            return;
        }
    }
    stacks.push_back({item, count});
}

}  // namespace

bool LootTables::parse(std::string_view text, LootTables& out, std::vector<std::string>& errors) {
    out = LootTables{};
    const std::size_t before = errors.size();
    LootTable* current = nullptr;
    engine::forEachLine(text, [&](int line, std::string_view raw) {
        const auto error = [&](const std::string& message) {
            errors.push_back("line " + std::to_string(line) + ": " + message);
        };
        const std::vector<std::string_view> words = engine::splitWords(engine::stripComment(raw));
        if (words.empty()) return;
        if (words[0] == "loot") {
            current = nullptr;
            if (words.size() != 2) return error("expected 'loot <name>'");
            if (out.find(words[1])) return error("loot table '" + std::string(words[1]) + "' is defined twice");
            out.tables_.push_back({std::string(words[1]), 1, 1, {}, {}});
            out.lines_.push_back(line);
            current = &out.tables_.back();
            return;
        }
        if (!current) return error("expected 'loot <name>', got '" + std::string(words[0]) + "'");
        if (words[0] == "rolls") {
            const auto range = words.size() == 2 ? engine::parseRange(words[1]) : std::nullopt;
            if (!range) return error("expected 'rolls <n>' or 'rolls <min>-<max>'");
            current->minRolls = range->first;
            current->maxRolls = range->second;
        } else if (words[0] == "always") {
            const auto range = words.size() == 3 ? engine::parseRange(words[2]) : std::pair<int, int>{1, 1};
            if (words.size() < 2 || words.size() > 3 || !range || range->first < 1) {
                return error("expected 'always <item> [count or min-max]'");
            }
            current->always.push_back({std::string(words[1]), 1, range->first, range->second});
        } else {
            // <item> <weight> [count or min-max]
            const std::optional<int> weight = words.size() >= 2 ? engine::parseInt(words[1]) : std::nullopt;
            const auto range = words.size() == 3 ? engine::parseRange(words[2]) : std::pair<int, int>{1, 1};
            if (words.size() < 2 || words.size() > 3 || !weight || *weight < 1 || !range || range->first < 1) {
                return error("expected '<item> <weight> [count or min-max]', 'always <item> [count]' or 'rolls <n>'");
            }
            current->weighted.push_back({std::string(words[0]), *weight, range->first, range->second});
        }
    });
    return errors.size() == before;
}

bool LootTables::validate(const ItemDb& db, std::vector<std::string>& errors) const {
    const std::size_t before = errors.size();
    for (std::size_t t = 0; t < tables_.size(); ++t) {
        const LootTable& table = tables_[t];
        for (const auto* list : {&table.always, &table.weighted}) {
            for (const LootEntry& entry : *list) {
                if (!db.find(entry.item)) {
                    errors.push_back("line " + std::to_string(t < lines_.size() ? lines_[t] : 0) + ": loot table '" +
                                     table.name + "' names unknown item '" + entry.item + "'");
                }
            }
        }
    }
    return errors.size() == before;
}

const LootTable* LootTables::find(std::string_view name) const {
    for (const LootTable& table : tables_) {
        if (table.name == name) return &table;
    }
    return nullptr;
}

std::vector<ItemStack> rollLoot(const LootTable& table, std::uint32_t seed) {
    Dice dice{engine::hashCombine(seed, engine::hashString(table.name))};
    std::vector<ItemStack> stacks;
    for (const LootEntry& entry : table.always) {
        addMerged(stacks, entry.item, dice.between(entry.minCount, entry.maxCount));
    }
    int total = 0;
    for (const LootEntry& entry : table.weighted) total += entry.weight;
    if (total <= 0) return stacks;
    const int rolls = dice.between(table.minRolls, table.maxRolls);
    for (int r = 0; r < rolls; ++r) {
        int pick = static_cast<int>(dice.next() % static_cast<std::uint32_t>(total));
        for (const LootEntry& entry : table.weighted) {
            if (pick < entry.weight) {
                addMerged(stacks, entry.item, dice.between(entry.minCount, entry.maxCount));
                break;
            }
            pick -= entry.weight;
        }
    }
    return stacks;
}

int scatterInto(Container& container, const std::vector<ItemStack>& stacks, const ItemDb& db, std::uint32_t seed) {
    Dice dice{engine::hashCombine(seed, 0x5ca77e4U)};
    int leftover = 0;
    for (const ItemStack& stack : stacks) {
        int count = stack.count;
        const int maxStack = db.maxStack(stack.item);
        while (count > 0) {
            std::vector<int> free;
            for (int i = 0; i < container.size(); ++i) {
                if (container[i].empty()) free.push_back(i);
            }
            if (free.empty()) {
                leftover += container.add(db, stack.item, count);  // top up what's there
                break;
            }
            const int slot = free[static_cast<std::size_t>(dice.next() % static_cast<std::uint32_t>(free.size()))];
            const int moved = std::min(count, maxStack);
            container[slot] = {stack.item, moved};
            count -= moved;
        }
    }
    return leftover;
}

}  // namespace rpg
