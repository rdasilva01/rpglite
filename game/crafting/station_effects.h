#pragma once

#include <cstdint>
#include <span>

#include "engine/gfx/particles.h"
#include "engine/math/vec.h"
#include "game/crafting/recipes.h"
#include "game/world/props.h"

namespace rpg {

// --- the stations' fire and work, through the particle system ------------------------------------
// Campfires near the player burn (flames licking up, sparks, a thread of smoke; brighter
// at night), and crafting at a station shows: sparks off the anvil, a puff of flame from
// the furnace's mouth, smoke from the campfire, shavings off the workbench. Every choice is
// a hash of the tick or burst count, so a run replays the same. Pure.
class StationEffects {
public:
    static constexpr float kFireRange = 45.0f;  // campfires farther from the player don't burn visibly

    void tick(float dt, std::span<const engine::Vec3> fires, engine::Vec3 player, float night,
              engine::ParticleSystem& particles);
    // Something was made `times` times at a station standing at `prop` (Hand: at `prop`'s
    // position, a few motes).
    void craftBurst(Station station, const PropInstance& prop, int times, engine::ParticleSystem& particles);

private:
    float roll(std::uint32_t salt, std::uint32_t k) const;

    std::uint32_t ticks_ = 0;
    std::uint32_t bursts_ = 0;
    float flameDebt_ = 0.0f, sparkDebt_ = 0.0f, smokeDebt_ = 0.0f;
};

// The middle of a campfire's flames, for its particles and its light.
engine::Vec3 fireCenter(const PropInstance& campfire);

}  // namespace rpg
