#include "game/creatures/creature_aura.h"

#include <algorithm>
#include <array>
#include <cmath>

#include "engine/gfx/color.h"
#include "engine/math/hash.h"
#include "engine/math/scalar.h"
#include "game/creatures/creatures.h"
#include "game/palette.h"

namespace rpg {
namespace {

using engine::Vec3;

engine::Rgba8 tint(Pal p, float alpha) {
    engine::Rgba8 c = engine::toRgba8(color(p));
    c.a = static_cast<std::uint8_t>(engine::clamp(alpha, 0.0f, 1.0f) * 255.0f + 0.5f);
    return c;
}

}  // namespace

void emitAura(const ElementDef& element, const AuraBody& body, std::uint64_t tick, float dt,
              engine::ParticleSystem& particles) {
    if (element.aura == ElementAura::None || element.auraRate <= 0.0f) return;
    const std::uint32_t idHash =
        engine::hashCombine(static_cast<std::uint32_t>(body.id), static_cast<std::uint32_t>(body.id >> 32));
    const std::uint32_t h = engine::hashCombine(engine::hashCombine(idHash, static_cast<std::uint32_t>(tick)),
                                                0xA07AU + static_cast<std::uint32_t>(element.aura));
    const float rate = element.auraRate * (0.5f + body.power);
    if (engine::unitFloat(h) >= rate * dt) return;
    const auto roll = [&](std::uint32_t salt) { return engine::unitFloat(engine::hashCombine(h, salt)); };

    // A point around the body: over its back, along its length.
    const float sinF = std::sin(body.facing), cosF = std::cos(body.facing);
    const float along = (roll(1) - 0.5f) * body.length, across = (roll(2) - 0.5f) * 1.6f * body.radius;
    const Vec3 forward{-sinF, 0.0f, -cosF}, right{cosF, 0.0f, -sinF};
    const Vec3 over = body.feet + forward * along + right * across;
    const std::array<Pal, 3>& colors = element.colors;
    const Pal pick = colors[static_cast<std::size_t>(roll(3) * 2.999f)];

    engine::Particle p;
    p.seed = engine::hashCombine(h, 9);
    switch (element.aura) {
        case ElementAura::Embers:
            p.position = over + Vec3{0.0f, body.height * (0.5f + 0.5f * roll(4)), 0.0f};
            p.velocity = {(roll(5) - 0.5f) * 0.3f, 0.5f + 0.5f * roll(6), (roll(7) - 0.5f) * 0.3f};
            p.color = tint(roll(8) < 0.5f ? colors[1] : colors[0], 1.0f);
            p.size = 0.05f + 0.03f * roll(10);
            p.endSize = 0.0f;
            p.life = 0.7f + 0.5f * roll(11);
            p.gravity = -0.8f;
            p.drag = 0.8f;
            p.wobble = 0.25f;
            p.wobbleRate = 2.2f;
            break;
        case ElementAura::Snow:
            p.position = over + Vec3{0.0f, body.height * (0.7f + 0.5f * roll(4)), 0.0f};
            p.velocity = {(roll(5) - 0.5f) * 0.3f, -0.25f, (roll(7) - 0.5f) * 0.3f};
            p.color = tint(pick, 0.95f);
            p.size = 0.04f + 0.03f * roll(10);
            p.life = 1.6f + 0.8f * roll(11);
            p.gravity = 0.25f;
            p.drag = 1.2f;
            p.wobble = 0.3f;
            p.wobbleRate = 0.9f;
            p.fadeIn = 0.15f;
            p.floor = body.feet.y + 0.02f;
            break;
        case ElementAura::Sparks:
            p.position = over + Vec3{0.0f, body.height * (0.3f + 0.8f * roll(4)), 0.0f};
            p.velocity = Vec3{roll(5) - 0.5f, roll(6) - 0.3f, roll(7) - 0.5f} * 2.4f;
            p.color = tint(roll(8) < 0.6f ? colors[1] : colors[0], 1.0f);
            p.size = 0.045f;
            p.endSize = 0.02f;
            p.life = 0.16f + 0.12f * roll(11);
            p.drag = 5.0f;
            p.fadeOut = 0.5f;
            break;
        case ElementAura::Motes:
            p.position = over + Vec3{0.0f, body.height * (0.2f + 1.0f * roll(4)), 0.0f};
            p.velocity = {(roll(5) - 0.5f) * 0.2f, 0.12f + 0.1f * roll(6), (roll(7) - 0.5f) * 0.2f};
            p.color = tint(roll(8) < 0.5f ? colors[1] : colors[0], 0.95f);
            p.size = 0.035f + 0.025f * roll(10);
            p.life = 1.1f + 0.7f * roll(11);
            p.fadeIn = 0.3f;
            p.fadeOut = 0.4f;
            p.wobble = 0.12f;
            p.wobbleRate = 1.1f;
            break;
        case ElementAura::Leaves:
            p.position = over + Vec3{0.0f, body.height * (0.6f + 0.5f * roll(4)), 0.0f};
            p.velocity = {(roll(5) - 0.5f) * 0.5f, 0.15f, (roll(7) - 0.5f) * 0.5f};
            p.color = tint(pick, 1.0f);
            p.size = 0.06f + 0.03f * roll(10);
            p.life = 2.2f + 0.8f * roll(11);
            p.gravity = 0.45f;
            p.drag = 1.6f;
            p.wobble = 0.5f;
            p.wobbleRate = 1.3f;
            p.floor = body.feet.y + 0.02f;
            break;
        case ElementAura::Dust:
            p.position = over + Vec3{0.0f, 0.06f + 0.12f * roll(4), 0.0f};
            p.velocity = {(roll(5) - 0.5f) * 0.5f, 0.18f, (roll(7) - 0.5f) * 0.5f};
            p.color = tint(pick, 0.6f);
            p.size = 0.07f;
            p.endSize = 0.16f + 0.08f * roll(10);
            p.life = 0.9f + 0.5f * roll(11);
            p.drag = 1.5f;
            p.fadeIn = 0.2f;
            p.fadeOut = 0.6f;
            break;
        case ElementAura::Drops:
            p.position = over + Vec3{0.0f, body.height * (0.35f + 0.5f * roll(4)), 0.0f};
            p.velocity = {(roll(5) - 0.5f) * 0.4f, 0.5f * roll(6), (roll(7) - 0.5f) * 0.4f};
            p.color = tint(roll(8) < 0.5f ? colors[1] : colors[0], 0.95f);
            p.size = 0.05f;
            p.endSize = 0.035f;
            p.life = 0.6f + 0.3f * roll(11);
            p.gravity = 5.5f;
            p.floor = body.feet.y + 0.02f;
            break;
        case ElementAura::Steam:
            p.position = over + Vec3{0.0f, body.height * (0.6f + 0.4f * roll(4)), 0.0f};
            p.velocity = {(roll(5) - 0.5f) * 0.2f, 0.35f + 0.25f * roll(6), (roll(7) - 0.5f) * 0.2f};
            p.color = tint(pick, 0.55f);
            p.size = 0.08f;
            p.endSize = 0.2f + 0.1f * roll(10);
            p.life = 1.2f + 0.6f * roll(11);
            p.gravity = -0.15f;
            p.drag = 0.9f;
            p.fadeIn = 0.25f;
            p.fadeOut = 0.6f;
            p.wobble = 0.15f;
            p.wobbleRate = 0.7f;
            break;
        case ElementAura::Gusts:
            p.position = over + Vec3{0.0f, body.height * (0.2f + 0.9f * roll(4)), 0.0f} - forward * (0.3f * body.length);
            p.velocity = forward * -(0.9f + 0.6f * roll(5)) + Vec3{0.0f, 0.25f * (roll(6) - 0.3f), 0.0f};
            p.color = tint(roll(8) < 0.5f ? colors[1] : colors[0], 0.8f);
            p.size = 0.05f;
            p.endSize = 0.02f;
            p.life = 0.55f + 0.3f * roll(11);
            p.drag = 1.2f;
            p.fadeIn = 0.2f;
            p.fadeOut = 0.5f;
            p.wobble = 0.5f;
            p.wobbleRate = 2.4f;
            break;
        case ElementAura::None:
        case ElementAura::Count: return;
    }
    particles.emit(p);
}

void emitCreatureAuras(const Creatures& creatures, const CreatureDb& db, Vec3 focus, float range, float dt,
                       engine::ParticleSystem& particles) {
    for (const auto& ptr : creatures.all()) {
        const Creature& c = *ptr;
        const int element = c.stats.element, aspect = c.genome[Gene::Aspect];
        if ((element == 0 && aspect == 0) || !c.alive()) continue;
        if (engine::length(c.body.position - focus) > range) continue;
        AuraBody body;
        body.id = c.id;
        body.feet = c.body.position;
        body.facing = c.body.facing;
        body.height = c.height;
        body.radius = c.radius;
        body.length = c.length;
        body.power = c.stats.elemental;
        if (element != 0) emitAura(db.element(element), body, creatures.ticks(), dt, particles);
        if (aspect != 0) {
            body.id ^= 0xA5BEC7ULL;
            body.power = 0.5f;
            emitAura(db.aspect(aspect), body, creatures.ticks(), dt, particles);
        }
    }
}

}  // namespace rpg
