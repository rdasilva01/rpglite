#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "engine/ui/ui_batch.h"
#include "game/items/inventory.h"
#include "game/ui/ui_style.h"

namespace engine {
class Input;
}

namespace rpg {

class Items;

// The inventory window (Tab / I) and the chest window (E on a chest): grids of slots for
// the backpack, the hotbar and the open chest, a tooltip for the hovered item, and the
// stack held on the mouse.
//
// Mouse: left click picks up a whole stack / puts it down (merging or swapping); right
// click picks up half / puts down one; shift-click moves a stack straight across (chest
// <-> player, or hotbar <-> backpack); clicking outside the windows drops the held stack
// (right click: one item) on the ground in front of the player.
class InventoryScreen {
public:
    enum class Mode { Closed, Inventory, Chest };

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
    };
    // Where everything goes for a window size (pure). The inventory window sits at the
    // bottom center with its hotbar row exactly where the HUD's hotbar is; the chest window
    // puts the chest's grid to the left of it.
    static Layout layout(Mode mode, const ui::Canvas& canvas, int chestSlots, const std::string& chestTitle);

    Mode mode() const { return mode_; }
    bool isOpen() const { return mode_ != Mode::Closed; }
    std::uint64_t chestId() const { return chestId_; }
    void openInventory();
    void openChest(std::uint64_t chestId, std::string title);
    // Closes the window. The held stack goes back into the inventory; what doesn't fit is
    // appended to `drops` for the caller to drop on the ground.
    void close(PlayerInventory& inventory, const Items& items, std::vector<ItemStack>& drops);

    struct Context {
        PlayerInventory& inventory;
        Container* chest;  // the open chest's contents, or null
        const Items& items;
        ui::Canvas canvas;
        engine::Vec2 mouse;  // in pixels
    };
    // Mouse clicks, once per tick. Stacks dropped outside the windows are appended to
    // `drops`.
    void handleInput(const engine::Input& input, Context& ctx, std::vector<ItemStack>& drops);
    void draw(engine::UiBatch& batch, const Context& ctx) const;
    // The top edge of the open windows, in pixels (the screen height when closed).
    float top(const Context& ctx) const;

    const ItemStack& held() const { return held_; }

private:
    ItemStack* slotStack(const SlotView& view, Context& ctx) const;
    const ItemStack* slotStack(const SlotView& view, const Context& ctx) const;
    Layout currentLayout(const Context& ctx) const;

    Mode mode_ = Mode::Closed;
    std::uint64_t chestId_ = 0;
    std::string chestTitle_;
    ItemStack held_;  // on the mouse pointer
};

}  // namespace rpg
