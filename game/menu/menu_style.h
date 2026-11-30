#pragma once

#include <cmath>
#include <string>
#include <string_view>

#include "engine/ui/ui_batch.h"
#include "game/palette.h"
#include "game/ui/ui_style.h"

namespace engine {
class Input;
}

namespace rpg::menu {

// Shared pieces of the menu screens (pause menu, options, save and load), in the UI's look:
// Cream panels with an ink border, Sand buttons with a darker lip, Butter for the one the
// keyboard is on, PeachLight under the mouse.

enum class Look { Normal, Hover, Focus, Disabled, Active };

inline constexpr int kButtonHeight = 16;  // UI pixels
inline constexpr int kRowHeight = 13;

// A button's frame (panel pass) and its centered label (text pass).
void drawButtonFrame(engine::UiBatch& batch, const ui::Canvas& canvas, engine::UiRect r, Look look);
void drawButtonLabel(engine::UiBatch& batch, const ui::Canvas& canvas, engine::UiRect r, std::string_view label, Look look);
// Text in a rect, vertically centered on a row, left (align 0), centered (1) or right (2).
void drawRowText(engine::UiBatch& batch, const ui::Canvas& canvas, engine::UiRect r, std::string_view text, Pal color,
                 int align = 0);
// The text cut to fit `width` pixels, ending in "..." when cut.
std::string fitText(const engine::UiBatch& batch, const ui::Canvas& canvas, std::string_view text, float width);
// A rect in UI pixels relative to a panel's top-left corner.
inline engine::UiRect at(const ui::Canvas& c, engine::UiRect panel, int x, int y, int w, int h) {
    return {panel.x + c.px(static_cast<float>(x)), panel.y + c.px(static_cast<float>(y)), c.px(static_cast<float>(w)),
            c.px(static_cast<float>(h))};
}
// Snaps a value in pixels to the UI pixel grid.
inline float snap(const ui::Canvas& c, float v) {
    const float u = c.px(1.0f);
    return std::round(v / u) * u;
}

// Menu keys (fixed, whatever the bindings): arrows, Enter or Space to choose, Esc back.
struct Nav {
    int dy = 0;  // -1 up, +1 down
    int dx = 0;  // -1 left, +1 right
    bool choose = false;
    bool back = false;
    bool tab = false;  // Tab: the next tab (Shift: the previous one)
    bool clear = false;  // Backspace / Delete
};
// `typing`: a text field has the keys, so letters and Space don't navigate.
Nav readNav(const engine::Input& input, bool typing = false);

}  // namespace rpg::menu
