#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "engine/anim/ik.h"
#include "engine/core/file.h"
#include "engine/math/scalar.h"
#include "game/character/appearance.h"
#include "game/character/character_anim.h"
#include "game/character/character_builder.h"
#include "game/character/character_db.h"
#include "game/combat/weapon_models.h"
#include "game/combat/weapons.h"
#include "game/player/player_controller.h"

using namespace rpg;
using engine::Mat4;
using engine::Vec3;

namespace {

const CharacterDb& gaitDb() {
    static const CharacterDb db = [] {
        CharacterDb d;
        std::vector<std::string> errors;
        if (const std::optional<std::string> text = engine::readTextFile(RPGLITE_ASSET_DIR "/data/characters.txt")) {
            CharacterDb::parse(*text, d, errors);
        }
        return d;
    }();
    return db;
}

const WeaponDb& gaitWeapons() {
    static const WeaponDb db = [] {
        WeaponDb d;
        std::vector<std::string> errors;
        if (const std::optional<std::string> text = engine::readTextFile(RPGLITE_ASSET_DIR "/data/weapons.txt")) {
            WeaponDb::parse(*text, d, errors);
        }
        return d;
    }();
    return db;
}

const MaterialLookup kNoMaterials = [](std::string_view) { return -1; };
const GroundFn kFlat = [](float, float) { return 0.0f; };

CharacterBuild build(std::string_view race) {
    return buildCharacter(gaitDb(), defaultAppearance(gaitDb(), std::string(race), "adventurer"), kNoMaterials);
}

// A stretch of driving the player: so long, at this share of the walk speed (0.3: a
// stroll), sprinting or not, heading `yaw` (0: stand still).
struct Leg {
    float seconds;
    float pace;
    bool sprint = false;
    float yaw = 1.5f;
};

// The pose layers combat gives a held weapon of a class (none: bare hands).
PlayerPoseLayers holding(WeaponClass weapon) {
    PlayerPoseLayers layers;
    const Moveset* set = gaitWeapons().forWeapon(weapon);
    if (!set || weapon == WeaponClass::None) return layers;
    layers.stance = PoseValues::of(set->stance, 0.0f);
    layers.grip = set->grip;
    layers.carry = set->carry;
    layers.hasCarry = set->hasCarry;
    layers.leftHand = set->hand == Hand::Left;
    layers.attackWeight = 1.0f;
    return layers;
}

// Drives the player through `legs` on flat ground, posing it like the game renders it:
// four frames per tick, blended between ticks. `frame` sees each one.
template <typename Frame>
void drive(PlayerController& pc, std::span<const Leg> legs, const PlayerPoseLayers& layers, Frame&& frame) {
    pc.place({}, 1.5f);
    std::vector<CharacterInstance> out;
    float t = 0.0f;
    for (const Leg& leg : legs) {
        for (int tick = 0; tick < static_cast<int>(leg.seconds * 60.0f); ++tick) {
            pc.beginTick();
            PlayerDrive d;
            d.speedScale = leg.pace > 0.0f ? leg.pace : 1.0f;
            pc.setDrive(d);
            PlayerIntent in;
            in.forward = leg.pace > 0.0f ? 1.0f : 0.0f;
            in.sprint = leg.sprint;
            pc.move(in, leg.yaw, 1.0f / 60.0f, kFlat, {});
            pc.tickStatus(1.0f / 60.0f);
            for (int a = 0; a < 4; ++a) {
                out.clear();
                pc.collect(static_cast<float>(a) / 4.0f, layers, kFlat, out);
                frame(t + static_cast<float>(a) / 240.0f);
            }
            t += 1.0f / 60.0f;
        }
    }
}

// How smoothly a pose moves over the frames: the worst second difference (meters per
// frame, frames 1/240 s apart) of every bone's pivot and of a point off it (so turns
// count too) and of the pelvis, and how often something shook (moved, went back and moved
// again within three frames, by more than `shake` meters each).
struct Smoothness {
    float jerk = 0.0f, pelvis = 0.0f, pelvisAt = 0.0f;
    int shakes = 0;
    std::string worst, shook;
};

Smoothness smoothness(const CharacterBuild& b, std::span<const Leg> legs, float shake) {
    PlayerController pc;
    pc.assignModel(b);
    std::vector<std::vector<Vec3>> frames;
    std::vector<float> times;
    // The face's bones switch their parts on and off by design (a blink shows the closed
    // eyes at once): they hold still with the head.
    const HumanoidBones& bn = b.shape.bones;
    const auto face = [&](std::size_t i) {
        const int bone = static_cast<int>(i);
        return bone == bn.eyes || bone == bn.eyesShut || bone == bn.eyesSqueezed || bone == bn.eyesX || bone == bn.browL ||
               bone == bn.browR || bone == bn.mouth;
    };
    drive(pc, legs, {}, [&](float t) {
        std::vector<Vec3> points;
        for (std::size_t i = 0; i < b.rig.size(); ++i) {
            const Mat4& m = face(i) ? pc.boneTransforms()[static_cast<std::size_t>(bn.head)] : pc.boneTransforms()[i];
            points.push_back(engine::transformPoint(m, {}));
            points.push_back(engine::transformPoint(m, Vec3{0.0f, -0.06f, -0.06f} * b.shape.scale));
        }
        points.push_back(pc.pose().rootOffset);
        frames.push_back(points);
        times.push_back(t);
    });
    Smoothness s;
    const std::size_t pelvis = frames.front().size() - 1;
    for (std::size_t c = 0; c < frames.front().size(); ++c) {
        for (int axis = 0; axis < 3; ++axis) {
            const auto at = [&](std::size_t i) {
                const Vec3 p = frames[i][c];
                return axis == 0 ? p.x : axis == 1 ? p.y : p.z;
            };
            for (std::size_t i = 1; i + 2 < frames.size(); ++i) {
                const float d0 = at(i) - at(i - 1), d1 = at(i + 1) - at(i), d2 = at(i + 2) - at(i + 1);
                const float jerk = std::fabs(d1 - d0);
                if (jerk > s.jerk) {
                    s.jerk = jerk;
                    s.worst = (c == pelvis ? std::string("pelvis") : b.rig.bones[c / 2].name) + " at " + std::to_string(times[i]);
                }
                if (c == pelvis && jerk > s.pelvis) {
                    s.pelvis = jerk;
                    s.pelvisAt = times[i];
                }
                if (d0 * d1 < 0.0f && d1 * d2 < 0.0f && std::min({std::fabs(d0), std::fabs(d1), std::fabs(d2)}) > shake) {
                    ++s.shakes;
                    s.shook = (c == pelvis ? std::string("pelvis") : b.rig.bones[c / 2].name + (c % 2 ? " tip" : "")) + " " +
                              "xyz"[axis] + " at " + std::to_string(times[i]) + " by " + std::to_string(std::fabs(d1));
                }
            }
        }
    }
    return s;
}

}  // namespace

