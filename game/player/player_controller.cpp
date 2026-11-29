#include "game/player/player_controller.h"

#include <algorithm>
#include <cmath>

#include "engine/math/scalar.h"
#include "game/character/character_builder.h"

namespace rpg {
namespace {

using engine::Mat4;
using engine::Vec3;

constexpr float kAnimationClockWrap = 3600.0f;  // character idle animation time wraps here

float wrapAngle(float a) {
    return angleDelta(0.0f, a);
}

Vec3 wrapAngles(Vec3 v) {
    return {wrapAngle(v.x), wrapAngle(v.y), wrapAngle(v.z)};
}

float smoothstep(float x) {
    x = engine::clamp(x, 0.0f, 1.0f);
    return x * x * (3.0f - 2.0f * x);
}

}  // namespace

// --- pose values -------------------------------------------------------------------------------

PoseValues PoseValues::of(const PoseTracks& tracks, float t) {
    PoseValues v;
    for (const PoseTrack& track : tracks) {
        const auto i = static_cast<std::size_t>(track.bone);
        if (i >= kCount || track.keys.empty()) continue;
        v.value[i] = track.at(t);
        v.weight[i] = 1.0f;
        v.set[i] = true;
    }
    return v;
}

PoseValues PoseValues::mix(const PoseValues& a, const PoseValues& b, float f) {
    PoseValues out;
    for (std::size_t i = 0; i < kCount; ++i) {
        if (a.set[i] && b.set[i]) {
            const bool offset = i == static_cast<std::size_t>(PoseBone::Offset) || i == static_cast<std::size_t>(PoseBone::Squash);
            const Vec3 d = offset ? b.value[i] - a.value[i] : wrapAngles(b.value[i] - a.value[i]);
            out.value[i] = a.value[i] + d * f;
            out.weight[i] = engine::lerp(a.weight[i], b.weight[i], f);
        } else if (a.set[i]) {
            out.value[i] = a.value[i];
            out.weight[i] = a.weight[i] * (1.0f - f);
        } else if (b.set[i]) {
            out.value[i] = b.value[i];
            out.weight[i] = b.weight[i] * f;
        } else {
            continue;
        }
        out.set[i] = true;
    }
    return out;
}

bool PoseValues::any() const {
    return std::any_of(set.begin(), set.end(), [](bool s) { return s; });
}

// --- the model and the body --------------------------------------------------------------------

void PlayerController::build(const CharacterDb& db, const Appearance& appearance, const MaterialLookup& layerOf) {
    model_.upload(buildCharacter(db, appearance, layerOf));
}

void PlayerController::place(Vec3 position, float facing) {
    body_.position = position;
    body_.velocity = {};
    body_.facing = facing;
    body_.onGround = true;
    prevBody_ = body_;
}

void PlayerController::beginTick() {
    prevBody_ = body_;
    prevMotion_ = motion_;
    prevRecoil_ = recoil_;
}

float PlayerController::speed() const {
    return std::hypot(body_.velocity.x, body_.velocity.z);
}

void PlayerController::move(const PlayerIntent& intent, float cameraYaw, float dt, const GroundFn& ground,
                            const ColliderQuery& colliders) {
    if (drive_.frozen) return;  // hit-stop: everything holds still, the animation clock too

    PlayerTuning tuning;
    tuning.height = height();
    tuning.sprintStride = kSprintStride;
    tuning.walkSpeed *= drive_.speedScale;
    tuning.sprintSpeed *= drive_.speedScale;
    PlayerInput input;
    if (controllable()) {
        input.forward = intent.forward;
        input.right = intent.right;
        input.jump = intent.jump && !drive_.noJump;
    }
    const bool wantsSprint = intent.sprint && !drive_.noSprint && (input.forward != 0.0f || input.right != 0.0f);
    sprinting_ = wantsSprint && vitals_.drainStamina(kSprintStamina * dt);
    input.sprint = sprinting_;
    if (drive_.dash) {
        body_.velocity.x = drive_.dashVelocity.x;
        body_.velocity.z = drive_.dashVelocity.y;
        input.keepVelocity = true;
    }
    if (drive_.face) {
        input.keepFacing = true;
        const float maxTurn = drive_.turnRate * dt;
        body_.facing += engine::clamp(angleDelta(body_.facing, drive_.facing), -maxTurn, maxTurn);
    }
    const bool wasOnGround = body_.onGround;
    const float fallSpeed = -body_.velocity.y;
    const float facingBefore = body_.facing;
    stepPlayer(body_, input, cameraYaw, dt, ground, colliders, tuning);  // still falls and settles when not in control

    if (body_.walkPhase > engine::kTwoPi) {  // wrap both so the blend stays continuous
        body_.walkPhase -= engine::kTwoPi;
        prevBody_.walkPhase -= engine::kTwoPi;
    }
    // What the animation needs beyond PlayerState.
    motion_.time += dt;
    if (motion_.time > kAnimationClockWrap) {
        motion_.time -= kAnimationClockWrap;
        prevMotion_.time = motion_.time;
    }
    motion_.speed = speed();
    motion_.verticalSpeed = body_.velocity.y;
    easeAir(motion_, body_.onGround, dt);
    // How the moving reads: a run at the normal pace, a sprint, leaning into starts and
    // stops (not into lunges and rolls), banking into turns, the jump and the landing.
    const auto ease = [dt](float& v, float target, float rate) { v += (target - v) * std::min(1.0f, rate * dt); };
    const float now = speed();
    ease(motion_.run, smoothstep((now - 2.2f) / 2.2f), 14.0f);
    ease(motion_.sprint, engine::clamp((now - 5.4f) / 3.2f, 0.0f, 1.0f), 10.0f);
    const float accel = drive_.dash || !body_.onGround ? 0.0f : (now - lastSpeed_) / dt / 40.0f;
    ease(motion_.accel, engine::clamp(accel, -1.0f, 1.0f), 12.0f);
    lastSpeed_ = now;
    ease(motion_.turn, engine::clamp(angleDelta(facingBefore, body_.facing) / dt / 12.0f, -1.0f, 1.0f), 10.0f);
    motion_.takeoff = input.jump && wasOnGround && !body_.onGround ? 1.0f : std::max(0.0f, motion_.takeoff - dt / 0.28f);
    if (!wasOnGround && body_.onGround && fallSpeed > 2.5f) {
        motion_.land = std::max(motion_.land, engine::clamp((fallSpeed - 2.0f) / 11.0f, 0.2f, 1.0f));
    } else {
        motion_.land = std::max(0.0f, motion_.land - 5.0f * dt);
    }
}

// --- health ------------------------------------------------------------------------------------

float PlayerController::hurt(float damage, Vec3 direction, float knockback, bool stagger) {
    if (!vulnerable() || damage <= 0.0f) return 0.0f;
    const float taken = vitals_.damage(damage);
    flash_ = 1.0f;
    iframes_ = kHurtIframes;
    recoil_ = 1.0f;
    if (stagger) stagger_ = kStaggerSeconds;
    push(direction, knockback);
    body_.velocity.y = std::max(body_.velocity.y, std::min(3.5f, 0.6f * knockback));
    body_.onGround = false;
    if (vitals_.dead()) {
        life_.die();
        stagger_ = 0.0f;
    }
    return taken;
}

void PlayerController::push(Vec3 direction, float speed) {
    Vec3 push{direction.x, 0.0f, direction.z};
    if (engine::length(push) > 1e-4f) push = engine::normalize(push);
    body_.velocity.x += push.x * speed;
    body_.velocity.z += push.z * speed;
}

PlayerLife::Event PlayerController::tickStatus(float dt) {
    flash_ = std::max(0.0f, flash_ - kFlashFade * dt);
    iframes_ = std::max(0.0f, iframes_ - dt);
    stagger_ = std::max(0.0f, stagger_ - dt);
    recoil_ = std::max(0.0f, recoil_ - 3.0f * dt);
    if (alive()) vitals_.tick(dt);
    return life_.tick(dt);
}

void PlayerController::respawn(Vec3 position, float facing) {
    vitals_.restore();
    place(position, facing);
    flash_ = stagger_ = recoil_ = prevRecoil_ = 0.0f;
    iframes_ = 1.5f;  // a moment to get bearings
}

void PlayerController::restore(Vec3 position, float facing, const PlayerVitals& vitals) {
    life_ = {};
    vitals_ = vitals;
    vitals_.health = std::max(1.0f, std::min(vitals_.health, vitals_.maxHealth));
    drive_ = {};
    place(position, facing);
    flash_ = stagger_ = recoil_ = prevRecoil_ = iframes_ = 0.0f;
    sprinting_ = false;
}

// --- drawing -----------------------------------------------------------------------------------

void PlayerController::layered(const PoseValues& attack, float weight, engine::Pose& pose, Vec3& grip) const {
    const HumanoidBones& b = model_.shape().bones;
    const std::array<int, PoseValues::kCount> boneOf = {b.root, b.body, b.head, b.armL, b.armR, b.legL, b.legR, -1, -1, -1};
    const float scale = model_.shape().scale;
    grip = layers_.grip;
    // The stance adds to the base pose (walking arms keep swinging, a little differently).
    for (std::size_t i = 0; i < PoseValues::kCount; ++i) {
        if (!layers_.stance.set[i]) continue;
        const Vec3 v = layers_.stance.value[i] * layers_.stance.weight[i];
        if (i == static_cast<std::size_t>(PoseBone::Grip)) {
            grip += v;
        } else if (i == static_cast<std::size_t>(PoseBone::Offset)) {
            pose.rootOffset += v * scale;
        } else if (boneOf[i] >= 0 && boneOf[i] < static_cast<int>(pose.rotation.size())) {
            pose.rotation[static_cast<std::size_t>(boneOf[i])] += v;
        }
    }
    // The attack overrides the bones it keys (the shortest way round, so spins and rolls
    // fade in and out without unwinding); its offset adds.
    if (weight <= 0.0f) return;
    for (std::size_t i = 0; i < PoseValues::kCount; ++i) {
        if (!attack.set[i]) continue;
        const float w = weight * attack.weight[i];
        if (w <= 0.0f) continue;
        if (i == static_cast<std::size_t>(PoseBone::Grip)) {
            grip += wrapAngles(attack.value[i] - grip) * w;
        } else if (i == static_cast<std::size_t>(PoseBone::Offset)) {
            pose.rootOffset += attack.value[i] * (scale * w);
        } else if (i == static_cast<std::size_t>(PoseBone::Squash)) {
            // Squash and stretch of the upper body (carried to the head and arms).
            if (b.body >= 0 && b.body < static_cast<int>(pose.scale.size())) {
                Vec3& sc = pose.scale[static_cast<std::size_t>(b.body)];
                sc += (attack.value[i] - sc) * w;
            }
        } else if (boneOf[i] >= 0 && boneOf[i] < static_cast<int>(pose.rotation.size())) {
            Vec3& r = pose.rotation[static_cast<std::size_t>(boneOf[i])];
            r += wrapAngles(attack.value[i] - r) * w;
        }
    }
}

Mat4 PlayerController::handWorld(const engine::Pose& pose, Vec3 grip) const {
    const engine::Rig& rig = model_.rig();
    BoneMatrices transforms{};
    const std::size_t n = std::min(rig.size(), transforms.size());
    engine::boneTransforms(rig, pose, std::span(transforms.data(), n));
    const int socket = rig.socket(layers_.leftHand ? kSocketLeftHand : kSocketRightHand);
    return world_ * engine::socketTransform(rig, std::span<const Mat4>(transforms.data(), n), socket) *
           engine::eulerRotation(grip);
}

Mat4 PlayerController::socketWorld(std::string_view socket) const {
    if (model_.empty()) return world_;
    const engine::Rig& rig = model_.rig();
    const std::size_t n = std::min(rig.size(), transforms_.size());
    return world_ * engine::socketTransform(rig, std::span<const Mat4>(transforms_.data(), n), rig.socket(socket));
}

Mat4 PlayerController::weaponWorldWith(const PoseValues& attack, float weight) const {
    if (model_.empty()) return weaponWorld_;
    engine::Pose pose = basePose_;
    Vec3 grip;
    layered(attack, weight, pose, grip);
    return handWorld(pose, grip);
}

void PlayerController::collect(float alpha, const PlayerPoseLayers& layers, const GroundFn& ground,
                               std::vector<CharacterInstance>& out) {
    if (model_.empty()) return;
    const PlayerState b = blendPlayer(prevBody_, body_, alpha);
    CharacterMotion motion = blendMotion(prevMotion_, motion_, alpha);
    motion.walkPhase = b.walkPhase;
    motion.walkAmount = b.walkAmount;
    motion.ready = layers.ready;
    const CharacterShape& shape = model_.shape();
    const engine::Rig& rig = model_.rig();
    const HumanoidBones& bones = shape.bones;
    animateCharacter(shape, rig, motion, pose_);
    basePose_ = pose_;
    layers_ = layers;
    Vec3 grip;
    layered(layers.attack, layers.attackWeight, pose_, grip);

    const auto rotate = [&](int bone, Vec3 r, float w) {
        if (bone >= 0 && bone < static_cast<int>(pose_.rotation.size())) pose_.rotation[static_cast<std::size_t>(bone)] += r * w;
    };
    // Recoil from a hit: rocked back, arms flung out.
    const float recoil = engine::lerp(prevRecoil_, recoil_, alpha);
    if (recoil > 0.0f) {
        const float r = smoothstep(recoil);
        rotate(bones.body, {-0.35f, 0.0f, 0.0f}, r);
        rotate(bones.head, {-0.3f, 0.0f, 0.0f}, r);
        rotate(bones.armL, {-0.3f, 0.0f, -0.5f}, r);
        rotate(bones.armR, {-0.3f, 0.0f, 0.5f}, r);
    }
    // Defeat: falls onto its back, arms out.
    deathFall_ = life_.fall();
    if (deathFall_ > 0.0f) {
        engine::Pose down = pose_;
        const auto set = [&](int bone, Vec3 r) {
            if (bone >= 0 && bone < static_cast<int>(down.rotation.size())) down.rotation[static_cast<std::size_t>(bone)] = r;
        };
        set(bones.root, {1.45f, 0.0f, 0.12f});
        set(bones.body, {0.05f, 0.0f, 0.0f});
        set(bones.head, {-0.15f, 0.4f, 0.0f});
        set(bones.armL, {0.3f, 0.0f, -1.25f});
        set(bones.armR, {-0.2f, 0.0f, 1.35f});
        set(bones.legL, {-0.25f, 0.0f, -0.15f});
        set(bones.legR, {0.1f, 0.0f, 0.12f});
        down.rootOffset = {0.0f, -(shape.hipHeight - 0.12f * shape.scale), 0.0f};
        // A quick fall with a little bounce at the end.
        const float t = deathFall_;
        const float fall = t < 0.8f ? smoothstep(t / 0.8f) : 1.0f - 0.06f * std::sin((t - 0.8f) / 0.2f * engine::kPi);
        engine::blendPose(pose_, down, fall);
    }

    CharacterInstance c;
    c.model = &model_;
    world_ = characterWorld(b.position, b.facing);
    c.world = world_;
    poseMatrices(rig, pose_, transforms_, c.skin);
    const std::size_t n = std::min(rig.size(), transforms_.size());
    const int socket = rig.socket(layers.leftHand ? kSocketLeftHand : kSocketRightHand);
    weaponWorld_ = world_ * engine::socketTransform(rig, std::span<const Mat4>(transforms_.data(), n), socket) *
                   engine::eulerRotation(grip);
    c.shadow = blobShadow(b.position, ground, shape.radius * 1.27f);
    c.flash = flash_;
    out.push_back(c);
}

}  // namespace rpg
