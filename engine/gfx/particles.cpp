#include "engine/gfx/particles.h"

#include <algorithm>
#include <cmath>

#include "engine/math/hash.h"
#include "engine/math/scalar.h"

namespace engine {

float Particle::currentSize() const {
    const float end = endSize < 0.0f ? size : endSize;
    return lerp(size, end, clamp(t(), 0.0f, 1.0f));
}

float Particle::opacity() const {
    const float x = clamp(t(), 0.0f, 1.0f);
    float o = 1.0f;
    if (fadeIn > 0.0f) o = std::min(o, x / fadeIn);
    if (fadeOut > 0.0f) o = std::min(o, (1.0f - x) / fadeOut);
    return clamp(o, 0.0f, 1.0f);
}

Vec3 coneDirection(Vec3 direction, float spread, float u, float v) {
    const float len = length(direction);
    const Vec3 d = len > 1e-6f ? direction / len : Vec3{0.0f, 1.0f, 0.0f};
    // Uniform over the spherical cap: cos(theta) uniform in [cos(spread), 1].
    const float cosMax = std::cos(clamp(spread, 0.0f, kPi));
    const float cosT = 1.0f - u * (1.0f - cosMax);
    const float sinT = std::sqrt(std::max(0.0f, 1.0f - cosT * cosT));
    const float phi = kTwoPi * v;
    // A basis around d.
    const Vec3 helper = std::fabs(d.y) < 0.9f ? Vec3{0.0f, 1.0f, 0.0f} : Vec3{1.0f, 0.0f, 0.0f};
    const Vec3 a = normalize(cross(helper, d));
    const Vec3 b = cross(d, a);
    return d * cosT + a * (sinT * std::cos(phi)) + b * (sinT * std::sin(phi));
}

void ParticleSystem::emit(Particle p) {
    if (capacity_ == 0) return;
    p.age = 0.0f;
    p.previous = p.position;
    if (particles_.size() < capacity_) {
        particles_.push_back(p);
        return;
    }
    // Full: the one closest to the end of its life makes room.
    std::size_t oldest = 0;
    for (std::size_t i = 1; i < particles_.size(); ++i) {
        if (particles_[i].t() > particles_[oldest].t()) oldest = i;
    }
    particles_[oldest] = p;
}

void ParticleSystem::burst(const Particle& base, int count, Vec3 direction, float spread, float speedMin,
                           float speedMax, std::uint32_t seed, float vary) {
    for (int i = 0; i < count; ++i) {
        const std::uint32_t h = hashCombine(seed, static_cast<std::uint32_t>(i));
        const float u = unitFloat(h), v = unitFloat(hash32(h ^ 0x51ed27u));
        const float s = unitFloat(hash32(h ^ 0x2c1b3c6du)), k = unitFloat(hash32(h ^ 0x297a2d39u));
        Particle p = base;
        p.velocity = base.velocity + coneDirection(direction, spread, u, v) * lerp(speedMin, speedMax, s);
        const float f = 1.0f + vary * (2.0f * k - 1.0f);
        p.life = base.life * f;
        p.size = base.size * (2.0f - f);
        if (base.endSize >= 0.0f) p.endSize = base.endSize * (2.0f - f);
        p.seed = h;
        emit(p);
    }
}

void ParticleSystem::ring(const Particle& base, int count, float radius, float speed, std::uint32_t seed) {
    for (int i = 0; i < count; ++i) {
        const std::uint32_t h = hashCombine(seed, static_cast<std::uint32_t>(i));
        const float a = kTwoPi * (static_cast<float>(i) + 0.5f * unitFloat(h)) / static_cast<float>(std::max(1, count));
        const Vec3 out{std::cos(a), 0.0f, std::sin(a)};
        Particle p = base;
        p.position = base.position + out * radius;
        p.velocity = base.velocity + out * speed;
        p.seed = h;
        emit(p);
    }
}

void ParticleSystem::tick(float dt) {
    for (Particle& p : particles_) {
        p.previous = p.position;
        p.age += dt;
        if (p.drag > 0.0f) p.velocity *= std::max(0.0f, 1.0f - p.drag * dt);
        p.velocity.y -= p.gravity * dt;
        Vec3 step = p.velocity * dt;
        if (p.wobble > 0.0f) {
            const float dir = kTwoPi * unitFloat(p.seed);
            const float phase = kTwoPi * unitFloat(hash32(p.seed));
            const float sway = p.wobble * std::sin(p.age * p.wobbleRate * kTwoPi + phase);
            step += Vec3{std::cos(dir), 0.0f, std::sin(dir)} * (sway * dt);
        }
        p.position += step;
        if (p.position.y < p.floor) {  // landed: rests there
            p.position.y = p.floor;
            p.velocity = {};
            p.wobble = 0.0f;
        }
    }
    std::erase_if(particles_, [](const Particle& p) { return p.age >= p.life; });
}

void ParticleSystem::append(FxBatch& batch, Vec3 right, Vec3 up, float alpha) const {
    for (const Particle& p : particles_) {
        const float opacity = p.opacity();
        const float size = p.currentSize();
        if (opacity <= 0.0f || size <= 0.0f) continue;
        Rgba8 c = p.color;
        c.a = static_cast<std::uint8_t>(static_cast<float>(c.a) * opacity + 0.5f);
        batch.square(lerp(p.previous, p.position, alpha), size, right, up, c);
    }
}

}  // namespace engine
