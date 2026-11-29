#pragma once

#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace rpg {

class ItemDb;

// Some number of one item. Items are referred to by id (ItemDef::id), so stacks survive
// reloading data/items.txt.
struct ItemStack {
    std::string item;
    int count = 0;

    bool empty() const { return count <= 0; }
    void clear() {
        item.clear();
        count = 0;
    }
};

// A fixed number of slots, each holding one stack (or nothing). Stacks never exceed
// their item's max stack (ItemDb::maxStack). Slot ranges are [begin, end), end -1 = size().
class Container {
public:
    Container() = default;
    explicit Container(int slots) : slots_(static_cast<std::size_t>(slots)) {}

    int size() const { return static_cast<int>(slots_.size()); }
    ItemStack& operator[](int slot) { return slots_[static_cast<std::size_t>(slot)]; }
    const ItemStack& operator[](int slot) const { return slots_[static_cast<std::size_t>(slot)]; }
    std::span<ItemStack> slots() { return slots_; }
    std::span<const ItemStack> slots() const { return slots_; }

    // Adds `count` of `item`: tops up stacks of the same item first, then fills empty
    // slots, each in slot order. Returns how many didn't fit (0 = all added).
    int add(const ItemDb& db, std::string_view item, int count, int begin = 0, int end = -1);
    // How many of `item` would fit.
    int room(const ItemDb& db, std::string_view item, int begin = 0, int end = -1) const;
    // Removes up to `count` of `item`, last slots first. Returns how many were removed.
    int remove(std::string_view item, int count);
    int count(std::string_view item) const;
    bool empty() const;
    void clear();

private:
    int clampEnd(int end) const { return end < 0 || end > size() ? size() : end; }
    std::vector<ItemStack> slots_;
};

// --- moving stacks with the mouse ------------------------------------------------------
// `cursor` is the stack held on the mouse pointer, `slot` the one clicked.

// Left click. Empty hand: pick up the whole slot. Holding a stack: put it into an empty
// slot, top up a slot of the same item (what doesn't fit stays held), or swap with a
// different item.
void leftClickSlot(ItemStack& cursor, ItemStack& slot, const ItemDb& db);
// Right click. Empty hand: pick up half the slot (rounded up). Holding a stack: put one
// into an empty slot or a slot of the same item with room.
void rightClickSlot(ItemStack& cursor, ItemStack& slot, const ItemDb& db);
// Shift-click: moves the slot's stack into `to` (Container::add rules); what doesn't fit
// stays in the slot. Returns how many moved.
int quickMove(ItemStack& slot, Container& to, const ItemDb& db, int begin = 0, int end = -1);

// The player's items: an 8-slot hotbar (slots 0-7, keys 1-8) and a 24-slot backpack
// (slots 8-31), in one container so adding fills the hotbar first.
struct PlayerInventory {
    static constexpr int kHotbarSlots = 8;
    static constexpr int kBackpackSlots = 24;
    static constexpr int kBackpackBegin = kHotbarSlots;

    Container slots{kHotbarSlots + kBackpackSlots};
    int selected = 0;  // hotbar slot in hand: combat reads selectedStack() to equip a weapon

    ItemStack& hotbar(int i) { return slots[i]; }
    ItemStack& backpack(int i) { return slots[kBackpackBegin + i]; }
    const ItemStack& selectedStack() const { return slots[selected]; }
    ItemStack& selectedStack() { return slots[selected]; }

    // Returns how many didn't fit.
    int add(const ItemDb& db, std::string_view item, int count) { return slots.add(db, item, count); }
    int remove(std::string_view item, int count) { return slots.remove(item, count); }
    int count(std::string_view item) const { return slots.count(item); }
};

}  // namespace rpg
