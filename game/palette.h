#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

#include "engine/gfx/color.h"

namespace rpg {

// The single palette for the whole game: pastel tones plus black. Every color in the
// game (texture recipes, sky, fog, UI) refers to an entry here, never a raw RGB value.
// Hue families run light to dark, so material palettes can pick base/shade/highlight.
enum class Pal : std::uint8_t {
    Black, Cream,
    SkyLight, Sky, Blue, Denim,
    LavenderLight, Lavender, Violet,
    PinkLight, Pink, Rose,
    PeachLight, Peach, Clay,
    Butter, Yellow, Ochre,
    MintLight, Mint, Grass, Moss, Forest,
    Sand, Dirt, Bark, Umber,
    StoneLight, Stone, Slate,
    Count
};

struct PalEntry {
    std::string_view name;  // as written in data/materials.txt
    engine::Rgb8 rgb;
};

// Same order as the enum.
inline constexpr std::array<PalEntry, static_cast<std::size_t>(Pal::Count)> kPalette = {{
    {"Black", engine::rgbHex(0x1B1A21)},
    {"Cream", engine::rgbHex(0xFFF6E5)},
    {"SkyLight", engine::rgbHex(0xD6EEFA)},
    {"Sky", engine::rgbHex(0xAFD8F2)},
    {"Blue", engine::rgbHex(0x8DB6E3)},
    {"Denim", engine::rgbHex(0x6F8FC2)},
    {"LavenderLight", engine::rgbHex(0xE2D5F2)},
    {"Lavender", engine::rgbHex(0xBBA8DE)},
    {"Violet", engine::rgbHex(0x9583C2)},
    {"PinkLight", engine::rgbHex(0xFADCE5)},
    {"Pink", engine::rgbHex(0xF2AFC4)},
    {"Rose", engine::rgbHex(0xD98AA3)},
    {"PeachLight", engine::rgbHex(0xFFE3CC)},
    {"Peach", engine::rgbHex(0xF8C09B)},
    {"Clay", engine::rgbHex(0xDB9A7B)},
    {"Butter", engine::rgbHex(0xFFF0B3)},
    {"Yellow", engine::rgbHex(0xF6DC8A)},
    {"Ochre", engine::rgbHex(0xD6B566)},
    {"MintLight", engine::rgbHex(0xD9F5DE)},
    {"Mint", engine::rgbHex(0xB3E6BF)},
    {"Grass", engine::rgbHex(0x9FD49A)},
    {"Moss", engine::rgbHex(0x7DB985)},
    {"Forest", engine::rgbHex(0x5E9A76)},
    {"Sand", engine::rgbHex(0xF0DDB8)},
    {"Dirt", engine::rgbHex(0xD8B898)},
    {"Bark", engine::rgbHex(0xB4927A)},
    {"Umber", engine::rgbHex(0x8C6E5D)},
    {"StoneLight", engine::rgbHex(0xDCD8E2)},
    {"Stone", engine::rgbHex(0xB5B0C0)},
    {"Slate", engine::rgbHex(0x8F8A9E)},
}};

constexpr engine::Rgb8 color(Pal entry) {
    return kPalette[static_cast<std::size_t>(entry)].rgb;
}

constexpr std::optional<engine::Rgb8> findColor(std::string_view name) {
    for (const PalEntry& entry : kPalette) {
        if (entry.name == name) {
            return entry.rgb;
        }
    }
    return std::nullopt;
}

// The palette entry with that name.
constexpr std::optional<Pal> findPal(std::string_view name) {
    for (std::size_t i = 0; i < kPalette.size(); ++i) {
        if (kPalette[i].name == name) return static_cast<Pal>(i);
    }
    return std::nullopt;
}

}  // namespace rpg
