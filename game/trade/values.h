#pragma once

#include <cstddef>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>

#include "game/crafting/recipes.h"
#include "game/items/items.h"

namespace rpg {

// --- what things are worth ------------------------------------------------------------------------
//
// Every item has a value in coins: its own `value` (data/items.txt) where it has one, else
// what its recipe makes of its inputs (`values` in data/shops.txt):
//
//   (sum of the inputs' values x craft  +  labor  +  level x the skill level it needs) / count
//
// where count is how many one craft makes. Raw materials, ores, food and creature drops set
// their value; tools, weapons, ingots and cooked food follow from their recipes, so a
// crafted item is always worth more than what went into it. Shops sell at value x their
// markup and buy at value x their share (game/trade/trade.h).

struct ValueRules {
    float craft = 1.3f;  // the inputs' worth is multiplied by this
    float labor = 0.5f;  // coins added to every craft
    float level = 0.2f;  // coins added per skill level the recipe needs
};

class ItemValues {
public:
    // Every item's value: its own, else the cheapest recipe making it (inputs worth nothing
    // count as 0; recipes that need their own output, directly or not, are skipped). Pure.
    static ItemValues compute(const ItemDb& items, const RecipeDb& recipes, const ValueRules& rules);

    // Coins one is worth; 0: worth nothing (no value and no recipe), and unknown ids.
    float of(std::string_view item) const;
    // True if the value came from a recipe rather than the item's own `value`.
    bool derived(std::string_view item) const;
    std::size_t size() const { return values_.size(); }

private:
    struct Hash {
        using is_transparent = void;
        std::size_t operator()(std::string_view s) const { return std::hash<std::string_view>{}(s); }
    };
    struct Entry {
        float value = 0.0f;
        bool derived = false;
    };
    std::unordered_map<std::string, Entry, Hash, std::equal_to<>> values_;
};

// One craft's worth per item made, from its inputs' values: pure (the formula above).
float craftedValue(const RecipeDef& recipe, float inputsValue, const ValueRules& rules);

}  // namespace rpg
