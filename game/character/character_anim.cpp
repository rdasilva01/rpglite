#include "game/character/character_anim.h"

#include <algorithm>
#include <cmath>

#include "engine/math/scalar.h"

namespace rpg {
namespace {

using engine::Vec3;

constexpr float kLegSwing = 0.7f;   // radians at full stride
constexpr float kArmSwing = 0.6f;
constexpr float kArmSplay = 0.18f;  // radians the arms angle out, so hands clear the belly
constexpr float kBob = 0.04f;       // meters (human scale) the body rises mid-stride

void set(engine::Pose& pose, int bone, Vec3 rotation) {
    if (bone >= 0 && bone < static_cast<int>(pose.rotation.size())) pose.rotation[static_cast<std::size_t>(bone)] = rotation;
}
void add(engine::Pose& pose, int bone, Vec3 rotation) {
    if (bone >= 0 && bone < static_cast<int>(pose.rotation.size())) pose.rotation[static_cast<std::size_t>(bone)] += rotation;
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
    const float stride = std::sin(m.walkPhase) * m.walkAmount;
    const float breath = std::sin(t * engine::kTwoPi / 3.4f);

    // --- base: idle breathing and the walk cycle ---
    pose.rootOffset.y = (std::fabs(std::sin(m.walkPhase)) * kBob * m.walkAmount + 0.006f * breath) * shape.scale;
    set(pose, b.legL, {stride * kLegSwing, 0.0f, 0.0f});
    set(pose, b.legR, {-stride * kLegSwing, 0.0f, 0.0f});
    const float armBreath = 0.025f * breath;
    set(pose, b.armL, {-stride * kArmSwing, 0.0f, -(kArmSplay + armBreath)});
    set(pose, b.armR, {stride * kArmSwing, 0.0f, kArmSplay + armBreath});
    set(pose, b.body, {-0.06f * m.walkAmount + 0.012f * breath, stride * 0.08f, 0.0f});
    set(pose, b.head, {0.02f * std::sin(t * 0.9f) + 0.03f * m.walkAmount, -stride * 0.07f, 0.0f});

    // --- jump and fall: arms out while rising, up while falling; one knee up ---
    if (m.air > 0.001f) {
        engine::Pose air(rig.size());
        const float falling = engine::clamp(-m.verticalSpeed / 8.0f, 0.0f, 1.0f);
        const float armUp = engine::lerp(0.95f, 1.45f, falling);
        set(air, b.armL, {-0.25f, 0.0f, -armUp});
        set(air, b.armR, {-0.25f, 0.0f, armUp});
        set(air, b.legL, {0.55f - 0.25f * falling, 0.0f, -0.05f});
        set(air, b.legR, {-0.3f + 0.1f * falling, 0.0f, 0.05f});
        set(air, b.body, {0.05f, 0.0f, 0.0f});
        set(air, b.head, {-0.05f, 0.0f, 0.0f});
        air.rootOffset = pose.rootOffset;
        engine::blendPose(pose, air, m.air);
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

    // --- secondary motion ---
    const float still = 1.0f - 0.6f * m.walkAmount;
    if (b.earR >= 0) {
        const float twitch = std::pow(std::max(0.0f, std::sin(t * 1.3f)), 24.0f);  // a quick flick now and then
        const float sway = 0.06f * std::sin(t * 2.1f) * still;
        const float back = 0.2f * m.walkAmount + 0.15f * m.air;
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
            const float phase = t * (lizard ? 1.4f : 2.2f) - 0.9f * static_cast<float>(i);
            const float side = amp * std::sin(phase) * (0.6f + 0.4f * still) + stride * 0.15f;
            const float lift = (lizard ? 0.03f : 0.08f) * std::sin(phase * 0.5f + 1.0f) - 0.15f * m.air;
            set(pose, bone, {lift, side, 0.0f});
        }
    }
    if (b.wingR >= 0) {
        const bool fairy = shape.wings == WingShape::Fairy;
        const float rate = fairy ? (m.air > 0.3f ? 22.0f : 5.0f) : 1.6f;
        const float amp = fairy ? (m.air > 0.3f ? 0.5f : 0.18f) : 0.08f;
        const float flap = amp * (0.5f + 0.5f * std::sin(t * rate)) + (fairy ? 0.05f : 0.1f) * m.walkAmount;
        set(pose, b.wingR, {0.0f, -flap, 0.0f});
        set(pose, b.wingL, {0.0f, flap, 0.0f});
    }
    if (b.cape >= 0) {
        const float move = std::min(m.speed / 7.0f, 1.0f);
        set(pose, b.cape, {-(0.05f + 0.3f * move + 0.3f * m.air) - 0.04f * std::sin(t * 4.0f + m.walkPhase) * (0.3f + move),
                           0.0f, 0.04f * stride});
    }
    if (b.hair >= 0) {
        const float move = std::min(m.speed / 7.0f, 1.0f);
        set(pose, b.hair, {-0.3f * move - 0.3f * m.air + 0.03f * std::sin(t * 1.7f),
                           0.0f, 0.18f * stride + 0.05f * std::sin(t * 1.1f) * still});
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
