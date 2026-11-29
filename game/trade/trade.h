#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "game/items/inventory.h"
#include "game/items/items.h"
#include "game/trade/shops.h"
#include "game/trade/values.h"

namespace rpg {

// --- money ------------------------------------------------------------------------------------
//
// Coins live in a wallet, not in the inventory: a `coin` item picked up (from the ground, a
// chest, loot) goes straight into it, so coins never take up slots.
inline constexpr std::string_view kCoinItem = "coin";
inline constexpr int kMaxCoins = 999999;

// --- days -------------------------------------------------------------------------------------
//
// Traders restock every morning at kRestockHour: trade day N runs from day N, 6:00 to day
// N + 1, 6:00. What the player bought and sold, and the coins that changed hands, count for
// the day they happened in, and are forgotten the next.
inline constexpr double kRestockHour = 6.0;
std::int64_t tradeDay(double totalHours);

// One trader's changes on one day: all a save keeps of them (the stock and the purse
// follow from the seed, the trader and the day).
struct VendorState {
    std::int64_t day = 0;
    int coins = 0;  // taken in minus paid out (the purse left is the day's purse plus this)
    // By stock key (stockKey: the item, "item@quality" for one that isn't Common, and a
    // forged piece's shape after a '#').
    std::map<std::string, int> bought;  // what the player bought from them
    std::map<std::string, int> sold;    // what the player sold them (they sell it on, at its quality)
    bool empty() const { return coins == 0 && bought.empty() && sold.empty(); }
};

// The key a VendorState counts an item of a quality under: "iron_sword" (Common) or
// "iron_sword@2", and a forged piece "iron_sword@2#<its shape>" (encodeShape: the trader
// sells on that very piece); and back (an unknown or bad quality reads as Common, a bad
// shape as none).
std::string stockKey(std::string_view item, int quality, const ForgedShape& shape = {});
std::string stockKey(const ItemStack& stack);
ItemStack stockEntry(std::string_view key, int count);

// The wallet and every trader's changes today: plain data, saved as it is.
struct TradeState {
    int coins = 0;
    std::map<std::uint64_t, VendorState> vendors;  // by trader (Resident::id)
};

// What a trader has for sale on a day before the player trades: every `sells` line of their
// shop that applies where they are, each matching item within the shop's tier there
// stocked with the line's chance, in a count from its range. A pure function of (seed,
// trader, day); the same item from two lines adds up. Items worth nothing are left out.
std::vector<ItemStack> dailyStock(const ShopDef& shop, SettlementKind where, const ItemDb& items,
                                  const ItemValues& values, std::uint32_t seed, std::uint64_t trader, std::int64_t day);

// --- one trade ------------------------------------------------------------------------------------

enum class TradeBlock : std::uint8_t {
    None,
    NoCoins,  // the player can't pay for one
    Broke,    // the trader's purse can't pay for one
    WontBuy,  // the trader doesn't buy that (or it's worth nothing)
    SoldOut,
    NoRoom,   // the player's inventory is full
    TooFew,   // fewer than make a coin ("4 sell for 1")
};
// "Not enough coins", "Mara can't afford that", "Mara doesn't buy that", "Sold out",
// "Inventory full", "Not worth a coin".
std::string tradeBlockText(TradeBlock block, std::string_view trader);

struct TradeResult {
    TradeBlock block = TradeBlock::None;  // why it stopped short (None: all of it went through)
    std::string item;
    int quality = 0;
    int count = 0;  // how many changed hands
    int coins = 0;  // how many coins (paid by the player for a buy, received for a sale)
    bool ok() const { return count > 0; }
};

// A request from the trade window (InventoryScreen's Trade mode): buy from the stock, or
// sell from one of the player's slots. `many`: shift held (buy up to five, sell the stack).
struct TradeRequest {
    enum class Kind : std::uint8_t { None, Buy, Sell };
    Kind kind = Kind::None;
    std::string item;  // Buy: the stock item
    int slot = -1;     // Sell: the player's slot (index into their container)
    bool many = false;
    int quality = 0;   // Buy: the stock item's quality
    ForgedShape shape{};  // Buy: a forged piece's shape (ItemStack::shape)
};

// One trader's counter on one day: the shop's terms where they are, the day's stock and
// their changes (`state`, which the desk updates). Prices, where value is the item's value
// times its quality's (ItemDb::quality: a Fine sword is worth 1.5 Common ones):
//   buying   one costs  max(1, round(value x markup))
//   selling  n fetch    floor(n x value x pays): a cheap item sells in lots ("4 sell for 1")
// and the trader pays out of the day's purse (plus what the player paid them). What the
// player sells, the trader sells on at its quality. Pure: no GL, no game state but what
// it's given.
class TradeDesk {
public:
    static constexpr int kManyBuy = 5;  // a shift-click buys up to this many

    TradeDesk(const ShopDef& shop, SettlementKind where, const ItemDb& items, const ItemValues& values,
              std::vector<ItemStack> dayStock, VendorState& state);

    const ShopDef& shop() const { return *shop_; }
    SettlementKind where() const { return where_; }
    // What's for sale now: the day's stock (all Common), less what the player bought, plus
    // what they sold (after it, in stock key order, at its quality). Empty entries are left out.
    std::vector<ItemStack> stock() const;
    int stockOf(std::string_view item, int quality = 0, const ForgedShape& shape = {}) const;
    // What one is worth to this desk: its value times its quality's.
    float worth(std::string_view item, int quality = 0) const;
    // What the player pays for one.
    int buyPrice(std::string_view item, int quality = 0) const;
    // Coins the trader pays per item (worth x pays), 0 if they don't buy it.
    float sellRate(std::string_view item, int quality = 0) const;
    bool buys(std::string_view item) const { return sellRate(item) > 0.0f; }
    // The fewest of an item that fetch a coin (1 for anything worth 2 or more to them).
    int sellLot(std::string_view item, int quality = 0) const;
    // What n of an item fetch.
    int sellTotal(std::string_view item, int count, int quality = 0) const;
    // Coins the trader can still pay out today.
    int purse() const;

    // Buys up to `count` of a stock item (of a quality; a forged piece: of its shape) into
    // `inventory`, paying from `wallet`: as many as the stock, the wallet and the inventory's
    // room allow.
    TradeResult buy(std::string_view item, int count, int& wallet, Container& inventory, int quality = 0,
                    const ForgedShape& shape = {});
    // Sells from a slot (at its quality): one lot (`many`: the whole stack), as much as the
    // purse covers.
    TradeResult sell(ItemStack& slot, bool many, int& wallet);

private:
    const ShopDef* shop_;
    SettlementKind where_;
    const ItemDb* items_;
    const ItemValues* values_;
    std::vector<ItemStack> dayStock_;
    VendorState* state_;
};

}  // namespace rpg
