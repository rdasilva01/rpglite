#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "engine/math/vec.h"
#include "engine/ui/ui_batch.h"
#include "game/menu/save_slots.h"
#include "game/ui/ui_style.h"

namespace engine {
class Input;
class TextureArray;
}  // namespace engine

namespace rpg {

// The Save and Load screens (pause menu): every slot as a card with its thumbnail, name,
// day and time, world seed, the player's race and class, play time and when it was saved.
// Save: the six manual slots; choosing one asks for a name (the place by default) and, for a
// slot in use, to confirm the overwrite. Load: the autosave, the quicksave, the manual slots
// and older saves; choosing one asks to confirm; New game asks for a world seed (random by
// default).
//
// Keys: arrows move, Enter chooses, Esc goes back (or cancels a question); a question with a
// text field takes typed text (Backspace deletes). The mouse clicks; the wheel scrolls.
class SaveScreen {
public:
    enum class Mode { Save, Load };
    struct Context {
        ui::Canvas canvas;
        engine::Vec2 mouse;
        float time = 0.0f;
        const std::vector<SlotSummary>* slots = nullptr;
        const engine::TextureArray* thumbs = nullptr;  // layers by SlotSummary::thumbLayer, 64x36 at the top of each
        bool enabled = true;          // saving is on (off in test runs without --save-dir)
        std::string autoName{};       // a new save's name: where the player is
        std::int64_t now = 0;         // seconds since 1970, for "Today 14:05"
        std::uint32_t randomSeed = 0;  // New game's suggested seed
        std::string_view typed{};     // text typed this tick
    };
    struct Request {
        enum class Kind { None, Back, Save, Load, NewGame };
        Kind kind = Kind::None;
        SlotRef slot;
        std::string name;
        std::uint32_t seed = 0;
    };

    void open(Mode mode, std::optional<SlotRef> focus = std::nullopt);
    Mode mode() const { return mode_; }
    // A question with a text field is open: the game turns text input on.
    bool typing() const { return dialog_ == Dialog::Save || dialog_ == Dialog::NewGame; }

    Request handleInput(const engine::Input& input, const Context& ctx);
    void draw(engine::UiBatch& batch, const Context& ctx) const;

    // --- layout (pure) ---
    // The slots this mode lists, in order (indices into ctx.slots).
    static std::vector<int> entries(Mode mode, const std::vector<SlotSummary>& slots);
    struct Layout {
        engine::UiRect panel;
        engine::UiRect grid;  // where the cards go
        int columns = 1, visibleRows = 1;
        engine::UiRect newGame, back;  // New game: Load only (else empty)
        engine::UiRect help;
    };
    static Layout layout(const ui::Canvas& canvas, Mode mode);
    static engine::UiRect cardRect(const Layout& l, const ui::Canvas& canvas, int index, int scroll);

    // Opens the question for an entry as if it were chosen (scripts, tests).
    void choose(const Context& ctx, int entry);

private:
    enum class Dialog { None, Save, Load, NewGame };
    int buttonCount() const { return mode_ == Mode::Load ? 2 : 1; }
    void keepVisible(const Layout& l, int count);
    Request confirm(const Context& ctx);

    Mode mode_ = Mode::Save;
    int focus_ = 0;   // an entry, or count + i: the buttons
    int scroll_ = 0;  // rows scrolled past
    Dialog dialog_ = Dialog::None;
    int dialogChoice_ = 0;  // the question's buttons: 0 the action (Save, Load, Start), then Random / Cancel
    int dialogEntry_ = -1;
    std::string field_;
    std::string message_;
    engine::Vec2 lastMouse_{-1.0f, -1.0f};
    std::optional<SlotRef> focusRef_;  // a slot to focus once the list is known
    bool fieldFresh_ = false;  // the field holds the suggestion, selected: typing replaces it
    float repeatAt_ = 0.0f;    // a held Backspace deletes again at this time
};

}  // namespace rpg
