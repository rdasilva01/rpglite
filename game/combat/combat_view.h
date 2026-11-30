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

class GroundItems;

// Draws combat: the weapon in hand (an outlined one-bone character), forged pieces lying
// on the ground (the same models, laid down), arrows, weapon trails, the bow string and
// magic bolts (into the effects batch), and the overlay: floating damage numbers, enemy
// health bars, the bow's crosshair, the defeat screen.
class CombatView {
public:
    // Forgets the models (materials or items changed); they're rebuilt as needed.
    void clear();

    // The held weapon, into the character draw list: its designed model, or a forged
    // piece's built from its shape (ItemStack::shape).
    void collect(const ItemDef* hand, const ForgedShape& shape, const PlayerController& player,
                 const MaterialLookup& layerOf, std::vector<CharacterInstance>& out);
    // Forged pieces lying in the world (forgedOnGround) within maxDistance of `eye`: their
    // weapon models, outlined like the held one, laid where they rest (weaponLyingDown).
    // After collect, each frame.
    void collectGround(const GroundItems& items, const ItemDb& db, const MaterialLookup& layerOf, float alpha,
                       engine::Vec3 eye, float maxDistance, std::vector<CharacterInstance>& out);
    // Arrows in flight, stuck in things and nocked on the bow, with the lit shader (bound,
    // textures set): one draw each.
    void drawArrows(GLint modelUniform, const PlayerCombat& combat, const PlayerController& player, const ItemDef* hand,
                    const MaterialLookup& layerOf, float alpha, engine::Vec3 eye);
    // Weapon trail, bow string and bolts, as blended effects.
    void appendEffects(engine::FxBatch& batch, const PlayerCombat& combat, const PlayerController& player,
                       const ItemDef* hand, const ForgedShape& shape, float alpha, engine::Vec3 cameraRight,
                       engine::Vec3 cameraUp, engine::Vec3 eye);
    // How many models are cached (designed ones per item, forged ones per piece).
    std::size_t cachedModels() const { return models_.size(); }
    // A forged piece's model neither held nor in view for this many frames is dropped.
    static constexpr std::uint64_t kForgedKeepFrames = 600;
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
        bool forged = false;
        std::uint64_t used = 0;  // the frame it was last held or seen on the ground
        engine::Mat4 lying;      // laid on the ground (weaponLyingDown)
    };
    // By item id, and a forged piece's shape after it ("iron_sword#01...").
    static std::string keyOf(const ItemDef& item, const ForgedShape& shape);
    const Model* model(const ItemDef& item, const ForgedShape& shape, const MaterialLookup& layerOf);
    // Whether the bow is drawn back (the string at the right hand, an arrow nocked).
    bool bowDrawn(const PlayerCombat& combat, float alpha) const;

    std::unordered_map<std::string, std::unique_ptr<Model>> models_;
    std::uint64_t frame_ = 0;
    engine::Mesh arrow_;
    bool showNumbers_ = true;
    bool showBars_ = true;
};

}  // namespace rpg
