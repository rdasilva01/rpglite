#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "engine/gfx/color.h"

namespace rpg {

// The single palette for the whole game: pastel tones plus black. Every color in the
// game (texture recipes, sky, fog, UI) refers to an entry here, never a raw RGB value.
enum class Pal : std::uint8_t {
    Black,
    Cream,
    SkyLight, Sky, Blue,
    LavenderLight, Lavender,
    PinkLight, Pink,
    PeachLight, Peach,
    Butter, Yellow,
    MintLight, Mint, Grass, Moss,
    Sand, Dirt, Bark,
    StoneLight, Stone, Slate,
    Count
};

inline constexpr std::array<engine::Rgb8, static_cast<std::size_t>(Pal::Count)> kPalette = {{
    engine::rgbHex(0x1B1A21),  // Black
    engine::rgbHex(0xFFF6E5),  // Cream
    engine::rgbHex(0xD6EEFA),  // SkyLight
    engine::rgbHex(0xAFD8F2),  // Sky
    engine::rgbHex(0x8DB6E3),  // Blue
    engine::rgbHex(0xE2D5F2),  // LavenderLight
    engine::rgbHex(0xBBA8DE),  // Lavender
    engine::rgbHex(0xFADCE5),  // PinkLight
    engine::rgbHex(0xF2AFC4),  // Pink
    engine::rgbHex(0xFFE3CC),  // PeachLight
    engine::rgbHex(0xF8C09B),  // Peach
    engine::rgbHex(0xFFF0B3),  // Butter
    engine::rgbHex(0xF6DC8A),  // Yellow
    engine::rgbHex(0xD9F5DE),  // MintLight
    engine::rgbHex(0xB3E6BF),  // Mint
    engine::rgbHex(0x9FD49A),  // Grass
    engine::rgbHex(0x7DB985),  // Moss
    engine::rgbHex(0xF0DDB8),  // Sand
    engine::rgbHex(0xD8B898),  // Dirt
    engine::rgbHex(0xB4927A),  // Bark
    engine::rgbHex(0xDCD8E2),  // StoneLight
    engine::rgbHex(0xB5B0C0),  // Stone
    engine::rgbHex(0x8F8A9E),  // Slate
}};

constexpr engine::Rgb8 color(Pal entry) {
    return kPalette[static_cast<std::size_t>(entry)];
}

}  // namespace rpg
