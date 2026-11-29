#pragma once

#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "engine/math/vec.h"
#include "engine/ui/ui_batch.h"
#include "game/menu/settings.h"
#include "game/palette.h"
#include "game/ui/ui_style.h"

namespace engine {
class Input;
}

namespace rpg {

// Options (from the pause menu): tabs Controls, Gameplay, Video and Interface. Every change
// applies at once (the game re-reads the settings when handleInput says Changed).
//
// Keys: Up/Down move between the tab bar, the rows and the buttons; Left/Right change a
// value (or switch tabs on the tab bar, or cells on Controls); Tab switches tabs; Enter
// chooses; Esc goes back. The mouse clicks tabs, values (left half: down, right half: up)
// and cells; the wheel scrolls.
//
// Controls lists every action with two cells: choose one, then press a key or mouse button
// (Esc cancels, Backspace clears the cell). A key another action has asks: swap them, take
// it from the other action, or cancel.
class OptionsScreen {
public:
    struct Context {
        ui::Canvas canvas;
        engine::Vec2 mouse;  // pixels
        int fitScale = 3;    // the largest UI scale that fits the window (UI scale's Auto)
        float time = 0.0f;   // seconds, for blinking
    };
    enum class Result { None, Changed, Back };

    void open(OptionsTab tab);
    OptionsTab tab() const { return tab_; }
    bool capturing() const { return capturing_; }
    bool conflictOpen() const { return conflict_.has_value(); }

    Result handleInput(const engine::Input& input, GameSettings& settings, const Context& ctx);
    void draw(engine::UiBatch& batch, const GameSettings& settings, const Context& ctx) const;

    // --- layout (pure) ---
    struct Layout {
        engine::UiRect panel;
        std::array<engine::UiRect, static_cast<std::size_t>(OptionsTab::Count)> tabs;
        engine::UiRect body;
        int visibleRows = 0;
        engine::UiRect help;
        engine::UiRect reset, back;
    };
    static Layout layout(const ui::Canvas& canvas);
    // A row of the Controls tab: a group heading, or an action.
    struct ControlRow {
        bool heading = false;
        std::string_view text;
        Action action = Action::Count;
    };
    static const std::vector<ControlRow>& controlRows();
    // A setting row's value box, and a control row's two cells, inside a row rect.
    static engine::UiRect valueBox(const ui::Canvas& canvas, engine::UiRect row);
    static engine::UiRect cellBox(const ui::Canvas& canvas, engine::UiRect row, int slot);
    // Starts rebinding (action, slot) as if its cell were chosen (scripts, tests).
    void beginCapture(Action action, int slot);

private:
    int rowCount() const;
    bool rowFocusable(int row) const;
    void moveFocus(int dy);
    void keepVisible(const Layout& l);
    engine::UiRect rowRect(const Layout& l, int row) const;  // empty if scrolled out
    void say(std::string text, Pal color);
    Result finishCapture(GameSettings& settings, Binding binding);

    OptionsTab tab_ = OptionsTab::Gameplay;
    int focus_ = 0;   // -1: the tab bar; 0..rows-1: a row; rows: the buttons
    int column_ = 0;  // Controls: which cell; buttons: Reset (0) or Back (1)
    int scroll_ = 0;  // rows scrolled past
    bool capturing_ = false;
    Action captureAction_ = Action::Count;
    int captureSlot_ = 0;
    int captureTicks_ = 0;
    struct Conflict {
        Action action;
        int slot;
        Binding binding;
        Bindings::Use other;
        int choice = 0;  // 0 swap, 1 replace, 2 cancel
    };
    std::optional<Conflict> conflict_;
    std::string message_;
    Pal messageColor_ = Pal::Umber;
    engine::Vec2 lastMouse_{-1.0f, -1.0f};
};

}  // namespace rpg