TEST_CASE("animation: the pose moves smoothly through walks, runs, sprints, starts, stops and turns") {
    // Every stretch starts and ends standing; the last goes through every pace.
    const std::vector<Leg> walk = {{0.4f, 0.0f}, {3.0f, 0.3f}, {1.0f, 0.0f}};
    const std::vector<Leg> run = {{0.4f, 0.0f}, {3.0f, 1.0f}, {1.0f, 0.0f}};
    const std::vector<Leg> sprint = {{0.4f, 0.0f}, {3.0f, 1.0f, true}, {1.0f, 0.0f}};
    const std::vector<Leg> paces = {{0.4f, 0.0f}, {1.5f, 0.3f}, {1.5f, 0.6f}, {1.5f, 1.0f}, {1.5f, 1.0f, true},
                                    {1.5f, 1.0f}, {1.5f, 0.3f}, {1.0f, 0.0f}};
    const std::vector<Leg> zigzag = {{0.4f, 0.0f}, {0.8f, 1.0f, false, 2.3f}, {0.8f, 1.0f, false, 0.7f},
                                     {0.8f, 1.0f, false, 2.3f}, {0.8f, 1.0f, false, 0.7f}, {1.0f, 0.0f}};
    struct Case {
        const char* name;
        const std::vector<Leg>* legs;
        float jerk;  // the worst second difference allowed, in units of the character's scale
        bool shortLegs;  // also for the dwarf (its 15 cm legs sprinting step in about a tick)
    };
    const std::array<Case, 5> cases = {Case{"walk", &walk, 0.03f, true}, Case{"run", &run, 0.035f, true},
                                       Case{"sprint", &sprint, 0.05f, false}, Case{"every pace", &paces, 0.05f, false},
                                       Case{"zigzag", &zigzag, 0.035f, true}};
    for (const char* race : {"human", "elf", "orc", "fairy", "dwarf"}) {
        const CharacterBuild b = build(race);
        const float k = b.shape.scale;
        for (const Case& c : cases) {
            if (std::string_view(race) == "dwarf" && !c.shortLegs) continue;
            const std::string label = std::string(race) + " " + c.name;
            INFO(label);
            const Smoothness s = smoothness(b, *c.legs, 0.004f * k);
            INFO("worst: " << s.worst << " " << s.jerk << ", pelvis " << s.pelvis << " at " << s.pelvisAt << ", shook: " << s.shook);
            CHECK(s.jerk < c.jerk * k);         // no pops
            CHECK(s.pelvis < 0.016f * k);       // the bob is smooth (it used to drop 5-16 cm in a frame)
            CHECK(s.shakes == 0);               // nothing vibrates
        }
    }
}

