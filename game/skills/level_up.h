#pragma once

#include <cstdint>

#include "engine/math/vec.h"

namespace engine {
class ParticleSystem;
}

namespace rpg {

// The moment a skill levels up: a ring of sparkles racing out around the player's feet, a
// column of them rising around the body, and a burst over the head, in Butter, Yellow and
// Cream. Deterministic in `seed`.
void levelUpBurst(engine::ParticleSystem& particles, engine::Vec3 feet, float height, std::uint32_t seed);

}  // namespace rpg
