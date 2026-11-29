#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <vector>

#include "engine/gfx/color.h"
#include "engine/gfx/fx.h"
#include "engine/math/vec.h"

namespace engine {

// --- particles ---------------------------------------------------------------------------
//
// Small CPU-simulated squares that always face the camera: sparks, dust, magic, and later
// butterflies, fireflies, smoke and falling leaves. Fill in a Particle (most fields have
// useful defaults), emit() it or burst() copies of it, tick() the system in the fixed
// simulation step, and append() it to an FxBatch every frame: every particle in the world
// costs one quad in a single draw call.
//
//     engine::Particle spark;
//     spark.position = hitPoint;
//     spark.color = toRgba8(color(Pal::Butter));
//     spark.size = 0.07f;
//     spark.endSize = 0.0f;   // shrinks away
//     spark.life = 0.35f;
//     spark.gravity = 9.0f;
//     spark.drag = 3.0f;
//     particles.burst(spark, 10, awayFromAttacker, 0.9f, 2.0f, 5.0f, hitSeed);
//
// Randomness comes only from the seeds given (hashes), so effects are deterministic.

struct Particle {
    Vec3 position;
    Vec3 velocity;                    // m/s
    Rgba8 color{255, 255, 255, 255};  // sRGB; alpha is its opacity at full fade
    float size = 0.08f;               // the square's side, meters
    float endSize = -1.0f;            // side at the end of its life; negative: stays `size`
    float life = 1.0f;                // seconds
    float gravity = 0.0f;             // m/s^2 pulling down (negative rises: smoke, embers)
    float drag = 0.0f;                // 1/s: the velocity loses this fraction per second
    float fadeIn = 0.0f;              // fraction of its life spent fading in
    float fadeOut = 0.3f;             // fraction of its life spent fading out at the end
    float wobble = 0.0f;              // m/s of sideways sway (leaves, butterflies), 0: none
    float wobbleRate = 1.5f;          // sways per second
    float floor = -std::numeric_limits<float>::infinity();  // height it lands on and rests at
    std::uint32_t seed = 0;           // picks the wobble's direction and phase

    // Kept by the system.
    float age = 0.0f;
    Vec3 previous;  // position at the previous tick, for blending

    float t() const { return life > 0.0f ? age / life : 1.0f; }
    // Current side length and opacity (0..1).
    float currentSize() const;
    float opacity() const;
};

class ParticleSystem {
public:
    explicit ParticleSystem(std::size_t capacity = 4096) : capacity_(capacity) {}

    // Adds a particle (age reset). When the system is full the oldest particle makes room.
    void emit(Particle particle);
    // `count` copies of `base`, flying from base.position in directions within `spread`
    // radians of `direction` (pi: every way), at speeds between speedMin and speedMax
    // (added to base.velocity), with life and size varied by up to +-`vary` (a fraction).
    // Everything random comes from hashes of `seed`.
    void burst(const Particle& base, int count, Vec3 direction, float spread, float speedMin, float speedMax,
               std::uint32_t seed, float vary = 0.25f);
    // `count` copies of `base` around a horizontal ring of `radius` around base.position,
    // moving outward at `speed` (plus base.velocity). Shockwaves, novas, dust rings.
    void ring(const Particle& base, int count, float radius, float speed, std::uint32_t seed);

    // One fixed step: drag, gravity, wobble, landing on the floor, aging; the dead leave.
    void tick(float dt);
    void clear() { particles_.clear(); }

    std::size_t size() const { return particles_.size(); }
    std::size_t capacity() const { return capacity_; }
    std::span<const Particle> particles() const { return particles_; }

    // Every particle as a square facing the camera (`right`, `up`: its unit axes), placed
    // between its last two ticks by `alpha`.
    void append(FxBatch& batch, Vec3 cameraRight, Vec3 cameraUp, float alpha) const;

private:
    std::vector<Particle> particles_;
    std::size_t capacity_;
};

// A unit vector within `spread` radians of `direction` (pi: anywhere on the sphere), from
// two uniform numbers in [0, 1).
Vec3 coneDirection(Vec3 direction, float spread, float u, float v);

}  // namespace engine
