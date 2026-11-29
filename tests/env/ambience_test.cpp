#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <set>
#include <vector>

#include "engine/gfx/particles.h"
#include "engine/math/scalar.h"
#include "game/env/ambient_life.h"
#include "game/env/sky_field.h"
#include "game/env/time_of_day.h"
#include "game/env/weather.h"
#include "game/lighting.h"
#include "game/palette.h"
#include "game/render/camera_fade.h"
#include "game/world/buildings.h"
#include "game/world/settlements.h"
#include "game/world/world.h"

using namespace rpg;
using engine::Vec2;
using engine::Vec3;

namespace {

float distance(Vec3 a, Vec3 b) {
    return engine::length(a - b);
}

float luminance(Vec3 c) {
    return 0.3f * c.x + 0.55f * c.y + 0.15f * c.z;
}

Vec3 pal(Pal entry) {
    return engine::toVec3(color(entry));
}

}  // namespace

// --- the clock and the sky --------------------------------------------------------------------

TEST_CASE("time of day: the clock starts mid-morning, runs a day in 24 minutes, and wraps") {
    TimeOfDay clock;
    CHECK(clock.hour() == doctest::Approx(kStartHour));
    CHECK(clock.day() == 0);
    for (int i = 0; i < 60 * 60; ++i) clock.tick(1.0 / 60.0);  // one real minute
    CHECK(clock.hour() == doctest::Approx(kStartHour + 1.0).epsilon(1e-4));
    clock.tick(60.0 * 24.0);  // a whole day more
    CHECK(clock.day() == 1);
    CHECK(clock.hour() == doctest::Approx(kStartHour + 1.0).epsilon(1e-4));
    clock.tick(1.0, 90.0);  // fast-forward: 90 seconds' worth
    CHECK(clock.hour() == doctest::Approx(kStartHour + 2.5).epsilon(1e-4));
    clock.setHour(23.5);
    CHECK(clock.day() == 1);
    CHECK(clock.hour() == doctest::Approx(23.5f));
    clock.tick(60.0);  // past midnight
    CHECK(clock.day() == 2);
    CHECK(clock.hour() == doctest::Approx(0.5f).epsilon(1e-4));
    CHECK(hourOfDay(-1.0) == doctest::Approx(23.0f));
    CHECK(hourOfDay(48.25) == doctest::Approx(0.25f));
    TimeOfDay slow(6.0, 48.0);  // --day-minutes 48
    slow.tick(60.0);
    CHECK(slow.hour() == doctest::Approx(6.5f).epsilon(1e-4));
}

TEST_CASE("time of day: the sun is up by day, stays raking, and the moon takes over at night") {
    float highest = -1.0f;
    for (int i = 0; i < 24 * 12; ++i) {
        const float h = static_cast<float>(i) / 12.0f;
        const Vec3 sun = sunDirection(h);
        CHECK(engine::length(sun) == doctest::Approx(1.0f).epsilon(1e-4));
        if (h > kSunrise + 0.05f && h < kSunset - 0.05f) {
            CHECK(sun.y > 0.0f);
        } else if (h < kSunrise - 0.05f || h > kSunset + 0.05f) {
            CHECK(sun.y < 0.0f);
            CHECK(moonDirection(h).y > 0.0f);
        }
        highest = std::max(highest, sun.y);
        // The key light is never below the horizon, and fades out as it reaches it.
        const SkyState sky = skyAt(h);
        CHECK(sky.lightDir.y >= 0.0f);
        if (sky.lightDir.y < 0.01f) CHECK(sky.lightIntensity < 0.05f);
    }
    CHECK(highest <= std::sin(kSunMaxElevation) + 1e-4f);
    CHECK(highest > 0.6f);
    // It rises in the east (+X), is south (+Z) at its highest, and sets in the west.
    CHECK(sunDirection(kSunrise + 0.5f).x > 0.5f);
    CHECK(sunDirection(0.5f * (kSunrise + kSunset)).z > 0.5f);
    CHECK(sunDirection(kSunset - 0.5f).x < -0.5f);
    CHECK(moonDirection(0.0f).y > 0.6f);
}

