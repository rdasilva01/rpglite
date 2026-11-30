#pragma once

#include <string_view>
#include <vector>

#include "engine/gfx/color.h"
#include "engine/ui/ui_batch.h"
#include "game/items/inventory.h"
#include "game/palette.h"

namespace rpg {

class Items;
class ItemDb;

// Shared look and metrics of the game's UI. Layout is in UI pixels: one UI pixel is
// `scale` screen pixels, so everything (font, icons, borders) stays on one pixel grid.
namespace ui {

// The UI is laid out to fit this many UI pixels; the scale is the largest whole number
// that fits the window (engine::uiScaleToFit): 3 at 1600x900, 4 at 1920x1080.
inline constexpr int kDesignWidth = 400;
inline constexpr int kDesignHeight = 240;

inline constexpr int kSlot = 20;     // slot size, with its border
inline constexpr int kSlotGap = 2;   // between slots
inline constexpr int kIconInset = 2;  // 16 px icon inside a 20 px slot
inline constexpr int kPad = 6;       // inside panels
inline constexpr int kTitle = 11;    // title row height (font height + gap)
inline constexpr int kMargin = 10;   // from the screen edges

engine::Rgba8 rgba(Pal entry, float alpha = 1.0f);

// The mouse cursor: a pixel-art arrow in the palette (ink outline, Cream body, a Butter
// edge), `scale` screen pixels per art pixel, the hot spot at its tip.
struct CursorImage {
    int width = 0, height = 0, hotX = 0, hotY = 0;
    std::vector<engine::Rgba8> pixels;  // width x height, row 0 at the top
};
CursorImage cursorImage(int scale);

// The UI scale chosen in Options (0: the largest whole scale that fits, the default). A
// chosen scale never goes above the one that fits.
void setScaleSetting(int scale);
int scaleSetting();

// The screen in UI pixels.
struct Canvas {
    int scale = 1;
    int pixelWidth = 0;
    int pixelHeight = 0;

    static Canvas forWindow(int pixelWidth, int pixelHeight);
    // The same screen one whole scale smaller (never below 2, nor above this one's): small
    // labels over the world (interaction prompts, gathering hints) stay crisp and readable
    // without covering the scene. 2 at 1600x900, 3 at 1080p.
    Canvas compact() const { return {scale > 2 ? scale - 1 : scale, pixelWidth, pixelHeight}; }
    int width() const { return pixelWidth / scale; }  // in UI pixels
    int height() const { return pixelHeight / scale; }
    // A rect given in UI pixels, in screen pixels.
    engine::UiRect rect(int x, int y, int w, int h) const {
        const auto s = static_cast<float>(scale);
        return {static_cast<float>(x) * s, static_cast<float>(y) * s, static_cast<float>(w) * s,
                static_cast<float>(h) * s};
    }
    float px(float units) const { return units * static_cast<float>(scale); }
};

// The cursor arrow's art is kCursorArtWidth x kCursorArtHeight art pixels, hanging down and
// right from its tip (the hot spot), cursorScale(canvas) screen pixels each: one under the
// UI's scale, at least 2.
inline constexpr int kCursorArtWidth = 11;
inline constexpr int kCursorArtHeight = 16;
inline int cursorScale(const Canvas& c) { return c.scale - 1 > 2 ? c.scale - 1 : 2; }

// Where an item tooltip w x h (screen pixels) goes with the mouse at `mouse`: up and left of
// the cursor's tip, close, its bottom-right corner kTooltipGap UI pixels from it, so the
// space up and right stays clear; where that's off the screen it flips below and/or to the
// right (below and right: clear of the arrow, which hangs down-right from the tip). Kept on
// screen and snapped to the UI pixel grid. Pure.
inline constexpr int kTooltipGap = 3;
engine::UiRect tooltipRect(const Canvas& canvas, engine::Vec2 mouse, float w, float h);

// The hotbar row, shared by the HUD and the inventory window (which puts its own
// hotbar row in the same place): slot i's rect in UI pixels.
inline constexpr int kHotbarSlots = 8;
inline int hotbarWidth() { return kHotbarSlots * kSlot + (kHotbarSlots - 1) * kSlotGap; }
inline int hotbarX(const Canvas& c) { return (c.width() - hotbarWidth()) / 2; }
inline int hotbarY(const Canvas& c) { return c.height() - kMargin - kSlot; }
inline engine::UiRect hotbarSlot(const Canvas& c, int i) {
    return c.rect(hotbarX(c) + i * (kSlot + kSlotGap), hotbarY(c), kSlot, kSlot);
}

enum class SlotLook { Normal, Hover, Selected };

// Pastel panel with a black ink border.
void drawPanel(engine::UiBatch& batch, const Canvas& canvas, engine::UiRect r, Pal fill = Pal::Cream);
// A slot's frame (draw in the panel pass).
void drawSlot(engine::UiBatch& batch, const Canvas& canvas, engine::UiRect r, SlotLook look);
// The stack's icon inside a slot rect (icon pass).
void drawStackIcon(engine::UiBatch& batch, const Canvas& canvas, const Items& items, const ItemStack& stack,
                   engine::UiRect slot);
// A forged piece's quality on its slot (not for Common): a frame just inside the slot and a
// pip in its top-left corner, in the quality's color (flat rects: any pass after the
// slot's frame). drawStackIcon draws it.
void drawQualityMark(engine::UiBatch& batch, const Canvas& canvas, const ItemDb& db, int quality, engine::UiRect slot);
// Its count in the slot's bottom-right corner, when more than one (text pass).
void drawStackCount(engine::UiBatch& batch, const Canvas& canvas, const ItemStack& stack, engine::UiRect slot);
// A small gold coin (kCoinSize UI pixels square, inked), its top-left at (x, y): beside
// prices and the wallet. Flat rects only, so it joins any draw.
inline constexpr int kCoinSize = 7;
void drawCoin(engine::UiBatch& batch, const Canvas& canvas, float x, float y);
// A number followed by a coin, with the number's top-left at (x, y) (screen pixels, on the
// UI grid). Returns the width. `outlined`: the text outlined in black, for over the world.
float drawCoins(engine::UiBatch& batch, const Canvas& canvas, float x, float y, int coins, Pal color,
                bool outlined = false);
float coinsWidth(const engine::UiBatch& batch, const Canvas& canvas, int coins);
// A key cap such as [E]: a small box with the key's letter (panel pass + text pass).
engine::UiRect keyCapRect(const engine::UiBatch& batch, const Canvas& canvas, float x, float y, std::string_view key);
void drawKeyCapFrame(engine::UiBatch& batch, const Canvas& canvas, engine::UiRect r);
void drawKeyCapText(engine::UiBatch& batch, const Canvas& canvas, engine::UiRect r, std::string_view key);

}  // namespace ui
}  // namespace rpg
