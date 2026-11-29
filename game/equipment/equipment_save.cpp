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
        if (stack.quality != 0) w.i(stack.quality);  // optional, as in [inventory]
    }
}

bool readEquipment(SaveLine& l, SaveGame& g) {
    if (l.key() != "slot") return true;
    const std::optional<EquipSlot> slot = parseEquipSlot(l.word());
    std::string item = l.text();
    const int count = l.i32();
    const int quality = l.done() ? 0 : clampQuality(l.i32());
    // A slot this game doesn't have (a newer game's) is left out; the item is kept even if
    // this game doesn't know it, like the inventory's.
    if (slot && count > 0 && !item.empty()) g.equipment.at(*slot) = {std::move(item), count, quality};
    return true;
}

}  // namespace rpg