TEST_CASE("animation: walking arms hang clear of the body; running ones sweep back behind it, leaning in") {
    const CharacterBuild b = build("human");
    const HumanoidBones& bones = b.shape.bones;
    const float k = b.shape.scale;
    const int handR = b.rig.socket(kSocketRightHand);
    const auto at = [&](float run, float sprint, float speed, float u) {
        CharacterMotion m;
        m.walkAmount = 1.0f;
        m.speed = speed;
        m.run = run;
        m.sprint = sprint;
        m.walkPhase = engine::kTwoPi * u;
        m.stride = strideFor(speed, b.shape.hipHeight);
        engine::Pose pose;
        animateCharacter(b.shape, b.rig, m, pose);
        return pose;
    };
    engine::Pose idle;
    animateCharacter(b.shape, b.rig, CharacterMotion{}, idle);
    for (int i = 0; i < 16; ++i) {
        const float u = static_cast<float>(i) / 16.0f;
        INFO("phase " << u);
        // Walking: further out than standing, the hand passing well outside the hip.
        const engine::Pose walk = at(0.0f, 0.0f, 1.5f, u);
        CHECK(walk.rotation[static_cast<std::size_t>(bones.armR)].z > idle.rotation[static_cast<std::size_t>(bones.armR)].z + 0.05f);
        const Mat4 hand = engine::socketTransform(b.rig, walk, handR);
        if (std::fabs(hand.at(2, 3)) < 0.05f * k) CHECK(hand.at(0, 3) > b.shape.limbs.hipX + 0.11f * k);
        // Running: both arms behind the body, nearly straight.
        const engine::Pose run = at(1.0f, 0.0f, 5.0f, u);
        for (const int arm : {bones.armR, bones.armL}) CHECK(run.rotation[static_cast<std::size_t>(arm)].x < -0.6f);
        for (const int fore : {bones.forearmR, bones.forearmL}) CHECK(run.rotation[static_cast<std::size_t>(fore)].x < 0.35f);
        CHECK(engine::socketTransform(b.rig, run, handR).at(2, 3) > 0.02f * k);  // behind the hips
    }
    // Walking, the arms swing against the legs: the right forward as the left heel strikes.
    CHECK(at(0.0f, 0.0f, 1.5f, 0.0f).rotation[static_cast<std::size_t>(bones.armR)].x > 0.25f);
    CHECK(at(0.0f, 0.0f, 1.5f, 0.5f).rotation[static_cast<std::size_t>(bones.armR)].x < -0.15f);
    // The lean (pelvis and waist): a little walking, clearly more running, more sprinting.
    const auto lean = [&](const engine::Pose& p) {
        return -(p.rotation[static_cast<std::size_t>(bones.root)].x + p.rotation[static_cast<std::size_t>(bones.body)].x);
    };
    CHECK(lean(at(0.0f, 0.0f, 1.5f, 0.0f)) < 0.1f);
    CHECK(lean(at(1.0f, 0.0f, 5.0f, 0.0f)) > 0.38f);
    CHECK(lean(at(1.0f, 1.0f, 9.0f, 0.0f)) > lean(at(1.0f, 0.0f, 5.0f, 0.0f)) + 0.1f);
}

