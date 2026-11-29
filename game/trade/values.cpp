#include "game/trade/values.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <vector>

namespace rpg {

float craftedValue(const RecipeDef& recipe, float inputsValue, const ValueRules& rules) {
    const float level = recipe.skill.empty() ? 0.0f : static_cast<float>(std::max(recipe.level, 0));
    const float total = inputsValue * rules.craft + rules.labor + rules.level * level;
    return total / static_cast<float>(std::max(recipe.output.count, 1));
}

ItemValues ItemValues::compute(const ItemDb& items, const RecipeDb& recipes, const ValueRules& rules) {
    ItemValues out;
    // Recipes by what they make.
    std::unordered_map<std::string, std::vector<const RecipeDef*>, Hash, std::equal_to<>> makers;
    for (const RecipeDef& r : recipes.recipes()) makers[r.output.item].push_back(&r);

    enum class Mark : std::uint8_t { None, Visiting, Done };
    std::unordered_map<std::string, Mark, Hash, std::equal_to<>> marks;
    // Depth-first: an item's value once all its recipes' inputs have theirs. A recipe that
    // leads back to an item still being worked out is part of a loop and doesn't count.
    const auto valueOf = [&](const auto& self, std::string_view id) -> std::optional<float> {
        const auto mark = marks.find(id);
        if (mark != marks.end() && mark->second == Mark::Visiting) return std::nullopt;  // a loop
        if (mark != marks.end() && mark->second == Mark::Done) return out.of(id);
        marks[std::string(id)] = Mark::Visiting;
        Entry entry;
        if (const ItemDef* def = items.find(id); def && def->value > 0.0f) {
            entry.value = def->value;
        } else if (const auto found = makers.find(id); found != makers.end()) {
            float best = -1.0f;
            for (const RecipeDef* r : found->second) {
                float inputs = 0.0f;
                bool loop = false;
                for (const ItemStack& in : r->inputs) {
                    const std::optional<float> v = self(self, in.item);
                    if (!v) {
                        loop = true;
                        break;
                    }
                    inputs += *v * static_cast<float>(in.count);
                }
                if (loop) continue;
                const float v = craftedValue(*r, inputs, rules);
                if (best < 0.0f || v < best) best = v;
            }
            if (best > 0.0f) {
                entry.value = best;
                entry.derived = true;
            }
        }
        out.values_[std::string(id)] = entry;
        marks[std::string(id)] = Mark::Done;
        return entry.value;
    };
    for (const ItemDef& item : items.items()) valueOf(valueOf, item.id);
    return out;
}

float ItemValues::of(std::string_view item) const {
    const auto found = values_.find(item);
    return found == values_.end() ? 0.0f : found->second.value;
}

bool ItemValues::derived(std::string_view item) const {
    const auto found = values_.find(item);
    return found != values_.end() && found->second.derived;
}

}  // namespace rpg
