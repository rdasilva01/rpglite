#include "game/skills/level_up.h"

#include <cmath>

#include "engine/gfx/particles.h"
#include "engine/math/hash.h"
#include "engine/math/scalar.h"
#include "game/palette.h"

namespace rpg {
namespace {

engine::Rgba8 paint(Pal p, float alpha = 1.0f) {
    engine::Rgba8 c = engine::toRgba8(color(p));
    c.a = static_cast<std::uint8_t>(alpha * 255.0f + 0.5f);
    return c;
}

}  // namespace

void levelUpBurst(engine::ParticleSystem& particles, engine::Vec3 feet, float height, std::uint32_t seed) {
    using engine::Vec3;
    engine::Particle p;
    p.size = 0.16f;
    p.endSize = 0.0f;
    p.life = 1.0f;
    p.drag = 2.5f;
    p.fadeOut = 0.4f;

    // A ring racing out over the ground.
    p.position = feet + Vec3{0.0f, 0.15f, 0.0f};
    p.gravity = -0.6f;
    p.color = paint(Pal::Butter);
    particles.ring(p, 36, 0.35f, 4.5f, engine::hashCombine(seed, 1u));
    p.color = paint(Pal::Yellow);
    particles.ring(p, 24, 0.25f, 2.6f, engine::hashCombine(seed, 2u));

    // Sparkles spiralling up around the body.
    for (int i = 0; i < 36; ++i) {
        const float t = static_cast<float>(i) / 36.0f;
        const float a = engine::kTwoPi * (2.0f * t) + engine::unitFloat(engine::hashCombine(seed, 10u + static_cast<std::uint32_t>(i)));
        engine::Particle s = p;
        s.position = feet + Vec3{0.55f * std::cos(a), 0.1f + 0.9f * height * t, 0.55f * std::sin(a)};
        s.velocity = Vec3{-0.6f * std::sin(a), 1.6f + 1.2f * t, 0.6f * std::cos(a)};
        s.gravity = -0.8f;
        s.life = 0.9f + 0.7f * t;
        s.size = i % 3 == 0 ? 0.18f : 0.12f;
        s.color = paint(i % 3 == 0 ? Pal::Cream : (i % 3 == 1 ? Pal::Butter : Pal::Yellow));
        s.wobble = 0.3f;
        s.seed = engine::hashCombine(seed, 40u + static_cast<std::uint32_t>(i));
        particles.emit(s);
    }

    // A burst over the head.
    engine::Particle star = p;
    star.position = feet + Vec3{0.0f, height + 0.35f, 0.0f};
    star.gravity = 1.5f;
    star.size = 0.15f;
    star.life = 0.9f;
    star.color = paint(Pal::Cream);
    particles.burst(star, 18, {0.0f, 1.0f, 0.0f}, engine::kPi, 1.5f, 3.5f, engine::hashCombine(seed, 3u));
    star.color = paint(Pal::Yellow);
    particles.burst(star, 14, {0.0f, 1.0f, 0.0f}, engine::kPi, 1.0f, 2.5f, engine::hashCombine(seed, 4u));
}

}  // namespace rpg
