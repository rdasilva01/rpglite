#include <doctest/doctest.h>

#include <cmath>
#include <vector>

#include "engine/math/scalar.h"
#include "game/player/follow_camera.h"
#include "game/player/player.h"
#include "game/player/player_controller.h"
#include "game/world/collision.h"
#include "game/world/terrain.h"

using namespace rpg;

namespace {

constexpr float kDt = 1.0f / 60.0f;

const GroundFn kFlat = [](float, float) { return 5.0f; };

PlayerState standingAt(float x, float z, const GroundFn& ground) {
    PlayerState s;
    s.position = {x, ground(x, z), z};
    return s;
}

void run(PlayerState& s, const PlayerInput& input, const GroundFn& ground, int ticks, float yaw = 0.0f) {
    for (int i = 0; i < ticks; ++i) stepPlayer(s, input, yaw, kDt, ground);
}

}  // namespace

TEST_CASE("player: W moves toward the camera's forward and reaches walk speed") {
    PlayerState s = standingAt(0, 0, kFlat);
    run(s, {.forward = 1.0f}, kFlat, 60);
    CHECK(s.position.z < -3.0f);  // yaw 0 looks toward -Z
    CHECK(std::fabs(s.position.x) < 1e-4f);
    CHECK(std::hypot(s.velocity.x, s.velocity.z) == doctest::Approx(PlayerTuning{}.walkSpeed));
    CHECK(s.onGround);
    CHECK(s.position.y == 5.0f);

    // Camera turned 90 degrees left: forward is now -X.
    PlayerState t = standingAt(0, 0, kFlat);
    run(t, {.forward = 1.0f}, kFlat, 30, engine::radians(90.0f));
    CHECK(t.position.x < -1.0f);
}

TEST_CASE("player: sprinting is faster, diagonal input isn't") {
    PlayerState sprint = standingAt(0, 0, kFlat);
    run(sprint, {.forward = 1.0f, .sprint = true}, kFlat, 60);
    CHECK(std::hypot(sprint.velocity.x, sprint.velocity.z) == doctest::Approx(PlayerTuning{}.sprintSpeed));

    PlayerState diagonal = standingAt(0, 0, kFlat);
    run(diagonal, {.forward = 1.0f, .right = 1.0f}, kFlat, 60);
    CHECK(std::hypot(diagonal.velocity.x, diagonal.velocity.z) == doctest::Approx(PlayerTuning{}.walkSpeed));
}

TEST_CASE("player: stops when input is released") {
    PlayerState s = standingAt(0, 0, kFlat);
    run(s, {.forward = 1.0f}, kFlat, 60);
    run(s, {}, kFlat, 30);
    CHECK(std::hypot(s.velocity.x, s.velocity.z) == 0.0f);
}

TEST_CASE("player: jump rises about 1.4 m and lands back on the ground") {
    PlayerState s = standingAt(0, 0, kFlat);
    stepPlayer(s, {.jump = true}, 0.0f, kDt, kFlat);
    CHECK_FALSE(s.onGround);
    float peak = s.position.y;
    for (int i = 0; i < 120 && !s.onGround; ++i) {
        stepPlayer(s, {}, 0.0f, kDt, kFlat);
        peak = std::max(peak, s.position.y);
    }
    CHECK(s.onGround);
    CHECK(s.position.y == 5.0f);
    CHECK(peak - 5.0f == doctest::Approx(1.44f).epsilon(0.05));
}

TEST_CASE("player: stays on the ground walking down a walkable slope") {
    // Falls 0.5 m per meter toward -Z: walkable, so no hopping.
    const GroundFn slope = [](float, float z) { return 0.5f * z + 20.0f; };
    PlayerState s = standingAt(0, 0, slope);
    for (int i = 0; i < 120; ++i) {
        stepPlayer(s, {.forward = 1.0f, .sprint = true}, 0.0f, kDt, slope);
        REQUIRE(s.onGround);
        REQUIRE(s.position.y == doctest::Approx(slope(s.position.x, s.position.z)));
    }
}

TEST_CASE("player: a cliff steeper than maxSlope is a wall, and you slide along it") {
    // A 10 m cliff rising at z < -2, too steep to climb.
    const GroundFn cliff = [](float, float z) { return z < -2.0f ? 10.0f : 0.0f; };
    PlayerState s = standingAt(0, 0, cliff);
    run(s, {.forward = 1.0f, .right = 1.0f}, cliff, 120);
    CHECK(s.position.z > -2.0f);  // never got up
    CHECK(s.position.y == 0.0f);
    CHECK(s.position.x > 2.0f);   // slid sideways along the wall
}

