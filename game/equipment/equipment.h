#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "game/character/appearance.h"
#include "game/equipment/equip_def.h"
#include "game/items/inventory.h"
#include "game/palette.h"

namespace rpg {

class ItemDb;
struct ItemDef;

// --- the player's equipment: what's worn, the rules for putting it on, what it gives ----------
//
// Pure (no GL), tested in tests/equipment. RpgApp keeps one PlayerEquipment (saved in the
// [equipment] section); the inventory window shows it as a row of slots above the backpack.

struct PlayerEquipment {
    Container slots{kEquipSlots};  // one per EquipSlot, in its order

    ItemStack& at(EquipSlot s) { return slots[static_cast<int>(s)]; }
    const ItemStack& at(EquipSlot s) const { return slots[static_cast<int>(s)]; }
};

// The item's `equip` data, if it's wearable at all (null otherwise, unknown ids too).
const EquipDef* equipOf(const ItemDb& db, std::string_view item);
// Whether a stack may go in that slot: a wearable item of that slot, one of it.
bool fitsSlot(const ItemDb& db, const ItemStack& stack, EquipSlot slot);

// Clicks on an equipment slot with `cursor` held on the mouse (left or right alike: worn
// things are single). Empty hand: take the piece off onto the mouse. Holding something that
// fits: put it on (one of a stack), swapping with what was worn. Anything else: nothing
// happens (false).
bool clickEquipSlot(ItemStack& cursor, ItemStack& slot, EquipSlot where, const ItemDb& db);
// Shift-click on a worn piece: into the inventory, backpack first. False if there's no room.
bool unequipInto(ItemStack& slot, Container& inventory, const ItemDb& db, int backpackBegin);
// Shift-click on an inventory slot holding something wearable: it goes on, and what was worn
// there takes its place in that slot (one of a stack: the old piece goes elsewhere in
// `inventory`, or stays on when there's no room). False when it isn't wearable.
bool equipFrom(ItemStack& from, PlayerEquipment& equipment, Container& inventory, const ItemDb& db);

// What one worn stack gives (its defense scaled by its quality), and everything worn.
EquipStats pieceStats(const ItemDb& db, const ItemStack& stack);
EquipStats totalStats(const ItemDb& db, const PlayerEquipment& equipment);

// Defense softens blows on a curve that never reaches zero: a blow of `damage` lands as
// damage x kDefenseHalf / (kDefenseHalf + defense), so kDefenseHalf defense halves it, twice
// that takes two thirds off. blockedShare is the part taken off (0..1).
inline constexpr float kDefenseHalf = 50.0f;
float damageAfterDefense(float damage, float defense);
float blockedShare(float defense);

// The look: every worn piece with a `wear` replaces the outfit's piece for its slot
// (appearance.equipment). Slots with nothing worn keep the class's own piece.
void dress(Appearance& appearance, const ItemDb& db, const PlayerEquipment& equipment);
// A key that changes exactly when dress() would give another look (the player model is
// rebuilt then).
std::string lookKey(const ItemDb& db, const PlayerEquipment& equipment);

// --- words for the windows ----------------------------------------------------------------------

struct EquipLine {
    std::string text;
    Pal color = Pal::Black;
};
// The tooltip's kind line for a wearable: "Armor - Chest, tier 3", "Accessory - Ring".
std::string equipKind(const ItemDef& def);
// The Shift details: its defense (and quality's share), bonuses, and how much of a blow
// the player's gear would take off with it on ("Worn: blows -32% (now -24%)").
std::vector<EquipLine> equipDetails(const ItemDb& db, const ItemStack& stack, const PlayerEquipment* worn);
// The equipment panel's stats line: "Defense 24  blows -32%  +10 health  +5% damage".
std::string statsText(const EquipStats& stats);
// What an empty slot takes: "Head: helmets, hoods and hats".
std::string_view slotHint(EquipSlot slot);

}  // namespace rpg
