#include "game/play/interaction.h"

#include <cmath>

namespace rpg {

int chooseInteractable(std::span<const Interactable> candidates, engine::Vec3 from, float facingYaw, float range) {
    const engine::Vec2 facing{-std::sin(facingYaw), -std::cos(facingYaw)};
    int best = -1;
    float bestScore = 0.0f;
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        const engine::Vec3 p = candidates[i].position;
        const engine::Vec2 to{p.x - from.x, p.z - from.z};
        const float distance = engine::length(to);
        if (distance > range || std::fabs(p.y - from.y) > kMaxHeightDifference) continue;
        // 1 straight ahead, 0 to the side, -1 behind; right underfoot counts as ahead.
        const float ahead = distance > 0.2f ? engine::dot(to, facing) / distance : 1.0f;
        const float score = distance * (1.0f + 0.75f * (1.0f - ahead));
        if (best < 0 || score < bestScore) {
            best = static_cast<int>(i);
            bestScore = score;
        }
    }
    return best;
}

int Interactions::add(InteractionSource source) {
    sources_.push_back(std::move(source));
    return static_cast<int>(sources_.size()) - 1;
}

void Interactions::update(engine::Vec3 playerPosition, float facingYaw) {
    candidates_.clear();
    for (std::size_t s = 0; s < sources_.size(); ++s) {
        const std::size_t first = candidates_.size();
        if (sources_[s].gather) sources_[s].gather(playerPosition, kRange + 0.5f, candidates_);
        for (std::size_t i = first; i < candidates_.size(); ++i) candidates_[i].source = static_cast<int>(s);
    }
    const int best = chooseInteractable(candidates_, playerPosition, facingYaw, kRange);
    if (best >= 0) {
        target_ = candidates_[static_cast<std::size_t>(best)];
    } else {
        target_.reset();
    }
}

bool Interactions::interact() {
    if (!target_ || target_->source < 0 || target_->source >= static_cast<int>(sources_.size())) return false;
    const Interactable target = *target_;  // the source may change things; work on a copy
    const InteractionSource& source = sources_[static_cast<std::size_t>(target.source)];
    if (source.interact) source.interact(target);
    return true;
}

}  // namespace rpg