TEST_CASE("time of day: mid-morning keeps the classic look, and the keys blend without jumps") {
    const SkyState day = skyAt(10.0f);
    const LightingSettings old = defaultLighting(true);
    const LightingSettings now = lightingFor(day, true);
    CHECK(now.sunIntensity == doctest::Approx(old.sunIntensity));
    CHECK(now.ambientIntensity == doctest::Approx(old.ambientIntensity));
    CHECK(distance(now.sunColor, old.sunColor) < 1e-4f);
    CHECK(distance(now.skyColor, old.skyColor) < 1e-4f);
    CHECK(distance(now.groundColor, old.groundColor) < 1e-4f);
    CHECK(distance(now.fogColor, old.fogColor) < 1e-4f);
    CHECK(distance(now.sunDir, old.sunDir) < 0.1f);  // the sun is about where it always was
    CHECK(day.night == doctest::Approx(0.0f));
    CHECK(day.daylight == doctest::Approx(1.0f));

    // Small steps change little, including over midnight.
    for (int i = 0; i < 24 * 60; ++i) {
        const float h = static_cast<float>(i) / 60.0f;
        const SkyState a = skyAt(h), b = skyAt(hourOfDay(h + 1.0f / 60.0f));
        CHECK(distance(a.horizon, b.horizon) < 0.03f);
        CHECK(distance(a.zenith, b.zenith) < 0.03f);
        CHECK(distance(a.ambientSky, b.ambientSky) < 0.03f);
        CHECK(std::fabs(a.ambientIntensity - b.ambientIntensity) < 0.01f);
        CHECK(std::fabs(a.lightIntensity - b.lightIntensity) < 0.05f);
        CHECK(std::fabs(a.night - b.night) < 0.06f);
    }
}

TEST_CASE("time of day: night stays pastel and readable, dusk turns warm") {
    const SkyState night = skyAt(0.0f);
    CHECK(night.night == doctest::Approx(1.0f));
    CHECK(night.stars == doctest::Approx(1.0f));
    CHECK(night.daylight == doctest::Approx(0.0f));
    CHECK(night.ambientIntensity >= 0.55f);  // stronger ambient than by day: no muddy dark
    CHECK(night.lightIntensity > 0.25f);     // the moon
    CHECK(luminance(night.horizon) > 0.45f);
    CHECK(luminance(night.zenith) > 0.4f);
    CHECK(luminance(night.ambientSky) > 0.5f);
    // Blue/lavender, not grey or brown.
    CHECK(night.ambientSky.z > night.ambientSky.x);
    CHECK(night.horizon.z > night.horizon.y);
    const SkyState dusk = skyAt(18.8f);
    CHECK(dusk.horizon.x > dusk.horizon.z);  // peach and pink
    CHECK(dusk.lightColor.x > dusk.lightColor.z);
    const SkyState dawn = skyAt(6.2f);
    CHECK(dawn.horizon.x > dawn.horizon.z);
    // Every keyframe color is a palette color: midday is exactly Sky / Blue.
    CHECK(distance(skyAt(12.0f).horizon, pal(Pal::Sky)) < 1e-4f);
    CHECK(distance(skyAt(12.0f).zenith, pal(Pal::Blue)) < 1e-4f);
}

TEST_CASE("time of day: rain greys the sky, dims the sun and fills in the clouds") {
    const SkyState dry = skyAt(12.0f, 0.0f), wet = skyAt(12.0f, 1.0f);
    CHECK(wet.lightIntensity < dry.lightIntensity * 0.6f);
    CHECK(wet.clouds > dry.clouds);
    CHECK(wet.clouds == doctest::Approx(1.0f));
    const float drySat = std::max({dry.horizon.x, dry.horizon.y, dry.horizon.z}) - std::min({dry.horizon.x, dry.horizon.y, dry.horizon.z});
    const float wetSat = std::max({wet.horizon.x, wet.horizon.y, wet.horizon.z}) - std::min({wet.horizon.x, wet.horizon.y, wet.horizon.z});
    CHECK(wetSat < drySat);
    CHECK(skyAt(0.0f, 1.0f).stars == doctest::Approx(0.0f));
    // The moon steps through its phases a day at a time.
    std::set<int> phases;
    for (int d = 0; d < 8; ++d) phases.insert(skyAt(0.0f, 0.0f, d).moonPhase);
    CHECK(phases.size() == 8);
}

// --- weather ------------------------------------------------------------------------------------

