#include "game/equipment/equipment.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "game/items/items.h"

namespace rpg {
namespace {

std::string number(float v) {
    const float r = std::round(v * 10.0f) / 10.0f;
    if (std::fabs(r - std::round(r)) < 0.05f) return std::to_string(static_cast<int>(std::lround(r)));
    std::string s = std::to_string(r);
    return s.substr(0, s.find('.') + 2);
}

std::string percent(float share) {
    return std::to_string(static_cast<int>(std::lround(share * 100.0f))) + "%";
}

}  // namespace

const EquipDef* equipOf(const ItemDb& db, std::string_view item) {
    const ItemDef* def = db.find(item);
    return def && def->equip.wearable() ? &def->equip : nullptr;
}

bool fitsSlot(const ItemDb& db, const ItemStack& stack, EquipSlot slot) {
    if (stack.empty()) return false;
    const EquipDef* def = equipOf(db, stack.item);
    return def && *def->slot == slot;
}

bool clickEquipSlot(ItemStack& cursor, ItemStack& slot, EquipSlot where, const ItemDb& db) {
    if (cursor.empty()) {
        if (slot.empty()) return false;
        cursor = std::move(slot);
        slot.clear();
        return true;
    }
    if (!fitsSlot(db, cursor, where)) return false;
    if (slot.empty()) {
        slot = cursor;  // one of it, with its quality and forged shape
        slot.count = 1;
        if (--cursor.count <= 0) cursor.clear();
        return true;
    }
    if (cursor.count != 1) return false;  // the mouse can't hold two kinds at once
    std::swap(cursor, slot);
    return true;
}

bool unequipInto(ItemStack& slot, Container& inventory, const ItemDb& db, int backpackBegin) {
    if (slot.empty()) return false;
    quickMove(slot, inventory, db, backpackBegin);
    if (!slot.empty()) quickMove(slot, inventory, db, 0, backpackBegin);
    return slot.empty();
}

bool equipFrom(ItemStack& from, PlayerEquipment& equipment, Container& inventory, const ItemDb& db) {
    const EquipDef* def = from.empty() ? nullptr : equipOf(db, from.item);
    if (!def) return false;
    ItemStack& worn = equipment.at(*def->slot);
    if (worn.sameKind(from)) return true;  // already wearing one just like it
    if (from.count == 1) {
        std::swap(from, worn);
        return true;
    }
    // One off a stack: the old piece needs a place of its own.
    if (!worn.empty()) {
        if (inventory.room(db, worn) < worn.count) return false;  // no room: it stays on
        inventory.add(db, worn);
    }
    worn = from;  // one of it, with its quality and forged shape
    worn.count = 1;
    if (--from.count <= 0) from.clear();
    return true;
}

EquipStats pieceStats(const ItemDb& db, const ItemStack& stack) {
    const EquipDef* def = stack.empty() ? nullptr : equipOf(db, stack.item);
    if (!def) return {};
    EquipStats s = def->stats;
    s.defense *= db.quality(stack.quality).defense;
    return s;
}

EquipStats totalStats(const ItemDb& db, const PlayerEquipment& equipment) {
    EquipStats total;
    for (int i = 0; i < kEquipSlots; ++i) {
        const ItemStack& stack = equipment.slots[i];
        if (fitsSlot(db, stack, static_cast<EquipSlot>(i))) total += pieceStats(db, stack);
    }
    return total;
}

float damageAfterDefense(float damage, float defense) {
    return damage * kDefenseHalf / (kDefenseHalf + std::max(0.0f, defense));
}

float blockedShare(float defense) {
    return 1.0f - damageAfterDefense(1.0f, defense);
}

void dress(Appearance& appearance, const ItemDb& db, const PlayerEquipment& equipment) {
    for (std::size_t slot = 0; slot < kSlotCount; ++slot) {
        const ItemStack& stack = equipment.slots[static_cast<int>(slot)];
        if (!fitsSlot(db, stack, static_cast<EquipSlot>(slot))) continue;
        const EquipDef& def = *equipOf(db, stack.item);
        if (def.wear) appearance.equipment[slot] = *def.wear;
    }
}

std::string lookKey(const ItemDb& db, const PlayerEquipment& equipment) {
    std::string key;
    for (std::size_t slot = 0; slot < kSlotCount; ++slot) {
        const ItemStack& stack = equipment.slots[static_cast<int>(slot)];
        if (fitsSlot(db, stack, static_cast<EquipSlot>(slot)) && equipOf(db, stack.item)->wear) key += stack.item;
        key += '|';
    }
    return key;
}

std::string equipKind(const ItemDef& def) {
    if (!def.equip.wearable()) return {};
    const EquipSlot slot = *def.equip.slot;
    std::string kind = std::string(isAccessory(slot) ? "Accessory - " : "Armor - ") + std::string(equipSlotLabel(slot));
    if (def.tier > 0 && !isAccessory(slot)) kind += ", tier " + std::to_string(def.tier);
    return kind;
}

std::vector<EquipLine> equipDetails(const ItemDb& db, const ItemStack& stack, const PlayerEquipment* worn) {
    std::vector<EquipLine> out;
    const EquipDef* def = stack.empty() ? nullptr : equipOf(db, stack.item);
    if (!def) return out;
    const EquipStats s = pieceStats(db, stack);
    if (s.defense > 0.0f) {
        std::string line = "Defense " + number(s.defense);
        if (stack.quality != 0) {
            const QualityDef& q = db.quality(stack.quality);
            const int p = static_cast<int>(std::lround((q.defense - 1.0f) * 100.0f));
            line += "  (base " + number(def->stats.defense) + ", " + q.name + " " + (p >= 0 ? "+" : "") +
                    std::to_string(p) + "%)";
        }
        out.push_back({line, Pal::Black});
    }
    if (s.health > 0.0f) out.push_back({"+" + number(s.health) + " max health", Pal::Black});
    if (s.damage > 0.0f) out.push_back({"+" + percent(s.damage) + " damage dealt", Pal::Black});
    if (worn && s.defense > 0.0f) {
        const ItemStack& there = worn->at(*def->slot);
        const EquipStats now = totalStats(db, *worn);
        if (&there == &stack) {
            out.push_back({"Worn: blows -" + percent(blockedShare(now.defense)) + " in all", Pal::Forest});
        } else {
            EquipStats with = now;
            const EquipStats old = pieceStats(db, there);
            with.defense += s.defense - old.defense;
            const float a = blockedShare(with.defense), b = blockedShare(now.defense);
            const Pal color = a > b + 0.004f ? Pal::Forest : (a < b - 0.004f ? Pal::Rose : Pal::Slate);
            out.push_back({"Worn: blows -" + percent(a) + " (now -" + percent(b) + ")", color});
        }
    }
    return out;
}

std::string statsText(const EquipStats& stats) {
    if (stats.defense <= 0.0f) return "Defense 0";
    return "Defense " + number(stats.defense) + "  blows -" + percent(blockedShare(stats.defense));
}

std::string_view slotHint(EquipSlot slot) {
    switch (slot) {
        case EquipSlot::Head: return "Head: helmets, hoods and caps";
        case EquipSlot::Chest: return "Chest: armor, tunics and robes";
        case EquipSlot::Legs: return "Legs: greaves and trousers";
        case EquipSlot::Feet: return "Feet: boots";
        case EquipSlot::Hands: return "Hands: gauntlets and gloves";
        case EquipSlot::Back: return "Back: cloaks and capes";
        case EquipSlot::Amulet: return "Amulet: worn at the neck";
        case EquipSlot::Ring: return "Ring: one on a finger";
        case EquipSlot::Count: break;
    }
    return {};
}

}  // namespace rpg
