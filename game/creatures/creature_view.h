#pragma once

#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

#include "engine/anim/rig.h"
#include "engine/math/frustum.h"
#include "game/character/character_renderer.h"
#include "game/creatures/creatures.h"
#include "game/materials.h"

namespace rpg {

// A creature model on the GPU, shared by every individual of a species with the same look
// and features.
struct CreatureModel {
    CharacterModel model;
    CreatureShape shape;
};

// Builds and keeps creature models, keyed by (species, look, features).
class CreatureModels {
public:
    static std::uint64_t key(int species, int look, std::uint32_t features);
    const CreatureModel* find(std::uint64_t key) const;
    // Builds it if it's missing.
    const CreatureModel& get(const CreatureDb& db, int species, int look, std::uint32_t features,
                             const MaterialLookup& layerOf);
    void clear() { models_.clear(); }
    int size() const { return static_cast<int>(models_.size()); }

private:
    std::unordered_map<std::uint64_t, std::unique_ptr<CreatureModel>> models_;
};

// The creatures on screen: their models (built lazily, nearest first, within a time
// budget) and the per-frame draw list.
class CreatureView {
public:
    static constexpr float kDrawDistance = 90.0f;

    // Builds missing models, nearest first, until budgetNs is spent.
    void sync(const Creatures& creatures, const CreatureDb& db, const MaterialLookup& layerOf, engine::Vec3 eye,
              std::uint64_t budgetNs);
    // Forget every model (materials or creatures reloaded).
    void clear() { models_.clear(); }

    // Appends the creatures within kDrawDistance and the frustum, posed between the last
    // two ticks. Dead ones sink into the ground at the end.
    void collect(const Creatures& creatures, float alpha, const engine::Frustum& frustum, engine::Vec3 eye,
                 const GroundFn& ground, std::vector<CharacterInstance>& out);

    int drawn() const { return drawn_; }
    int built() const { return models_.size(); }

private:
    CreatureModels models_;
    engine::Pose pose_;
    BoneMatrices transforms_;
    int drawn_ = 0;
};

}  // namespace rpg
