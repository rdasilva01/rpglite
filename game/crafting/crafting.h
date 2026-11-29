#pragma once

#include <string>

#include "game/crafting/recipes.h"
#include "game/items/inventory.h"

namespace rpg {

// --- crafting: can it be made, how many times, make it -----------------------------------------
// Pure: recipes against a container (the player's whole inventory) and a skill level.

// Why a recipe can't be made now.
enum class CraftBlock : std::uint8_t {
    None,     // it can
    Skill,    // the skill level is too low ("Needs Smithing 20")
    Missing,  // some input is short
};

struct CraftCheck {
    CraftBlock block = CraftBlock::None;
    int times = 0;  // how many times the inputs on hand allow (0 when short)
};

// How many times the container holds every input of one craft.
int timesCraftable(const RecipeDef& recipe, const Container& items);
// Whether it can be made now: the skill first (locked recipes stay locked whatever you
// carry), then the inputs.
CraftCheck checkCraft(const RecipeDef& recipe, const Container& items, int skillLevel);

struct CraftResult {
    int times = 0;       // how many times it was made (0: nothing happened)
    ItemStack made;      // the output, all of it
    int leftover = 0;    // how many of `made` didn't fit in the container: drop them
    float xp = 0.0f;     // skill XP earned
};
// Makes the recipe up to `times` times (no more than checkCraft allows): takes every
// input from anywhere in the container, then adds the output, which may now fit where the
// inputs were. What doesn't fit comes back as `leftover`.
CraftResult craft(const RecipeDef& recipe, int times, Container& items, const ItemDb& db, int skillLevel);

// "Needs Smithing 20" (the skill's display name), for locked recipes.
std::string craftNeedsText(const RecipeDef& recipe, const SkillDb& skills);

}  // namespace rpg
