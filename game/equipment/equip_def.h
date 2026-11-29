#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "game/character/character_db.h"

namespace rpg {

// --- what an item is when worn (data/items.txt: `equip` and `wear`) ----------------------------
//
// Plain data with no dependency on the item database, so ItemDef can hold it. The rules
// (slots, clicks, defense, the look) are in game/equipment/equipment.h.

// Where something is worn. The first six are the outfit's slots (Slot, in the same order):
// a piece worn there replaces the class's own piece for that slot. The accessories (amulet,
// ring) only give their stats; they don't show on the figure.
enum class EquipSlot : std::uint8_t { Head, Chest, Legs, Feet, Hands, Back, Amulet, Ring, Count };
inline constexpr int kEquipSlots = static_cast<int>(EquipSlot::Count);
static_assert(static_cast<int>(EquipSlot::Head) == static_cast<int>(Slot::Head) &&
                  static_cast<int>(EquipSlot::Chest) == static_cast<int>(Slot::Chest) &&
                  static_cast<int>(EquipSlot::Legs) == static_cast<int>(Slot::Legs) &&
                  static_cast<int>(EquipSlot::Feet) == static_cast<int>(Slot::Feet) &&
                  static_cast<int>(EquipSlot::Hands) == static_cast<int>(Slot::Hands) &&
                  static_cast<int>(EquipSlot::Back) == static_cast<int>(Slot::Back),
              "the outfit slots come first, in Slot's order");

std::string_view equipSlotName(EquipSlot slot);   // "head" ... "ring" (the data files' word)
std::string_view equipSlotLabel(EquipSlot slot);  // "Head" ... "Ring"
std::optional<EquipSlot> parseEquipSlot(std::string_view word);
// The outfit slot a piece worn here replaces (head .. back); none for accessories.
std::optional<Slot> outfitSlot(EquipSlot slot);
// Accessories (amulet, ring) rather than armor.
inline bool isAccessory(EquipSlot slot) { return slot == EquipSlot::Amulet || slot == EquipSlot::Ring; }

// What wearing something gives. Defense softens every blow (see damageAfterDefense); a
// forged piece's quality scales its defense (QualityDef::defense). The bonuses are small
// extras, mostly on accessories.
struct EquipStats {
    float defense = 0.0f;
    float health = 0.0f;  // more max health
    float damage = 0.0f;  // a share more damage dealt (0.05: +5%)

    EquipStats& operator+=(const EquipStats& o) {
        defense += o.defense;
        health += o.health;
        damage += o.damage;
        return *this;
    }
    bool any() const { return defense > 0.0f || health > 0.0f || damage > 0.0f; }
};

// An item's `equip` and `wear` lines.
struct EquipDef {
    std::optional<EquipSlot> slot;   // empty: not wearable
    EquipStats stats;
    std::optional<OutfitPiece> wear;  // the outfit piece it shows as (head .. back); empty: nothing shown

    bool wearable() const { return slot.has_value(); }
};

// Parses `equip <slot> [defense=N] [health=N] [damage=N]` (damage in percent) and `wear
// <piece> [main=<paint>] [trim=<paint>] [accent=<paint>] [length=x]` (words[0] is the key)
// into `def`. Returns what's wrong, empty when the line is fine.
std::string parseEquipLine(const std::vector<std::string_view>& words, EquipDef& def);
std::string parseWearLine(const std::vector<std::string_view>& words, EquipDef& def);
// After an item is read: its `wear` piece belongs in its `equip` slot (and needs one).
std::string checkEquip(const EquipDef& def);

}  // namespace rpg
