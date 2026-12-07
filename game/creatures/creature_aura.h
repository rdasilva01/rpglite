#pragma once

#include <cstdint>

#include "engine/gfx/particles.h"
#include "engine/math/vec.h"
#include "game/creatures/creature_db.h"

namespace rpg {

// --- what drifts off an elemental creature -------------------------------------------------------
//
// The small effect of an element or an aspect (ElementAura, set per element in the data):
// embers rising off a fire creature, snow off a frost one, sparks, motes, leaves, dust,
// drops, steam, gusts. Particles, in the element's three colors; whether one is emitted
// this tick and where is a hash of (creature id, tick), so a run replays the same.

// What an aura needs to know about a body.
struct AuraBody {
    std::uint64_t id = 0;
    engine::Vec3 feet;     // where it stands
    float facing = 0.0f;
    float height = 1.0f;   // meters, as it stands (scaled)
    float radius = 0.3f;
    float length = 0.6f;
    float power = 0.5f;    // how elemental it is: the share of its parts that carry an element, 0..1
};

// Emits this tick's particles of one element or aspect for one body (none for
// ElementAura::None). `dt` is the tick's length.
void emitAura(const ElementDef& element, const AuraBody& body, std::uint64_t tick, float dt,
              engine::ParticleSystem& particles);

class Creatures;
// The auras of every living creature within `range` of `focus`, elements and aspects.
void emitCreatureAuras(const Creatures& creatures, const CreatureDb& db, engine::Vec3 focus, float range, float dt,
                       engine::ParticleSystem& particles);

}  // namespace rpg
