#include "game/equipment/equip_def.h"

#include <array>

#include "engine/core/text.h"

namespace rpg {
namespace {

struct SlotNames {
    std::string_view word;
    std::string_view label;
};
constexpr std::array<SlotNames, kEquipSlots> kSlotNames = {{
    {"head", "Head"},
    {"chest", "Chest"},
    {"legs", "Legs"},
    {"feet", "Feet"},
    {"hands", "Hands"},
    {"back", "Back"},
    {"amulet", "Amulet"},
    {"ring", "Ring"},
}};

std::string slotList() {
    std::string out;
    for (const SlotNames& s : kSlotNames) out += (out.empty() ? "" : "|") + std::string(s.word);
    return out;
}

// key=value, split at the first '='.
bool splitPair(std::string_view word, std::string_view& key, std::string_view& value) {
    const std::size_t eq = word.find('=');
    if (eq == std::string_view::npos || eq == 0 || eq + 1 >= word.size()) return false;
    key = word.substr(0, eq);
    value = word.substr(eq + 1);
    return true;
}

}  // namespace

std::string_view equipSlotName(EquipSlot slot) {
    const auto i = static_cast<std::size_t>(slot);
    return i < kSlotNames.size() ? kSlotNames[i].word : "";
}

std::string_view equipSlotLabel(EquipSlot slot) {
    const auto i = static_cast<std::size_t>(slot);
    return i < kSlotNames.size() ? kSlotNames[i].label : "";
}

std::optional<EquipSlot> parseEquipSlot(std::string_view word) {
    for (std::size_t i = 0; i < kSlotNames.size(); ++i) {
        if (kSlotNames[i].word == word) return static_cast<EquipSlot>(i);
    }
    return std::nullopt;
}

std::optional<Slot> outfitSlot(EquipSlot slot) {
    if (static_cast<int>(slot) < static_cast<int>(Slot::Count)) return static_cast<Slot>(slot);
    return std::nullopt;
}

std::string parseEquipLine(const std::vector<std::string_view>& words, EquipDef& def) {
    const std::optional<EquipSlot> slot = words.size() >= 2 ? parseEquipSlot(words[1]) : std::nullopt;
    if (!slot) return "expected 'equip " + slotList() + " [defense=N] [health=N] [damage=N]'";
    EquipDef out = def;
    out.slot = *slot;
    out.stats = {};
    for (std::size_t i = 2; i < words.size(); ++i) {
        std::string_view key, value;
        const std::optional<float> v = splitPair(words[i], key, value) ? engine::parseFloat(value) : std::nullopt;
        if (!v || *v < 0.0f || *v > 1000.0f) {
            return "equip: expected '<defense|health|damage>=<0..1000>', got '" + std::string(words[i]) + "'";
        }
        if (key == "defense") {
            out.stats.defense = *v;
        } else if (key == "health") {
            out.stats.health = *v;
        } else if (key == "damage") {
            out.stats.damage = *v / 100.0f;  // written in percent
        } else {
            return "equip: unknown stat '" + std::string(key) + "' (defense health damage)";
        }
    }
    def = std::move(out);
    return {};
}

std::string parseWearLine(const std::vector<std::string_view>& words, EquipDef& def) {
    if (words.size() < 2) return "expected 'wear <piece> [main=<paint>] [trim=<paint>] [accent=<paint>] [length=x]'";
    OutfitPiece piece;
    bool found = false;
    for (int k = 1; k < static_cast<int>(PieceKind::Count); ++k) {
        if (pieceKindName(static_cast<PieceKind>(k)) == words[1]) {
            piece.kind = static_cast<PieceKind>(k);
            found = true;
        }
    }
    if (!found) return "wear: unknown piece '" + std::string(words[1]) + "' (see data/characters.txt: hood helmet padded boots...)";
    for (std::size_t i = 2; i < words.size(); ++i) {
        std::string_view key, value;
        if (!splitPair(words[i], key, value)) return "wear: expected key=value, got '" + std::string(words[i]) + "'";
        if (key == "main" || key == "trim" || key == "accent") {
            const std::optional<Dye> paint = parseDye(value);
            if (!paint) return "wear: bad paint '" + std::string(value) + "' (a palette color, a material, skin or hair)";
            std::vector<Dye>& paints = key == "main" ? piece.main : key == "trim" ? piece.trim : piece.accent;
            paints.assign(1, *paint);
        } else if (key == "length") {
            const std::optional<float> v = engine::parseFloat(value);
            if (!v || *v < 0.2f || *v > 3.0f) return "wear: expected length=0.2..3";
            piece.length = *v;
        } else {
            return "wear: unknown key '" + std::string(key) + "' (main trim accent length)";
        }
    }
    def.wear = std::move(piece);
    return {};
}

std::string checkEquip(const EquipDef& def) {
    if (!def.wear) return {};
    if (!def.slot) return "'wear' needs an 'equip <slot>' line";
    const std::optional<Slot> slot = outfitSlot(*def.slot);
    if (!slot) return "a " + std::string(equipSlotName(*def.slot)) + " isn't shown on the figure: no 'wear' line";
    if (pieceSlot(def.wear->kind) != *slot) {
        return "'" + std::string(pieceKindName(def.wear->kind)) + "' is worn on the " +
               std::string(slotName(pieceSlot(def.wear->kind))) + ", not the " + std::string(equipSlotName(*def.slot));
    }
    return {};
}

}  // namespace rpg
