#include "game/play/eating.h"

#include <algorithm>

#include "engine/math/scalar.h"

namespace rpg {

bool Eating::start(const ItemDef& food, int slot, const AttackDef* eat) {
    if (!food.food.edible() || !eat) return false;
    const float windup = std::max(0.0f, eat->windup), active = std::max(0.0f, eat->active);
    const float recovery = std::max(0.0f, eat->recovery);
    duration_ = std::max(0.1f, windup + active + recovery);
    bite_ = windup + active;
    active_ = true;
    bitten_ = false;
    item_ = food.id;
    slot_ = slot;
    time_ = prevTime_ = 0.0f;
    return true;
}

Eating::Event Eating::tick(float dt, int handSlot, std::string_view handItem, bool interrupt) {
    prevTime_ = time_;
    if (!active_) return Event::None;
    // Before the bite anything else stops it (the food stays); after it, only the pose is
    // left, and that just fades.
    if (!bitten_ && (interrupt || handSlot != slot_ || handItem != item_)) {
        active_ = false;
        return Event::Interrupted;
    }
    time_ += dt;
    Event event = Event::None;
    if (!bitten_ && time_ >= bite_) {
        bitten_ = true;
        event = Event::Bite;
    }
    if (time_ >= duration_ || (bitten_ && interrupt)) active_ = false;
    return event;
}

float Eating::normalized(float alpha) const {
    const float t = engine::lerp(prevTime_, time_, alpha);
    return engine::clamp(t / duration_, 0.0f, 1.0f);
}

float Eating::weight(float alpha) const {
    if (!active_ && time_ <= 0.0f) return 0.0f;
    const float t = normalized(alpha);
    if (!active_ && t >= 1.0f) return 0.0f;
    return engine::clamp(std::min(t, 1.0f - t) * 8.0f, 0.0f, 1.0f);
}

}  // namespace rpg
