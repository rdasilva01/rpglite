#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "engine/gfx/particles.h"
#include "engine/math/vec.h"
#include "game/crafting/recipes.h"
#include "game/npc/dialogue.h"
#include "game/npc/villagers.h"
#include "game/palette.h"
#include "game/play/interaction.h"
#include "game/trade/shops.h"
#include "game/trade/trade.h"
#include "game/trade/values.h"

namespace rpg {

// What trading reads and changes in the rest of the game.
struct TradeWorld {
    Container* inventory = nullptr;  // the player's slots
    const ItemDb* items = nullptr;
    const DialogueDb* dialogue = nullptr;
    engine::ParticleSystem* particles = nullptr;
    std::uint32_t seed = 0;
    std::function<void(const std::string& text, Pal color)> toast;
    std::function<void(std::string_view item, int count, int quality)> itemToast;  // "+1 Fine Copper Sword"
    std::function<void(int coins)> coinToast;                         // "+24 coins", "-38 coins"
};

// --- trading: the wallet, who trades, and the trade window's counter -------------------------------
//
// Ties the trade pieces to the game: the shop data (data/shops.txt) and every item's value,
// the player's wallet, which villagers trade (tradersOf, cached per settlement), the
// "Trade with <name>" prompts (and a closed trader's stall or door at night), the open
// trade (a TradeDesk) with the trader's line, and every trader's changes today (saved). No
// GL: InventoryScreen's Trade mode draws the window.
class Trading {
public:
    static constexpr float kUseRange = 3.5f;  // walking farther from the trader closes the window

    // Loads data/shops.txt (on errors the old shops stay) and works out every item's value.
    bool load(const std::string& path, const ItemDb& items, const RecipeDb& recipes);
    // Items or recipes changed (F5): values again, and the open counter rebuilt.
    void revalue(const ItemDb& items, const RecipeDb& recipes);
    const ShopDb& shops() const { return shops_.db(); }
    const ItemValues& values() const { return values_; }

    // --- the wallet ------------------------------------------------------------------------
    int coins() const { return coins_; }
    // Adds (or takes, if negative) coins, kept within [0, kMaxCoins]. Returns the change.
    int addCoins(int coins);

    // --- who trades --------------------------------------------------------------------------
    // The shop a villager runs, or null. Assigned per settlement from all its residents
    // (the villagers of that settlement in `villagers`), and remembered.
    const ShopDef* shopOf(const Villager& v, const Villagers& villagers, std::uint32_t seed);
    // ...with the post they run it at (null: not a trader).
    const Trader* traderOf(const Villager& v, const Villagers& villagers, std::uint32_t seed);
    // Why a trader won't trade now: they've gone home (or are on their way: bedtime) or
    // are hiding from danger.
    enum class Closed : std::uint8_t { Open, Night, Danger };
    static Closed closed(const Villager& v, float hour);
    // "Mara has gone home for the night", "Mara is hiding from danger".
    static std::string closedText(Closed why, const Villager& v);

    // The villagers' interactables from `first` on: traders say "Trade with <name>" (with a
    // coin). Traders gone in for the night leave their stall (or door) behind: "Trade at
    // Mara's stall", which says they're closed.
    void gather(const Villagers& villagers, std::uint32_t seed, engine::Vec3 center, float radius,
                std::vector<Interactable>& out, std::size_t first);

    // --- the trade window ---------------------------------------------------------------------
    // Opens the counter of a trader (one shopOf gives a shop) at the time `hours`, with
    // their greeting. False if they don't trade.
    bool open(const Villager& v, Villagers& villagers, std::uint32_t seed, double hours, const ItemDb& items,
              std::string greeting);
    void close();
    bool isOpen() const { return desk_.has_value(); }
    std::uint64_t trader() const { return trader_; }
    const TradeDesk* desk() const { return desk_ ? &*desk_ : nullptr; }
    const std::string& title() const { return title_; }  // "Mara - General Goods"
    const std::string& line() const { return line_; }    // what the trader said last
    const std::string& traderName() const { return traderName_; }
    float flash() const { return flash_; }               // 1 right after a trade, fading (the wallet glints)

    // Does what the window asked: buys or sells, with toasts, a reaction from the trader
    // and a sparkle of coins between them and the player.
    void trade(const TradeRequest& request, TradeWorld& w);
    // Each tick: keeps the trader facing the player, restocks at dawn, and says why the
    // window must close (they left, it's too far, they closed up); nullopt while it stays.
    std::optional<std::string> tick(float dt, Villagers& villagers, engine::Vec3 player, float hour, double hours,
                                    std::uint32_t seed, const ItemDb& items);

    // --- saving -------------------------------------------------------------------------------
    // The wallet and today's changes of every trader (older days are forgotten).
    TradeState state(double hours) const;
    void restore(const TradeState& state);

private:
    VendorState& vendor(std::uint64_t id, std::int64_t day);
    void openDesk(const ItemDb& items, std::uint32_t seed, std::int64_t day);

    Shops shops_;
    ItemValues values_;
    int coins_ = 0;
    std::unordered_map<std::uint64_t, VendorState> vendors_;  // by trader
    // Settlement id -> its traders by resident id.
    std::unordered_map<std::uint64_t, std::unordered_map<std::uint64_t, Trader>> traders_;

    // The open trade.
    std::optional<TradeDesk> desk_;
    std::uint64_t trader_ = 0;
    std::string shopId_;
    SettlementKind where_ = SettlementKind::Town;
    std::string traderName_;
    std::string settlementName_;
    std::string role_;
    std::string title_;
    std::string line_;
    std::int64_t day_ = 0;
    std::uint32_t seed_ = 0;
    engine::Vec3 traderAt_;  // the trader's hands, for the sparkle
    std::uint32_t trades_ = 0;
    float flash_ = 0.0f;
};

}  // namespace rpg
