#pragma once

#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "engine/ui/ui_batch.h"
#include "game/crafting/crafting.h"
#include "game/crafting/recipes.h"
#include "game/skills/skills.h"
#include "game/ui/ui_style.h"

namespace engine {
class Input;
}

namespace rpg {

class Items;

// The crafting panel: one station's recipes (or the hand recipes, in the inventory window)
// as a scrolling list under their group headings, each with its output's icon, name, count
// and tier; locked ones greyed. Below it (or beside it, when the panel is wide) the
// selected recipe: its output, every ingredient with have / need (short ones in Rose), the
// skill it needs and the XP it gives, and the Craft button. Click a row to select it, the
// button to craft one (shift: up to five); the wheel scrolls. A recipe that can be forged
// (Context::forgeable: the anvil's weapons and tools) has two buttons: Forge (the forging
// minigame) and Quick (crafted at once, Common). The game does the crafting: handleInput
// only asks for it.
class CraftingPanel {
public:
    static constexpr int kRow = 18;          // a recipe row: its icon and name
    static constexpr int kHeading = 12;      // a group heading
    static constexpr int kIngredient = 17;   // an ingredient line in the details
    static constexpr int kWide = 290;        // from this width (UI px) the details go beside the list
    static constexpr int kShiftCraft = 5;    // shift-click makes up to this many

    struct Context {
        const RecipeDb& recipes;
        const Items& items;
        const SkillDb& skills;
        const PlayerSkills& playerSkills;
        const Container& inventory;
        ui::Canvas canvas;
        engine::Vec2 mouse;  // in pixels
        bool shift = false;  // the Craft button says how many a shift-click makes
        std::function<bool(const RecipeDef&)> forgeable{};  // the recipe can be forged (empty: none can)
    };

    // One line of the list: a group heading, a tier line inside a group that spans tiers,
    // or a recipe (index into the station's list).
    struct Entry {
        std::string heading;
        int recipe = -1;
        bool tier = false;  // a tier line
    };
    struct Line {
        int entry = 0;          // index into Layout::entries
        engine::UiRect rect;    // in pixels
    };
    struct Layout {
        engine::UiRect panel, list, details, button;
        engine::UiRect quick;  // left of the button: Quick, when the button is Forge
        std::vector<Entry> entries;  // every heading and recipe in order
        std::vector<Line> visible;   // the ones that fit, from the scroll position on
        int maxScroll = 0;
        bool wide = false;
    };
    // Where everything goes in `panel` (pixels) for a station's recipe list (pure).
    static Layout layout(const ui::Canvas& canvas, engine::UiRect panel, const std::vector<const RecipeDef*>& recipes,
                         const ItemDb& items, int scroll);

    // Shows this station's recipes, from the top, the first one selected.
    void open(Station station);
    Station station() const { return station_; }
    // Selects a recipe by id (if the station has it) and scrolls it into view.
    void select(std::string_view recipe, const Context& ctx, engine::UiRect panel);
    const std::string& selected() const { return selected_; }

    struct Request {
        const RecipeDef* recipe = nullptr;
        int times = 0;
        bool forge = false;  // forge it (the minigame) instead of crafting it at once
    };
    // Mouse clicks and the wheel, once per tick. A click on Craft returns what to make.
    Request handleInput(const engine::Input& input, const Context& ctx, engine::UiRect panel);
    void draw(engine::UiBatch& batch, const Context& ctx, engine::UiRect panel, const std::string& title) const;

private:
    std::vector<const RecipeDef*> recipes(const Context& ctx) const { return ctx.recipes.at(station_, ctx.items.db()); }
    const RecipeDef* current(const std::vector<const RecipeDef*>& list) const;

    Station station_ = Station::Hand;
    std::string selected_;
    int scroll_ = 0;
};

}  // namespace rpg
