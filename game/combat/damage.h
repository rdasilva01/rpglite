#pragma once

#include <cstdint>

#include "engine/math/vec.h"

namespace rpg {

// --- damage and guarding: pure rules ----------------------------------------------------

inline constexpr float kCritChance = 0.1f;
inline constexpr float kCritMultiplier = 1.6f;
inline constexpr float kDamageVariance = 0.1f;  // +-10%

struct DamageRoll {
    float amount = 0.0f;
    bool crit = false;
};

// One blow on one target: `base` (weapon damage x attack multiplier x charge) with a
// little variance and a kCritChance chance of a critical hit, all from a hash of (swing,
// target): the same swing always rolls the same on the same target, and differently on
// the next one. Never below 1.
DamageRoll rollDamage(float base, std::uint32_t swing, std::uint64_t target);

// Seconds of hit-stop for a blow of this much damage (heavier blows freeze longer).
float hitstopFor(float damage);

enum class GuardResult : std::uint8_t { None, Block, Parry };
inline constexpr float kGuardHalfAngle = 1.3f;  // radians either side of the facing a guard covers

// Whether a raised guard catches a blow arriving along `direction` (horizontal, attacker
// to player): only from the front. A guard raised at most `parryWindow` seconds before
// the blow (`guardAge`) parries it.
GuardResult resolveGuard(bool guarding, float guardAge, float parryWindow, float facing, engine::Vec3 direction);

}  // namespace rpg
