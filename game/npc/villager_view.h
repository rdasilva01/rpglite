#pragma once

#include <cstdint>
#include <unordered_map>
#include <vector>

#include "engine/anim/rig.h"
#include "engine/math/frustum.h"
#include "engine/math/mat4.h"
#include "engine/ui/ui_batch.h"
#include "game/character/character_renderer.h"
#include "game/materials.h"
#include "game/npc/villagers.h"
#include "game/ui/ui_style.h"

namespace rpg {

// The villagers on screen: their character models (built lazily, nearest first, within a
// time budget, and dropped when they leave), the per-frame draw list and speech bubbles.
class VillagerView {
public:
    static constexpr float kDrawDistance = 80.0f;

    // Builds missing models (nearest first, until budgetNs is spent) and drops those of
    // villagers who left.
    void sync(const Villagers& villagers, const CharacterDb& db, const MaterialLookup& layerOf, engine::Vec3 eye,
              std::uint64_t budgetNs);
    // Forget every model (materials or characters reloaded).
    void clear() { models_.clear(); }

    // Appends the villagers within kDrawDistance and the frustum, posed between the last
    // two ticks.
    void collect(const Villagers& villagers, float alpha, const engine::Frustum& frustum, engine::Vec3 eye,
                 const GroundFn& ground, std::vector<CharacterInstance>& out);

    // Speech bubbles over the heads of villagers who are talking.
    void drawBubbles(const Villagers& villagers, float alpha, engine::UiBatch& batch, const ui::Canvas& canvas,
                     const engine::Mat4& viewProj) const;

    int drawn() const { return drawn_; }
    int built() const { return static_cast<int>(models_.size()); }

private:
    std::unordered_map<std::uint64_t, CharacterModel> models_;
    engine::Pose pose_;
    BoneMatrices transforms_;
    int drawn_ = 0;
    int seenChanges_ = -1;
};

}  // namespace rpg