TEST_CASE("player: walking off a ledge falls instead of snapping down") {
    const GroundFn ledge = [](float, float z) { return z < -2.0f ? 0.0f : 10.0f; };
    PlayerState s = standingAt(0, 0, ledge);
    bool fell = false;
    for (int i = 0; i < 120; ++i) {
        stepPlayer(s, {.forward = 1.0f}, 0.0f, kDt, ledge);
        fell = fell || !s.onGround;
    }
    CHECK(fell);
    CHECK(s.onGround);
    CHECK(s.position.y == 0.0f);
}

TEST_CASE("player: can wade into shallow water but not deep water") {
    // The seabed drops away toward -Z: 0.5 m deep at z = -1, 3 m deep from z = -6.
    const GroundFn shore = [](float, float z) { return z >= 0.0f ? 1.0f : std::max(-3.0f, z * 0.5f); };
    PlayerState s = standingAt(0, 5, shore);
    run(s, {.forward = 1.0f}, shore, 240);
    CHECK(s.position.z < -1.0f);                                  // got into the shallows
    CHECK(shore(s.position.x, s.position.z) >= kSeaLevel - 1.0f - 0.1f);  // but no deeper
}

TEST_CASE("player: the body turns to face the direction of travel") {
    PlayerState s = standingAt(0, 0, kFlat);
    run(s, {.right = 1.0f}, kFlat, 60);  // moving +X: facing is -90 degrees
    CHECK(s.facing == doctest::Approx(engine::radians(-90.0f)).epsilon(0.01));
}

TEST_CASE("angleDelta takes the short way round") {
    CHECK(angleDelta(0.0f, 1.0f) == doctest::Approx(1.0f));
    CHECK(angleDelta(3.0f, -3.0f) == doctest::Approx(engine::kTwoPi - 6.0f));
    CHECK(angleDelta(-3.0f, 3.0f) == doctest::Approx(6.0f - engine::kTwoPi));
}

TEST_CASE("findSpawn picks dry land and is deterministic") {
    const GroundFn world = [](float x, float z) { return terrainHeight(1337, x, z); };
    const engine::Vec3 a = findSpawn(world);
    const engine::Vec3 b = findSpawn(world);
    CHECK(a.x == b.x);
    CHECK(a.z == b.z);
    CHECK(a.y > kSeaLevel + 1.0f);
}

TEST_CASE("follow camera: the eye never goes below the ground") {
    const GroundFn hill = [](float, float) { return 30.0f; };
    FollowCamera camera;
    camera.pitch = 0.5f;  // looking up, so the eye goes below the target
    const engine::Vec3 eye = camera.eye({0, 31.4f, 0}, hill);
    CHECK(eye.y >= 30.5f);
}

TEST_CASE("follow camera: it comes in front of a wall instead of going through it") {
    const GroundFn flat = [](float, float) { return 0.0f; };
    FollowCamera camera;
    camera.yaw = 0.0f;  // looking toward -Z, so the eye is behind the target, toward +Z
    camera.pitch = -0.3f;
    camera.distance = 10.0f;
    const engine::Vec3 target{0.0f, 1.0f, 0.0f};
    Collider house = Collider::box({0.0f, 6.0f}, {4.0f, 2.0f}, 0.0f);  // its near wall at z = 4
    house.bottom = -1.0f;
    house.top = 8.0f;
    const ColliderQuery query = [&](float, float, float, std::vector<Collider>& out) { out.push_back(house); };
    const engine::Vec3 free = camera.eye(target, flat);
    const engine::Vec3 blocked = camera.eye(target, flat, query);
    CHECK(free.z > 9.0f);
    CHECK(blocked.z < 4.0f);
    CHECK(blocked.z > 3.0f);
    // Low things (a fence) and trunks (circles) don't pull it in.
    house.top = 0.5f;
    CHECK(camera.eye(target, flat, query).z == doctest::Approx(free.z));
    house = Collider::circle({0.0f, 6.0f}, 1.0f);
    CHECK(camera.eye(target, flat, query).z == doctest::Approx(free.z));
}

TEST_CASE("player: a tree trunk blocks the way, and the player slides around it") {
    const std::vector<Collider> trunk = {Collider::circle({0.1f, -3.0f}, 0.3f)};
    const ColliderQuery query = [&](float, float, float, std::vector<Collider>& out) {
        out.insert(out.end(), trunk.begin(), trunk.end());
    };
    PlayerState s = standingAt(0, 0, kFlat);
    for (int i = 0; i < 180; ++i) {
        stepPlayer(s, {.forward = 1.0f}, 0.0f, kDt, kFlat, query);
        REQUIRE(std::hypot(s.position.x - 0.1f, s.position.z + 3.0f) >= 0.6f - 1e-3f);
    }
    CHECK(s.position.z < -6.0f);  // got past it
    CHECK(s.position.x < -0.3f);  // by stepping aside
}

