#include "game/crafting/station_effects.h"

#include <array>
#include <cmath>

#include "engine/math/hash.h"
#include "engine/math/scalar.h"
#include "game/palette.h"

namespace rpg {
namespace {

using engine::Particle;
using engine::Vec3;

constexpr Vec3 kUp{0.0f, 1.0f, 0.0f};
constexpr std::uint32_t kFlame = 0xf1a3e, kSpark = 0x5ba7c, kSmoke = 0x5304e, kBurst = 0xb0257;

engine::Rgba8 paint(Pal p, float alpha = 1.0f) {
    engine::Rgba8 c = engine::toRgba8(color(p));
    c.a = static_cast<std::uint8_t>(engine::clamp(alpha, 0.0f, 1.0f) * 255.0f + 0.5f);
    return c;
}

Vec3 forwardOf(float yaw) {
    return {-std::sin(yaw), 0.0f, -std::cos(yaw)};
}

}  // namespace

Vec3 fireCenter(const PropInstance& campfire) {
    return campfire.position + kUp * (0.18f * campfire.scale);
}

float StationEffects::roll(std::uint32_t salt, std::uint32_t k) const {
    return engine::unitFloat(engine::hashCombine(engine::hashCombine(ticks_, salt), k));
}

void StationEffects::tick(float dt, std::span<const Vec3> fires, Vec3 player, float night,
                          engine::ParticleSystem& particles) {
    ++ticks_;
    std::array<Vec3, 8> near{};
    std::size_t n = 0;
    for (const Vec3& f : fires) {
        if (n < near.size() && engine::length(f - player) < kFireRange) near[n++] = f;
    }
    if (n == 0) {
        flameDebt_ = sparkDebt_ = smokeDebt_ = 0.0f;
        return;
    }
    const auto pick = [&](std::uint32_t salt, std::uint32_t k) {
        return near[static_cast<std::size_t>(roll(salt, k) * static_cast<float>(n)) % n];
    };
    // Flames: warm squares rising from the embers and shrinking away, yellow at the heart,
    // peach and clay at the tips.
    flameDebt_ += static_cast<float>(n) * 38.0f * dt;
    for (std::uint32_t k = 0; flameDebt_ >= 1.0f; ++k) {
        flameDebt_ -= 1.0f;
        static constexpr Pal kFlames[] = {Pal::Butter, Pal::Yellow, Pal::Yellow, Pal::Peach, Pal::Clay};
        const Vec3 c = pick(kFlame, k * 8);
        const float a = engine::kTwoPi * roll(kFlame, k * 8 + 1), r = 0.13f * std::sqrt(roll(kFlame, k * 8 + 2));
        Particle p;
        p.position = c + Vec3{std::cos(a) * r, -0.08f, std::sin(a) * r};
        p.velocity = kUp * (0.9f + 0.7f * roll(kFlame, k * 8 + 3)) - Vec3{std::cos(a), 0.0f, std::sin(a)} * (0.6f * r);
        p.color = paint(kFlames[static_cast<std::size_t>(roll(kFlame, k * 8 + 4) * 5.0f) % 5]);
        p.size = 0.17f + 0.09f * roll(kFlame, k * 8 + 5);
        p.endSize = 0.03f;
        p.life = 0.45f + 0.25f * roll(kFlame, k * 8 + 6);
        p.gravity = -1.5f;
        p.drag = 1.5f;
        p.fadeIn = 0.1f;
        p.fadeOut = 0.4f;
        p.wobble = 0.25f;
        p.wobbleRate = 3.0f;
        p.seed = engine::hashCombine(ticks_, k);
        particles.emit(p);
    }
    // Sparks now and then, more noticeable at night.
    sparkDebt_ += static_cast<float>(n) * (1.5f + 2.5f * night) * dt;
    for (std::uint32_t k = 0; sparkDebt_ >= 1.0f; ++k) {
        sparkDebt_ -= 1.0f;
        Particle p;
        p.position = pick(kSpark, k * 8) + kUp * 0.1f;
        p.velocity = engine::coneDirection(kUp, 0.5f, roll(kSpark, k * 8 + 1), roll(kSpark, k * 8 + 2)) *
                     (1.6f + 1.4f * roll(kSpark, k * 8 + 3));
        p.color = paint(Pal::Yellow);
        p.size = 0.035f;
        p.endSize = 0.0f;
        p.life = 0.9f + 0.6f * roll(kSpark, k * 8 + 4);
        p.gravity = -0.3f;
        p.drag = 1.0f;
        p.wobble = 0.5f;
        p.wobbleRate = 2.0f;
        p.seed = engine::hashCombine(ticks_, k + 101u);
        particles.emit(p);
    }
    // A thin thread of grey smoke.
    smokeDebt_ += static_cast<float>(n) * 2.2f * dt;
    for (std::uint32_t k = 0; smokeDebt_ >= 1.0f; ++k) {
        smokeDebt_ -= 1.0f;
        Particle p;
        p.position = pick(kSmoke, k * 8) + kUp * (0.45f + 0.1f * roll(kSmoke, k * 8 + 1));
        p.velocity = kUp * (0.45f + 0.2f * roll(kSmoke, k * 8 + 2)) + Vec3{0.12f, 0.0f, 0.06f};
        p.color = paint(roll(kSmoke, k * 8 + 3) < 0.5f ? Pal::Stone : Pal::StoneLight, 0.55f);
        p.size = 0.14f;
        p.endSize = 0.5f;
        p.life = 2.4f + 0.8f * roll(kSmoke, k * 8 + 4);
        p.gravity = -0.2f;
        p.drag = 0.6f;
        p.fadeIn = 0.15f;
        p.fadeOut = 0.6f;
        p.wobble = 0.15f;
        p.seed = engine::hashCombine(ticks_, k + 211u);
        particles.emit(p);
    }
}

void StationEffects::craftBurst(Station station, const PropInstance& prop, int times, engine::ParticleSystem& particles) {
    const std::uint32_t seed = engine::hashCombine(kBurst, ++bursts_);
    const Vec3 front = forwardOf(prop.yaw);
    const int more = std::min(times, 5) - 1;
    switch (station) {
        case Station::Anvil: {  // sparks fly off the face
            Particle spark;
            spark.position = prop.position + kUp * 0.86f;
            spark.color = paint(Pal::Butter);
            spark.size = 0.05f;
            spark.endSize = 0.0f;
            spark.life = 0.45f;
            spark.gravity = 8.0f;
            spark.drag = 2.0f;
            spark.floor = prop.position.y + 0.02f;
            particles.burst(spark, 16 + 3 * more, kUp + front * 0.3f, 1.1f, 2.0f, 4.5f, seed);
            spark.color = paint(Pal::Yellow);
            spark.size = 0.035f;
            particles.burst(spark, 10, kUp, 1.4f, 1.0f, 3.0f, seed + 1);
            break;
        }
        case Station::Furnace: {  // a puff of flame out of the mouth, then smoke from the chimney
            Particle flame;
            flame.position = prop.position + kUp * 0.4f + front * 0.55f;
            flame.color = paint(Pal::Yellow, 0.95f);
            flame.size = 0.16f;
            flame.endSize = 0.03f;
            flame.life = 0.5f;
            flame.gravity = -2.0f;
            flame.drag = 3.0f;
            flame.fadeOut = 0.5f;
            particles.burst(flame, 14 + 2 * more, front + kUp * 0.4f, 0.5f, 1.2f, 2.6f, seed);
            flame.color = paint(Pal::Peach, 0.95f);
            particles.burst(flame, 8, front + kUp * 0.6f, 0.6f, 0.8f, 1.8f, seed + 1);
            Particle smoke;
            smoke.position = prop.position + kUp * 1.9f + forwardOf(prop.yaw) * -0.22f;
            smoke.color = paint(Pal::Stone, 0.6f);
            smoke.size = 0.2f;
            smoke.endSize = 0.6f;
            smoke.life = 2.0f;
            smoke.gravity = -0.4f;
            smoke.drag = 0.8f;
            smoke.fadeIn = 0.1f;
            smoke.fadeOut = 0.6f;
            particles.burst(smoke, 6, kUp, 0.4f, 0.3f, 0.8f, seed + 2);
            break;
        }
        case Station::Campfire: {  // a gust of smoke and a flare of the flames
            Particle smoke;
            smoke.position = fireCenter(prop) + kUp * 0.3f;
            smoke.color = paint(Pal::StoneLight, 0.65f);
            smoke.size = 0.2f;
            smoke.endSize = 0.55f;
            smoke.life = 1.8f;
            smoke.gravity = -0.5f;
            smoke.drag = 1.2f;
            smoke.fadeIn = 0.1f;
            smoke.fadeOut = 0.6f;
            particles.burst(smoke, 10 + 2 * more, kUp, 0.7f, 0.4f, 1.2f, seed);
            Particle flame = smoke;
            flame.position = fireCenter(prop);
            flame.color = paint(Pal::Yellow);
            flame.size = 0.12f;
            flame.endSize = 0.02f;
            flame.life = 0.5f;
            flame.gravity = -2.5f;
            particles.burst(flame, 10, kUp, 0.6f, 0.8f, 1.6f, seed + 1);
            break;
        }
        case Station::Workbench: {  // wood shavings off the top
            Particle shaving;
            shaving.position = prop.position + kUp * 0.92f;
            shaving.color = paint(Pal::Sand);
            shaving.size = 0.05f;
            shaving.endSize = 0.04f;
            shaving.life = 0.9f;
            shaving.gravity = 6.0f;
            shaving.drag = 2.5f;
            shaving.wobble = 0.6f;
            shaving.wobbleRate = 3.0f;
            shaving.floor = prop.position.y + 0.02f;
            particles.burst(shaving, 12 + 2 * more, kUp + front * 0.4f, 1.0f, 1.0f, 2.5f, seed);
            shaving.color = paint(Pal::Dirt);
            particles.burst(shaving, 6, kUp, 1.2f, 0.8f, 2.0f, seed + 1);
            break;
        }
        case Station::Hand:
        case Station::Count: {  // a few motes where the hands are
            Particle mote;
            mote.position = prop.position + kUp * 1.0f + front * 0.35f;
            mote.color = paint(Pal::Cream, 0.9f);
            mote.size = 0.05f;
            mote.endSize = 0.0f;
            mote.life = 0.6f;
            mote.gravity = -0.5f;
            mote.drag = 3.0f;
            particles.burst(mote, 8, kUp, 1.2f, 0.6f, 1.4f, seed);
            break;
        }
    }
}

}  // namespace rpg
