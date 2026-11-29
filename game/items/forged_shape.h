#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace rpg {

// --- the shape a forged piece came off the anvil with ---------------------------------------------
//
// The forging minigame (game/forging) reshapes a bar blow by blow; the shape it ends with
// travels with the item (ItemStack::shape), so the held weapon, its model on the ground and
// the tooltip show the piece that was really made. Compact and plain: kShapeColumns columns
// resampled over the piece's length (forgedShape in game/forging/forge_piece.h), in the
// anvil's units (a cell: one pixel of the bar on the anvil, up to 48 columns long and 14
// rows thick). Empty (length 0) for anything not forged: the designed shape.

inline constexpr int kShapeColumns = 24;
inline constexpr float kShapeUnit = 16.0f;  // thickness and middles are stored in sixteenths of a cell

struct ForgedShape {
    std::uint8_t length = 0;                           // forge columns, first to last (0: no shape)
    std::array<std::uint8_t, kShapeColumns> thick{};   // cells of metal, x16
    std::array<std::uint8_t, kShapeColumns> center{};  // its middle's row from the top, x16
    std::array<std::uint8_t, kShapeColumns> edge{};    // how beveled, 0..255

    bool empty() const { return length == 0; }
    float thickness(int column) const;  // cells
    float middle(int column) const;     // rows from the top
    float bevel(int column) const;      // 0..1

    // At u (0 the handle end .. 1 the far end), linear between column middles and level
    // past the outer ones.
    struct Sample {
        float thick = 0.0f, center = 0.0f, edge = 0.0f;
    };
    Sample at(float u) const;
    // Metal in all (cells: the columns' thickness times their width in forge columns).
    float mass() const;

    bool operator==(const ForgedShape&) const = default;
};

// The shape as one word for saves, stock keys and command lines: hex digits only (no
// spaces, ':', ',', '@' or '#'), a version byte first. "" for no shape.
std::string encodeShape(const ForgedShape& shape);
// Back from encodeShape. nullopt for anything else (bad digits, the wrong size, another
// version): the item then has the designed shape.
std::optional<ForgedShape> decodeShape(std::string_view text);

}  // namespace rpg