TEST_CASE("player: slides along a rotated wall instead of stopping") {
    // A long wall turned 20 degrees, crossing the path ahead.
    const Collider wall = Collider::box({0.0f, -3.0f}, {30.0f, 0.5f}, engine::radians(20.0f));
    const ColliderQuery query = [&](float, float, float, std::vector<Collider>& out) { out.push_back(wall); };
    PlayerState s = standingAt(0, 0, kFlat);
    for (int i = 0; i < 180; ++i) stepPlayer(s, {.forward = 1.0f}, 0.0f, kDt, kFlat, query);
    // Still on the near side of the wall...
    const engine::Vec2 normal{std::sin(wall.yaw), std::cos(wall.yaw)};
    const engine::Vec2 offset{s.position.x - wall.center.x, s.position.z - wall.center.y};
    CHECK(engine::dot(offset, normal) == doctest::Approx(0.5f + PlayerTuning{}.radius).epsilon(0.01));
    // ...but moving along it, at a good part of walk speed.
    CHECK(std::hypot(s.velocity.x, s.velocity.z) > 0.25f * PlayerTuning{}.walkSpeed);
    CHECK(s.position.x > 2.0f);  // the wall's slope sends -Z walkers toward +X
}

TEST_CASE("player: jumps over a low log but not through a tree") {
    Collider log = Collider::box({0.0f, -2.0f}, {3.0f, 0.3f}, 0.0f);
    log.bottom = 4.0f;
    log.top = 5.5f;  // ground is at 5
    const ColliderQuery query = [&](float, float, float, std::vector<Collider>& out) { out.push_back(log); };

    PlayerState walker = standingAt(0, 0, kFlat);
    for (int i = 0; i < 120; ++i) stepPlayer(walker, {.forward = 1.0f}, 0.0f, kDt, kFlat, query);
    CHECK(walker.position.z == doctest::Approx(-1.4f));  // stopped against it

    PlayerState jumper = standingAt(0, -0.8f, kFlat);
    jumper.velocity = {0.0f, 0.0f, -5.0f};
    stepPlayer(jumper, {.forward = 1.0f, .jump = true}, 0.0f, kDt, kFlat, query);
    for (int i = 0; i < 60; ++i) stepPlayer(jumper, {.forward = 1.0f}, 0.0f, kDt, kFlat, query);
    CHECK(jumper.position.z < -3.0f);
}

TEST_CASE("player: W walks, Shift runs, Caps Lock's always-run swaps them; running costs no stamina") {
    CHECK(paceFor(false, false) == Pace::Walk);  // W alone
    CHECK(paceFor(true, false) == Pace::Run);    // Shift
    CHECK(paceFor(false, true) == Pace::Run);    // always run: W runs...
    CHECK(paceFor(true, true) == Pace::Walk);    // ...and Shift walks

    // The pace on flat ground: the walk is brisk, with strides held short (a foot down);
    // the run is the usual pace and leaves stamina alone; a sprint (scripts) still drains it.
    const GroundFn flat = [](float, float) { return 0.0f; };
    struct Result {
        float speed, stride, stamina;
    };
    const auto after = [&](bool walk, bool sprint) {
        PlayerController pc;
        pc.place({}, 0.0f);
        for (int tick = 0; tick < 120; ++tick) {
            pc.beginTick();
            PlayerIntent in;
            in.forward = 1.0f;
            in.walk = walk;
            in.sprint = sprint;
            pc.move(in, 0.0f, 1.0f / 60.0f, flat, {});
            pc.tickStatus(1.0f / 60.0f);
        }
        return Result{pc.speed(), pc.body().stride, pc.vitals().stamina};
    };
    const PlayerTuning tuning;
    const Result walk = after(true, false), run = after(false, false), sprint = after(false, true);
    CHECK(walk.speed == doctest::Approx(PlayerController::kWalkPace).epsilon(0.02));
    CHECK(walk.speed == doctest::Approx(3.3f).epsilon(0.1));
    CHECK(walk.stride <= tuning.walkStrideLegs * 0.36f + 1e-3f);
    CHECK(walk.stride < strideFor(walk.speed, 0.36f));
    CHECK(run.speed == doctest::Approx(PlayerController::kRunPace).epsilon(0.02));
    CHECK(run.stamina == doctest::Approx(100.0f));
    CHECK(walk.stamina == doctest::Approx(100.0f));
    CHECK(sprint.speed > run.speed);
    CHECK(sprint.stamina < 100.0f);
}
