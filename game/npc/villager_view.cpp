#include "game/npc/villager_view.h"

#include <algorithm>
#include <unordered_set>

#include "engine/platform/time.h"
#include "game/ui/hud.h"
#include "game/ui/speech_bubble.h"

namespace rpg {

using engine::Vec3;

void VillagerView::sync(const Villagers& villagers, const CharacterDb& db, const MaterialLookup& layerOf, Vec3 eye,
                        std::uint64_t budgetNs) {
    // Drop the models of villagers who left.
    if (villagers.changes() != seenChanges_) {
        seenChanges_ = villagers.changes();
        std::unordered_set<std::uint64_t> present;
        for (const auto& v : villagers.all()) present.insert(v->resident.id);
        std::erase_if(models_, [&](const auto& entry) { return !present.contains(entry.first); });
    }
    // Build the missing ones, nearest first.
    std::vector<std::pair<float, const Villager*>> missing;
    for (const auto& v : villagers.all()) {
        if (models_.contains(v->resident.id)) continue;
        const float d = engine::length(v->body.position - eye);
        if (d > kDrawDistance + 20.0f) continue;
        missing.emplace_back(d, v.get());
    }
    std::sort(missing.begin(), missing.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    const std::uint64_t start = engine::nowNs();
    for (const auto& [distance, v] : missing) {
        models_[v->resident.id].upload(buildCharacter(db, v->resident.appearance, layerOf));
        if (engine::nowNs() - start > budgetNs) break;
    }
}

void VillagerView::collect(const Villagers& villagers, float alpha, const engine::Frustum& frustum, Vec3 eye,
                           const GroundFn& ground, std::vector<CharacterInstance>& out) {
    drawn_ = 0;
    for (const auto& ptr : villagers.all()) {
        const Villager& v = *ptr;
        if (v.indoors) continue;
        const auto found = models_.find(v.resident.id);
        if (found == models_.end()) continue;
        const CharacterModel& model = found->second;
        const PlayerState body = blendPlayer(v.prevBody, v.body, alpha);
        if (engine::length(body.position - eye) > kDrawDistance) continue;
        const CharacterShape& shape = model.shape();
        const Vec3 p = body.position;
        const float r = std::max({-shape.boundsMin.x, shape.boundsMax.x, -shape.boundsMin.z, shape.boundsMax.z});
        if (!frustum.intersectsBox(p + Vec3{-r, shape.boundsMin.y, -r}, p + Vec3{r, shape.boundsMax.y, r})) continue;

        CharacterInstance c;
        c.model = &model;
        c.world = characterWorld(p, body.facing);
        animateCharacter(shape, model.rig(), blendMotion(v.prevMotion, v.motion, alpha), pose_,
                         footGround(ground, p, body.facing));
        poseMatrices(model.rig(), pose_, transforms_, c.skin);
        c.shadow = blobShadow(p, ground, shape.radius * 1.15f);
        out.push_back(c);
        ++drawn_;
    }
}

void VillagerView::drawBubbles(const Villagers& villagers, float alpha, engine::UiBatch& batch, const ui::Canvas& canvas,
                               const engine::Mat4& viewProj) const {
    for (const auto& ptr : villagers.all()) {
        const Villager& v = *ptr;
        if (v.indoors || v.line.empty() || v.lineAge >= v.lineTime) continue;
        const Vec3 p = engine::lerp(v.prevBody.position, v.body.position, alpha);
        const std::optional<engine::Vec2> at =
            projectToScreen(viewProj, p + Vec3{0.0f, v.height + 0.25f, 0.0f}, canvas.pixelWidth, canvas.pixelHeight);
        if (!at) continue;
        const float fadeIn = std::min(1.0f, v.lineAge / 0.15f);
        const float fadeOut = std::min(1.0f, (v.lineTime - v.lineAge) / 0.4f);
        drawSpeechBubble(batch, canvas, v.resident.name, v.line, *at, std::min(fadeIn, fadeOut));
    }
}

}  // namespace rpg
