#include "game/crafting/crafting.h"

#include <algorithm>
#include <climits>

namespace rpg {

int timesCraftable(const RecipeDef& recipe, const Container& items) {
    int times = INT_MAX;
    for (const ItemStack& in : recipe.inputs) {
        if (in.count <= 0) continue;
        times = std::min(times, items.count(in.item) / in.count);
    }
    return times == INT_MAX ? 0 : times;
}

CraftCheck checkCraft(const RecipeDef& recipe, const Container& items, int skillLevel) {
    CraftCheck check;
    check.times = timesCraftable(recipe, items);
    if (!recipe.skill.empty() && skillLevel < recipe.level) {
        check.block = CraftBlock::Skill;
    } else if (check.times <= 0) {
        check.block = CraftBlock::Missing;
    }
    return check;
}

CraftResult craft(const RecipeDef& recipe, int times, Container& items, const ItemDb& db, int skillLevel) {
    CraftResult result;
    const CraftCheck check = checkCraft(recipe, items, skillLevel);
    if (check.block != CraftBlock::None) return result;
    result.times = std::clamp(times, 0, check.times);
    if (result.times <= 0) return result;
    for (const ItemStack& in : recipe.inputs) items.remove(in.item, in.count * result.times);
    result.made = {recipe.output.item, recipe.output.count * result.times};
    result.leftover = items.add(db, result.made.item, result.made.count);
    result.xp = recipe.xp * static_cast<float>(result.times);
    return result;
}

std::string craftNeedsText(const RecipeDef& recipe, const SkillDb& skills) {
    const SkillDef* skill = skills.find(recipe.skill);
    return "Needs " + (skill ? skill->name : recipe.skill) + " " + std::to_string(recipe.level);
}

}  // namespace rpg
