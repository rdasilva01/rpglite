#pragma once

#include <cstdint>
#include <vector>

#include "engine/math/vec.h"
#include "game/combat/weapons.h"
#include "game/player/player.h"
#include "game/world/collision.h"

namespace rpg {

class Creatures;

// --- arrows and magic bolts ----------------------------------------------------------------

struct Projectile {
    std::uint32_t id = 0;
    int def = -1;  // index into WeaponDb::projectiles
    ProjectileDef::Look look = ProjectileDef::Look::Arrow;
    engine::Vec3 position, previous, velocity;  // position: the point (arrows) or the middle (bolts)
    float damage = 0.0f, knockback = 0.0f, slow = 0.0f;
    float age = 0.0f;                // seconds in flight
    float stuck = -1.0f;             // seconds stuck in the ground or a prop (-1: flying)
    engine::Vec3 stuckDirection;     // its direction when it struck (stuck arrows keep it)
    std::uint64_t target = 0;        // homing target (a creature id), 0: none
    std::uint32_t swing = 0;         // the shot's id (damage rolls)
    WeaponClass weapon = WeaponClass::None;  // what shot it (skills train by it)

    bool flying() const { return stuck < 0.0f; }
};

struct ProjectileHit {
    std::uint32_t projectile = 0;
    int def = -1;
    std::uint64_t creature = 0;
    engine::Vec3 position;   // where it struck
    engine::Vec3 direction;  // unit, its flight direction
    float damage = 0.0f, knockback = 0.0f, slow = 0.0f;
    std::uint32_t swing = 0;
    WeaponClass weapon = WeaponClass::None;
};

// What happened this tick, for damage and effects.
struct ProjectileEvents {
    std::vector<ProjectileHit> hits;
    std::vector<engine::Vec3> stuck;    // arrows that sank into the ground or a prop
    std::vector<engine::Vec3> fizzled;  // bolts that hit the ground or ran out of time
    void clear() {
        hits.clear();
        stuck.clear();
        fizzled.clear();
    }
};

struct ProjectileWorld {
    GroundFn ground;               // the rendered ground
    ColliderQuery colliders;       // props and buildings (arrows stick in them)
    const Creatures* creatures = nullptr;
};

// Everything in flight (and arrows stuck in things for a while). Pure: no GL.
class Projectiles {
public:
    // Launches one. `target` (a creature id) is what a homing projectile turns toward.
    std::uint32_t spawn(const ProjectileDef& def, int defIndex, engine::Vec3 position, engine::Vec3 velocity,
                        float damage, float knockback, std::uint32_t swing, std::uint64_t target = 0, float slow = 0.0f,
                        WeaponClass weapon = WeaponClass::None);
    // Flies everything one tick: homing, gravity, then the first creature its path passes
    // (a hit: it's gone), the ground or a solid prop (arrows stick for their `stick`
    // seconds, bolts fizzle), or running out of life.
    void tick(float dt, const WeaponDb& db, const ProjectileWorld& world, ProjectileEvents& events);
    void clear() { projectiles_.clear(); }

    const std::vector<Projectile>& all() const { return projectiles_; }
    std::size_t size() const { return projectiles_.size(); }

private:
    std::vector<Projectile> projectiles_;
    std::uint32_t nextId_ = 1;
};

// Where a point inside a collider (circle or box) footprint and height span is: true if
// `point` is inside it, grown by `grow` sideways.
bool insideCollider(engine::Vec3 point, const Collider& collider, float grow = 0.0f);

}  // namespace rpg
