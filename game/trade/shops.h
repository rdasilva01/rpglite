#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "game/items/items.h"
#include "game/npc/residents.h"
#include "game/trade/values.h"
#include "game/world/settlements.h"

namespace rpg {

// --- shops as data: data/shops.txt -------------------------------------------------------------
//
// A shop kind (general goods, a smith, a stall's produce...) says what it stocks each
// morning, what it buys, its markup and share, its daily purse, and who may run it (a
// trader's post: a market stall, a town shop, the tavern, a village trader, a lone hut).

// Some items a shop line names: one item, or every item of a category, weapon class or
// tool kind: "copper_ore", "category:food", "weapon:sword", "tool:pickaxe".
struct ItemSelector {
    enum class Kind : std::uint8_t { Item, Category, Weapon, Tool };
    Kind kind = Kind::Item;
    std::string id;  // the item (Item) or the tool kind (Tool)
    ItemCategory category = ItemCategory::Misc;
    WeaponClass weapon = WeaponClass::None;

    static std::optional<ItemSelector> parse(std::string_view word);
    bool matches(const ItemDef& item) const;
    std::string text() const;  // as written
};

// Numbers that depend on where the shop is: hut, village, town (SettlementKind order).
inline constexpr int kSettlementKinds = 3;
using PerSettlement = std::array<int, kSettlementKinds>;

// One `sells` line: what it adds to the stock each morning.
struct StockLine {
    ItemSelector what;
    int min = 1, max = 1;          // how many of each item
    float chance = 1.0f;           // each item is stocked on a day with this chance
    std::uint8_t where = 0b111;    // bit per SettlementKind: where the line applies
};

struct ShopDef {
    std::string id;        // stable: saves don't refer to it, but traders are assigned by it
    std::string name;      // "General Goods": the trade window's title
    std::array<std::string, kSettlementKinds> named;  // the title where it's run, if not `name` ("Master Smith" in towns)
    std::string goods;     // "tools, blades and ingots": dialogue's {goods}
    std::vector<std::string> runs;  // the posts it may be run at (knownPost)
    float weight = 1.0f;   // among the shops a post fits
    float markup = 1.25f;  // sells at value x this
    float pays = 0.5f;     // buys at value x this
    PerSettlement purse{20, 80, 250};  // coins it can pay out a day
    PerSettlement tiers{99, 99, 99};   // the highest item tier it stocks
    std::vector<StockLine> sells;
    std::vector<ItemSelector> buys;

    bool buysItem(const ItemDef& item) const;
    bool runsAt(std::string_view post) const;
    int purseAt(SettlementKind where) const { return purse[static_cast<std::size_t>(where) % kSettlementKinds]; }
    const std::string& nameAt(SettlementKind where) const {
        const std::string& n = named[static_cast<std::size_t>(where) % kSettlementKinds];
        return n.empty() ? name : n;
    }
    int tierAt(SettlementKind where) const { return tiers[static_cast<std::size_t>(where) % kSettlementKinds]; }
};

class ShopDb {
public:
    // Each bad line adds one "line N: ..." message to `errors`; false if there were any.
    static bool parse(std::string_view text, ShopDb& out, std::vector<std::string>& errors);
    // Adds an error for every item that doesn't exist and every selector that matches
    // nothing.
    bool validate(const ItemDb& items, std::vector<std::string>& errors) const;

    const ShopDef* find(std::string_view id) const;
    std::span<const ShopDef> shops() const { return shops_; }
    bool empty() const { return shops_.empty(); }
    const ValueRules& valueRules() const { return values_; }
    // The shop a post gets: a weighted pick among those that run there, by `roll` in
    // [0, 1). Null if none does.
    const ShopDef* pick(std::string_view post, float roll) const;

private:
    std::vector<ShopDef> shops_;
    ValueRules values_;
};

// The game's shop data: loads data/shops.txt; on errors logs them and keeps the old data.
class Shops {
public:
    bool load(const std::string& path, const ItemDb& items);
    const ShopDb& db() const { return db_; }

private:
    ShopDb db_;
};

// --- who trades ---------------------------------------------------------------------------------
//
// A trader's post says where they trade:
//   stall:<0..3>   a town market stall's vendor (by the counter's look: 0 fruit, 1 vegetables,
//                  2 bread and cheese, 3 pots and jugs)
//   shop, hall     a town Shop's vendor, the market hall's
//   tavern         the innkeeper
//   village        one villager or farmer per village
//   farm           some of the other village farmers (half)
//   hut:<role>     a lone hut's owner (hermit, woodcutter, farmer)
// A shop's `runs` names posts; "stall" alone fits every stall, "stall:0,1" two of them.
bool knownPost(std::string_view pattern);
bool postMatches(std::string_view pattern, std::string_view post);

struct Trader {
    std::uint64_t resident = 0;  // Resident::id
    std::string post;
    const ShopDef* shop = nullptr;
};

// Which of a settlement's residents trade, and what they run: a pure function of (seed,
// settlement, residents), with its own salt, so the residents themselves (ids, names,
// roles, looks) are untouched. Vendors and innkeepers always trade when a shop runs at
// their post; villages get one trader and some farmers; a hut's owner trades a little.
std::vector<Trader> tradersOf(std::uint32_t seed, const Settlement& settlement,
                              std::span<const Resident* const> residents, const ShopDb& shops);

}  // namespace rpg
