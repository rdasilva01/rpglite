#include "game/character/character_anim.h"

#include <algorithm>
#include <cmath>

#include "engine/math/scalar.h"

namespace rpg {
namespace {

using engine::Vec3;

constexpr float kArmSplay = 0.18f;  // radians the arms angle out, so hands clear the belly

void set(engine::Pose& pose, int bone, Vec3 rotation) {
    if (bone >= 0 && bone < static_cast<int>(pose.rotation.size())) pose.rotation[static_cast<std::size_t>(bone)] = rotation;
}
void add(engine::Pose& pose, int bone, Vec3 rotation) {
    if (bone >= 0 && bone < static_cast<int>(pose.rotation.size())) pose.rotation[static_cast<std::size_t>(bone)] += rotation;
}
void scale(engine::Pose& pose, int bone, Vec3 factors) {
    if (bone >= 0 && bone < static_cast<int>(pose.scale.size())) pose.scale[static_cast<std::size_t>(bone)] = factors;
}

float clamp01(float v) {
    return engine::clamp(v, 0.0f, 1.0f);
}

// 0 below edge0, 1 above edge1, smooth between.
float smoothstep(float edge0, float edge1, float x) {
    const float u = clamp01((x - edge0) / (edge1 - edge0));
    return u * u * (3.0f - 2.0f * u);
}

}  // namespace

CharacterMotion blendMotion(const CharacterMotion& from, const CharacterMotion& to, float t) {
    CharacterMotion m = to;
    m.walkPhase = engine::lerp(from.walkPhase, to.walkPhase, t);
    m.walkAmount = engine::lerp(from.walkAmount, to.walkAmount, t);
    m.speed = engine::lerp(from.speed, to.speed, t);
    m.air = engine::lerp(from.air, to.air, t);
    m.verticalSpeed = engine::lerp(from.verticalSpeed, to.verticalSpeed, t);
    m.time = to.time >= from.time ? engine::lerp(from.time, to.time, t) : to.time;  // no blend across a wrap
    m.lookYaw = engine::lerp(from.lookYaw, to.lookYaw, t);
    m.lookPitch = engine::lerp(from.lookPitch, to.lookPitch, t);
    m.talk = engine::lerp(from.talk, to.talk, t);
    m.run = engine::lerp(from.run, to.run, t);
    m.sprint = engine::lerp(from.sprint, to.sprint, t);
    m.accel = engine::lerp(from.accel, to.accel, t);
    m.turn = engine::lerp(from.turn, to.turn, t);
    m.takeoff = engine::lerp(from.takeoff, to.takeoff, t);
    m.land = engine::lerp(from.land, to.land, t);
    m.ready = engine::lerp(from.ready, to.ready, t);
    return m;
}

void easeAir(CharacterMotion& motion, bool onGround, float dt) {
    const float target = onGround ? 0.0f : 1.0f;
    motion.air += (target - motion.air) * std::min(1.0f, (onGround ? 18.0f : 10.0f) * dt);
}

void animateCharacter(const CharacterShape& shape, const engine::Rig& rig, const CharacterMotion& m, engine::Pose& pose) {
    const HumanoidBones& b = shape.bones;
    pose.reset(rig.size());
    const float t = m.time;
    const float k = shape.scale;           // meters per human unit
    const float leg = shape.hipHeight;     // hip to sole, meters
    const float s = std::sqrt(clamp01(m.walkAmount));   // how far into a stride (slow steps aren't shuffles)
    const float run = clamp01(m.run) * s;               // running gait
    const float sprint = clamp01(m.sprint) * run;
    const float speedish = std::min(m.speed / 5.0f, 1.0f);
    const float accel = engine::clamp(m.accel, -1.0f, 1.0f);
    const float brake = clamp01((-accel - 0.15f) / 0.85f);  // planting the feet to stop
    const float land = clamp01(m.land);
    const float readyFeet = clamp01(m.ready) * (1.0f - s);  // the stance's feet only while standing
    const float readyUpper = clamp01(m.ready) * (1.0f - 0.5f * s);
    const float idle = (1.0f - s) * (1.0f - readyFeet);    // the relaxed idle
    const float breath = std::sin(t * engine::kTwoPi / engine::lerp(3.4f, 2.2f, readyUpper));
    const float phase = m.walkPhase;
    const float sp = std::sin(phase), cp = std::cos(phase);
    const float bank = engine::clamp(m.turn, -1.0f, 1.0f) * speedish * engine::lerp(0.16f, 0.3f, run);

    // --- legs: swing, knees (a shorter leg is a bent knee), and the stances ---
    // The left leg is forward at phase pi/2 and plants; it carries the weight around pi
    // while the right one swings through, lifted.
    const float swing = s * engine::lerp(engine::lerp(0.5f, 0.8f, run), 1.0f, sprint);
    const float drive = 0.1f * run;  // a run keeps the knees ahead of the hips
    Vec3 legL{swing * sp + drive, 0.0f, 0.0f};
    Vec3 legR{-swing * sp + drive, 0.0f, 0.0f};
    const float lift = s * (engine::lerp(0.12f, 0.3f, run) + 0.06f * sprint);  // the swinging leg's knee
    const float flex = run * 0.08f * (1.0f - std::fabs(sp));                    // the loaded leg's knee
    float shortL = lift * std::pow(std::max(0.0f, cp), 1.5f) + flex * std::max(0.0f, -cp);
    float shortR = lift * std::pow(std::max(0.0f, -cp), 1.5f) + flex * std::max(0.0f, cp);
    // Braking: the front foot plants ahead, the body sinks back over the other.
    legL.x += 0.32f * brake;
    legR.x -= 0.12f * brake;
    shortR += 0.1f * brake;
    // The combat stance: feet apart, one ahead, knees bent.
    legL += Vec3{0.32f, 0.0f, -0.14f} * readyFeet;
    legR += Vec3{-0.26f, 0.0f, 0.16f} * readyFeet;
    shortL += 0.1f * readyFeet;
    shortR += 0.12f * readyFeet;
    // The relaxed idle: the weight drifts from foot to foot, the free knee softens.
    const float drift = std::sin(t * 0.45f);
    shortL += 0.025f * idle * std::max(0.0f, -drift);
    shortR += 0.025f * idle * std::max(0.0f, drift);
    // Landing: knees give, feet spread a little.
    legL.x += 0.22f * land;
    legR.x -= 0.12f * land;
    legL.z -= 0.08f * land;
    legR.z += 0.08f * land;
    shortL += 0.2f * land;
    shortR += 0.22f * land;
    set(pose, b.legL, legL);
    set(pose, b.legR, legR);
    const auto knee = [&](int bone, float shorter) {
        const float sy = 1.0f - engine::clamp(shorter, 0.0f, 0.45f);
        scale(pose, bone, {1.0f + 0.4f * (1.0f - sy), sy, 1.0f + 0.4f * (1.0f - sy)});
    };
    knee(b.legL, shortL);
    knee(b.legR, shortR);

    // --- the hips: pitch with the lean, yaw with the stride, drop on the free side, bank ---
    const float lean = s * (0.05f + 0.24f * run + 0.2f * sprint) + 0.3f * accel * std::max(speedish, 0.4f) -
                       0.25f * brake;  // forward (+)
    const float twist = s * engine::lerp(0.1f, 0.16f, run);
    const float drop = s * 0.055f * (1.0f - 0.5f * run);
    const Vec3 root{-0.5f * lean * run, -twist * sp, drop * cp + bank + 0.025f * idle * drift};
    set(pose, b.root, root);

    // The pelvis sits where the lower foot touches the ground (the hips dip as the stride
    // opens), plus a running bounce with a flight phase.
    const auto footDrop = [&](Vec3 r, float shorter) {
        return leg * (1.0f - engine::clamp(shorter, 0.0f, 0.45f)) * std::cos(r.x + root.x) * std::cos(r.z + root.z);
    };
    const float support = std::max(footDrop(legL, shortL), footDrop(legR, shortR));
    float y = support - leg;
    y += run * (0.035f + 0.015f * sprint) * k * smoothstep(0.2f, 0.95f, std::fabs(sp));
    y += 0.008f * k * readyFeet * (0.5f + 0.5f * std::sin(t * engine::kTwoPi * 1.6f));  // light on the toes
    y += 0.004f * k * breath * (1.0f - s);
    // Weight over the standing foot; banking pivots at the feet, not the hips.
    const float shift = s * engine::lerp(0.022f, 0.01f, run) * k * cp + 0.012f * k * idle * drift;
    pose.rootOffset = {shift - leg * std::sin(bank), y - leg * (1.0f - std::cos(bank)), 0.0f};

    // --- the upper body: lean, shoulders against hips, squash and stretch ---
    const float shoulders = s * engine::lerp(0.09f, 0.24f, run) + 0.08f * sprint;
    set(pose, b.body, {-(lean + 0.16f * readyUpper) + 0.5f * lean * run + 0.012f * breath, (twist + shoulders) * sp + 0.12f * bank,
                       -0.7f * (drop * cp + 0.025f * idle * drift) - 0.35f * bank});
    const float squash = run * (0.035f + 0.02f * sprint) * (2.0f * sp * sp - 1.0f) - 0.06f * land;
    scale(pose, b.body, {1.0f - 0.5f * squash, 1.0f + squash, 1.0f - 0.5f * squash});
    // The head looks ahead: it takes back most of the lean and the twist, and nods softly a
    // beat behind the steps.
    const float nod = s * 0.035f * (1.0f - 0.4f * run) * std::sin(2.0f * phase - 0.7f);
    set(pose, b.head, {0.02f * std::sin(t * 0.9f) * (1.0f - s) + 0.45f * lean + nod + 0.06f * readyUpper + 0.12f * land,
                       -0.85f * shoulders * sp, -0.25f * bank + 0.3f * (drop * cp)});

    // --- arms: a relaxed swing that trails the legs, pumping when running ---
    const float armSwing = s * engine::lerp(engine::lerp(0.42f, 0.85f, run), 1.2f, sprint) * (1.0f + 0.25f * clamp01(accel));
    const float lag = engine::lerp(0.4f, 0.15f, run);
    const float sa = std::sin(phase - lag);
    const auto fore = [](float x) { return x > 0.0f ? x : 0.6f * x; };  // further forward than back
    const float held = 0.38f * run + 0.12f * sprint + 0.3f * brake + 0.3f * land;  // elbows bent, hands up
    const float splay = (kArmSplay + 0.025f * breath) * (1.0f - 0.35f * run) + 0.25f * land + 0.1f * brake;
    set(pose, b.armR, {armSwing * fore(sa) + held + 0.45f * readyUpper, 0.22f * run * std::max(0.0f, sa),
                       splay + 0.05f * s * std::fabs(sa) - 0.08f * readyUpper});
    set(pose, b.armL, {armSwing * fore(-sa) + held + 0.5f * readyUpper, -0.22f * run * std::max(0.0f, -sa) - 0.25f * readyUpper,
                       -(splay + 0.05f * s * std::fabs(sa) - 0.08f * readyUpper)});

    // --- the jump: crouch, stretch on takeoff, tuck at the apex, reach down falling ---
    if (m.air > 0.001f || m.takeoff > 0.001f) {
        const float vy = m.verticalSpeed;
        const float rising = smoothstep(1.0f, 6.0f, vy);
        const float falling = smoothstep(1.0f, 7.0f, -vy);
        const float apex = std::max(0.0f, 1.0f - rising - falling);
        engine::Pose air(rig.size());
        const auto mix = [&](Vec3 up, Vec3 top, Vec3 down) { return up * rising + top * apex + down * falling; };
        set(air, b.legL, mix({-0.1f, 0.0f, -0.04f}, {0.95f, 0.0f, -0.08f}, {0.4f, 0.0f, -0.06f}));
        set(air, b.legR, mix({-0.35f, 0.0f, 0.04f}, {0.65f, 0.0f, 0.08f}, {-0.08f, 0.0f, 0.06f}));
        set(air, b.armL, mix({1.5f, 0.0f, -0.35f}, {0.55f, 0.0f, -0.75f}, {0.25f, 0.0f, -1.35f}));
        set(air, b.armR, mix({1.5f, 0.0f, 0.35f}, {0.55f, 0.0f, 0.75f}, {0.25f, 0.0f, 1.35f}));
        set(air, b.body, mix({0.1f, 0.0f, 0.0f}, {-0.18f, 0.0f, 0.0f}, {0.05f, 0.0f, 0.0f}));
        set(air, b.head, mix({-0.12f, 0.0f, 0.0f}, {0.1f, 0.0f, 0.0f}, {0.12f, 0.0f, 0.0f}));
        const float tuck = 0.22f * apex + 0.04f * falling;
        if (b.legL >= 0) air.scale[static_cast<std::size_t>(b.legL)] = {1.0f + 0.4f * tuck, 1.0f - tuck, 1.0f + 0.4f * tuck};
        if (b.legR >= 0) air.scale[static_cast<std::size_t>(b.legR)] = {1.0f + 0.4f * tuck, 1.0f - tuck, 1.0f + 0.4f * tuck};
        const float stretch = 0.1f * rising - 0.04f * apex;
        if (b.body >= 0) air.scale[static_cast<std::size_t>(b.body)] = {1.0f - 0.5f * stretch, 1.0f + stretch, 1.0f - 0.5f * stretch};
        air.rootOffset = pose.rootOffset;
        air.rotation[static_cast<std::size_t>(std::max(0, b.root))] = pose.rotation[static_cast<std::size_t>(std::max(0, b.root))];
        engine::blendPose(pose, air, clamp01(std::max(m.air, 0.6f * m.takeoff)));

        // Takeoff: for a few frames a crouch (the legs still pushing), then the stretch.
        const float crouch = smoothstep(0.72f, 1.0f, m.takeoff);
        const float spring = m.takeoff * (1.0f - crouch);
        if (crouch > 0.0f) {
            pose.rootOffset.y -= 0.14f * leg * crouch;
            knee(b.legL, 0.18f * crouch);
            knee(b.legR, 0.18f * crouch);
            add(pose, b.body, {-0.2f * crouch, 0.0f, 0.0f});
            add(pose, b.armL, {-0.5f * crouch, 0.0f, -0.2f * crouch});
            add(pose, b.armR, {-0.5f * crouch, 0.0f, 0.2f * crouch});
        }
        const float sq = -0.1f * crouch + 0.1f * spring;
        if (b.body >= 0) {
            Vec3& sc = pose.scale[static_cast<std::size_t>(b.body)];
            sc = {sc.x * (1.0f - 0.5f * sq), sc.y * (1.0f + sq), sc.z * (1.0f - 0.5f * sq)};
        }
    }

    // --- talking: the right hand gestures, the head nods ---
    if (m.talk > 0.001f) {
        const float g = m.talk;
        add(pose, b.armR, {(-0.45f - 0.2f * std::sin(t * 3.1f)) * g, 0.0f, 0.15f * g});
        add(pose, b.armL, {-0.1f * g, 0.0f, -0.05f * g});
        add(pose, b.head, {0.05f * std::sin(t * 4.7f) * g, 0.0f, 0.04f * std::sin(t * 1.9f) * g});
    }

    // --- head look ---
    add(pose, b.head, {engine::clamp(m.lookPitch, -0.5f, 0.5f), engine::clamp(m.lookYaw, -1.1f, 1.1f), 0.0f});

    // --- secondary motion: ears, tail, wings, cape and hair trail the body ---
    const float still = 1.0f - 0.6f * s;
    const float stride = sp * s;
    const float rush = clamp01(0.6f * run + 0.4f * sprint + 0.5f * m.air);
    if (b.earR >= 0) {
        const float twitch = std::pow(std::max(0.0f, std::sin(t * 1.3f)), 24.0f);  // a quick flick now and then
        const float sway = 0.06f * std::sin(t * 2.1f) * still;
        const float back = 0.2f * s + 0.25f * rush - 0.3f * land + 0.05f * std::sin(2.0f * phase) * s;
        const float bunny = shape.ears == EarShape::Bunny ? 1.6f : 1.0f;
        set(pose, b.earR, {back * bunny, 0.0f, (sway + 0.25f * twitch) * bunny});
        set(pose, b.earL, {back * bunny, 0.0f, -(0.06f * std::sin(t * 2.1f + 0.9f) * still) * bunny});
    }
    if (b.tail[0] >= 0) {
        const bool lizard = shape.tail == TailShape::Lizard;
        const float amp = lizard ? 0.12f : 0.3f;
        for (int i = 0; i < 3; ++i) {
            const int bone = b.tail[static_cast<std::size_t>(i)];
            if (bone < 0) continue;
            const float tphase = t * (lizard ? 1.4f : 2.2f) - 0.9f * static_cast<float>(i);
            const float side = amp * std::sin(tphase) * (0.6f + 0.4f * still) * (1.0f - 0.5f * rush) +
                               stride * 0.15f - 0.25f * bank;
            const float rise = (lizard ? 0.03f : 0.08f) * std::sin(tphase * 0.5f + 1.0f) - 0.15f * m.air -
                               (lizard ? 0.1f : 0.3f) * rush + 0.2f * land;
            set(pose, bone, {rise, side, 0.0f});
        }
    }
    if (b.wingR >= 0) {
        const bool fairy = shape.wings == WingShape::Fairy;
        const float rate = fairy ? (m.air > 0.3f ? 22.0f : 5.0f + 6.0f * run) : 1.6f;
        const float amp = fairy ? (m.air > 0.3f ? 0.5f : 0.18f) : 0.08f;
        const float flap = amp * (0.5f + 0.5f * std::sin(t * rate)) + (fairy ? 0.05f : 0.1f) * s + 0.2f * rush;
        set(pose, b.wingR, {0.0f, -flap, 0.0f});
        set(pose, b.wingL, {0.0f, flap, 0.0f});
    }
    if (b.cape >= 0) {
        const float move = std::min(m.speed / 7.0f, 1.0f);
        set(pose, b.cape, {-(0.05f + 0.3f * move + 0.3f * m.air + 0.2f * rush) -
                               0.04f * std::sin(t * 4.0f + m.walkPhase) * (0.3f + move) + 0.3f * land,
                           0.0f, 0.04f * stride - 0.2f * bank});
    }
    if (b.hair >= 0) {
        const float move = std::min(m.speed / 7.0f, 1.0f);
        set(pose, b.hair, {-0.3f * move - 0.3f * m.air + 0.03f * std::sin(t * 1.7f) + 0.25f * land,
                           0.0f, 0.18f * stride + 0.05f * std::sin(t * 1.1f) * still - 0.2f * bank});
    }
}

void poseMatrices(const engine::Rig& rig, const engine::Pose& pose, BoneMatrices& transforms, BoneMatrices& skin) {
    const std::size_t n = std::min(rig.size(), transforms.size());
    engine::boneTransforms(rig, pose, std::span(transforms.data(), n));
    engine::skinMatrices(rig, std::span<const engine::Mat4>(transforms.data(), n), std::span(skin.data(), n));
    for (std::size_t i = n; i < skin.size(); ++i) skin[i] = engine::Mat4{};
}

engine::BoneMask rightArmMask(const engine::Rig& rig, const HumanoidBones& bones) {
    return engine::subtreeMask(rig, bones.armR);
}

engine::BoneMask upperBodyMask(const engine::Rig& rig, const HumanoidBones& bones) {
    engine::BoneMask mask = engine::maskUnion(engine::subtreeMask(rig, bones.armR), engine::subtreeMask(rig, bones.armL));
    if (bones.body >= 0) mask[static_cast<std::size_t>(bones.body)] = 1.0f;
    if (bones.head >= 0) mask[static_cast<std::size_t>(bones.head)] = 0.5f;
    return mask;
}

}  // namespace rpg
