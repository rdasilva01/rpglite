#pragma once

#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "game/items/forged_shape.h"

namespace rpg {

class ItemDb;

// The quality of a forged weapon or tool (game/forging): -1 Flawed, 0 Common, 1 Fine,
// 2 Superior, 3 Masterwork, 4 Legendary. Everything else is always Common (0). What each
// one does (damage, tool power, value, its name and color) is data: `quality` lines in
// data/items.txt (ItemDb::quality).
inline constexpr int kMinQuality = -1;
inline constexpr int kMaxQuality = 4;
inline constexpr int kQualityCount = kMaxQuality - kMinQuality + 1;
inline int clampQuality(int quality) {
    return quality < kMinQuality ? kMinQuality : (quality > kMaxQuality ? kMaxQuality : quality);
}

// Some number of one item, of one quality. Items are referred to by id (ItemDef::id), so
// stacks survive reloading data/items.txt. Stacks only merge with the same item of the
// same quality and shape.
struct ItemStack {
    std::string item;
    int count = 0;
    int quality = 0;  // kMinQuality..kMaxQuality; 0 for anything not forged
    // A piece forged at the anvil (not Quick-crafted): the shape it came off the anvil with,
    // shown by its model and tooltip. Empty: the designed shape.
    ForgedShape shape{};

    bool empty() const { return count <= 0; }
    // The same item, quality and shape: the two can share a slot.
    bool sameKind(const ItemStack& other) const {
        return item == other.item && quality == other.quality && shape == other.shape;
    }
    bool sameKind(std::string_view id, int q, const ForgedShape& s = {}) const {
        return item == id && quality == q && shape == s;
    }
    void clear() {
        item.clear();
        count = 0;
        quality = 0;
        shape = {};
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

    // Adds `count` of `item` (Common): tops up stacks of the same item and quality first,
    // then fills empty slots, each in slot order. Returns how many didn't fit (0 = all added).
    int add(const ItemDb& db, std::string_view item, int count, int begin = 0, int end = -1);
    // The same for a stack of any quality (its item, count, quality and shape).
    int add(const ItemDb& db, const ItemStack& stack, int begin = 0, int end = -1);
    // How many of `item` (Common, or of a quality) would fit; or of a stack's kind (its
    // item, quality and shape).
    int room(const ItemDb& db, std::string_view item, int begin = 0, int end = -1) const;
    int room(const ItemDb& db, std::string_view item, int quality, int begin, int end) const;
    int room(const ItemDb& db, const ItemStack& kind, int begin = 0, int end = -1) const;
    // Removes up to `count` of `item`, of any quality, last slots first (crafting inputs are
    // never forged). Returns how many were removed.
    int remove(std::string_view item, int count);
    // How many of `item` there are, of any quality; or of one quality (any shape).
    int count(std::string_view item) const;
    int count(std::string_view item, int quality) const;
    bool empty() const;
    void clear();

private:
    int clampEnd(int end) const { return end < 0 || end > size() ? size() : end; }
    std::vector<ItemStack> slots_;
};

// --- moving stacks with the mouse ------------------------------------------------------
// `cursor` is the stack held on the mouse pointer, `slot` the one clicked.

// Left click. Empty hand: pick up the whole slot. Holding a stack: put it into an empty
// slot, top up a slot of the same item and quality (what doesn't fit stays held), or swap
// with anything else.
void leftClickSlot(ItemStack& cursor, ItemStack& slot, const ItemDb& db);
// Right click. Empty hand: pick up half the slot (rounded up). Holding a stack: put one
// into an empty slot or a slot of the same item and quality with room.
void rightClickSlot(ItemStack& cursor, ItemStack& slot, const ItemDb& db);
// Shift-click: moves the slot's stack into `to` (Container::add rules, keeping its
// quality and shape); what doesn't fit stays in the slot. Returns how many moved.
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
    int add(const ItemDb& db, const ItemStack& stack) { return slots.add(db, stack); }
    int remove(std::string_view item, int count) { return slots.remove(item, count); }
    int count(std::string_view item) const { return slots.count(item); }
};

}  // namespace rpg