TEST_CASE("weather: a pure schedule from the seed, clear on the first day, showers ramp in and out") {
    for (double t = 0.0; t < 24.0; t += 0.1) CHECK(rainAt(1337, t) == 0.0f);
    int wetSlots = 0, slots = 0;
    float previous = rainAt(1337, 24.0);
    for (double t = 24.0; t < 24.0 * 60.0; t += 0.02) {
        const float r = rainAt(1337, t);
        CHECK(r == rainAt(1337, t));  // pure
        CHECK(r >= 0.0f);
        CHECK(r <= 1.0f);
        CHECK(std::fabs(r - previous) < 0.05f);  // never switches at once
        previous = r;
    }
    for (int s = 6; s < 6 * 60; ++s) {
        ++slots;
        if (rainAt(1337, (static_cast<double>(s) + 0.5) * kWeatherSlotHours) > 0.3f) ++wetSlots;
    }
    const float share = static_cast<float>(wetSlots) / static_cast<float>(slots);
    CHECK(share > kRainChance * 0.5f);
    CHECK(share < kRainChance * 1.6f);
    // Another seed, other weather.
    int differ = 0;
    for (double t = 24.0; t < 24.0 * 30.0; t += 1.0) differ += (rainAt(1337, t) > 0.3f) != (rainAt(42, t) > 0.3f);
    CHECK(differ > 0);
    CHECK(rainAt(1337, 10.0, WeatherMode::Rain) > 0.5f);
    CHECK(rainAt(1337, 10.0, WeatherMode::Clear) == 0.0f);
}

// --- stars and clouds -----------------------------------------------------------------------------

TEST_CASE("sky field: stars are a pure function of the seed, on the unit sphere, looping twinkles") {
    const std::vector<Star> a = starField(7), b = starField(7), c = starField(8);
    REQUIRE(a.size() == static_cast<std::size_t>(kStarCount));
    REQUIRE(b.size() == a.size());
    int moved = 0;
    for (std::size_t i = 0; i < a.size(); ++i) {
        CHECK(distance(a[i].direction, b[i].direction) == 0.0f);
        CHECK(a[i].phase == b[i].phase);
        CHECK(engine::length(a[i].direction) == doctest::Approx(1.0f).epsilon(1e-4));
        CHECK(a[i].twinkle > 0);
        CHECK(a[i].brightness > 0.0f);
        CHECK(a[i].brightness <= 1.0f);
        CHECK((a[i].size == 1.0f || a[i].size == 2.0f));
        moved += distance(a[i].direction, c[i].direction) > 1e-3f;
    }
    CHECK(moved > static_cast<int>(a.size()) / 2);
    int above = 0;
    for (const Star& s : a) above += s.direction.y > 0.0f;
    CHECK(above > kStarCount / 3);
    CHECK(above < 2 * kStarCount / 3);
}

TEST_CASE("sky field: clouds fill their tile, float above the mountains, and wrap around the camera") {
    const std::vector<Cloud> a = cloudField(1337), b = cloudField(1337);
    REQUIRE(a.size() == b.size());
    CHECK(a.size() > 30);
    for (std::size_t i = 0; i < a.size(); ++i) {
        CHECK(a[i].center.x == b[i].center.x);
        CHECK(a[i].center.y == b[i].center.y);
        CHECK(a[i].puffs.size() == b[i].puffs.size());
        CHECK(a[i].center.x >= 0.0f);
        CHECK(a[i].center.x < kCloudTile);
        CHECK(a[i].center.y >= 0.0f);
        CHECK(a[i].center.y < kCloudTile);
        CHECK(a[i].altitude >= kCloudMinAltitude);
        CHECK(a[i].altitude <= kCloudMaxAltitude);
        CHECK(a[i].rank >= 0.0f);
        CHECK(a[i].rank < 1.0f);
        CHECK(a[i].puffs.size() >= 3);
    }
    // Wrapped, a cloud is always the copy within half a tile of the camera.
    for (const Vec2 camera : {Vec2{0.0f, 0.0f}, Vec2{5000.0f, -3000.0f}, Vec2{-12345.0f, 777.0f}}) {
        for (const Cloud& c : a) {
            const Vec2 p = wrapCloud(c.center, cloudDrift(1000.0), camera);
            CHECK(std::fabs(p.x - camera.x) <= 0.5f * kCloudTile + 0.01f);
            CHECK(std::fabs(p.y - camera.y) <= 0.5f * kCloudTile + 0.01f);
        }
    }
    // The drift moves with the wind and folds into the tile without jumping.
    for (double t = 0.0; t < 3600.0 * 8.0; t += 37.0) {
        const Vec2 d0 = cloudDrift(t), d1 = cloudDrift(t + 1.0);
        Vec2 step = d1 - d0;
        step.x -= kCloudTile * std::round(step.x / kCloudTile);
        step.y -= kCloudTile * std::round(step.y / kCloudTile);
        CHECK(engine::length(step) == doctest::Approx(kCloudSpeed).epsilon(0.01));
    }
}

