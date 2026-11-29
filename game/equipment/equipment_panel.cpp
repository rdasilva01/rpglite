#include "game/equipment/equipment_panel.h"

#include <cmath>
#include <string>

namespace rpg::equipui {
namespace {

// The silhouettes, 16 x 16 like the icons ('x' filled), one per slot in EquipSlot order.
constexpr const char* kSilhouettes[kEquipSlots][16] = {
    {// head: a helmet
     "................", "................", "................", "......xxxx......", "....xxxxxxxx....",
     "...xxxxxxxxxx...", "...xxxxxxxxxx...", "..xxxxxxxxxxxx..", "..xxxxxxxxxxxx..", "..xxx..xx..xxx..",
     "..xxx..xx..xxx..", "..xxx..xx..xxx..", "..xxx......xxx..", "...xx......xx...", "................",
     "................"},
    {// chest: a tunic
     "................", "................", "....xx....xx....", "..xxxxx..xxxxx..", ".xxxxxxxxxxxxxx.",
     ".xxxxxxxxxxxxxx.", ".xxx.xxxxxx.xxx.", ".xx..xxxxxx..xx.", ".....xxxxxx.....", ".....xxxxxx.....",
     ".....xxxxxx.....", "....xxxxxxxx....", "....xxxxxxxx....", "....xxxxxxxx....", "................",
     "................"},
    {// legs: trousers
     "................", "................", "................", "....xxxxxxxx....", "....xxxxxxxx....",
     "....xxxxxxxx....", "....xxx..xxx....", "....xxx..xxx....", "....xxx..xxx....", "....xxx..xxx....",
     "....xxx..xxx....", "....xxx..xxx....", "...xxxx..xxxx...", "................", "................",
     "................"},
    {// feet: a boot
     "................", "................", "................", ".....xxxx.......", ".....xxxx.......",
     ".....xxxx.......", ".....xxxx.......", ".....xxxx.......", ".....xxxx.......", ".....xxxxx......",
     ".....xxxxxxx....", "....xxxxxxxxx...", "....xxxxxxxxx...", "................", "................",
     "................"},
    {// hands: a glove
     "................", "................", ".....xx.xx......", "....xxxxxxx.....", "....xxxxxxx.....",
     "....xxxxxxx.xx..", "....xxxxxxxxxx..", "....xxxxxxxxx...", "....xxxxxxxx....", ".....xxxxxx.....",
     ".....xxxxxx.....", "....xxxxxxxx....", "....xxxxxxxx....", "................", "................",
     "................"},
    {// back: a cape
     "................", "................", ".....xxxxxx.....", "....xx....xx....", "....xxxxxxxx....",
     "...xxxxxxxxxx...", "...xxxxxxxxxx...", "...xxxxxxxxxx...", "..xxxxxxxxxxxx..", "..xxxxxxxxxxxx..",
     "..xxxxxxxxxxxx..", ".xxxxxxxxxxxxxx.", ".xxx.xxxxxx.xxx.", "................", "................",
     "................"},
    {// amulet: a pendant on a chain
     "................", "................", "...x........x...", "...x........x...", "....x......x....",
     "....x......x....", ".....x....x.....", "......xxxx......", ".....xxxxxx.....", "....xxxxxxxx....",
     "....xxxxxxxx....", ".....xxxxxx.....", "......xxxx......", "................", "................",
     "................"},
    {// ring: a band with a stone
     "................", "................", "......xxxx......", ".....xxxxxx.....", "......xxxx......",
     ".....xxxxxx.....", "....xx....xx....", "...xx......xx...", "...x........x...", "...x........x...",
     "...xx......xx...", "....xx....xx....", ".....xxxxxx.....", "................", "................",
     "................"},
};

std::string whole(float v) {
    return std::to_string(static_cast<int>(std::lround(v)));
}

}  // namespace

int panelHeight() {
    return 2 * ui::kPad + ui::kTitle + ui::kSlot + kStatsRow;
}

PanelLayout panelLayout(const ui::Canvas& canvas, int x, int y, int width) {
    PanelLayout l;
    l.panel = canvas.rect(x, y, width, panelHeight());
    const int slotsY = y + ui::kPad + ui::kTitle;
    for (int i = 0; i < kEquipSlots; ++i) {
        l.slots[static_cast<std::size_t>(i)] =
            canvas.rect(x + ui::kPad + i * (ui::kSlot + ui::kSlotGap), slotsY, ui::kSlot, ui::kSlot);
    }
    l.stats = canvas.rect(x + ui::kPad, slotsY + ui::kSlot + 3, width - 2 * ui::kPad, kStatsRow - 3);
    return l;
}

void drawSilhouette(engine::UiBatch& batch, const ui::Canvas& canvas, EquipSlot slot, engine::UiRect rect) {
    const auto index = static_cast<std::size_t>(slot);
    if (index >= static_cast<std::size_t>(kEquipSlots)) return;
    const float u = canvas.px(1.0f);
    const float x0 = rect.x + u * ui::kIconInset, y0 = rect.y + u * ui::kIconInset;
    const engine::Rgba8 shade = ui::rgba(Pal::Dirt, 0.5f);
    for (int row = 0; row < 16; ++row) {
        const char* line = kSilhouettes[index][row];
        for (int col = 0; col < 16;) {  // one rect per run of filled pixels
            if (line[col] != 'x') {
                ++col;
                continue;
            }
            int end = col;
            while (end < 16 && line[end] == 'x') ++end;
            batch.rect({x0 + u * static_cast<float>(col), y0 + u * static_cast<float>(row), u * static_cast<float>(end - col), u},
                       shade);
            col = end;
        }
    }
}

void drawStats(engine::UiBatch& batch, const ui::Canvas& canvas, engine::UiRect stats, const EquipStats& total,
               std::optional<EquipSlot> hoveredEmpty) {
    const int s = canvas.scale;
    const float u = canvas.px(1.0f);
    if (hoveredEmpty) {
        batch.text(stats.x + u, stats.y, std::string(slotHint(*hoveredEmpty)), s, ui::rgba(Pal::Slate));
        return;
    }
    batch.text(stats.x + u, stats.y, statsText(total), s, ui::rgba(total.defense > 0.0f ? Pal::Umber : Pal::Slate));
    // The bonuses at the right of the panel's title row.
    std::string bonus;
    if (total.health > 0.0f) bonus += "+" + whole(total.health) + " health";
    if (total.damage > 0.0f) bonus += (bonus.empty() ? "" : "  ") + std::string("+") + whole(total.damage * 100.0f) + "% damage";
    if (bonus.empty()) return;
    const float titleY = stats.y - u * static_cast<float>(ui::kSlot + 3 + ui::kTitle + 1);
    batch.text(stats.right() - batch.textWidth(bonus, s) - u, titleY, bonus, s, ui::rgba(Pal::Forest));
}

}  // namespace rpg::equipui
