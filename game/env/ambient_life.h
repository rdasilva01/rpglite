#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <vector>

#include "engine/gfx/fx.h"
#include "engine/gfx/particles.h"
#include "engine/math/vec.h"
#include "game/env/time_of_day.h"
#include "game/lighting.h"
#include "game/palette.h"

namespace rpg {

class World;

// --- ambient life ------------------------------------------------------------------------
//
// The small things that make the world feel lived in, all near the player and capped:
//   - butterflies over meadows and flowers by day, fluttering on two pairs of wings;
//   - fireflies blinking at dusk and night, near forests and water;
//   - leaves drifting down from the trees around (pink petals under blossom trees);
//   - smoke rising from the settlements' chimneys;
//   - dust motes floating in the sunlight, dust kicked up running, splashes wading;
//   - spray from town fountains;
//   - now and then a flock of birds crossing the sky in a V;
//   - after dark, a glow around every lamp and campfire (and its light in LightingSettings::lamps);
//   - rain: streaks around the camera, rings on the water, drops bouncing on the ground.
// Particle effects go into the game's ParticleSystem; butterflies, birds, halos and rain
// are drawn into the effects batch by append(). Every choice comes from hash dice of the
// world seed and the tick count, so a run replays the same.

struct AmbientInputs {
    std::uint32_t seed = 0;
    const SkyState* sky = nullptr;
    engine::Vec3 player;          // feet
    engine::Vec3 playerVelocity;
    bool playerOnGround = true;
    float playerWalkPhase = 0.0f;  // a footstep every pi
    float playerSpeed = 0.0f;
    float sprintSpeed = 5.0f;      // faster than this kicks up dust
    engine::Vec3 eye;              // the camera: rain and motes stay around it
    const World* world = nullptr;
    std::span<const engine::Vec3> fires;  // campfires' flames: lamps at night like the lanterns
};

struct Butterfly {
    engine::Vec3 position, previous;
    engine::Vec3 home;       // flutters around here
    float heading = 0.0f;
    float age = 0.0f, life = 30.0f;
    float flap = 0.0f;       // wing phase, radians
    float flapRate = 9.0f;   // wing beats, radians per second
    float wander = 0.0f;     // phase of its turning
    float lift = 0.0f;       // fleeing upward
    Pal front = Pal::Pink, back = Pal::Rose;
    std::uint32_t seed = 0;
};

struct Bird {
    engine::Vec3 offset;  // from the flock's leader: back and to the side
    float phase = 0.0f;
};
struct Flock {
    engine::Vec3 start;
    engine::Vec3 direction;  // unit, horizontal
    float speed = 10.0f;
    float distance = 0.0f, previous = 0.0f;  // traveled
    float length = 280.0f;   // gone after this
    std::vector<Bird> birds;
};

class AmbientLife {
public:
    static constexpr int kMaxButterflies = 12;
    static constexpr int kMaxFireflies = 70;
    static constexpr float kLampReach = 8.5f;

    void reset();
    void tick(float dt, const AmbientInputs& in, engine::ParticleSystem& particles);

    // Butterflies, birds, lamp halos and rain, blended, as of `alpha` between the last two
    // ticks. `right` and `up` are the camera's axes.
    struct View {
        engine::Vec3 eye, right, up;
        const SkyState* sky = nullptr;
        float alpha = 1.0f;
    };
    void append(engine::FxBatch& batch, const View& view) const;

    // The lamps nearest `eye` into the lighting (warm point lights, by night).
    void lightLamps(LightingSettings& lighting, float night, engine::Vec3 eye) const;

    const std::vector<Butterfly>& butterflies() const { return butterflies_; }
    const std::vector<Flock>& flocks() const { return flocks_; }
    const std::vector<engine::Vec3>& lamps() const { return lamps_; }
    const std::vector<engine::Vec3>& chimneys() const { return chimneys_; }
    int fireflies() const;
    std::uint64_t ticks() const { return ticks_; }

private:
    float roll(std::uint32_t salt, std::uint32_t k = 0) const;
    void refreshNearby(const AmbientInputs& in);
    void tickButterflies(float dt, const AmbientInputs& in);
    void tickBirds(float dt, const AmbientInputs& in);
    void emitFireflies(float dt, const AmbientInputs& in, engine::ParticleSystem& particles);
    void emitLeaves(float dt, const AmbientInputs& in, engine::ParticleSystem& particles);
    void emitSmoke(float dt, const AmbientInputs& in, engine::ParticleSystem& particles);
    void emitMotes(float dt, const AmbientInputs& in, engine::ParticleSystem& particles);
    void emitSteps(const AmbientInputs& in, engine::ParticleSystem& particles);
    void emitFountains(float dt, const AmbientInputs& in, engine::ParticleSystem& particles);
    void emitRain(float dt, const AmbientInputs& in, engine::ParticleSystem& particles);

    std::uint64_t ticks_ = 0;
    std::uint32_t seed_ = 0;
    double seconds_ = 0.0, previousSeconds_ = 0.0;  // ambient clock (normal speed): rain falls with it
    float rain_ = 0.0f;
    engine::Vec3 rainCenter_;

    std::vector<Butterfly> butterflies_;
    std::vector<Flock> flocks_;
    std::vector<float> fireflyDeaths_;  // when each live firefly goes out (seconds_)

    // What's around the player, looked up a few times a second.
    struct Tree {
        engine::Vec3 crown;  // middle of the canopy
        float radius = 1.5f;
        int variant = 0;
    };
    std::vector<Tree> trees_;
    std::vector<engine::Vec3> chimneys_;
    std::vector<engine::Vec3> lamps_;      // lantern centers, nearest the player first
    std::vector<engine::Vec3> fountains_;  // bases
    std::vector<float> fountainScales_;
    int refreshIn_ = 0;

    // Fractional spawn counts carried between ticks.
    float fireflyDebt_ = 0.0f, leafDebt_ = 0.0f, smokeDebt_ = 0.0f, moteDebt_ = 0.0f, fountainDebt_ = 0.0f,
          rippleDebt_ = 0.0f;
    int lastStep_ = 0;
    bool wasOnGround_ = true;
    float fallSpeed_ = 0.0f;
};

}  // namespace rpg