// --- the camera fade --------------------------------------------------------------------------------

TEST_CASE("camera fade: a 4x4 Bayer threshold, gone at the eye, untouched farther, occluders thinned") {
    std::set<float> thresholds;
    for (int y = 0; y < 4; ++y) {
        for (int x = 0; x < 4; ++x) {
            const float t = bayer4(x, y);
            CHECK(t > 0.0f);
            CHECK(t < 1.0f);
            thresholds.insert(t);
            CHECK(bayer4(x + 4, y - 8) == t);  // tiles the screen
        }
    }
    CHECK(thresholds.size() == 16);
    // Neighbors differ a lot: the pattern is spread out, not clumped.
    CHECK(std::fabs(bayer4(0, 0) - bayer4(1, 0)) >= 0.5f);

    const Vec3 eye{0.0f, 2.0f, 0.0f};
    const Vec3 head{0.0f, 1.0f, -4.5f};
    const CameraFadeSettings s;
    CHECK(cameraFade(eye + Vec3{0.1f, 0.0f, 0.0f}, eye, std::nullopt) == doctest::Approx(1.0f));
    CHECK(cameraFade(eye + Vec3{5.0f, 0.0f, 0.0f}, eye, std::nullopt) == doctest::Approx(0.0f));
    float last = 1.0f;
    for (float d = 0.3f; d < 3.0f; d += 0.1f) {
        const float f = cameraFade(eye + Vec3{d, 0.0f, 0.0f}, eye, std::nullopt);
        CHECK(f <= last + 1e-6f);
        last = f;
    }
    // On the way to the player: thinned, at most occluderFade. Beside or behind them: kept.
    const Vec3 middle = engine::lerp(eye, head, 0.55f);
    CHECK(cameraFade(middle, eye, head) == doctest::Approx(s.occluderFade));
    CHECK(cameraFade(middle + Vec3{3.0f, 0.0f, 0.0f}, eye, head) == doctest::Approx(0.0f));
    CHECK(cameraFade(head + Vec3{0.0f, 0.0f, -1.0f}, eye, head) == doctest::Approx(0.0f));
    CHECK(cameraFade(head + Vec3{0.6f, 0.0f, 0.0f}, eye, head) == doctest::Approx(0.0f));
    CHECK(cameraFade(middle, eye, std::nullopt) == doctest::Approx(0.0f));  // free camera
}

// --- chimneys ---------------------------------------------------------------------------------------

TEST_CASE("buildings: chimney tops sit above the roof, inside the footprint, only with a chimney") {
    const SettlementPtr town = nearestSettlement(1337, 0.0f, 0.0f, SettlementKind::Town, 3000.0f);
    REQUIRE(town);
    int chimneys = 0;
    for (const Building& b : town->buildings) {
        const std::optional<Vec3> top = chimneyTop(b);
        CHECK(top.has_value() == b.chimney);
        if (!top) continue;
        ++chimneys;
        CHECK(top->y > b.floorHeight() + b.wallHeight());
        CHECK(b.distance({top->x, top->z}) < 0.0f);
        const std::optional<Vec3> again = chimneyTop(b);
        CHECK(distance(*again, *top) == 0.0f);
    }
    CHECK(chimneys > 0);
    for (const Building& w : town->walls) CHECK(!chimneyTop(w));
}

// --- ambient life -----------------------------------------------------------------------------------

