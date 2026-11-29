#include <doctest/doctest.h>

#include <cmath>
#include <cstdio>

#include "engine/gfx/fx.h"
#include "engine/gfx/particles.h"
#include "engine/math/scalar.h"
#include "engine/platform/time.h"

using namespace engine;

namespace {
constexpr float kDt = 1.0f / 60.0f;
}

TEST_CASE("particles: fall with gravity, slow with drag, land on their floor and leave when old") {
    ParticleSystem ps;
    Particle p;
    p.position = {0.0f, 1.0f, 0.0f};
    p.velocity = {2.0f, 0.0f, 0.0f};
    p.gravity = 10.0f;
    p.life = 1.0f;
    p.floor = 0.0f;
    ps.emit(p);
    Particle still = p;
    still.gravity = 0.0f;
    still.drag = 2.0f;
    still.life = 0.5f;
    ps.emit(still);
    REQUIRE(ps.size() == 2);
    for (int i = 0; i < 12; ++i) ps.tick(kDt);
    CHECK(ps.particles()[0].position.y < 1.0f);
    CHECK(ps.particles()[0].velocity.y < 0.0f);
    CHECK(ps.particles()[1].velocity.x < 2.0f * 0.9f);  // drag
    for (int i = 0; i < 30; ++i) ps.tick(kDt);
    CHECK(ps.size() == 1);  // the half-second one is gone
    CHECK(ps.particles()[0].position.y == 0.0f);  // resting on its floor
    for (int i = 0; i < 20; ++i) ps.tick(kDt);
    CHECK(ps.size() == 0);
}

TEST_CASE("particles: bursts are deterministic and spread within their cone; full systems make room") {
    ParticleSystem a, b;
    Particle base;
    base.life = 1.0f;
    a.burst(base, 50, {0.0f, 1.0f, 0.0f}, 0.5f, 1.0f, 2.0f, 1234);
    b.burst(base, 50, {0.0f, 1.0f, 0.0f}, 0.5f, 1.0f, 2.0f, 1234);
    REQUIRE(a.size() == 50);
    for (std::size_t i = 0; i < a.size(); ++i) {
        const Particle& p = a.particles()[i];
        CHECK(p.velocity.x == b.particles()[i].velocity.x);
        const float speed = length(p.velocity);
        CHECK(speed >= 1.0f - 1e-4f);
        CHECK(speed <= 2.0f + 1e-4f);
        CHECK(p.velocity.y / speed >= std::cos(0.5f) - 1e-4f);
    }
    ParticleSystem small(3);
    for (int i = 0; i < 5; ++i) small.emit(base);
    CHECK(small.size() == 3);
    // Rings: evenly around, moving out.
    ParticleSystem r;
    r.ring(base, 8, 1.0f, 3.0f, 7);
    REQUIRE(r.size() == 8);
    for (const Particle& p : r.particles()) {
        CHECK(std::hypot(p.position.x, p.position.z) == doctest::Approx(1.0f));
        CHECK(p.velocity.x * p.position.x + p.velocity.z * p.position.z > 0.0f);
    }
}

TEST_CASE("particles: they fade and shrink as told, and append one camera-facing quad each") {
    Particle p;
    p.size = 0.2f;
    p.endSize = 0.0f;
    p.life = 1.0f;
    p.fadeIn = 0.1f;
    p.fadeOut = 0.5f;
    p.age = 0.0f;
    CHECK(p.opacity() == 0.0f);
    p.age = 0.3f;
    CHECK(p.opacity() == 1.0f);
    CHECK(p.currentSize() == doctest::Approx(0.14f));
    p.age = 0.75f;
    CHECK(p.opacity() == doctest::Approx(0.5f));

    ParticleSystem ps;
    Particle q;
    q.size = 0.5f;
    q.position = {1.0f, 2.0f, 3.0f};
    ps.emit(q);
    ps.emit(q);
    FxBatch batch;
    ps.append(batch, {1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, 1.0f);
    CHECK(batch.quadCount() == 2);
    CHECK(batch.indices().size() == 12);
    // Square, centered, spanned by the camera axes.
    const FxVertex& v0 = batch.vertices()[0];
    const FxVertex& v2 = batch.vertices()[2];
    CHECK(v0.position.x == doctest::Approx(0.75f));
    CHECK(v2.position.y == doctest::Approx(2.25f));
    CHECK(v0.position.z == doctest::Approx(3.0f));
}

// Run with: rpglite_tests -tc="particles: timing" --no-skip (use a Release build).
TEST_CASE("particles: timing" * doctest::skip()) {
    for (const int alive : {300, 1000, 4000}) {
        ParticleSystem ps(static_cast<std::size_t>(alive));
        Particle base;
        base.life = 1e6f;  // they stay for the measurement
        base.gravity = 9.0f;
        base.drag = 2.0f;
        base.floor = -100.0f;
        ps.burst(base, alive, {0.0f, 1.0f, 0.0f}, kPi, 1.0f, 4.0f, 99);
        FxBatch batch;
        constexpr int kFrames = 200;
        const std::uint64_t start = nowNs();
        for (int i = 0; i < kFrames; ++i) {
            ps.tick(kDt);
            batch.clear();
            ps.append(batch, {1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, 0.5f);
        }
        const double ms = static_cast<double>(nowNs() - start) * 1e-6 / kFrames;
        std::printf("particles: %d alive, %.4f ms per tick + batch\n", alive, ms);
        CHECK(batch.quadCount() == static_cast<std::size_t>(alive));
    }
}
