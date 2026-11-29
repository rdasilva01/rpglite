#include "game/creatures/creature_view.h"

#include <algorithm>
#include <cmath>

#include "engine/math/scalar.h"
#include "engine/platform/time.h"

namespace rpg {

using engine::Vec3;

std::uint64_t CreatureModels::key(int species, int look, std::uint32_t features) {
    return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(species) & 0xffffffu) << 40) |
           (static_cast<std::uint64_t>(static_cast<std::uint32_t>(look) & 0xffu) << 32) | features;
}

const CreatureModel* CreatureModels::find(std::uint64_t k) const {
    const auto it = models_.find(k);
    return it == models_.end() ? nullptr : it->second.get();
}

const CreatureModel& CreatureModels::get(const CreatureDb& db, int species, int look, std::uint32_t features,
                                         const MaterialLookup& layerOf) {
    const std::uint64_t k = key(species, look, features);
    auto& slot = models_[k];
    if (!slot) {
        slot = std::make_unique<CreatureModel>();
        if (species >= 0 && species < static_cast<int>(db.size())) {
            CreatureBuild built = buildCreature(db.species()[static_cast<std::size_t>(species)], look, features, layerOf);
            CharacterBuild character;
            character.mesh = std::move(built.mesh);
            character.rig = std::move(built.rig);
            character.shape.height = built.shape.height;
            character.shape.radius = built.shape.radius;
            character.shape.boundsMin = built.shape.boundsMin;
            character.shape.boundsMax = built.shape.boundsMax;
            slot->model.upload(character);
            slot->shape = built.shape;
        }
    }
    return *slot;
}

void CreatureView::sync(const Creatures& creatures, const CreatureDb& db, const MaterialLookup& layerOf, Vec3 eye,
                        std::uint64_t budgetNs) {
    std::vector<std::pair<float, const Creature*>> missing;
    for (const auto& c : creatures.all()) {
        if (models_.find(CreatureModels::key(c->species, c->appearance.look, c->appearance.features))) continue;
        const float d = engine::length(c->body.position - eye);
        if (d > kDrawDistance + 20.0f) continue;
        missing.emplace_back(d, c.get());
    }
    if (missing.empty()) return;
    std::sort(missing.begin(), missing.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    const std::uint64_t start = engine::nowNs();
    for (const auto& [distance, c] : missing) {
        models_.get(db, c->species, c->appearance.look, c->appearance.features, layerOf);
        if (engine::nowNs() - start > budgetNs) break;
    }
}

void CreatureView::collect(const Creatures& creatures, float alpha, const engine::Frustum& frustum, Vec3 eye,
                           const GroundFn& ground, std::vector<CharacterInstance>& out) {
    drawn_ = 0;
    for (const auto& ptr : creatures.all()) {
        const Creature& c = *ptr;
        const CreatureModel* m = models_.find(CreatureModels::key(c.species, c.appearance.look, c.appearance.features));
        if (!m || m->model.empty()) continue;
        const PlayerState body = blendPlayer(c.prevBody, c.body, alpha);
        if (engine::length(body.position - eye) > kDrawDistance) continue;
        const float s = c.appearance.scale;
        const CreatureShape& shape = m->shape;
        const Vec3 p = body.position;
        const float r = std::max({-shape.boundsMin.x, shape.boundsMax.x, -shape.boundsMin.z, shape.boundsMax.z}) * s;
        if (!frustum.intersectsBox(p + Vec3{-r, shape.boundsMin.y * s - 0.5f, -r}, p + Vec3{r, shape.boundsMax.y * s, r})) {
            continue;
        }
        // The dead lie still for a while, then sink and shrink away.
        const float fade = c.fade();
        const float sink = engine::clamp((fade - 0.65f) / 0.35f, 0.0f, 1.0f);
        CharacterInstance inst;
        inst.model = &m->model;
        inst.world = creatureWorld(p - Vec3{0.0f, sink * 0.6f * c.height, 0.0f}, body.facing, s * (1.0f - 0.4f * sink));
        animateCreature(shape, m->model.rig(), blendCreatureMotion(c.prevMotion, c.motion, alpha), pose_);
        poseMatrices(m->model.rig(), pose_, transforms_, inst.skin);
        inst.flash = c.flash;
        const bool afloat = ground && ground(p.x, p.z) < p.y - 0.05f && c.motion.swim > 0.5f;
        if (sink < 0.9f && !afloat) {
            const float shadowRadius = std::max(shape.radius, 0.3f * shape.length) * s * 1.1f * (1.0f - sink);
            inst.shadow = blobShadow(p, ground, shadowRadius);
        }
        out.push_back(inst);
        ++drawn_;
    }
}

}  // namespace rpg
