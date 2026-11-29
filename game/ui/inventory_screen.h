#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "engine/ui/ui_batch.h"
#include "game/items/inventory.h"
#include "game/ui/crafting_panel.h"
#include "game/ui/ui_style.h"

namespace engine {
class Input;
}

namespace rpg {

class Items;

// The inventory window (Tab / I), the chest window (E on a chest) and the crafting window
// (E on a station): grids of slots for the backpack, the hotbar and the open chest, a
// tooltip for the hovered item, and the stack held on the mouse. The inventory window
// has the hand-crafting panel beside the backpack, the crafting window the station's.
//
// Mouse: left click picks up a whole stack / puts it down (merging or swapping); right
// click picks up half / puts down one; shift-click moves a stack straight across (chest
// <-> player, or hotbar <-> backpack); clicking outside the windows drops the held stack
// (right click: one item) on the ground in front of the player.
class InventoryScreen {
public:
    enum class Mode { Closed, Inventory, Chest, Crafting };

    // Which slots a slot view shows.
    enum class Group { Hotbar, Backpack, Chest };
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
    };
    // Where everything goes for a window size (pure). The backpack panel ends with its
    // hotbar row; the chest window puts the chest's grid to the left of it (above, when
    // the window is too narrow), the inventory and crafting windows a crafting panel as
    // tall as the screen allows. sideTitle names that other panel.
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
    };
    // Mouse clicks and the wheel, once per tick. Stacks dropped outside the windows are
    // appended to `drops`; a click on Craft fills `craft`.
    void handleInput(const engine::Input& input, Context& ctx, std::vector<ItemStack>& drops,
                     CraftingPanel::Request& craft);
    void draw(engine::UiBatch& batch, const Context& ctx) const;
    // The top edge of the open windows but the crafting panel (toasts stack above it), in
    // pixels (the screen height when closed).
    float top(const Context& ctx) const;

    const ItemStack& held() const { return held_; }

private:
    ItemStack* slotStack(const SlotView& view, Context& ctx) const;
    const ItemStack* slotStack(const SlotView& view, const Context& ctx) const;
    Layout currentLayout(const Context& ctx) const;
    std::optional<CraftingPanel::Context> craftingContext(const Context& ctx) const;
    std::string sideTitle() const;

    Mode mode_ = Mode::Closed;
    std::uint64_t chestId_ = 0;
    std::uint64_t stationId_ = 0;
    std::string chestTitle_;
    CraftingPanel crafting_;
    ItemStack held_;  // on the mouse pointer
};

}  // namespace rpg
