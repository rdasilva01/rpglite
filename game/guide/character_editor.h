#pragma once

#include <memory>
#include <vector>

#include "engine/anim/rig.h"
#include "engine/gfx/texture_array.h"
#include "engine/math/mat4.h"
#include "engine/platform/input.h"
#include "engine/ui/ui_batch.h"
#include "game/character/character_renderer.h"
#include "game/guide/character_edit.h"
#include "game/lighting.h"
#include "game/materials.h"
#include "game/ui/ui_style.h"

namespace rpg {

// The character editor: the player's look, changed row by row (race, class, hair, hair
// color, skin, eyes, the race's optional features) with arrows, beside a live preview of
// the figure idling and turning on a little stage (drag it to turn it). Apply keeps the new
// look (RpgApp::setPlayerAppearance), Cancel (or Esc) the old one; Random rolls a look in
// the same class. The rules are character_edit.h's. Keys: Up/Down (W/S) pick a row,
// Left/Right (A/D) change it, Enter applies, Esc cancels.
//
// It draws in three steps around the 3D preview: drawPanel (the window and the stage's
// backdrop), drawPreview (the figure, in the stage's viewport), drawOverlay (the words over
// the stage).
class CharacterEditor {
public:
    bool isOpen() const { return open_; }
    void open(const CharacterDb& db, const Appearance& current);
    void close();

    struct Context {
        const CharacterDb& db;
        ui::Canvas canvas;
        engine::Vec2 mouse;  // window pixels
        const engine::TextureArray* materials = nullptr;  // hair color swatches
        MaterialLookup layerOf;
        bool toggle = false;  // the editor's own key (Action::Character) was pressed: it cancels
    };
    enum class Action { None, Apply, Cancel };
    Action handleInput(const engine::Input& input, const Context& ctx);
    void tick(float dt);

    const Appearance& look() const { return look_; }
    const Appearance& original() const { return original_; }
    // Changes the look shown (scripts and tests); the preview rebuilds.
    void setLook(const CharacterDb& db, Appearance look);
    // A row's choice moved by `step` (as the arrows do).
    void step(const CharacterDb& db, int row, int step);

    struct RowView {
        engine::UiRect rect;   // the whole row
        engine::UiRect left;   // the "<" arrow
        engine::UiRect right;  // the ">" arrow
        engine::UiRect value;  // between them
    };
    struct Layout {
        engine::UiRect panel;
        engine::UiRect stage;  // the preview's viewport
        std::vector<RowView> rows;
        engine::UiRect random, cancel, apply;
        engine::UiRect help;   // the keys, under the rows
    };
    static Layout layout(const ui::Canvas& canvas, int rows);

    void drawPanel(engine::UiBatch& batch, const Context& ctx) const;
    // The figure on the stage (builds its model when the look changed). GL: the viewport is
    // the stage's while it draws, the depth buffer is cleared first.
    void drawPreview(CharacterRenderer& renderer, const Context& ctx, const LightingSettings& lighting, float alpha);
    void drawOverlay(engine::UiBatch& batch, const Context& ctx) const;

private:
    struct StageCamera {
        engine::Mat4 viewProj;
        engine::Vec3 eye;
        float horizon = 0.4f;  // where the horizon crosses the stage, 0 top .. 1 bottom
        float outline = 0.018f;
    };
    StageCamera camera(const Layout& layout, const ui::Canvas& canvas) const;

    bool open_ = false;
    Appearance original_;
    Appearance look_;
    int row_ = 0;
    std::uint32_t randoms_ = 0;
    std::unique_ptr<CharacterModel> model_;
    bool dirty_ = true;
    engine::Pose pose_;
    BoneMatrices transforms_{};
    float time_ = 0.0f, prevTime_ = 0.0f;
    float turn_ = 0.0f, prevTurn_ = 0.0f;
    bool dragging_ = false;
    float dragX_ = 0.0f;
    float idle_ = 0.0f;  // seconds since the last drag: turning resumes after a moment
};

}  // namespace rpg
