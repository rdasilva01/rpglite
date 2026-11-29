#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "game/items/inventory.h"
#include "game/items/items.h"
#include "game/skills/skills.h"
#include "game/world/props.h"

namespace rpg {

// --- crafting stations ------------------------------------------------------------------------
//
// Where a recipe is made. Hand recipes are made anywhere, from the inventory window. The
// others are things standing in the world, each a prop kind: settlements have their own
// (Settlement::stations), and the player places them from an item with `places <station>`
// (data/items.txt). E on one opens the crafting window with its recipes.
enum class Station : std::uint8_t { Hand, Workbench, Campfire, Furnace, Anvil, Count };
inline constexpr int kStationCount = static_cast<int>(Station::Count);

std::string_view stationId(Station station);    // "hand", "workbench", "campfire", "furnace", "anvil"
std::string_view stationName(Station station);  // "Crafting", "Workbench", "Campfire"...
std::optional<Station> parseStation(std::string_view id);
// The prop kind that is the station in the world (Count for Hand), and back.
PropKind stationProp(Station station);
std::optional<Station> stationOfProp(PropKind kind);

// --- recipes as data: data/recipes.txt ----------------------------------------------------------

struct RecipeDef {
    std::string id;                  // stable
    ItemStack output;                // what one craft makes
    std::vector<ItemStack> inputs;   // what one craft takes (from anywhere in the inventory)
    Station station = Station::Hand;
    std::string skill;               // the skill it needs and trains (data/skills.txt); empty: none
    int level = 1;                   // the skill level it needs
    float xp = 0.0f;                 // skill XP per craft
    std::string group;               // heading in the crafting window (empty: "Other")
};

// Every recipe, from data/recipes.txt (format in its header).
class RecipeDb {
public:
    // Each bad line adds one "line N: ..." message to `errors`; false if there were any.
    static bool parse(std::string_view text, RecipeDb& out, std::vector<std::string>& errors);
    // Adds an error for every item or skill that doesn't exist, and for every item that
    // places a station that isn't one.
    bool validate(const ItemDb& items, const SkillDb& skills, std::vector<std::string>& errors) const;

    const RecipeDef* find(std::string_view id) const;
    std::span<const RecipeDef> recipes() const { return recipes_; }
    bool empty() const { return recipes_.empty(); }
    std::size_t size() const { return recipes_.size(); }
    // A station's recipes in the order the crafting window lists them: by group (in the
    // order groups first appear in the file), then by the output's tier, then file order.
    std::vector<const RecipeDef*> at(Station station, const ItemDb& items) const;
    // The groups in the order they first appear.
    const std::vector<std::string>& groups() const { return groups_; }

private:
    std::vector<RecipeDef> recipes_;
    std::vector<std::string> groups_;
};

// The game's recipe data: loads data/recipes.txt; on errors logs them and keeps the old data.
class Recipes {
public:
    bool load(const std::string& path, const ItemDb& items, const SkillDb& skills);
    const RecipeDb& db() const { return db_; }

private:
    RecipeDb db_;
};

}  // namespace rpg
