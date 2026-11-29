#include "game/combat/projectiles.h"

#include <algorithm>
#include <cmath>

#include "engine/math/scalar.h"
#include "game/creatures/creatures.h"

namespace rpg {
namespace {

using engine::Vec3;

// Turns `v` toward `want` by at most `maxAngle` radians, keeping its length.
Vec3 turnToward(Vec3 v, Vec3 want, float maxAngle) {
    const float speed = engine::length(v);
    if (speed < 1e-4f || engine::length(want) < 1e-4f) return v;
    const Vec3 a = v / speed;
    const Vec3 b = engine::normalize(want);
    const float cosine = engine::clamp(engine::dot(a, b), -1.0f, 1.0f);
    const float angle = std::acos(cosine);
    if (angle <= maxAngle) return b * speed;
    // Rotate a toward b in their plane.
    Vec3 axis = engine::cross(a, b);
    if (engine::length(axis) < 1e-5f) return v;
    axis = engine::normalize(axis);
    const Vec3 ortho = engine::cross(axis, a);
    return (a * std::cos(maxAngle) + ortho * std::sin(maxAngle)) * speed;
}

}  // namespace

bool insideCollider(Vec3 p, const Collider& c, float grow) {
    if (p.y < c.bottom || p.y > c.top) return false;
    const engine::Vec2 d{p.x - c.center.x, p.z - c.center.y};
    if (c.shape == Collider::Shape::Circle) return engine::length(d) <= c.radius + grow;
    // Into the box's frame (rotationY(yaw): local x -> (cos, -sin)).
    const float cs = std::cos(c.yaw), sn = std::sin(c.yaw);
    const float lx = d.x * cs - d.y * sn;
    const float lz = d.x * sn + d.y * cs;
    return std::fabs(lx) <= c.halfExtents.x + grow && std::fabs(lz) <= c.halfExtents.y + grow;
}

std::uint32_t Projectiles::spawn(const ProjectileDef& def, int defIndex, Vec3 position, Vec3 velocity, float damage,
                                 float knockback, std::uint32_t swing, std::uint64_t target, float slow,
                                 WeaponClass weapon) {
    Projectile p;
    p.id = nextId_++;
    p.def = defIndex;
    p.look = def.look;
    p.position = p.previous = position;
    p.velocity = velocity;
    p.damage = damage;
    p.knockback = knockback;
    p.slow = slow;
    p.swing = swing;
    p.target = target;
    p.weapon = weapon;
    projectiles_.push_back(p);
    return p.id;
}

void Projectiles::tick(float dt, const WeaponDb& db, const ProjectileWorld& world, ProjectileEvents& events) {
    std::vector<CreatureTarget> targets;
    std::vector<Collider> nearby;
    for (Projectile& p : projectiles_) {
        const ProjectileDef* def = db.projectile(p.def);
        p.previous = p.position;
        if (!def) {
            p.age = 1e9f;
            continue;
        }
        if (!p.flying()) {
            p.stuck += dt;
            continue;
        }
        p.age += dt;

        // Homing: turn toward the target's middle.
        if (def->homing > 0.0f && p.target && world.creatures) {
            if (const Creature* c = world.creatures->find(p.target); c && c->alive()) {
                const Vec3 aim = c->body.position + Vec3{0.0f, 0.5f * c->height, 0.0f};
                p.velocity = turnToward(p.velocity, aim - p.position, def->homing * dt);
            }
        }
        p.velocity.y -= def->gravity * dt;
        p.position += p.velocity * dt;
        const Vec3 dir = engine::length(p.velocity) > 1e-4f ? engine::normalize(p.velocity) : Vec3{0.0f, 0.0f, -1.0f};

        // A creature in the way: the nearest along the path.
        if (world.creatures) {
            targets.clear();
            world.creatures->alongSegment(p.previous, p.position, def->radius, targets);
            if (!targets.empty()) {
                const CreatureTarget& t = targets.front();
                const float along = engine::length(p.position - p.previous);
                const float f = along > 1e-5f ? engine::clamp(t.distance / along, 0.0f, 1.0f) : 1.0f;
                ProjectileHit hit;
                hit.projectile = p.id;
                hit.def = p.def;
                hit.creature = t.id;
                hit.position = engine::lerp(p.previous, p.position, f);
                hit.direction = dir;
                hit.damage = p.damage;
                hit.knockback = p.knockback;
                hit.slow = p.slow;
                hit.swing = p.swing;
                hit.weapon = p.weapon;
                events.hits.push_back(hit);
                p.age = 1e9f;  // gone
                continue;
            }
        }

        // The ground: find where the path went under it.
        bool struck = false;
        Vec3 at = p.position;
        if (world.ground && p.position.y <= world.ground(p.position.x, p.position.z)) {
            float lo = 0.0f, hi = 1.0f;
            for (int i = 0; i < 8; ++i) {
                const float mid = 0.5f * (lo + hi);
                const Vec3 q = engine::lerp(p.previous, p.position, mid);
                (q.y <= world.ground(q.x, q.z) ? hi : lo) = mid;
            }
            at = engine::lerp(p.previous, p.position, hi);
            struck = true;
        }
        // A solid prop (trunks, rocks, walls): check a few points along the path.
        if (!struck && world.colliders) {
            nearby.clear();
            const Vec3 mid = engine::lerp(p.previous, p.position, 0.5f);
            world.colliders(mid.x, mid.z, engine::length(p.position - p.previous) * 0.5f + 0.5f, nearby);
            for (int k = 1; k <= 4 && !struck; ++k) {
                const Vec3 q = engine::lerp(p.previous, p.position, static_cast<float>(k) / 4.0f);
                for (const Collider& c : nearby) {
                    if (insideCollider(q, c)) {
                        at = q;
                        struck = true;
                        break;
                    }
                }
            }
        }
        if (struck) {
            if (def->stick > 0.0f) {
                p.position = p.previous = at + dir * 0.1f;  // the point sinks in
                p.stuckDirection = dir;
                p.velocity = {};
                p.stuck = 0.0f;
                events.stuck.push_back(at);
            } else {
                events.fizzled.push_back(at);
                p.age = 1e9f;
            }
            continue;
        }
        if (p.age >= def->life) {
            if (p.look == ProjectileDef::Look::Bolt) events.fizzled.push_back(p.position);
            p.age = 1e9f;
        }
    }
    std::erase_if(projectiles_, [&](const Projectile& p) {
        if (p.age >= 1e8f) return true;
        const ProjectileDef* def = db.projectile(p.def);
        return !p.flying() && (!def || p.stuck >= def->stick);
    });
}

}  // namespace rpg
