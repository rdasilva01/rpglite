#include "game/combat/damage.h"

#include <algorithm>
#include <cmath>

#include "engine/math/hash.h"

namespace rpg {

DamageRoll rollDamage(float base, std::uint32_t swing, std::uint64_t target) {
    const std::uint32_t t = engine::hashCombine(static_cast<std::uint32_t>(target), static_cast<std::uint32_t>(target >> 32));
    const std::uint32_t h = engine::hashCombine(engine::hash32(swing ^ 0xa5c3u), t);
    const float variance = 1.0f + kDamageVariance * (2.0f * engine::unitFloat(h) - 1.0f);
    DamageRoll roll;
    roll.crit = engine::unitFloat(engine::hash32(h)) < kCritChance;
    roll.amount = std::max(1.0f, std::round(base * variance * (roll.crit ? kCritMultiplier : 1.0f)));
    return roll;
}

float hitstopFor(float damage) {
    return std::clamp(0.035f + damage * 0.0028f, 0.035f, 0.12f);
}

GuardResult resolveGuard(bool guarding, float guardAge, float parryWindow, float facing, engine::Vec3 direction) {
    if (!guarding) return GuardResult::None;
    const float len = std::hypot(direction.x, direction.z);
    if (len < 1e-4f) return GuardResult::None;
    // The attacker is at -direction from the player; the player faces (-sin, -cos).
    const float toAttackerX = -direction.x / len, toAttackerZ = -direction.z / len;
    const float cosine = -std::sin(facing) * toAttackerX - std::cos(facing) * toAttackerZ;
    if (cosine < std::cos(kGuardHalfAngle)) return GuardResult::None;
    return guardAge <= parryWindow ? GuardResult::Parry : GuardResult::Block;
}

}  // namespace rpg