namespace {

struct AmbientRun {
    std::vector<engine::Particle> particles;
    std::vector<Butterfly> butterflies;
    std::size_t flocks = 0;
    int fireflies = 0;
};

AmbientRun runAmbience(World& world, float hour, Vec3 player, int ticks, float rain = 0.0f) {
    AmbientLife life;
    engine::ParticleSystem particles(4096);
    const SkyState sky = skyAt(hour, rain);
    AmbientInputs in;
    in.seed = world.seed();
    in.sky = &sky;
    in.player = player;
    in.eye = player + Vec3{0.0f, 2.0f, 4.0f};
    in.world = &world;
    AmbientRun run;
    for (int i = 0; i < ticks; ++i) {
        in.playerWalkPhase = static_cast<float>(i) * 0.3f;  // footsteps
        in.playerSpeed = 6.0f;
        in.playerVelocity = {6.0f, 0.0f, 0.0f};
        life.tick(1.0f / 60.0f, in, particles);
        particles.tick(1.0f / 60.0f);
        run.fireflies = std::max(run.fireflies, life.fireflies());
    }
    run.particles.assign(particles.particles().begin(), particles.particles().end());
    run.butterflies = life.butterflies();
    run.flocks = life.flocks().size();
    return run;
}

bool same(const AmbientRun& a, const AmbientRun& b) {
    if (a.particles.size() != b.particles.size() || a.butterflies.size() != b.butterflies.size()) return false;
    for (std::size_t i = 0; i < a.particles.size(); ++i) {
        if (distance(a.particles[i].position, b.particles[i].position) != 0.0f) return false;
        if (a.particles[i].seed != b.particles[i].seed) return false;
    }
    for (std::size_t i = 0; i < a.butterflies.size(); ++i) {
        if (distance(a.butterflies[i].position, b.butterflies[i].position) != 0.0f) return false;
    }
    return a.flocks == b.flocks;
}

}  // namespace

TEST_CASE("ambient life: spawns are a pure function of the seed and the ticks, near the player, capped") {
    World world(false);
    world.setViewRadius(1);
    world.reset(1337, TerrainLayers{}, nullptr);
    const Vec3 home{40.0f, 0.0f, 40.0f};
    world.preload(home);
    const Vec3 player{home.x, world.surfaceHeight(home.x, home.z), home.z};

    const AmbientRun day = runAmbience(world, 11.0f, player, 60 * 40);
    CHECK(same(day, runAmbience(world, 11.0f, player, 60 * 40)));
    CHECK(!day.particles.empty());  // leaves, motes, footstep dust...
    CHECK(day.butterflies.size() <= static_cast<std::size_t>(AmbientLife::kMaxButterflies));
    for (const engine::Particle& p : day.particles) CHECK(engine::length(Vec2{p.position.x - player.x, p.position.z - player.z}) < 60.0f);
    for (const Butterfly& b : day.butterflies) CHECK(distance(b.position, player) < 50.0f);

    // Night: fireflies, no butterflies; under rain, neither.
    const AmbientRun night = runAmbience(world, 23.0f, player, 60 * 20);
    CHECK(same(night, runAmbience(world, 23.0f, player, 60 * 20)));
    CHECK(night.butterflies.empty());
    CHECK(night.fireflies > 0);
    CHECK(night.fireflies <= AmbientLife::kMaxFireflies);
    const AmbientRun wet = runAmbience(world, 23.0f, player, 60 * 10, 1.0f);
    CHECK(wet.fireflies == 0);
}

// Prints a few meadow spots (where butterflies gather) near the origin, for screenshots:
// rpglite_tests -tc="ambient life: meadows" --no-skip
TEST_CASE("ambient life: meadows" * doctest::skip()) {
    for (const std::uint32_t seed : {1337u, 42u, 7u}) {
        int found = 0;
        for (float r = 20.0f; r < 1500.0f && found < 3; r += 23.0f) {
            for (float a = 0.0f; a < engine::kTwoPi && found < 3; a += 0.37f) {
                const float x = r * std::cos(a), z = r * std::sin(a);
                const NatureFields f = natureFieldsAt(seed, x, z);
                const float h = terrainSurfaceHeight(seed, x, z);
                if (f.meadow > 0.72f && f.forest < 0.2f && h > 2.0f && h < 40.0f) {
                    MESSAGE("seed " << seed << ": --spawn " << x << "," << z << "  meadow " << f.meadow);
                    ++found;
                }
            }
        }
    }
}
