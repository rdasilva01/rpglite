#pragma once

#include <cstdint>
#include <string_view>
#include <vector>

#include "engine/ui/ui_batch.h"
#include "game/items/forged_shape.h"
#include "game/palette.h"
#include "game/ui/ui_style.h"

namespace rpg::ui {

// --- a forged piece's shape as pixel art (the tooltip's Shift details) -----------------------------
//
// The bar as it came off the anvil, seen from the side like in the forging window: two UI
// pixels per cell, inked a UI pixel round, its columns along (the handle end left), the
// rows it covers (cropped to them). Pieces side by side in a shop or a chest compare at a
// glance.

struct Silhouette {
    enum Cell : std::uint8_t { Empty, Metal, Lit, Shade, Glint };  // body, top row, bottom row, a beveled edge
    int width = 0, height = 0;
    std::vector<std::uint8_t> cells;  // row by row from the top
    Cell at(int x, int y) const;
    bool empty() const { return width <= 0 || height <= 0; }
};
// Pure: the cells of a shape (empty for no shape). Columns sample it along its length (the
// forge's columns: as many as it's long), rows as the anvil fills them.
Silhouette silhouetteOf(const ForgedShape& shape);

// The metal's colors (body, lit top, shaded bottom) by the material a weapon's `look` names
// (data/items.txt: metal_copper .. metal_moon); anything else is stone grey.
struct MetalTones {
    Pal body = Pal::Stone, lit = Pal::StoneLight, shade = Pal::Slate;
};
MetalTones metalTones(std::string_view material);
// The metal material of an item tier (2 copper .. 6 moonsteel; "" otherwise): forged armor
// names no `look metal`, its tier says what it was forged from.
std::string_view tierMetal(int tier);

// Its frame (a Sand box with an ink border) and the piece inked inside it, the box's
// top-left at (x, y), screen pixels on the UI grid. silhouetteBox is the box's size.
engine::Vec2 silhouetteBox(const Canvas& canvas, const Silhouette& s);
void drawSilhouette(engine::UiBatch& batch, const Canvas& canvas, const Silhouette& s, MetalTones tones, float x,
                    float y);

}  // namespace rpg::ui
