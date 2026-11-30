#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "engine/ui/ui_batch.h"
#include "game/equipment/equipment.h"
#include "game/items/inventory.h"
#include "game/trade/trade.h"
#include "game/ui/crafting_panel.h"
#include "game/ui/ui_style.h"

namespace engine {
class Input;
}

namespace rpg {

class Items;
class ItemValues;

// The inventory window (Tab / I), the chest window (E on a chest), the crafting window
// (E on a station) and the trade window (E on a trader): grids of slots for the backpack,
// the hotbar and the open chest or the trader's stock, a tooltip for the hovered item, and
// the stack held on the mouse. The inventory window has the hand-crafting panel beside the
// backpack, the crafting window the station's. The backpack's title row shows the wallet.
//
// Mouse: left click picks up a whole stack / puts it down (merging or swapping); right
// click picks up half / puts down one; shift-click moves a stack straight across (chest
// <-> player, or hotbar <-> backpack); clicking outside the windows drops the held stack
// (right click: one item) on the ground in front of the player. Coins in a chest go
// straight into the wallet. In the trade window a click on the stock buys one (shift: up
// to five) and a click on the player's items sells one (a lot of cheap ones; shift: the
// stack); nothing is picked up there, and what the trader won't buy is greyed.
class InventoryScreen {
public:
    enum class Mode { Closed, Inventory, Chest, Crafting, Trade };

    static constexpr int kStockRows = 4;     // the trader's stock shows up to this many rows of 8 (the wheel scrolls)
    static constexpr int kMinStockRows = 2;

    // Which slots a slot view shows.
    enum class Group { Hotbar, Backpack, Chest, Stock, Equipment };  // Equipment: index is the EquipSlot
    struct SlotView {
        Group group;
        int index;  // within its group
        engine::UiRect rect;
    };
    struct PanelView {
        engine::UiRect rect;
        std::string title;
    };
    struct Layout {
        std::vector<PanelView> panels;
        std::vector<SlotView> slots;
        engine::UiRect crafting;  // the crafting panel (inventory and crafting windows), else empty
        engine::UiRect quote;     // the trade window: what the trader says, over the stock
        engine::UiRect footer;    // ...and the purse line under it
        engine::UiRect wallet;    // the backpack's title row, where the wallet shows
        int stockRows = 0;        // the trade window's rows of stock
        engine::UiRect equipStats;  // the inventory window: the line under the equipment slots
    };
    // Where everything goes for a window size (pure). The backpack panel ends with its
    // hotbar row; the chest window puts the chest's grid to the left of it (above, when
    // the window is too narrow), the trade window the trader's panel (their line, the
    // stock with a price under each slot, the purse), the inventory and crafting windows a
    // crafting panel as tall as the screen allows. sideTitle names that other panel.
    static Layout layout(Mode mode, const ui::Canvas& canvas, int chestSlots, const std::string& sideTitle);

    Mode mode() const { return mode_; }
    bool isOpen() const { return mode_ != Mode::Closed; }
    std::uint64_t chestId() const { return chestId_; }
    // The station whose crafting window is open (its prop id), and its kind.
    std::uint64_t stationId() const { return stationId_; }
    Station station() const { return crafting_.station(); }
    CraftingPanel& crafting() { return crafting_; }
    void openInventory();
    void openChest(std::uint64_t chestId, std::string title);
    void openCrafting(Station station, std::uint64_t stationId);
    // The trade window, titled "Mara - General Goods".
    void openTrade(std::string title);
    // Closes the window. The held stack goes back into the inventory; what doesn't fit is
    // appended to `drops` for the caller to drop on the ground.
    void close(PlayerInventory& inventory, const Items& items, std::vector<ItemStack>& drops);

    struct Context {
        PlayerInventory& inventory;
        Container* chest;  // the open chest's contents, or null
        const Items& items;
        ui::Canvas canvas;
        engine::Vec2 mouse;  // in pixels
        // For the crafting panel: the recipes and the skills they need (null: no panel).
        const RecipeDb* recipes = nullptr;
        const SkillDb* skills = nullptr;
        const PlayerSkills* playerSkills = nullptr;
        bool shift = false;
        std::function<bool(const RecipeDef&)> forgeable{};  // recipes the crafting panel offers to forge
        // The wallet, shown in the backpack's title (-1: not shown), glinting while
        // coinFlash (0..1) is up. Clicks on `walletItem` stacks in a chest add them to
        // *wallet instead (null: they're picked up like anything else).
        int coins = -1;
        float coinFlash = 0.0f;
        int* wallet = nullptr;
        std::string_view walletItem{};
        // The trade window: the trader's counter, name and what they said last.
        const TradeDesk* trade = nullptr;
        std::string_view traderName{};
        std::string_view traderLine{};
        // What items are worth, for the tooltip's details (held Shift; null: not shown).
        const ItemValues* values = nullptr;
        // The inventory window's Equipment panel (game/equipment): what's worn (null: no
        // panel's slots work) and what it all gives.
        PlayerEquipment* equipment = nullptr;
        EquipStats equipStats{};
        bool shiftHint = true;  // tooltips end with "Hold Shift: details" (Options)
    };
    // Mouse clicks and the wheel, once per tick. Stacks dropped outside the windows are
    // appended to `drops`; a click on Craft fills `craft`, one on a trade slot `trade`.
    void handleInput(const engine::Input& input, Context& ctx, std::vector<ItemStack>& drops,
                     CraftingPanel::Request& craft, TradeRequest& trade);
    void draw(engine::UiBatch& batch, const Context& ctx) const;
    // The top edge of the open windows but the crafting panel (toasts stack above it), in
    // pixels (the screen height when closed).
    float top(const Context& ctx) const;

    const ItemStack& held() const { return held_; }
    // The open window's layout as it's drawn now (the trade window's grid fits the stock).
    Layout currentLayout(const Context& ctx) const;

private:
    ItemStack* slotStack(const SlotView& view, Context& ctx) const;
    const ItemStack* slotStack(const SlotView& view, const Context& ctx) const;
    std::optional<CraftingPanel::Context> craftingContext(const Context& ctx) const;
    std::string sideTitle() const;
    void syncStock(const Context& ctx) const;
    void drawTooltip(engine::UiBatch& batch, const Context& ctx, const SlotView& hovered, const ItemStack& stack) const;
    void drawTrade(engine::UiBatch& batch, const Context& ctx, const Layout& layout) const;

    Mode mode_ = Mode::Closed;
    std::uint64_t chestId_ = 0;
    std::uint64_t stationId_ = 0;
    std::string chestTitle_;  // the chest's name, or the trade window's title
    CraftingPanel crafting_;
    ItemStack held_;  // on the mouse pointer
    int stockScroll_ = 0;  // the trade window: rows of stock scrolled past
    mutable int stockRows_ = kMinStockRows;  // ...and the rows its grid shows
    mutable std::vector<ItemStack> stock_;  // the trader's stock as of the last syncStock
};

}  // namespace rpg
