#include "game/equipment/equipment_save.h"

#include <string>

#include "game/save/save_format.h"
#include "game/save/save_game.h"

namespace rpg {

void writeEquipment(const SaveGame& g, SaveWriter& w) {
    for (int i = 0; i < kEquipSlots; ++i) {
        const ItemStack& stack = g.equipment.slots[i];
        if (stack.empty()) continue;
        w.line("slot").word(equipSlotName(static_cast<EquipSlot>(i))).word(stack.item).i(stack.count);
        writeStackKind(w, stack);  // optional quality and forged shape, as in [inventory]
    }
}

bool readEquipment(SaveLine& l, SaveGame& g) {
    if (l.key() != "slot") return true;
    const std::optional<EquipSlot> slot = parseEquipSlot(l.word());
    ItemStack stack;
    stack.item = l.text();
    stack.count = l.i32();
    readStackKind(l, stack);  // its quality and a forged piece's shape (missing: Common, designed)
    // A slot this game doesn't have (a newer game's) is left out; the item is kept even if
    // this game doesn't know it, like the inventory's.
    if (slot && stack.count > 0 && !stack.item.empty()) g.equipment.at(*slot) = std::move(stack);
    return true;
}

}  // namespace rpg
