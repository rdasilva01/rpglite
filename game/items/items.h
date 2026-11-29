#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "engine/gfx/color.h"
#include "engine/gfx/texture_array.h"
#include "game/equipment/equip_def.h"
#include "game/items/inventory.h"
#include "game/items/loot.h"
#include "game/palette.h"

namespace rpg {

enum class ItemCategory : std::uint8_t { Material, Food, Tool, Weapon, Misc, Armor };
inline constexpr ItemCategory kLastCategory = ItemCategory::Armor;

// Weapon classes: each fights with its own moveset (data/weapons.txt).
enum class WeaponClass : std::uint8_t { None, Sword, Axe, Spear, Dagger, Hammer, Bow, Staff, Pickaxe };
inline constexpr WeaponClass kLastWeaponClass = WeaponClass::Pickaxe;

std::string_view categoryName(ItemCategory category);  // "material", "food"...
std::string_view weaponClassName(WeaponClass weapon);  // "" for None, else "sword", "axe"...

inline constexpr int kIconSize = 16;
using IconPixels = std::array<engine::Rgba8, kIconSize * kIconSize>;  // row 0 at the top

// A fully transparent icon. (IconPixels{} is opaque black: Rgba8's alpha defaults to 255.)
constexpr IconPixels clearIcon() {
    IconPixels icon{};
    for (engine::Rgba8& c : icon) c = {0, 0, 0, 0};
    return icon;
}

// The materials (data/materials.txt) a held weapon or tool is built from, by part (`look`
// in data/items.txt). Empty: the weapon class's default material for that part.
struct WeaponLook {
    std::string metal;  // blades, heads and points
    std::string wood;   // handles, shafts and staves
    std::string grip;   // leather wraps and lashings
    std::string trim;   // guards, pommels, bands, caps and prongs
    std::string gem;    // a staff's stone
};

// What eating one restores (`food` in data/items.txt). All zero: not edible.
struct FoodStats {
    float heal = 0.0f;
    float stamina = 0.0f;
    float mana = 0.0f;
    bool edible() const { return heal > 0.0f || stamina > 0.0f || mana > 0.0f; }
};

// One kind of item, from data/items.txt.
struct ItemDef {
    std::string id;           // stable: inventories, loot tables and props refer to it
    std::string name;         // display name
    std::string description;  // one short sentence for tooltips
    ItemCategory category = ItemCategory::Misc;
    WeaponClass weapon = WeaponClass::None;
    int maxStack = 1;
    // Combat numbers (weapons; others punch with the unarmed moveset): damage per hit,
    // attack speed (attack timings divide by it), reach multiplier and tier. Better
    // weapons only change these.
    float damage = 0.0f;
    float attackSpeed = 1.0f;
    float reach = 1.0f;
    int tier = 0;
    // Size on the ground, meters across, for items shown as their extruded icon. 0 = by
    // category (see groundSize()).
    float size = 0.0f;
    // Gathering tools (`tool` in data/items.txt): the kind of tool it is ("axe", "pickaxe":
    // data/resources.txt says which kind gathers what; empty: not a tool), its tier (what
    // it can gather) and its power (how much each hit gathers).
    std::string tool;
    int toolTier = 0;
    float toolPower = 0.0f;
    WeaponLook look;     // the held model's materials (`look`)
    FoodStats food;      // eating it (`food`)
    std::string places;  // a crafting station it puts in the world (`places workbench`); empty: none
    // What one is worth in coins (`value`), before a shop's markup or share. 0: not set,
    // so its recipe decides (game/trade/values.h); raw materials and drops set it.
    float value = 0.0f;
    IconPixels icon = clearIcon();  // baked: palette colors, transparent background, ink outline
    int iconLayer = 0;  // layer in the icon texture (ItemDb::iconPixels)

    float groundSize() const;
    // A book (`teaches <technique>`): reading it (RMB in hand) teaches a forging
    // technique (data/forging.txt). Empty: not a book.
    std::string teaches;
    // Armor and accessories (`equip <slot>`, `wear <piece>`; game/equipment): where it's
    // worn, what it gives and how it looks on the figure. Empty slot: not wearable.
    EquipDef equip;
};

// What a quality does (`quality` lines in data/items.txt; see ItemStack::quality): its
// name ("Fine Iron Sword"; Common adds nothing to names), the color of its frame and pip
// on icons and of its name in tooltips, and what it multiplies: a weapon's damage, a
// tool's power and the value (shops' prices) of anything of that quality.
struct QualityDef {
    int level = 0;
    std::string name;
    Pal color = Pal::Stone;
    float damage = 1.0f;
    float power = 1.0f;
    float value = 1.0f;
    float defense = 1.0f;  // armor's defense (game/equipment)
};
// The agreed table, used for any level data/items.txt doesn't set.
const QualityDef& defaultQuality(int level);

// Every item definition, looked up by id. Built by parse() from data/items.txt.
class ItemDb {
public:
    // Parses the items text format (documented at the top of data/items.txt). Each bad
    // line adds one message to `errors` ("line 12: ..."), and the result is false if there
    // were any; `out` is then incomplete.
    static bool parse(std::string_view text, ItemDb& out, std::vector<std::string>& errors);

    // Adds or replaces an item (assigns its iconLayer). For tests and code-made items.
    void add(ItemDef item);

    const ItemDef* find(std::string_view id) const;
    std::span<const ItemDef> items() const { return items_; }
    std::size_t size() const { return items_.size(); }
    // Unknown ids (an item removed from the file) still work: stack size 1, the id as
    // the name, and a "?" icon.
    int maxStack(std::string_view id) const;
    std::string_view name(std::string_view id) const;
    // The name with its quality: "Fine Iron Sword" (Common: just "Iron Sword").
    std::string displayName(std::string_view id, int quality) const;
    std::string displayName(const ItemStack& stack) const { return displayName(stack.item, stack.quality); }
    int iconLayer(std::string_view id) const;
    // What a quality does (clamped to kMinQuality..kMaxQuality).
    const QualityDef& quality(int level) const;
    void setQuality(const QualityDef& def);
    int unknownIconLayer() const { return static_cast<int>(items_.size()); }

    // All icons as texture-array layers: one per item in order, then the unknown icon.
    std::vector<engine::Rgba8> iconPixels() const;

private:
    struct Hash {
        using is_transparent = void;
        std::size_t operator()(std::string_view s) const { return std::hash<std::string_view>{}(s); }
    };
    std::vector<ItemDef> items_;
    std::unordered_map<std::string, std::size_t, Hash, std::equal_to<>> index_;
    std::array<QualityDef, kQualityCount> qualities_ = defaultQualities();
    static std::array<QualityDef, kQualityCount> defaultQualities();
};

// Black (Pal::Black) outline around the opaque pixels of an icon: every transparent pixel
// next to (4-neighbors) an opaque one becomes black.
void outlineIcon(IconPixels& icon);

// The game's item data: data/items.txt and data/loot.txt, with the icons baked into a
// texture array (16 x 16 px layers, nearest filtering). F5 reloads both files.
class Items {
public:
    // Loads both files. On any error it logs every problem, keeps the previously loaded
    // data and returns false.
    bool load(const std::string& itemsPath, const std::string& lootPath);

    const ItemDb& db() const { return db_; }
    const LootTables& loot() const { return loot_; }
    const engine::TextureArray& icons() const { return icons_; }

private:
    ItemDb db_;
    LootTables loot_;
    engine::TextureArray icons_;
};

}  // namespace rpg
