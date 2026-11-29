#include "game/player/player_controller.h"

#include <algorithm>
#include <cmath>

#include "engine/anim/ik.h"
#include "engine/math/scalar.h"
#include "game/character/character_builder.h"

namespace rpg {
namespace {

using engine::Mat4;
using engine::Vec3;

constexpr float kAnimationClockWrap = 3600.0f;  // character idle animation time wraps here
constexpr Vec3 kStraightElbow{0.12f, 0.0f, 0.0f};  // an attack's elbow when it doesn't key one
constexpr Vec3 kStraightKnee{-0.05f, 0.0f, 0.0f};
// How much of the arm swing the hand takes out of a held item, walking and running.
constexpr float kSteadyWalk = 0.92f, kSteadyRun = 0.7f;
constexpr float kHeldArmSwing = 0.3f;  // the share of the walk's swing the arm holding something keeps
constexpr float kWalkTilt = 0.3f;  // walking, a held item tips forward-down from the rest arm's angle
constexpr Vec3 kHeldRunArm{0.4f, 0.0f, 0.1f};  // running, the weapon arm sweeps back this much less, and out
constexpr std::uint32_t kFaceSeed = 0x5eedfaceu;  // the player's blinks
constexpr float kWinceSeconds = 0.7f;  // the eyes stay squeezed shut after a hit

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
    tuning.strideLeg = model_.rigged() ? model_.shape().hipHeight : 0.36f;  // planted feet keep up with the ground
    tuning.fullStrideSpeed = 1.0f;
    tuning.walkSpeed = kRunPace;
    tuning.walkPace = kWalkPace;
    walking_ = intent.walk && !intent.sprint;
    if (walking_) {  // the walk: a brisk pace with short, quick strides (a foot always down)
        tuning.walkSpeed = tuning.walkPace;
        tuning.strideCap = tuning.walkStrideLegs * tuning.strideLeg;
    }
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
    // Walking reads as a walk at its whole pace: the run only blends in above it (a dash,
    // a knock), else from 2.2 m/s.
    const float runFrom = walking_ && !drive_.dash ? kWalkPace + 0.4f : 2.2f;
    ease(motion_.run, smoothstep((now - runFrom) / 2.2f), 14.0f);
    ease(motion_.sprint, engine::clamp((now - (kRunPace + 0.4f)) / 3.1f, 0.0f, 1.0f), 10.0f);
    // (These two step whenever the speed or the turn starts or stops changing: eased in two
    // stages, the lean and the bank they drive start and settle smoothly.)
    const float accel = drive_.dash || !body_.onGround ? 0.0f : (now - lastSpeed_) / dt / 40.0f;
    ease(accelEased_, engine::clamp(accel, -1.0f, 1.0f), 24.0f);
    ease(motion_.accel, accelEased_, 24.0f);
    lastSpeed_ = now;
    ease(turnEased_, engine::clamp(angleDelta(facingBefore, body_.facing) / dt / 12.0f, -1.0f, 1.0f), 20.0f);
    ease(motion_.turn, turnEased_, 20.0f);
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
    motion_.wince = 1.0f;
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
    motion_.wince = std::max(0.0f, motion_.wince - dt / kWinceSeconds);
    if (alive()) vitals_.tick(dt);
    return life_.tick(dt);
}

void PlayerController::respawn(Vec3 position, float facing) {
    vitals_.restore();
    place(position, facing);
    flash_ = stagger_ = recoil_ = prevRecoil_ = 0.0f;
    motion_.wince = prevMotion_.wince = 0.0f;
    iframes_ = 1.5f;  // a moment to get bearings
}

void PlayerController::restore(Vec3 position, float facing, const PlayerVitals& vitals) {
    life_ = {};
    vitals_ = vitals;
    vitals_.health = std::max(1.0f, std::min(vitals_.health, vitals_.maxHealth));
    drive_ = {};
    place(position, facing);
    flash_ = stagger_ = recoil_ = prevRecoil_ = iframes_ = 0.0f;
    motion_.wince = prevMotion_.wince = 0.0f;
    sprinting_ = false;
}

// --- drawing -----------------------------------------------------------------------------------

void PlayerController::layered(const PoseValues& keyed, float weight, engine::Pose& pose, Vec3& grip, bool feet) const {
    const HumanoidBones& b = model_.shape().bones;
    const std::array<int, PoseValues::kCount> boneOf = {
        b.root, b.body, b.head, b.armL, b.armR, b.legL, b.legR, b.forearmL, b.forearmR, b.shinL, b.shinR, -1, -1, -1};
    // An attack that keys an arm or a leg and not its elbow or knee holds that joint
    // nearly straight (the walk's bend would swing the weapon off its arc).
    PoseValues attack = keyed;
    const auto joint = [&](PoseBone limb, PoseBone bend, Vec3 straight) {
        const auto l = static_cast<std::size_t>(limb), j = static_cast<std::size_t>(bend);
        if (!attack.set[l] || attack.set[j]) return;
        attack.set[j] = true;
        attack.value[j] = straight;
        attack.weight[j] = attack.weight[l];
    };
    joint(PoseBone::ArmL, PoseBone::ElbowL, kStraightElbow);
    joint(PoseBone::ArmR, PoseBone::ElbowR, kStraightElbow);
    joint(PoseBone::LegL, PoseBone::KneeL, kStraightKnee);
    joint(PoseBone::LegR, PoseBone::KneeR, kStraightKnee);
    const auto legWeight = [&](PoseBone limb) {
        const auto l = static_cast<std::size_t>(limb);
        return attack.set[l] ? engine::clamp(weight * attack.weight[l], 0.0f, 1.0f) : 0.0f;
    };
    const float keyedL = legWeight(PoseBone::LegL), keyedR = legWeight(PoseBone::LegR);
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
    // A keyed leg's foot follows its shin; the others stay planted where the base pose put
    // them while the attack moves the hips (crouches bend the knees, spins carry the feet).
    for (const auto& [foot, share] : {std::pair{b.footL, keyedL}, std::pair{b.footR, keyedR}}) {
        if (foot >= 0 && foot < static_cast<int>(pose.rotation.size())) {
            pose.rotation[static_cast<std::size_t>(foot)] *= 1.0f - share;
        }
    }
    if (feet) keepFeet(model_.shape(), model_.rig(), basePose_, baseFeet_, pose, {1.0f - keyedL, 1.0f - keyedR});
}

float PlayerController::carryStrength(const CharacterMotion& motion, const PlayerPoseLayers& layers) const {
    if (!alive()) return 0.0f;
    // Not while an attack, the aim or eating moves the hand, nor in the combat stance.
    float action = 0.0f;
    for (std::size_t i = 0; i < PoseValues::kCount; ++i) {
        if (layers.attack.set[i]) action = std::max(action, layers.attack.weight[i] * layers.attackWeight);
    }
    return strideShare(motion) * (1.0f - engine::clamp(action, 0.0f, 1.0f)) *
           (1.0f - engine::clamp(layers.ready, 0.0f, 1.0f));
}

void PlayerController::calmHeldArm(const CharacterMotion& motion, const PlayerPoseLayers& layers) {
    const HumanoidBones& b = model_.shape().bones;
    const bool left = layers.leftHand;
    const int arm = left ? b.armL : b.armR, fore = left ? b.forearmL : b.forearmR;
    if (!layers.hasCarry || arm < 0 || fore < 0) return;
    // Walking only: the run's swept-back arms keep their own carry.
    const float calm = (1.0f - kHeldArmSwing) * carryStrength(motion, layers) * (1.0f - armTrail(motion));
    if (calm <= 1e-3f) return;
    const auto stance = [&](PoseBone bone) {
        const auto i = static_cast<std::size_t>(bone);
        return layers.stance.set[i] ? layers.stance.value[i] * layers.stance.weight[i] : Vec3{};
    };
    const ArmRest rest = armRest(motion, left);
    const Vec3 upper = rest.upper + stance(left ? PoseBone::ArmL : PoseBone::ArmR);
    const Vec3 elbow{rest.elbow + stance(left ? PoseBone::ElbowL : PoseBone::ElbowR).x, 0.0f, 0.0f};
    Vec3& armRot = pose_.rotation[static_cast<std::size_t>(arm)];
    Vec3& foreRot = pose_.rotation[static_cast<std::size_t>(fore)];
    armRot = engine::lerp(armRot, upper, calm);
    foreRot = engine::lerp(foreRot, elbow, calm);
}

Vec3 PlayerController::steadied(const CharacterMotion& motion, const PlayerPoseLayers& layers, Vec3 grip) const {
    const HumanoidBones& b = model_.shape().bones;
    const bool left = layers.leftHand;
    const int arm = left ? b.armL : b.armR, fore = left ? b.forearmL : b.forearmR;
    if (arm < 0 || fore < 0) return grip;
    const float strength = carryStrength(motion, layers);
    if (strength <= 1e-3f) return grip;
    const Mat4 hand = engine::eulerRotation(pose_.rotation[static_cast<std::size_t>(arm)]) *
                      engine::eulerRotation(pose_.rotation[static_cast<std::size_t>(fore)]);  // in the chest's frame
    const Mat4 natural = hand * engine::eulerRotation(grip);
    // How the hand holds it with the arm at rest (where it hangs on average, with the
    // stance), and how the arm's swing turns it from there.
    const auto stance = [&](PoseBone bone) {
        const auto i = static_cast<std::size_t>(bone);
        return layers.stance.set[i] ? layers.stance.value[i] * layers.stance.weight[i] : Vec3{};
    };
    const float trail = armTrail(motion);
    const ArmRest rest = armRest(motion, left);
    Vec3 restUpper = rest.upper + stance(left ? PoseBone::ArmL : PoseBone::ArmR);
    if (layers.hasCarry) restUpper += left ? engine::mirrorRotation(kHeldRunArm * trail) : kHeldRunArm * trail;
    const float restElbow = rest.elbow + stance(left ? PoseBone::ElbowL : PoseBone::ElbowR).x;
    const Mat4 still = engine::eulerRotation(restUpper) * engine::eulerRotation({restElbow, 0.0f, 0.0f}) *
                       engine::eulerRotation(grip);
    const Mat4 swing = engine::transposedRotation(still) * natural;
    // Walking it's carried as at rest, straight ahead (not turned in with the elbow) and
    // tipped a little down; running, as the moveset's carry has it, in the character's
    // frame (the chest leans and twists under it). The hand keeps a little of the swing: a
    // bob.
    const Mat4 walking = engine::rotationX(-kWalkTilt) * engine::eulerRotation({restUpper.x, 0.0f, restUpper.z}) *
                         engine::eulerRotation({restElbow, 0.0f, 0.0f}) * engine::eulerRotation(grip);
    Mat4 chest;
    for (const int bone : {b.root, b.body, b.chest}) {
        if (bone >= 0) chest = chest * engine::eulerRotation(pose_.rotation[static_cast<std::size_t>(bone)]);
    }
    const Mat4 carried = engine::transposedRotation(chest) * engine::eulerRotation(layers.carry);
    const Mat4 target = layers.hasCarry ? engine::slerpRotation(walking, carried, trail) : walking;
    const Mat4 steady = target * engine::slerpRotation(Mat4{}, swing, 1.0f - engine::lerp(kSteadyWalk, kSteadyRun, trail));
    return engine::eulerFromRotation(engine::transposedRotation(hand) * engine::slerpRotation(natural, steady, strength));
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
    if (!model_.rigged()) return world_;
    const engine::Rig& rig = model_.rig();
    const std::size_t n = std::min(rig.size(), transforms_.size());
    return world_ * engine::socketTransform(rig, std::span<const Mat4>(transforms_.data(), n), rig.socket(socket));
}

Mat4 PlayerController::weaponWorldWith(const PoseValues& attack, float weight) const {
    if (!model_.rigged()) return weaponWorld_;
    engine::Pose pose = basePose_;
    Vec3 grip;
    layered(attack, weight, pose, grip, false);  // the hand doesn't hang on the legs
    return handWorld(pose, grip);
}

void PlayerController::collect(float alpha, const PlayerPoseLayers& layers, const GroundFn& ground,
                               std::vector<CharacterInstance>& out) {
    if (!model_.rigged()) return;
    const PlayerState b = blendPlayer(prevBody_, body_, alpha);
    CharacterMotion motion = blendMotion(prevMotion_, motion_, alpha);
    motion.walkPhase = b.walkPhase;
    motion.walkAmount = b.walkAmount;
    motion.stride = b.stride;
    motion.ready = layers.ready;
    // The face: determined in a fight (the stance comes up with the first swing), X eyes
    // once defeated.
    motion.faceSeed = kFaceSeed;
    motion.frown = alive() ? engine::clamp(1.6f * layers.ready, 0.0f, 1.0f) : 0.0f;
    motion.knockout = life_.fall() > 0.0f ? 1.0f : 0.0f;
    const CharacterShape& shape = model_.shape();
    const engine::Rig& rig = model_.rig();
    const HumanoidBones& bones = shape.bones;
    animateCharacter(shape, rig, motion, pose_, footGround(ground, b.position, b.facing), &baseFeet_);
    if (layers.hasCarry) {  // running with a weapon: its arm sweeps back less, so it can point ahead
        const int arm = layers.leftHand ? bones.armL : bones.armR;
        const Vec3 less = kHeldRunArm * armTrail(motion);
        if (arm >= 0) pose_.rotation[static_cast<std::size_t>(arm)] += layers.leftHand ? engine::mirrorRotation(less) : less;
    }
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
        set(bones.legR, {0.35f, 0.0f, 0.12f});
        set(bones.forearmL, {0.35f, 0.0f, 0.0f});
        set(bones.forearmR, {0.5f, 0.0f, 0.0f});
        set(bones.shinL, {-0.1f, 0.0f, 0.0f});
        set(bones.shinR, {-0.7f, 0.0f, 0.0f});
        set(bones.footL, {0.3f, 0.0f, 0.0f});
        set(bones.footR, {0.4f, 0.0f, 0.0f});
        down.rootOffset = {0.0f, -(shape.hipHeight - 0.12f * shape.scale), 0.0f};
        // A quick fall with a little bounce at the end.
        const float t = deathFall_;
        const float fall = t < 0.8f ? smoothstep(t / 0.8f) : 1.0f - 0.06f * std::sin((t - 0.8f) / 0.2f * engine::kPi);
        engine::blendPose(pose_, down, fall);
    }

    // Walking and running, the hand steadies what it holds against the arm's swing; walking,
    // that arm also swings much less, so the item doesn't sweep back and forth.
    calmHeldArm(motion, layers);
    grip = steadied(motion, layers, grip);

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
