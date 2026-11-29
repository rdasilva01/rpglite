#pragma once

#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "engine/gfx/fx.h"
#include "engine/gfx/mesh.h"
#include "engine/math/mat4.h"
#include "engine/ui/ui_batch.h"
#include "game/character/character_renderer.h"
#include "game/combat/combat.h"
#include "game/combat/weapon_models.h"
#include "game/items/items.h"
#include "game/ui/ui_style.h"

namespace rpg {

// Draws combat: the weapon in hand (an outlined one-bone character), arrows, weapon
// trails, the bow string and magic bolts (into the effects batch), and the overlay:
// floating damage numbers, enemy health bars, the bow's crosshair, the defeat screen.
class CombatView {
public:
    // Forgets the models (materials or items changed); they're rebuilt as needed.
    void clear();

    // The held weapon, into the character draw list.
    void collect(const ItemDef* hand, const PlayerController& player, const MaterialLookup& layerOf,
                 std::vector<CharacterInstance>& out);
    // Arrows in flight, stuck in things and nocked on the bow, with the lit shader (bound,
    // textures set): one draw each.
    void drawArrows(GLint modelUniform, const PlayerCombat& combat, const PlayerController& player, const ItemDef* hand,
                    const MaterialLookup& layerOf, float alpha, engine::Vec3 eye);
    // Weapon trail, bow string and bolts, as blended effects.
    void appendEffects(engine::FxBatch& batch, const PlayerCombat& combat, const PlayerController& player,
                       const ItemDef* hand, float alpha, engine::Vec3 cameraRight, engine::Vec3 cameraUp,
                       engine::Vec3 eye);
    // Options: damage numbers (hits, crits and the player's) and creatures' health bars.
    void setShown(bool numbers, bool bars) {
        showNumbers_ = numbers;
        showBars_ = bars;
    }
    // Damage numbers, health bars, the crosshair and the defeat screen.
    void drawUi(engine::UiBatch& batch, const ui::Canvas& canvas, const engine::Mat4& viewProj,
                const PlayerCombat& combat, const PlayerController& player, const Creatures& creatures, float alpha) const;

private:
    struct Model {
        CharacterModel model;
        WeaponModelData data;  // trail and string points (the mesh is on the GPU)
    };
    const Model* model(const ItemDef& item, const MaterialLookup& layerOf);
    // Whether the bow is drawn back (the string at the right hand, an arrow nocked).
    bool bowDrawn(const PlayerCombat& combat, float alpha) const;

    std::unordered_map<std::string, std::unique_ptr<Model>> models_;
    engine::Mesh arrow_;
    bool showNumbers_ = true;
    bool showBars_ = true;
};

}  // namespace rpg
