#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "game/character/appearance.h"

namespace rpg {

// --- the character editor's rules: what the player may change about their look -----------------
//
// The rows of the editor (race, class, hair style, hair color, skin, eyes, then a row per
// optional feature of the race, such as a dwarf's beard) and the choices each allows: what
// data/characters.txt gives the race (its skins, eyes, hair colors and styles) and every
// playable class. Changing the race keeps what the new race allows and picks its first
// otherwise; features go back to the new race's own. Equipment (Appearance::equipment)
// and the variation are never touched. Pure: tests check it, the editor uses it.

enum class LookField : std::uint8_t { Race, Class, HairStyle, HairColor, Skin, Eyes, Feature };

struct LookRow {
    LookField field = LookField::Race;
    int feature = -1;   // Feature: the race's feature index
    std::string label;  // "Race", "Hair color", "Beard"...
};

// The editor's rows for this look (the optional features follow the race's).
std::vector<LookRow> lookRows(const CharacterDb& db, const Appearance& look);
// The choices a row offers, as ids (Pal names for skin and eyes, "on"/"off" for features).
std::vector<std::string> lookChoices(const CharacterDb& db, const Appearance& look, const LookRow& row);
// Which choice the look has (-1: none of them, e.g. a villager role as the outfit).
int lookChoice(const CharacterDb& db, const Appearance& look, const LookRow& row);
// The row's current value as the editor shows it ("Elf", "Ponytail", "Silver", "Peach light").
std::string lookValueName(const CharacterDb& db, const Appearance& look, const LookRow& row);
// The look with the row's choice moved `step` places (wrapping around).
Appearance stepLook(const CharacterDb& db, const Appearance& look, const LookRow& row, int step);
// The look with every choice the race doesn't allow replaced by its first (an unknown race
// becomes the first race). `resetFeatures`: the race's own features (chance >= 0.5).
Appearance conformLook(const CharacterDb& db, Appearance look, bool resetFeatures = false);
// A random look (race, hair, colors, optional features) in the same class, a pure
// function of the seed; equipment kept.
Appearance randomLook(const CharacterDb& db, const Appearance& look, std::uint32_t seed);

// Display names: "hair_silver" -> "Silver", Pal::PeachLight -> "Peach light".
std::string hairColorName(std::string_view material);
std::string colorName(Pal color);

}  // namespace rpg
