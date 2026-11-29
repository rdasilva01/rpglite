#pragma once

#include <array>
#include <optional>

#include "engine/ui/ui_batch.h"
#include "game/equipment/equipment.h"
#include "game/ui/ui_style.h"

namespace rpg::equipui {

// The inventory window's Equipment panel (game/ui/inventory_screen.cpp places it at the
// top left, over the backpack): a title, one row of slots (head, chest, legs, feet, hands,
// back, amulet, ring: as wide as the backpack's grid) and a stats line under them.
inline constexpr int kStatsRow = 11;  // the stats line under the slots

// The panel's height in UI pixels.
int panelHeight();

struct PanelLayout {
    engine::UiRect panel;
    std::array<engine::UiRect, kEquipSlots> slots;
    engine::UiRect stats;
};
// The panel with its top-left at (x, y) UI pixels, `width` wide (the backpack's).
PanelLayout panelLayout(const ui::Canvas& canvas, int x, int y, int width);

// An empty slot's faint silhouette of what goes there (flat rects: any pass after the frames).
void drawSilhouette(engine::UiBatch& batch, const ui::Canvas& canvas, EquipSlot slot, engine::UiRect rect);
// The stats line (text pass): the defense and how much of each blow it takes off, the
// bonuses at the right; over an empty slot, what goes there.
void drawStats(engine::UiBatch& batch, const ui::Canvas& canvas, engine::UiRect stats, const EquipStats& total,
               std::optional<EquipSlot> hoveredEmpty);

}  // namespace rpg::equipui