TEST_CASE("animation: held weapons and tools stay steady walking and running, ahead and a little down running") {
    const CharacterBuild b = build("human");
    const float k = b.shape.scale;
    const HumanoidBones& bones = b.shape.bones;
    for (int c = 1; c <= static_cast<int>(kLastWeaponClass); ++c) {
        const auto weapon = static_cast<WeaponClass>(c);
        const std::string name(weaponClassName(weapon));
        INFO(name);
        // The item's length along its local +Y, from its model.
        ItemDef item;
        item.weapon = weapon;
        const WeaponModelData model = buildWeaponModel(item, kNoMaterials);
        float low = 0.0f, high = 0.0f;
        for (const engine::SkinnedVertex& v : model.mesh.vertices) {
            low = std::min(low, v.position.y);
            high = std::max(high, v.position.y);
        }
        const PlayerPoseLayers layers = holding(weapon);
        for (const float pace : {0.3f, 1.0f}) {
            const std::string pacing = pace < 0.5f ? "walking" : "running";
            INFO(pacing);
            PlayerController pc;
            pc.assignModel(b);
            std::vector<Vec3> axes;
            float closest = 1e9f;
            const std::vector<Leg> legs = {{2.5f, pace}};
            drive(pc, legs, layers, [&](float t) {
                if (t < 1.0f) return;  // up to speed
                // The item in the character's frame (world() is a turn and a move).
                const Mat4& world = pc.world();
                const Mat4 held = engine::transposedRotation(world) *
                                  engine::translation({-world.at(0, 3), -world.at(1, 3), -world.at(2, 3)}) * pc.weaponWorld();
                axes.push_back(engine::normalize(engine::transformDir(held, {0.0f, 1.0f, 0.0f})));
                // Its shaft against the legs (thigh and shin lines).
                const auto modelPoint = [&](float y) { return engine::transformPoint(held, {0.0f, y, 0.0f}); };
                for (const int leg : {bones.legL, bones.legR}) {
                    const int shin = leg == bones.legL ? bones.shinL : bones.shinR, foot = leg == bones.legL ? bones.footL : bones.footR;
                    const std::array<Vec3, 3> joints = {engine::transformPoint(pc.boneTransforms()[static_cast<std::size_t>(leg)], {}),
                                                        engine::transformPoint(pc.boneTransforms()[static_cast<std::size_t>(shin)], {}),
                                                        engine::transformPoint(pc.boneTransforms()[static_cast<std::size_t>(foot)], {})};
                    for (int i = 0; i <= 24; ++i) {
                        const Vec3 p = modelPoint(engine::lerp(low, high, static_cast<float>(i) / 24.0f));
                        for (int j = 0; j < 2; ++j) {
                            const Vec3 a = joints[static_cast<std::size_t>(j)], e = joints[static_cast<std::size_t>(j) + 1] - a;
                            const float along = engine::clamp(engine::dot(p - a, e) / std::max(engine::dot(e, e), 1e-6f), 0.0f, 1.0f);
                            closest = std::min(closest, engine::length(p - (a + e * along)));
                        }
                    }
                }
            });
            Vec3 mean;
            for (const Vec3& a : axes) mean += a;
            mean = engine::normalize(mean);
            float wobble = 0.0f;
            for (const Vec3& a : axes) wobble = std::max(wobble, std::acos(engine::clamp(engine::dot(a, mean), -1.0f, 1.0f)));
            CHECK(wobble < 0.3f);               // a little bob, not the whole arm swing
            CHECK(wobble > 0.01f);              // ...but some
            CHECK(closest > 0.1f * k);          // clear of the legs (a thigh is about 8 cm thick)
            if (pace > 0.5f) {
                CHECK(mean.z < -0.9f);          // ahead (the character faces -Z)
                CHECK(mean.y < -0.03f);         // a little down
                CHECK(mean.y > -0.4f);
            }
        }
    }
    // Running with a weapon, its arm sweeps back less than the free one.
    PlayerController pc;
    pc.assignModel(b);
    const std::vector<Leg> legs = {{1.5f, 1.0f}};
    drive(pc, legs, holding(WeaponClass::Sword), [](float) {});
    CHECK(pc.pose().rotation[static_cast<std::size_t>(bones.armR)].x >
          pc.pose().rotation[static_cast<std::size_t>(bones.armL)].x + 0.2f);
}

TEST_CASE("animation: attacks, the aim, eating and the combat stance hold the weapon by their own grip") {
    const CharacterBuild b = build("human");
    PlayerPoseLayers layers = holding(WeaponClass::Sword);
    // An attack keying the arm and the grip, walking.
    const std::size_t arm = static_cast<std::size_t>(PoseBone::ArmR), grip = static_cast<std::size_t>(PoseBone::Grip);
    layers.attack.set[arm] = layers.attack.set[grip] = true;
    layers.attack.value[arm] = {1.2f, 0.4f, 0.3f};
    layers.attack.value[grip] = {-2.0f, 0.0f, 0.3f};
    layers.attack.weight[arm] = layers.attack.weight[grip] = 1.0f;
    PlayerController pc;
    pc.assignModel(b);
    const std::vector<Leg> legs = {{1.0f, 0.3f}};
    drive(pc, legs, layers, [](float) {});
    const Mat4 held = pc.weaponWorld(), keyed = pc.weaponWorldWith(layers.attack, 1.0f);
    for (int i = 0; i < 16; ++i) CHECK(held.m[i] == doctest::Approx(keyed.m[i]).epsilon(1e-4).scale(1.0));
    // In the combat stance the hand holds it by the grip too.
    PlayerPoseLayers ready = holding(WeaponClass::Sword);
    ready.ready = 1.0f;
    drive(pc, legs, ready, [](float) {});
    const Mat4 stance = pc.weaponWorld(), plain = pc.weaponWorldWith({}, 0.0f);
    for (int i = 0; i < 16; ++i) CHECK(stance.m[i] == doctest::Approx(plain.m[i]).epsilon(1e-4).scale(1.0));
}
