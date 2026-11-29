#pragma once

#include <string>
#include <vector>

#include "engine/ui/ui_batch.h"
#include "game/forging/forging.h"
#include "game/ui/ui_style.h"

namespace engine {
class Input;
}

namespace rpg {

class Items;

// The forging window: the hot bar on the anvil seen from the side as pixel art (glowing by
// its heat: Butter, Peach, Rose, Pink, then Stone cold) over the faint outline of the
// target shape, the heat bar, the power meter with its swinging needle and green zone, the
// techniques the smith knows as buttons, the class's instructions with what's done so far,
// the tricks known, and after the quench the reveal: the piece, its quality's name, the
// score and what was discovered. Sparks and a flash on every blow.
//
// Mouse: a technique button picks it; a click on the bar aims the blow there, a second
// click (or Space) strikes with the needle where it is; RMB cancels the aim. Reheat and
// Quench are buttons; Done closes the reveal. handleInput only asks: Forging does it.
class ForgeScreen {
public:
    static constexpr int kWidth = 388, kHeight = 232;  // the window, UI px
    static constexpr int kCell = 5;                    // one cell of the bar, UI px
    static constexpr int kButtonW = 58, kButtonH = 15;

    struct Context {
        const Forging& forging;
        const Items& items;
        ui::Canvas canvas;
        engine::Vec2 mouse;  // pixels
        bool furnaceNear = false;
        float hour = 12.0f;
    };

    // A button: a technique (Select or Act), Reheat, Quench or Done.
    struct Button {
        ForgeRequest::Kind kind = ForgeRequest::Kind::None;
        std::string technique;
        std::string label;
        engine::UiRect rect;
    };
    struct Layout {
        engine::UiRect panel, view, heat, meter, hint, describe, steps, tricks, reveal;
        std::vector<Button> buttons;
    };
    // Where everything goes (pure): the buttons for the techniques the smith can use on
    // this piece's metal, or the reveal's Done once it's quenched.
    static Layout layout(const ui::Canvas& canvas, const Forging& forging);

    void open();
    void close() { open_ = false; }
    bool isOpen() const { return open_; }

    // Sparks and the flash after each blow (following Forging::blows()).
    void tick(float dt, const Forging& forging);
    ForgeRequest handleInput(const engine::Input& input, const Context& ctx) const;
    void draw(engine::UiBatch& batch, const Context& ctx) const;
    // The column under a screen point, or a negative number off the anvil view.
    static float columnAt(const Layout& layout, const ui::Canvas& canvas, engine::Vec2 point);

private:
    struct Spark {
        float x, y, vx, vy, age, life;
        Pal color;
    };
    void drawPiece(engine::UiBatch& batch, const Context& ctx, const Layout& l) const;
    void drawRight(engine::UiBatch& batch, const Context& ctx, const Layout& l) const;
    void drawReveal(engine::UiBatch& batch, const Context& ctx, const Layout& l) const;

    bool open_ = false;
    int blows_ = 0;
    float flash_ = 99.0f;   // seconds since the last blow
    float flashX_ = 0.0f;   // ...and where it landed (columns)
    bool cracked_ = false;
    float reveal_ = 0.0f;   // seconds since the reveal began
    std::vector<Spark> sparks_;
    std::uint32_t sparkSeed_ = 1;
};

}  // namespace rpg
