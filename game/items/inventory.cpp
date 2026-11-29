#include "game/items/inventory.h"

#include <algorithm>
#include <utility>

#include "game/items/items.h"

namespace rpg {

int Container::add(const ItemDb& db, std::string_view item, int count, int begin, int end) {
    return add(db, ItemStack{std::string(item), count, 0}, begin, end);
}

int Container::add(const ItemDb& db, const ItemStack& stack, int begin, int end) {
    int count = stack.count;
    const std::string_view item = stack.item;
    if (count <= 0 || item.empty()) return 0;
    end = clampEnd(end);
    const int maxStack = db.maxStack(item);
    for (int i = begin; i < end && count > 0; ++i) {  // top up stacks of the same item and quality
        ItemStack& s = (*this)[i];
        if (s.empty() || !s.sameKind(stack) || s.count >= maxStack) continue;
        const int moved = std::min(count, maxStack - s.count);
        s.count += moved;
        count -= moved;
    }
    for (int i = begin; i < end && count > 0; ++i) {  // then fill empty slots
        ItemStack& s = (*this)[i];
        if (!s.empty()) continue;
        const int moved = std::min(count, maxStack);
        s.item = std::string(item);
        s.count = moved;
        s.quality = stack.quality;
        s.shape = stack.shape;
        count -= moved;
    }
    return count;
}

int Container::room(const ItemDb& db, std::string_view item, int begin, int end) const {
    return room(db, item, 0, begin, end);
}

int Container::room(const ItemDb& db, std::string_view item, int quality, int begin, int end) const {
    return room(db, ItemStack{std::string(item), 1, quality}, begin, end);
}

int Container::room(const ItemDb& db, const ItemStack& kind, int begin, int end) const {
    end = clampEnd(end);
    const int maxStack = db.maxStack(kind.item);
    int room = 0;
    for (int i = begin; i < end; ++i) {
        const ItemStack& s = (*this)[i];
        if (s.empty()) {
            room += maxStack;
        } else if (s.sameKind(kind)) {
            room += std::max(0, maxStack - s.count);
        }
    }
    return room;
}

int Container::remove(std::string_view item, int count) {
    int removed = 0;
    for (int i = size() - 1; i >= 0 && removed < count; --i) {
        ItemStack& s = (*this)[i];
        if (s.empty() || s.item != item) continue;
        const int taken = std::min(count - removed, s.count);
        s.count -= taken;
        removed += taken;
        if (s.count <= 0) s.clear();
    }
    return removed;
}

int Container::count(std::string_view item) const {
    int total = 0;
    for (const ItemStack& s : slots_) {
        if (!s.empty() && s.item == item) total += s.count;
    }
    return total;
}

int Container::count(std::string_view item, int quality) const {
    int total = 0;
    for (const ItemStack& s : slots_) {
        if (!s.empty() && s.item == item && s.quality == quality) total += s.count;
    }
    return total;
}

bool Container::empty() const {
    return std::all_of(slots_.begin(), slots_.end(), [](const ItemStack& s) { return s.empty(); });
}

void Container::clear() {
    for (ItemStack& s : slots_) s.clear();
}

void leftClickSlot(ItemStack& cursor, ItemStack& slot, const ItemDb& db) {
    if (cursor.empty()) {
        cursor = std::move(slot);
        slot.clear();
        return;
    }
    if (slot.empty()) {
        slot = std::move(cursor);
        cursor.clear();
        return;
    }
    if (slot.sameKind(cursor)) {
        const int moved = std::min(cursor.count, std::max(0, db.maxStack(slot.item) - slot.count));
        slot.count += moved;
        cursor.count -= moved;
        if (cursor.count <= 0) cursor.clear();
        return;
    }
    std::swap(cursor, slot);
}

void rightClickSlot(ItemStack& cursor, ItemStack& slot, const ItemDb& db) {
    if (cursor.empty()) {
        if (slot.empty()) return;
        const int half = (slot.count + 1) / 2;
        cursor.item = slot.item;
        cursor.count = half;
        cursor.quality = slot.quality;
        cursor.shape = slot.shape;
        slot.count -= half;
        if (slot.count <= 0) slot.clear();
        return;
    }
    if (slot.empty()) {
        slot.item = cursor.item;
        slot.count = 1;
        slot.quality = cursor.quality;
        slot.shape = cursor.shape;
    } else if (slot.sameKind(cursor) && slot.count < db.maxStack(slot.item)) {
        ++slot.count;
    } else {
        return;
    }
    if (--cursor.count <= 0) cursor.clear();
}

int quickMove(ItemStack& slot, Container& to, const ItemDb& db, int begin, int end) {
    if (slot.empty()) return 0;
    const int left = to.add(db, slot, begin, end);
    const int moved = slot.count - left;
    slot.count = left;
    if (slot.count <= 0) slot.clear();
    return moved;
}

}  // namespace rpg
