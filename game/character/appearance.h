#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "game/character/character_db.h"

namespace rpg {

// Everything that decides how one character looks: race, class or villager role, the
// colors and hair the race allows, and equipment. Build it with defaultAppearance (the
// player) or randomAppearance (villagers: a pure function of a seed), then
// buildCharacter (character_builder.h) turns it into a mesh and rig.
struct Appearance {
    std::string race = "human";
    std::string outfit = "adventurer";  // a class or a villager role (data/characters.txt)
    Pal skin = Pal::PeachLight;
    Pal eyes = Pal::Black;
    std::string hairStyle = "short";
    std::string hairColor = "hair_brown";  // a material
    // Picks among an outfit's alternatives and paint options, and decides optional
    // pieces. 0: the first of everything, always (the player's classes).
    std::uint32_t variation = 0;
    // Bit i set: the race's feature i is present (features with chance < 1 vary).
    std::uint32_t features = ~0u;
    // Equipped items, per slot: a piece replaces the outfit's (kind None takes the slot
    // off). Empty: the outfit's own piece. game/equipment's dress() fills them from what the player wears.
    std::array<std::optional<OutfitPiece>, kSlotCount> equipment;
};

// A worn piece with its paints decided.
struct WornPiece {
    PieceKind kind = PieceKind::None;
    Dye main = Dye::ofColor(Pal::Cream);
    Dye trim = Dye::ofColor(Pal::Umber);
    Dye accent = Dye::ofColor(Pal::Rose);
    float length = 1.0f;
};
using Outfit = std::array<WornPiece, kSlotCount>;

// What the appearance wears: the outfit's pieces (alternatives and options picked by
// `variation`), with equipment replacing them slot by slot. Pure.
Outfit resolveOutfit(const CharacterDb& db, const Appearance& appearance);

// The plain look of a race in an outfit: its first skin, eye and hair colors and hair
// style, and the features most of the race have.
Appearance defaultAppearance(const CharacterDb& db, std::string_view race, std::string_view outfit);

// A villager's look, a pure function of the seed: the race picked by RaceDef::weight
// (unless `race` is given), then skin, eyes, hair, features and outfit options.
Appearance randomAppearance(const CharacterDb& db, std::uint32_t seed, std::string_view outfit,
                            std::string_view race = {});

}  // namespace rpg
