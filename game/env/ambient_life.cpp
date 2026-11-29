#include "game/env/ambient_life.h"

#include <algorithm>
#include <cmath>

#include "engine/math/hash.h"
#include "engine/math/scalar.h"
#include "game/world/buildings.h"
#include "game/world/props.h"
#include "game/world/settlements.h"
#include "game/world/world.h"

namespace rpg {
namespace {

using engine::Particle;
using engine::Rgba8;
using engine::Vec2;
using engine::Vec3;

constexpr Vec3 kUp{0.0f, 1.0f, 0.0f};
constexpr Vec3 kWind{0.8f, 0.0f, 0.6f};  // the foliage's wind (lit.vert), on the ground plane
constexpr int kRefreshTicks = 20;        // nearby trees, chimneys, lamps and fountains, 3 times a second

// Salts: one dice stream per kind of decision.
enum Salt : std::uint32_t {
    kButterflySpawn = 1, kButterflyLook, kBirdSpawn, kBirdLook, kFirefly, kLeaf, kSmoke, kMote, kStep, kFountain,
    kRipple, kSplash, kRainDrop,
};

float smoothstep(float edge0, float edge1, float x) {
    const float t = engine::clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

Rgba8 rgba(Pal entry, float alpha) {
    Rgba8 c = engine::toRgba8(color(entry));
    c.a = static_cast<std::uint8_t>(engine::clamp(alpha, 0.0f, 1.0f) * 255.0f + 0.5f);
    return c;
}

// The next darker palette entry of the same family: particles aren't lit, so after dark
// they take these instead of glowing in day colors.
Pal dimmed(Pal c) {
    switch (c) {
        case Pal::Cream: return Pal::LavenderLight;
        case Pal::StoneLight: return Pal::Stone;
        case Pal::Stone: return Pal::Slate;
        case Pal::LavenderLight: return Pal::Lavender;
        case Pal::Lavender: return Pal::Violet;
        case Pal::SkyLight: return Pal::Sky;
        case Pal::Sky: return Pal::Blue;
        case Pal::Blue: return Pal::Denim;
        case Pal::PinkLight: return Pal::Pink;
        case Pal::Pink: return Pal::Rose;
        case Pal::MintLight: return Pal::Mint;
        case Pal::Mint: return Pal::Moss;
        case Pal::Grass: return Pal::Moss;
        case Pal::Moss: return Pal::Forest;
        case Pal::Sand: return Pal::Dirt;
        case Pal::Dirt: return Pal::Bark;
        case Pal::Bark: return Pal::Umber;
        case Pal::Butter: return Pal::Yellow;
        case Pal::Yellow: return Pal::Ochre;
        case Pal::PeachLight: return Pal::Peach;
        case Pal::Peach: return Pal::Clay;
        default: return c;
    }
}
// Night-adjusted color: dimmed with probability `night` (rolled by `r`), so a scene at
// dusk mixes both, each particle in a palette color.
Pal byNight(Pal c, float night, float r) {
    return r < night ? dimmed(c) : c;
}

// A point on the ground plane `r` meters from `center` at angle `a`.
Vec3 around(Vec3 center, float r, float a) {
    return {center.x + r * std::cos(a), center.y, center.z + r * std::sin(a)};
}

float distanceXZ(Vec3 a, Vec3 b) {
    return std::hypot(a.x - b.x, a.z - b.z);
}

// Canopy middle and radius of the round tree variants (prop_models.cpp), before scale.
constexpr float kCrownHeight[4] = {4.25f, 5.0f, 4.4f, 4.25f};
constexpr float kCrownRadius[4] = {1.9f, 1.35f, 1.6f, 1.9f};

// Fountain model (buildings.cpp), before scale: the jet on top, the bowl's water and rim,
// the basin's water.
constexpr float kJetHeight = 2.15f;
constexpr float kBowlWater = 1.69f;
constexpr float kBowlRim = 0.6f;
constexpr float kBasinWater = 0.64f;

constexpr std::array<std::pair<Pal, Pal>, 6> kWings = {{
    {Pal::Pink, Pal::Rose},
    {Pal::Butter, Pal::Yellow},
    {Pal::LavenderLight, Pal::Lavender},
    {Pal::SkyLight, Pal::Sky},
    {Pal::PeachLight, Pal::Peach},
    {Pal::Cream, Pal::Pink},
}};

}  // namespace

void AmbientLife::reset() {
    *this = AmbientLife{};
}

float AmbientLife::roll(std::uint32_t salt, std::uint32_t k) const {
    const std::uint32_t t = engine::hash2(static_cast<std::int32_t>(ticks_), static_cast<std::int32_t>(ticks_ >> 32), seed_);
    return engine::unitFloat(engine::hashCombine(engine::hashCombine(t, salt), k));
}

int AmbientLife::fireflies() const {
    return static_cast<int>(std::count_if(fireflyDeaths_.begin(), fireflyDeaths_.end(),
                                          [&](float d) { return static_cast<double>(d) > seconds_; }));
}

void AmbientLife::tick(float dt, const AmbientInputs& in, engine::ParticleSystem& particles) {
    if (!in.sky || !in.world) return;
    seed_ = in.seed;
    ++ticks_;
    previousSeconds_ = seconds_;
    seconds_ += dt;
    rain_ = in.sky->rain;
    rainCenter_ = in.eye;
    std::erase_if(fireflyDeaths_, [&](float d) { return static_cast<double>(d) <= seconds_; });
    if (refreshIn_-- <= 0) {
        refreshIn_ = kRefreshTicks;
        refreshNearby(in);
    }
    tickButterflies(dt, in);
    tickBirds(dt, in);
    emitFireflies(dt, in, particles);
    emitLeaves(dt, in, particles);
    emitSmoke(dt, in, particles);
    emitMotes(dt, in, particles);
    emitSteps(in, particles);
    emitFountains(dt, in, particles);
    emitRain(dt, in, particles);
}

void AmbientLife::refreshNearby(const AmbientInputs& in) {
    const World& world = *in.world;
    std::vector<PropInstance> found;
    trees_.clear();
    world.propsNear(in.player, 24.0f, PropKind::RoundTree, found);
    for (const PropInstance& p : found) {
        const int v = std::clamp(static_cast<int>(p.variant), 0, 3);
        trees_.push_back({p.position + p.up * (kCrownHeight[v] * p.scale), kCrownRadius[v] * p.scale, v});
    }

    chimneys_.clear();
    for (const SettlementPtr& s : settlementsNear(in.seed, in.player.x, in.player.z, 150.0f)) {
        for (const Building& b : s->buildings) {
            if (!b.chimney || engine::length(b.center - Vec2{in.player.x, in.player.z}) > 140.0f) continue;
            if (const std::optional<Vec3> top = chimneyTop(b)) chimneys_.push_back(*top);
        }
    }
    std::sort(chimneys_.begin(), chimneys_.end(),
              [&](Vec3 a, Vec3 b) { return distanceXZ(a, in.player) < distanceXZ(b, in.player); });
    if (chimneys_.size() > 14) chimneys_.resize(14);

    found.clear();
    lamps_.clear();
    world.propsNear(in.player, 90.0f, PropKind::LampPost, found);
    for (const PropInstance& p : found) lamps_.push_back(p.position + kUp * (kLanternHeight * p.scale));
    for (const Vec3& fire : in.fires) lamps_.push_back(fire + kUp * 0.25f);
    std::sort(lamps_.begin(), lamps_.end(), [&](Vec3 a, Vec3 b) { return distanceXZ(a, in.player) < distanceXZ(b, in.player); });

    found.clear();
    fountains_.clear();
    fountainScales_.clear();
    world.propsNear(in.player, 70.0f, PropKind::Fountain, found);
    for (const PropInstance& p : found) {
        fountains_.push_back(p.position);
        fountainScales_.push_back(p.scale);
    }
}

// --- butterflies --------------------------------------------------------------------------

void AmbientLife::tickButterflies(float dt, const AmbientInputs& in) {
    const SkyState& sky = *in.sky;
    const World& world = *in.world;
    // A new one now and then, where the meadows bloom.
    if (sky.daylight > 0.35f && sky.rain < 0.25f && static_cast<int>(butterflies_.size()) < kMaxButterflies &&
        roll(kButterflySpawn) < dt * 1.5f) {
        const Vec3 p = around(in.player, 2.5f + 11.0f * roll(kButterflySpawn, 1), engine::kTwoPi * roll(kButterflySpawn, 2));
        const float ground = world.surfaceHeight(p.x, p.z);
        const NatureFields f = natureFieldsAt(in.seed, p.x, p.z);
        const float habitat = smoothstep(0.42f, 0.66f, f.meadow) * (1.0f - 0.7f * f.forest) + 0.25f * f.blossom + 0.06f;
        if (ground > kSeaLevel + 0.3f && roll(kButterflySpawn, 3) < habitat * sky.daylight) {
            Butterfly b;
            b.seed = engine::hash2(static_cast<std::int32_t>(ticks_), 7, in.seed);
            b.home = {p.x, ground + 0.8f, p.z};
            b.position = b.previous = b.home;
            b.heading = engine::kTwoPi * roll(kButterflyLook);
            b.life = 25.0f + 20.0f * roll(kButterflyLook, 1);
            b.flapRate = engine::kTwoPi * (5.0f + 2.5f * roll(kButterflyLook, 2));
            b.wander = 10.0f * roll(kButterflyLook, 3);
            const auto& wings = kWings[static_cast<std::size_t>(roll(kButterflyLook, 4) * kWings.size()) % kWings.size()];
            b.front = wings.first;
            b.back = wings.second;
            butterflies_.push_back(b);
        }
    }

    for (Butterfly& b : butterflies_) {
        b.previous = b.position;
        b.age += dt;
        b.wander += dt;
        b.flap = std::fmod(b.flap + b.flapRate * dt, engine::kTwoPi);
        const float phase = engine::unitFloat(b.seed) * engine::kTwoPi;
        float turn = 1.7f * std::sin(b.wander * 1.3f + phase) + 1.0f * std::sin(b.wander * 3.3f + 2.0f * phase);
        // Drift back toward home, flee from the player.
        const Vec3 toHome = b.home - b.position;
        const Vec3 fromPlayer = b.position - in.player;
        float want = b.heading;
        float steer = 0.0f;
        if (std::hypot(fromPlayer.x, fromPlayer.z) < 1.8f) {
            want = std::atan2(fromPlayer.z, fromPlayer.x);
            steer = 6.0f;
            b.lift = 1.0f;
        } else if (std::hypot(toHome.x, toHome.z) > 3.5f) {
            want = std::atan2(toHome.z, toHome.x);
            steer = 2.5f;
        }
        if (steer > 0.0f) {
            float d = std::remainder(want - b.heading, engine::kTwoPi);
            turn += engine::clamp(d * steer, -steer, steer);
        }
        b.heading += turn * dt;
        b.lift = std::max(0.0f, b.lift - 0.4f * dt);
        const float speed = 1.0f + 0.35f * std::sin(b.wander * 2.1f + phase) + 1.6f * b.lift;
        const float ground = std::max(in.world->surfaceHeight(b.position.x, b.position.z), kSeaLevel);
        const float target = ground + 0.55f + 0.65f * (0.5f + 0.5f * std::sin(b.wander * 0.7f + phase)) + 2.2f * b.lift;
        const float climb = (target - b.position.y) * 1.6f + 0.45f * std::sin(b.flap);
        b.position += Vec3{std::cos(b.heading) * speed, climb, std::sin(b.heading) * speed} * dt;
    }
    std::erase_if(butterflies_, [&](const Butterfly& b) { return b.age >= b.life || distanceXZ(b.position, in.player) > 45.0f; });
}

// --- birds ----------------------------------------------------------------------------------

void AmbientLife::tickBirds(float dt, const AmbientInputs& in) {
    const SkyState& sky = *in.sky;
    if (flocks_.empty() && sky.daylight > 0.3f && sky.rain < 0.4f && roll(kBirdSpawn) < dt / 30.0f) {
        Flock f;
        const float heading = engine::kTwoPi * roll(kBirdSpawn, 1);
        f.direction = {std::cos(heading), 0.0f, std::sin(heading)};
        const Vec3 side{-f.direction.z, 0.0f, f.direction.x};
        const float ground = std::max(in.world->surfaceHeight(in.player.x, in.player.z), kSeaLevel);
        f.start = in.player - f.direction * 140.0f + side * (80.0f * roll(kBirdSpawn, 2) - 40.0f);
        f.start.y = std::max(in.player.y, ground) + 20.0f + 14.0f * roll(kBirdSpawn, 3);
        f.speed = 9.0f + 3.0f * roll(kBirdSpawn, 4);
        const int n = 4 + static_cast<int>(roll(kBirdSpawn, 5) * 5.0f);
        for (int i = 0; i < n; ++i) {
            Bird b;
            const float k = static_cast<float>((i + 1) / 2);
            const float s = i % 2 == 1 ? 1.0f : -1.0f;
            b.offset = f.direction * (-3.0f * k) + side * (2.6f * k * s) + kUp * (0.5f * (roll(kBirdLook, static_cast<std::uint32_t>(i)) - 0.5f));
            b.phase = engine::kTwoPi * roll(kBirdLook, static_cast<std::uint32_t>(i) + 100u);
            f.birds.push_back(b);
        }
        flocks_.push_back(std::move(f));
    }
    for (Flock& f : flocks_) {
        f.previous = f.distance;
        f.distance += f.speed * dt;
    }
    std::erase_if(flocks_, [](const Flock& f) { return f.distance > f.length; });
}

// --- particles --------------------------------------------------------------------------------

void AmbientLife::emitFireflies(float dt, const AmbientInputs& in, engine::ParticleSystem& particles) {
    const SkyState& sky = *in.sky;
    if (sky.night < 0.35f || sky.rain > 0.3f) {
        fireflyDebt_ = 0.0f;
        return;
    }
    fireflyDebt_ += 24.0f * sky.night * dt;
    int alive = static_cast<int>(fireflyDeaths_.size());
    for (std::uint32_t k = 0; fireflyDebt_ >= 1.0f; ++k) {
        fireflyDebt_ -= 1.0f;
        if (alive >= kMaxFireflies) continue;
        const Vec3 p = around(in.player, 2.5f + 18.0f * roll(kFirefly, k * 8), engine::kTwoPi * roll(kFirefly, k * 8 + 1));
        const float ground = in.world->surfaceHeight(p.x, p.z);
        const NatureFields f = natureFieldsAt(in.seed, p.x, p.z);
        const float water = ground < 1.5f ? 0.5f : 0.0f;
        float habitat = std::min(1.0f, 0.15f + 0.7f * f.forestRegion + 0.5f * f.shore + water + 0.25f * f.meadow);
        if (settlementGroundAt(in.seed, p.x, p.z) != SettlementGround::Wild) habitat *= 0.1f;  // few in the streets
        if (roll(kFirefly, k * 8 + 2) > habitat) continue;
        Particle glow;
        const float base = std::max(ground, kSeaLevel);
        const float h = roll(kFirefly, k * 8 + 3);
        glow.position = {p.x, base + 0.35f + 1.9f * h * h, p.z};
        glow.velocity = {0.24f * (roll(kFirefly, k * 8 + 4) - 0.5f), 0.08f * (roll(kFirefly, k * 8 + 5) - 0.5f),
                         0.24f * (roll(kFirefly, k * 8 + 6) - 0.5f)};
        glow.life = 1.8f + 1.6f * roll(kFirefly, k * 8 + 7);
        glow.fadeIn = 0.35f;
        glow.fadeOut = 0.45f;
        glow.wobble = 0.3f;
        glow.wobbleRate = 0.4f;
        glow.seed = engine::hash2(static_cast<std::int32_t>(ticks_), static_cast<std::int32_t>(k), in.seed ^ kFirefly);
        Particle halo = glow;  // same seed and velocity: they move as one
        glow.color = rgba(Pal::Butter, 1.0f);
        glow.size = 0.05f;
        halo.color = rgba(Pal::Yellow, 0.3f);
        halo.size = 0.15f;
        particles.emit(halo);
        particles.emit(glow);
        fireflyDeaths_.push_back(static_cast<float>(seconds_) + glow.life);
        ++alive;
    }
}

void AmbientLife::emitLeaves(float dt, const AmbientInputs& in, engine::ParticleSystem& particles) {
    if (trees_.empty()) {
        leafDebt_ = 0.0f;
        return;
    }
    const SkyState& sky = *in.sky;
    const float trees = static_cast<float>(std::min<std::size_t>(trees_.size(), 10));
    leafDebt_ += trees * 0.32f * (0.6f + 0.4f * sky.daylight) * (1.0f + sky.rain) * dt;
    for (std::uint32_t k = 0; leafDebt_ >= 1.0f; ++k) {
        leafDebt_ -= 1.0f;
        const Tree& t = trees_[static_cast<std::size_t>(roll(kLeaf, k * 8) * static_cast<float>(trees_.size())) % trees_.size()];
        const float r = t.radius * 0.85f * std::sqrt(roll(kLeaf, k * 8 + 1));
        Vec3 p = around(t.crown, r, engine::kTwoPi * roll(kLeaf, k * 8 + 2));
        p.y -= t.radius * 0.4f * roll(kLeaf, k * 8 + 3);
        static constexpr Pal kGreen[] = {Pal::Moss, Pal::Grass, Pal::Moss, Pal::Forest, Pal::Grass, Pal::Ochre};
        static constexpr Pal kBirch[] = {Pal::Grass, Pal::Mint, Pal::Butter, Pal::Grass, Pal::Yellow, Pal::Grass};
        static constexpr Pal kPetal[] = {Pal::Pink, Pal::PinkLight, Pal::Pink, Pal::Rose, Pal::PinkLight, Pal::Cream};
        const Pal* colors = t.variant == 3 ? kPetal : (t.variant == 1 ? kBirch : kGreen);
        const auto pick = static_cast<std::size_t>(roll(kLeaf, k * 8 + 4) * 6.0f) % 6;
        Particle leaf;
        leaf.position = p;
        leaf.velocity = kWind * (0.25f + 0.3f * roll(kLeaf, k * 8 + 5)) + Vec3{0.0f, -0.1f, 0.0f};
        leaf.color = rgba(byNight(colors[pick], sky.night, roll(kLeaf, k * 8 + 6)), 1.0f);
        leaf.size = t.variant == 3 ? 0.075f : 0.09f;
        leaf.life = 7.0f + 3.0f * roll(kLeaf, k * 8 + 7);
        leaf.gravity = 0.45f;
        leaf.drag = 1.6f;
        leaf.fadeIn = 0.04f;
        leaf.fadeOut = 0.2f;
        leaf.wobble = 0.55f;
        leaf.wobbleRate = 0.45f;
        leaf.floor = std::max(in.world->surfaceHeight(p.x, p.z), kSeaLevel) + 0.015f;
        leaf.seed = engine::hash2(static_cast<std::int32_t>(ticks_), static_cast<std::int32_t>(k), in.seed ^ kLeaf);
        particles.emit(leaf);
    }
}

void AmbientLife::emitSmoke(float dt, const AmbientInputs& in, engine::ParticleSystem& particles) {
    if (chimneys_.empty()) {
        smokeDebt_ = 0.0f;
        return;
    }
    const SkyState& sky = *in.sky;
    // More fires burn in the evening and the cold morning.
    smokeDebt_ += static_cast<float>(chimneys_.size()) * 3.0f * (0.6f + 0.4f * sky.night) * dt;
    for (std::uint32_t k = 0; smokeDebt_ >= 1.0f; ++k) {
        smokeDebt_ -= 1.0f;
        const Vec3 top = chimneys_[static_cast<std::size_t>(roll(kSmoke, k * 8) * static_cast<float>(chimneys_.size())) %
                                   chimneys_.size()];
        // Grey-lavender, so it reads against a pale sky.
        static constexpr Pal kPuffs[] = {Pal::Stone, Pal::StoneLight, Pal::Lavender, Pal::Stone};
        Particle puff;
        puff.position = top + Vec3{0.16f * (roll(kSmoke, k * 8 + 1) - 0.5f), 0.0f, 0.16f * (roll(kSmoke, k * 8 + 2) - 0.5f)};
        puff.velocity = kUp * (0.55f + 0.3f * roll(kSmoke, k * 8 + 3)) + kWind * 0.3f;
        const Pal c = byNight(kPuffs[static_cast<std::size_t>(roll(kSmoke, k * 8 + 4) * 4.0f) % 4], sky.night,
                              roll(kSmoke, k * 8 + 5));
        puff.color = rgba(c, 0.7f);
        puff.size = 0.22f + 0.1f * roll(kSmoke, k * 8 + 6);
        puff.endSize = 0.9f + 0.4f * roll(kSmoke, k * 8 + 7);
        puff.life = 4.5f + 1.5f * roll(kSmoke, k * 8 + 6);
        puff.gravity = -0.12f;
        puff.drag = 0.35f;
        puff.fadeIn = 0.12f;
        puff.fadeOut = 0.6f;
        puff.wobble = 0.25f;
        puff.wobbleRate = 0.3f;
        puff.seed = engine::hash2(static_cast<std::int32_t>(ticks_), static_cast<std::int32_t>(k), in.seed ^ kSmoke);
        particles.emit(puff);
    }
}

void AmbientLife::emitMotes(float dt, const AmbientInputs& in, engine::ParticleSystem& particles) {
    const SkyState& sky = *in.sky;
    if (sky.daylight < 0.5f || sky.rain > 0.15f) {
        moteDebt_ = 0.0f;
        return;
    }
    moteDebt_ += 4.0f * sky.daylight * dt;
    for (std::uint32_t k = 0; moteDebt_ >= 1.0f; ++k) {
        moteDebt_ -= 1.0f;
        const Vec3 p = around(in.eye, 1.5f + 8.0f * roll(kMote, k * 8), engine::kTwoPi * roll(kMote, k * 8 + 1));
        const float ground = std::max(in.world->surfaceHeight(p.x, p.z), kSeaLevel);
        Particle mote;
        mote.position = {p.x, ground + 0.3f + 2.2f * roll(kMote, k * 8 + 2), p.z};
        mote.velocity = kWind * 0.15f + Vec3{0.1f * (roll(kMote, k * 8 + 3) - 0.5f), 0.04f, 0.1f * (roll(kMote, k * 8 + 4) - 0.5f)};
        mote.color = rgba(roll(kMote, k * 8 + 5) < 0.6f ? Pal::Butter : Pal::Cream, 0.8f);
        mote.size = 0.028f;
        mote.life = 4.0f + 2.0f * roll(kMote, k * 8 + 6);
        mote.fadeIn = 0.3f;
        mote.fadeOut = 0.35f;
        mote.wobble = 0.15f;
        mote.wobbleRate = 0.3f;
        mote.seed = engine::hash2(static_cast<std::int32_t>(ticks_), static_cast<std::int32_t>(k), in.seed ^ kMote);
        particles.emit(mote);
    }
}

void AmbientLife::emitSteps(const AmbientInputs& in, engine::ParticleSystem& particles) {
    const SkyState& sky = *in.sky;
    const World& world = *in.world;
    const int step = static_cast<int>(std::floor(in.playerWalkPhase / engine::kPi));
    const bool stepped = step != lastStep_;
    lastStep_ = step;
    const bool landed = in.playerOnGround && !wasOnGround_ && fallSpeed_ > 4.0f;
    wasOnGround_ = in.playerOnGround;
    fallSpeed_ = in.playerOnGround ? 0.0f : std::max(fallSpeed_, -in.playerVelocity.y);
    if (!in.playerOnGround || (!stepped && !landed)) return;

    const Vec3 feet = in.player;
    const float ground = world.surfaceHeight(feet.x, feet.z);
    const auto seed = engine::hash2(static_cast<std::int32_t>(ticks_), 0, in.seed ^ kStep);
    if (ground < kSeaLevel - 0.08f && feet.y < kSeaLevel + 0.1f) {
        if (in.playerSpeed < 0.6f && !landed) return;
        // Wading: droplets thrown up, a ring of foam on the surface.
        Particle drop;
        drop.position = {feet.x, kSeaLevel + 0.03f, feet.z};
        drop.color = rgba(byNight(Pal::SkyLight, sky.night, roll(kSplash)), 0.9f);
        drop.size = 0.05f;
        drop.endSize = 0.03f;
        drop.life = 0.6f;
        drop.gravity = 9.0f;
        drop.floor = kSeaLevel;
        drop.fadeOut = 0.3f;
        particles.burst(drop, landed ? 14 : 7, kUp, 0.65f, 1.1f, landed ? 3.2f : 2.3f, seed);
        Particle foam;
        foam.position = {feet.x, kSeaLevel + 0.02f, feet.z};
        foam.color = rgba(byNight(Pal::Cream, sky.night, roll(kSplash, 1)), 0.7f);
        foam.size = 0.07f;
        foam.life = 0.55f;
        foam.drag = 2.0f;
        foam.fadeOut = 0.5f;
        particles.ring(foam, landed ? 12 : 8, 0.15f, landed ? 1.1f : 0.7f, seed ^ 0x51u);
        return;
    }
    if (!landed && in.playerSpeed < in.sprintSpeed) return;
    // Running (or a hard landing): a puff of whatever the ground is made of.
    Pal dust = Pal::Dirt;
    switch (world.groundAt(feet.x, feet.z)) {
        case Ground::Sand: dust = Pal::Sand; break;
        case Ground::Snow: dust = Pal::Cream; break;
        case Ground::Rock: dust = Pal::StoneLight; break;
        case Ground::Grass: dust = Pal::Mint; break;
        case Ground::Dirt: dust = Pal::Dirt; break;
    }
    if (settlementGroundAt(in.seed, feet.x, feet.z) == SettlementGround::Paved) dust = Pal::StoneLight;
    Particle puff;
    puff.position = feet + Vec3{0.0f, 0.06f, 0.0f};
    puff.color = rgba(byNight(dust, sky.night, roll(kStep)), 0.55f);
    puff.size = 0.12f;
    puff.endSize = 0.32f;
    puff.life = 0.65f;
    puff.gravity = -0.25f;
    puff.drag = 3.5f;
    puff.fadeOut = 0.6f;
    if (landed) {
        particles.ring(puff, 10, 0.25f, 1.4f, seed);
    } else {
        Vec3 back = -in.playerVelocity;
        back.y = 0.0f;
        particles.burst(puff, 4, engine::normalize(back + kUp * 0.6f), 0.7f, 0.3f, 0.9f, seed);
    }
}

void AmbientLife::emitFountains(float dt, const AmbientInputs& in, engine::ParticleSystem& particles) {
    if (fountains_.empty()) {
        fountainDebt_ = 0.0f;
        return;
    }
    const SkyState& sky = *in.sky;
    fountainDebt_ += static_cast<float>(fountains_.size()) * 26.0f * dt;
    for (std::uint32_t k = 0; fountainDebt_ >= 1.0f; ++k) {
        fountainDebt_ -= 1.0f;
        const auto i = static_cast<std::size_t>(roll(kFountain, k * 8) * static_cast<float>(fountains_.size())) % fountains_.size();
        const Vec3 base = fountains_[i];
        const float s = fountainScales_[i];
        const float a = engine::kTwoPi * roll(kFountain, k * 8 + 1);
        const Vec3 out{std::cos(a), 0.0f, std::sin(a)};
        Particle drop;
        drop.color = rgba(byNight(roll(kFountain, k * 8 + 2) < 0.6f ? Pal::SkyLight : Pal::Cream, sky.night,
                                  roll(kFountain, k * 8 + 3)), 0.85f);
        drop.size = 0.05f;
        drop.gravity = 9.0f;
        drop.fadeOut = 0.25f;
        drop.life = 0.6f;
        if (roll(kFountain, k * 8 + 4) < 0.55f) {  // the jet on top, falling into the bowl
            drop.position = base + kUp * (kJetHeight * s);
            drop.velocity = kUp * (1.1f + 0.5f * roll(kFountain, k * 8 + 5)) + out * (0.25f + 0.35f * roll(kFountain, k * 8 + 6));
            drop.floor = base.y + kBowlWater * s;
        } else {  // over the bowl's rim, down to the basin
            drop.position = base + kUp * (kBowlWater * s - 0.02f) + out * (kBowlRim * s);
            drop.velocity = out * (0.3f + 0.25f * roll(kFountain, k * 8 + 5));
            drop.floor = base.y + kBasinWater * s;
            drop.life = 0.7f;
        }
        drop.seed = engine::hash2(static_cast<std::int32_t>(ticks_), static_cast<std::int32_t>(k), in.seed ^ kFountain);
        particles.emit(drop);
    }
}

void AmbientLife::emitRain(float dt, const AmbientInputs& in, engine::ParticleSystem& particles) {
    const SkyState& sky = *in.sky;
    if (sky.rain < 0.02f) {
        rippleDebt_ = 0.0f;
        return;
    }
    // Rings on the water and drops bouncing on the ground around the player.
    rippleDebt_ += 45.0f * sky.rain * dt;
    for (std::uint32_t k = 0; rippleDebt_ >= 1.0f; ++k) {
        rippleDebt_ -= 1.0f;
        const Vec3 p = around(in.player, 14.0f * std::sqrt(roll(kRipple, k * 4)), engine::kTwoPi * roll(kRipple, k * 4 + 1));
        const float ground = in.world->surfaceHeight(p.x, p.z);
        const auto seed = engine::hash2(static_cast<std::int32_t>(ticks_), static_cast<std::int32_t>(k), in.seed ^ kRipple);
        if (ground < kSeaLevel - 0.05f) {
            Particle ring;
            ring.position = {p.x, kSeaLevel + 0.02f, p.z};
            ring.color = rgba(byNight(Pal::SkyLight, sky.night, roll(kRipple, k * 4 + 2)), 0.6f);
            ring.size = 0.04f;
            ring.life = 0.6f;
            ring.drag = 1.5f;
            ring.fadeOut = 0.6f;
            particles.ring(ring, 6, 0.05f, 0.4f, seed);
        } else {
            Particle drop;
            drop.position = {p.x, ground + 0.03f, p.z};
            drop.color = rgba(byNight(Pal::SkyLight, sky.night, roll(kRipple, k * 4 + 2)), 0.7f);
            drop.size = 0.035f;
            drop.life = 0.3f;
            drop.gravity = 6.0f;
            drop.floor = ground;
            particles.burst(drop, 2, kUp, 0.5f, 0.5f, 0.9f, seed);
        }
    }
}

// --- drawing ----------------------------------------------------------------------------------

void AmbientLife::append(engine::FxBatch& batch, const View& v) const {
    const float night = v.sky ? v.sky->night : 0.0f;

    // Butterflies: two pairs of wings beating together around a dark body, every wing inked
    // like the characters (a dark copy a little bigger, drawn first: the batch draws in order).
    const Rgba8 ink = rgba(Pal::Black, 0.9f);
    const auto wing = [&](Vec3 a, Vec3 b, Vec3 c, Vec3 d, Rgba8 paint) {
        const Vec3 mid = (a + b + c + d) * 0.25f;
        const auto grow = [&](Vec3 q) { return mid + (q - mid) * 1.22f; };
        batch.quad(grow(a), grow(b), grow(c), grow(d), ink);
        batch.quad(a, b, c, d, paint);
    };
    for (const Butterfly& b : butterflies_) {
        const float fade = std::min({1.0f, b.age / 0.8f, (b.life - b.age) / 0.8f});
        if (fade <= 0.0f) continue;
        const Vec3 p = engine::lerp(b.previous, b.position, v.alpha);
        const Vec3 f{std::cos(b.heading), 0.0f, std::sin(b.heading)};
        const Vec3 side{-f.z, 0.0f, f.x};
        const float size = 0.2f * fade;  // big for a butterfly: chibi scale, and it has to read
        // Wing angle above level: mostly spread flat (so they read from above), a quick beat up.
        const float beat = 0.5f + 0.5f * std::sin(b.flap);
        const float open = -0.15f + 1.35f * beat * beat;
        const Rgba8 front = rgba(byNight(b.front, night, 0.5f), 1.0f);
        const Rgba8 back = rgba(byNight(b.back, night, 0.5f), 1.0f);
        // The body: a thin dark stroke along the heading, turned to face the eye.
        const Vec3 across = engine::cross(f, v.eye - p);
        const float len = engine::length(across);
        if (len > 1e-4f) {
            const Vec3 w = across * (0.045f * size / len);
            const Vec3 head = p + f * (0.35f * size), tail = p - f * (0.55f * size);
            batch.quad(tail - w, tail + w, head + w, head - w, ink);
        }
        for (const float s : {1.0f, -1.0f}) {
            const Vec3 w = side * (s * std::cos(open)) + kUp * std::sin(open);
            const Vec3 a = p + f * (0.35f * size), c = p - f * (0.05f * size);
            wing(a, c, c + w * (0.9f * size) - f * (0.05f * size), a + w * (0.85f * size) + f * (0.3f * size), front);
            const Vec3 d = p - f * (0.5f * size);
            wing(c, d, d + w * (0.55f * size) - f * (0.25f * size), c + w * (0.75f * size) - f * (0.1f * size), back);
        }
    }

    // Birds: thin V silhouettes, flapping, now and then gliding.
    const float t = engine::lerp(static_cast<float>(previousSeconds_), static_cast<float>(seconds_), v.alpha);
    for (const Flock& flock : flocks_) {
        const Vec3 leader = flock.start + flock.direction * engine::lerp(flock.previous, flock.distance, v.alpha);
        const Vec3 f = flock.direction, side{-f.z, 0.0f, f.x};
        const float fadeIn = engine::clamp(flock.distance / 25.0f, 0.0f, 1.0f);
        const float fadeOut = engine::clamp((flock.length - flock.distance) / 25.0f, 0.0f, 1.0f);
        const Rgba8 silhouette = rgba(Pal::Black, 0.82f * std::min(fadeIn, fadeOut));
        for (const Bird& bird : flock.birds) {
            const Vec3 c = leader + bird.offset;
            const bool glide = std::sin(t * 0.7f + bird.phase) > 0.45f;
            const float angle = glide ? 0.2f : 0.55f * std::sin(t * engine::kTwoPi * 3.0f + bird.phase);
            const float span = 0.9f;  // half the wingspan: gull-sized, so it reads from below
            for (const float s : {1.0f, -1.0f}) {
                const Vec3 tip = c + side * (s * span * std::cos(angle)) + kUp * (span * std::sin(angle)) - f * 0.2f;
                batch.quad(c + f * 0.16f, c - f * 0.12f, tip - f * 0.06f, tip + f * 0.05f, silhouette);
            }
        }
    }

    // Lamp halos after dark: a soft diamond and a brighter square around each lantern.
    if (night > 0.03f) {
        const Vec3 dr = (v.right + v.up) * 0.70710678f, du = (v.up - v.right) * 0.70710678f;
        for (const Vec3& lamp : lamps_) {
            if (engine::length(lamp - v.eye) > 90.0f) continue;
            batch.square(lamp, 1.3f, dr, du, rgba(Pal::Butter, 0.09f * night));
            batch.square(lamp, 0.62f, v.right, v.up, rgba(Pal::Yellow, 0.2f * night));
        }
    }

    // Rain: streaks falling in cells anchored to the world around the camera, each drop's
    // height a pure function of the clock, so nothing is simulated.
    if (rain_ > 0.02f) {
        constexpr float kCell = 2.0f, kRadius = 15.0f, kSpan = 18.0f, kFall = 11.0f, kLength = 0.65f;
        const Vec3 velocity = Vec3{kWind.x * 1.4f, -kFall, kWind.z * 1.4f};
        const Vec3 axis = engine::normalize(velocity);
        const Rgba8 streak = rgba(night > 0.5f ? Pal::Lavender : Pal::SkyLight, 0.55f * std::min(1.0f, 0.4f + rain_));
        const int cells = static_cast<int>(kRadius / kCell);
        const int cx0 = static_cast<int>(std::floor(rainCenter_.x / kCell)), cz0 = static_cast<int>(std::floor(rainCenter_.z / kCell));
        for (int dz = -cells; dz <= cells; ++dz) {
            for (int dx = -cells; dx <= cells; ++dx) {
                if (dx * dx + dz * dz > cells * cells) continue;
                for (std::uint32_t k = 0; k < 5; ++k) {
                    const std::uint32_t h = engine::hashCombine(engine::hash2(cx0 + dx, cz0 + dz, seed_ ^ kRainDrop), k);
                    if (engine::unitFloat(h) > rain_) continue;
                    const float fx = engine::unitFloat(engine::hash32(h ^ 0x1u)), fz = engine::unitFloat(engine::hash32(h ^ 0x2u));
                    const float phase = engine::unitFloat(engine::hash32(h ^ 0x3u));
                    const float y = rainCenter_.y + 0.5f * kSpan - std::fmod(t * kFall + phase * kSpan, kSpan);
                    const Vec3 p{(static_cast<float>(cx0 + dx) + fx) * kCell, y, (static_cast<float>(cz0 + dz) + fz) * kCell};
                    const Vec3 toEye = v.eye - p;
                    const Vec3 across = engine::cross(axis, toEye);
                    const float len = engine::length(across);
                    if (len < 1e-3f) continue;
                    const Vec3 w = across * (0.01f / len);
                    const Vec3 tail = p - axis * kLength;
                    batch.quad(tail - w, tail + w, p + w, p - w, streak);
                }
            }
        }
    }
}

void AmbientLife::lightLamps(LightingSettings& lighting, float night, Vec3 eye) const {
    lighting.lampIntensity = 0.0f;
    lighting.lampCount = 0;
    lighting.lamps = {};
    if (night < 0.02f || lamps_.empty()) return;
    std::array<std::pair<float, Vec3>, 64> nearest{};
    std::size_t n = 0;
    for (const Vec3& lamp : lamps_) {
        const float d = engine::length(lamp - eye);
        if (d > 70.0f || n >= nearest.size()) continue;
        nearest[n++] = {d, lamp};
    }
    std::sort(nearest.begin(), nearest.begin() + static_cast<std::ptrdiff_t>(n),
              [](const auto& a, const auto& b) { return a.first < b.first; });
    for (std::size_t i = 0; i < std::min<std::size_t>(n, LightingSettings::kMaxLamps); ++i) {
        const Vec3 p = nearest[i].second;
        lighting.lamps[i] = {p.x, p.y, p.z, kLampReach};
        ++lighting.lampCount;
    }
    lighting.lampColor = engine::toVec3(color(Pal::Peach));
    lighting.lampIntensity = 1.0f * night;
}

}  // namespace rpg
