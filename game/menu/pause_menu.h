#pragma once

#include <array>
#include <optional>
#include <string>
#include <string_view>

#include "engine/math/vec.h"
#include "engine/ui/ui_batch.h"
#include "game/ui/ui_style.h"

namespace engine {
class Input;
}

namespace rpg {

// The pause menu (Esc in the World view): a column of buttons over the frozen, pixelated
// world. Arrows (or W/S) move, Enter or Space chooses, the mouse points and clicks, Esc
// resumes.
class PauseMenu {
public:
    static constexpr char kNewline = '\n';  // between the info's two lines
    enum class Item { Resume, Guide, Character, Save, Load, Options, Quit, Count };
    static constexpr std::size_t kItems = static_cast<std::size_t>(Item::Count);
    static std::string_view label(Item item);

    struct Layout {
        engine::UiRect panel;
        std::array<engine::UiRect, kItems> buttons;
        float titleY = 0.0f, infoY = 0.0f, hintY = 0.0f;
    };
    static Layout layout(const ui::Canvas& canvas);

    void reset(Item focus = Item::Resume);
    Item focus() const { return static_cast<Item>(focus_); }
    // The item chosen this tick (Esc: Resume), if any.
    std::optional<Item> handleInput(const engine::Input& input, const ui::Canvas& canvas, engine::Vec2 mouse);
    // `info`: two lines about the game under the title ("Brindlemoor", newline, "Day 3, 14:20 - World 42").
    void draw(engine::UiBatch& batch, const ui::Canvas& canvas, std::string_view info) const;

private:
    int focus_ = 0;
    engine::Vec2 lastMouse_{-1.0f, -1.0f};
};

}  // namespace rpg
