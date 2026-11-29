#include "game/character/character_anim.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "engine/anim/ik.h"
#include "engine/math/scalar.h"
#include "game/character/face.h"

namespace rpg {
namespace {

using engine::Mat4;
using engine::Vec3;

constexpr float kArmSplay = 0.2f;  // radians the arms angle out, so hands clear the belly
// The share of a leg's length the pelvis may stretch a planted one to: short of where the
// IK eases into full extension, so the knees never snap straight.
constexpr float kReach = 0.975f;

void set(engine::Pose& pose, int bone, Vec3 rotation) {
    if (bone >= 0 && bone < static_cast<int>(pose.rotation.size())) pose.rotation[static_cast<std::size_t>(bone)] = rotation;
}
void add(engine::Pose& pose, int bone, Vec3 rotation) {
    if (bone >= 0 && bone < static_cast<int>(pose.rotation.size())) pose.rotation[static_cast<std::size_t>(bone)] += rotation;
}
void scale(engine::Pose& pose, int bone, Vec3 factors) {
    if (bone >= 0 && bone < static_cast<int>(pose.scale.size())) pose.scale[static_cast<std::size_t>(bone)] = factors;
}
Vec3 rotationOf(const engine::Pose& pose, int bone) {
    return bone >= 0 && bone < static_cast<int>(pose.rotation.size()) ? pose.rotation[static_cast<std::size_t>(bone)] : Vec3{};
}

float clamp01(float v) {
    return engine::clamp(v, 0.0f, 1.0f);
}

// 0 below edge0, 1 above edge1, smooth between.
float smoothstep(float edge0, float edge1, float x) {
    const float u = clamp01((x - edge0) / (edge1 - edge0));
    return u * u * (3.0f - 2.0f * u);
}

float frac(float x) {
    return x - std::floor(x);
}

// 0 to 1 with zero slope and curvature at both ends.
float smootherstep(float x) {
    x = clamp01(x);
    return x * x * x * (x * (6.0f * x - 15.0f) + 10.0f);
}

// A swing foot's lift over its swing (0..1): rising from rest to 1 at `peak`, then coming
// down, settling onto the ground (land 0) or meeting it with some speed (land 1: a run's
// foot strikes the ground).
float liftCurve(float s, float peak, float land) {
    if (s <= 0.0f || s >= 1.0f) return 0.0f;
    if (s < peak) return smoothstep(0.0f, peak, s);
    const float x = (s - peak) / (1.0f - peak);
    return 1.0f - engine::lerp(x * x * (3.0f - 2.0f * x), x * x, land);
}

// min(a, b), rounded over a width k (C1), so a limit taking over doesn't kink the motion.
float smoothMin(float a, float b, float k) {
    const float h = std::max(k - std::fabs(a - b), 0.0f) / k;
    return std::min(a, b) - 0.25f * k * h * h;
}

// cos over a cycle: 1 at u = 0 (and 1, 2...), -1 at u = 0.5.
float wave(float u) {
    return std::cos(engine::kTwoPi * u);
}
// sin over a cycle.
float swing(float u) {
    return std::sin(engine::kTwoPi * u);
}

// One foot's target for a frame, in model space.
struct Plant {
    float x = 0.0f;       // sideways
    float f = 0.0f;       // forward (model z = -f)
    float pitch = 0.0f;   // + the toes up (on the heel), - the heel up (on the ball)
    float lift = 0.0f;    // meters above the ground
    float yaw = 0.0f;     // the toes turned out
    float weight = 1.0f;  // 1 planted .. 0 swinging: how much the pelvis must keep it in reach
};

Plant mix(const Plant& a, const Plant& b, float t) {
    if (t <= 0.0f) return a;
    if (t >= 1.0f) return b;
    return {engine::lerp(a.x, b.x, t),       engine::lerp(a.f, b.f, t),     engine::lerp(a.pitch, b.pitch, t),
            engine::lerp(a.lift, b.lift, t), engine::lerp(a.yaw, b.yaw, t), engine::lerp(a.weight, b.weight, t)};
}

struct Leg {
    int thigh = -1, shin = -1, foot = -1;
    float side = 1.0f;  // -1 left, 1 right
    bool valid() const { return thigh >= 0 && shin >= 0 && foot >= 0; }
};

std::array<Leg, 2> legsOf(const HumanoidBones& b) {
    return {Leg{b.legL, b.shinL, b.footL, -1.0f}, Leg{b.legR, b.shinR, b.footR, 1.0f}};
}

// The ground under a foot: its height, and how much it rises per meter to the right and
// forward.
struct GroundPatch {
    float height = 0.0f, rightRise = 0.0f, forwardRise = 0.0f;
};

// The slope under the character (rise per meter to the right and forward), from a few
// samples around its feet: the terrain is planar over a footprint.
GroundPatch groundSlope(const FootGround& ground, float reach) {
    if (!ground) return {};
    const float here = ground(0.0f, 0.0f);
    return {here, (ground(reach, 0.0f) - here) / reach, (ground(0.0f, -reach) - here) / reach};
}

// The ankle and the foot's frame for a plant: the sole laid on the ground's slope, then
// rolled about its heel (toes up) or its ball (heel up), so the point on the ground stays
// put.
void footPose(const LimbMeasures& l, const Plant& p, const GroundPatch& g, float side, Vec3& ankle, Mat4& frame) {
    const float a = l.ankle, heel = 0.8f * l.heel, ball = 0.6f * l.toe;
    Mat4 lay = engine::rotationY(-side * p.yaw);
    if (g.rightRise != 0.0f || g.forwardRise != 0.0f) {
        lay = engine::rotationZ(std::atan(g.rightRise)) * engine::rotationX(std::atan(g.forwardRise)) * lay;
    }
    const Mat4 roll = engine::rotationX(p.pitch);
    const Vec3 base{p.x, g.height + p.lift, -p.f};
    const Vec3 pivot = p.pitch >= 0.0f ? Vec3{0.0f, 0.0f, heel} : Vec3{0.0f, 0.0f, -ball};
    ankle = base + engine::transformDir(lay, pivot + engine::transformDir(roll, Vec3{0.0f, a, 0.0f} - pivot));
    frame = lay * roll;
}

// The pelvis's frame in model space (the root bone isn't scaled).
Mat4 rootFrame(const engine::Rig& rig, int root, Vec3 rotation, Vec3 offset) {
    const Vec3 pivot = root >= 0 ? rig.bones[static_cast<std::size_t>(root)].pivot : Vec3{};
    return engine::translation(pivot + offset) * engine::eulerRotation(rotation);
}

Vec3 origin(const Mat4& m) {
    return {m.at(0, 3), m.at(1, 3), m.at(2, 3)};
}

// How high the pelvis may sit (its offset from rest, with `root0` at offset 0) for the
// leg to reach `ankle`. Smooth: an ankle far out sideways or ahead saturates short of the
// reach instead of pulling the hip down to its own height (the IK eases the rest).
float reachLimit(const engine::Rig& rig, const Leg& leg, const Mat4& root0, Vec3 ankle, float reach) {
    const Vec3 hip = engine::transformPoint(root0, rig.bones[static_cast<std::size_t>(leg.thigh)].pivot);
    constexpr float kFree = 0.75f, kMost = 0.94f;  // shares of the reach
    float r = std::hypot(ankle.x - hip.x, ankle.z - hip.z) / reach;
    if (r > kFree) r = kFree + (kMost - kFree) * std::tanh((r - kFree) / (kMost - kFree));
    return ankle.y - hip.y + reach * std::sqrt(1.0f - r * r);
}

float legLength(const engine::Rig& rig, const Leg& leg) {
    return engine::length(rig.bones[static_cast<std::size_t>(leg.shin)].pivot) +
           engine::length(rig.bones[static_cast<std::size_t>(leg.foot)].pivot);
}

// The thigh and shin that put the ankle on `target`, the knee forward (a little out, over
// the toes), and the foot turned to `frame` (model space). `root` is the pelvis's frame.
void solveLeg(const engine::Rig& rig, const Leg& leg, const Mat4& root, Vec3 target, const Mat4& frame,
              engine::Pose& pose) {
    const Vec3 hip = rig.bones[static_cast<std::size_t>(leg.thigh)].pivot;
    const float thigh = engine::length(rig.bones[static_cast<std::size_t>(leg.shin)].pivot);
    const float shin = engine::length(rig.bones[static_cast<std::size_t>(leg.foot)].pivot);
    const Mat4 inverse = engine::transposedRotation(root);
    Vec3 local = engine::transformDir(inverse, target - origin(root));
    // A foot drawn up close to its hip (a sprint's heel kick) would fold the knee shut and
    // leave the leg's plane to chance: it stays a fifth of the leg away, below the hip
    // (smoothly: farther than twice that, nothing changes).
    const float closest = 0.2f * (thigh + shin);
    if (Vec3 v = local - hip; engine::length(v) < 2.0f * closest) {
        const float d = engine::length(v), inside = 1.0f - d / (2.0f * closest);
        v.y -= closest * inside * inside;
        local = hip + v * ((closest + d * d / (4.0f * closest)) / std::max(engine::length(v), 1e-5f));
    }
    // The knee points forward and a little out, and down when the foot kicks up behind
    // (a pole along the leg would leave its plane undefined: it never lines up in a gait).
    const Vec3 pole = engine::transformDir(inverse, engine::normalize(Vec3{0.18f * leg.side, -0.3f, -1.0f}));
    const engine::TwoBoneIk ik = engine::solveTwoBone(hip, local, thigh, shin, pole, false);
    set(pose, leg.thigh, ik.upper);
    set(pose, leg.shin, ik.lower);
    const Mat4 shinFrame = root * engine::eulerRotation(ik.upper) * engine::eulerRotation(ik.lower);
    set(pose, leg.foot, engine::eulerFromRotation(engine::transposedRotation(shinFrame) * frame));
}

// What shapes the arms, from a motion.
struct ArmDrive {
    float w = 0.0f, run = 0.0f, sprint = 0.0f, trail = 0.0f, accel = 0.0f;
    float brake = 0.0f, land = 0.0f, ready = 0.0f, breath = 0.0f;
};

ArmDrive armDrive(const CharacterMotion& m) {
    ArmDrive d;
    d.w = strideShare(m);
    d.run = clamp01(m.run) * d.w;
    d.sprint = clamp01(m.sprint) * d.run;
    d.trail = armTrail(m);
    d.accel = engine::clamp(m.accel, -1.0f, 1.0f);
    d.brake = clamp01((-d.accel - 0.15f) / 0.85f) * (1.0f - 0.5f * d.run);  // planting the feet to stop
    d.land = clamp01(m.land);
    d.ready = clamp01(m.ready) * (1.0f - 0.5f * d.w);  // the combat stance's upper body
    d.breath = std::sin(m.time * engine::kTwoPi / engine::lerp(3.4f, 2.2f, d.ready));
    return d;
}

// One arm (right side; mirrorRotation for the left), its upper arm and elbow. `s` is its
// swing (1 forward .. -1 back; its mean, 0, with `rest`), `f` the forearm's follow-through,
// `flutter` the run's. Walking, the arm hangs a little away from the body (the elbow out,
// the hand clearing the hip as it passes) and swings further forward than back, the
// forearm following through. Running, it straightens and sweeps back behind the body (a
// ninja run), fluttering with the steps.
void armPose(const ArmDrive& d, bool left, float s, float f, float flutter, bool rest, Vec3& arm, float& elbow) {
    const auto fore = [](float x) { return 0.8f * x + 0.2f * x * std::fabs(x); };  // smooth: 1 forward, -0.6 back
    const float swingWalk = d.w * 0.45f * (1.0f + 0.25f * clamp01(d.accel));
    const float sweep = engine::lerp(0.85f, 0.95f, d.sprint);  // the run's arms, behind the chest
    const float pass = rest ? 0.5f : 1.0f - s * s;            // 1 as the hand passes the hip (0.5 on average)
    const Vec3 walking{swingWalk * fore(s), 0.18f * d.w, kArmSplay + 0.025f * d.breath + d.w * (0.07f + 0.07f * pass)};
    const Vec3 running{-sweep + 0.05f * d.w * s + flutter, 0.0f, 0.24f + 0.5f * flutter};
    arm = engine::lerp(walking, running, d.trail);
    arm.x += 0.3f * d.brake + 0.3f * d.land + (left ? 0.5f : 0.45f) * d.ready;
    arm.y += left ? 0.25f * d.ready : 0.0f;  // (in the right side's terms)
    arm.z += 0.25f * d.land + 0.1f * d.brake - 0.08f * d.ready;
    const float walkElbow = 0.22f + 0.04f * d.breath * (1.0f - d.w) + d.w * 0.35f * (0.5f + 0.5f * f);
    const float runElbow = 0.15f + 0.06f * d.w * (0.5f + 0.5f * f) - 0.5f * flutter;
    elbow = engine::lerp(walkElbow, runElbow, d.trail) + 0.9f * d.ready + 0.4f * d.land + 0.3f * d.brake;
}

}  // namespace

ArmRest armRest(const CharacterMotion& motion, bool left) {
    ArmRest r;
    armPose(armDrive(motion), left, 0.0f, 0.0f, 0.0f, true, r.upper, r.elbow);
    if (left) r.upper = engine::mirrorRotation(r.upper);
    return r;
}

CharacterMotion blendMotion(const CharacterMotion& from, const CharacterMotion& to, float t) {
    CharacterMotion m = to;
    m.walkPhase = engine::lerp(from.walkPhase, to.walkPhase, t);
    m.walkAmount = engine::lerp(from.walkAmount, to.walkAmount, t);
    m.stride = engine::lerp(from.stride, to.stride, t);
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
    m.speak = engine::lerp(from.speak, to.speak, t);
    m.frown = engine::lerp(from.frown, to.frown, t);
    m.wince = engine::lerp(from.wince, to.wince, t);
    m.knockout = engine::lerp(from.knockout, to.knockout, t);
    return m;
}

float strideShare(const CharacterMotion& m) {
    const float a = 1.0f - clamp01(m.walkAmount);
    return 1.0f - a * a;
}

float armTrail(const CharacterMotion& m) {
    return smoothstep(0.1f, 0.9f, clamp01(m.run) * strideShare(m));
}

void easeAir(CharacterMotion& motion, bool onGround, float dt) {
    const float target = onGround ? 0.0f : 1.0f;
    motion.air += (target - motion.air) * std::min(1.0f, (onGround ? 18.0f : 10.0f) * dt);
}

FootGround footGround(const GroundFn& ground, Vec3 position, float yaw) {
    if (!ground) return {};
    const float c = std::cos(yaw), s = std::sin(yaw);
    return [ground, position, c, s](float x, float z) {
        // characterWorld turns the model by `yaw` about Y.
        return ground(position.x + c * x + s * z, position.z - s * x + c * z) - position.y;
    };
}

void animateCharacter(const CharacterShape& shape, const engine::Rig& rig, const CharacterMotion& m, engine::Pose& pose,
                      const FootGround& ground, FeetPlacement* placed) {
    const HumanoidBones& b = shape.bones;
    pose.reset(rig.size());
    const LimbMeasures& limbs = shape.limbs;
    const float t = m.time;
    const float k = shape.scale;         // meters per human unit
    const float hipH = shape.hipHeight;  // hip joint over the soles
    const std::array<Leg, 2> legs = legsOf(b);
    const bool haveLegs = legs[0].valid() && legs[1].valid() && b.root >= 0;
    const float leg = haveLegs ? legLength(rig, legs[0]) : hipH;  // hip to ankle
    const float w = strideShare(m);
    const float run = clamp01(m.run) * w;                          // running gait
    const float sprint = clamp01(m.sprint) * run;
    const float speedish = std::min(m.speed / 5.0f, 1.0f);
    const float accel = engine::clamp(m.accel, -1.0f, 1.0f);
    const float brake = clamp01((-accel - 0.15f) / 0.85f) * (1.0f - 0.5f * run);  // planting the feet to stop
    const float land = clamp01(m.land);
    const float air = clamp01(m.air);
    const float readyFeet = clamp01(m.ready) * (1.0f - w);  // the stance's feet only while standing
    const float readyUpper = clamp01(m.ready) * (1.0f - 0.5f * w);
    const float idle = (1.0f - w) * (1.0f - readyFeet);     // the relaxed idle
    const float breath = std::sin(t * engine::kTwoPi / engine::lerp(3.4f, 2.2f, readyUpper));
    const float drift = std::sin(t * 0.45f);                // the idle's slow weight shift
    const float u = frac(m.walkPhase / engine::kTwoPi);    // 0: the left heel strikes, 0.5: the right
    const float bank = engine::clamp(m.turn, -1.0f, 1.0f) * speedish * engine::lerp(0.16f, 0.3f, run);
    const float stride = m.stride > 0.0f ? m.stride : strideFor(std::max(m.speed, 0.3f), hipH);
    const float crouch = smoothstep(0.72f, 1.0f, m.takeoff);  // a jump's first frames

    // --- where the feet go ---
    // Each foot is planted for `beta` of the cycle, moving back exactly as fast as the
    // ground goes by (`travel` per stance), never further than the leg reaches with the
    // pelvis a little low: faster gaits get shorter stances and a flight phase. The roll
    // off the toes raises the ankle, so the stance reaches further back than ahead.
    const float beta = std::min(engine::lerp(engine::lerp(0.6f, 0.34f, run), 0.28f, sprint),
                                leg * engine::lerp(engine::lerp(1.25f, 1.0f, run), 1.05f, sprint) / stride);
    const float travel = beta * stride;
    const float center = -leg * engine::lerp(0.06f, 0.14f, run);
    const float heelUp = engine::lerp(0.3f, 0.08f, run), toeOff = engine::lerp(0.55f, 0.8f, run);
    const float liftH = leg * (engine::lerp(0.16f, 0.5f, run) + 0.05f * sprint);
    // The swing: the foot leaves and lands moving back with the ground (so neither end
    // jolts), its drift back after the toe-off reined in quickly (the knee folds it up into
    // the heel kick instead), lifted in a bump that rises from and settles to rest, early
    // and high when running. A fast run's ground goes by too fast for a short leg to keep
    // up at both ends: there the foot leaves and lands with part of its speed, so it stays
    // in reach.
    const float passing = stride * (1.0f - beta);  // how far the ground goes by over a swing
    const float rein = engine::lerp(3.0f, 5.0f, run), settle = engine::lerp(3.0f, 8.0f, run);
    const auto keep = [&](float n, float room) {   // as much of it as overshoots by at most `room` legs
        const float most = std::pow(n / (n + 1.0f), n) / (n + 1.0f);  // the peak of s (1 - s)^n
        return passing * std::min(1.0f, room * leg / std::max(passing * most, 1e-5f));
    };
    const float leaving = keep(rein, 0.22f), landing = keep(settle, engine::lerp(0.25f, 0.1f, run));
    const float liftPeak = engine::lerp(0.42f, 0.3f, run);
    const auto cycle = [&](float ui, float side) {
        Plant p;
        p.x = side * limbs.hipX * 0.92f;
        p.yaw = 0.06f;
        if (ui < beta) {  // stance: contact, down, passing, up
            const float s = ui / beta;
            p.f = center + travel * (0.5f - s);
            // Onto the toes late in a walk; over most of a run's short stance (a sudden roll
            // would jerk the ankle forward against the ground going by).
            const float onToes = smoothstep(engine::lerp(0.45f, 0.1f, run), 1.0f, s);
            p.pitch = heelUp * (1.0f - smoothstep(0.0f, 0.22f, s)) -
                      toeOff * engine::lerp(onToes * std::sqrt(onToes), onToes, run);
        } else {  // swing: the knee leads, the foot follows through and reaches for the next contact
            const float s = (ui - beta) / (1.0f - beta);
            p.f = center - 0.5f * travel + travel * smootherstep(s) - leaving * s * std::pow(1.0f - s, rein) +
                  landing * (1.0f - s) * std::pow(s, settle);
            p.lift = liftH * liftCurve(s, liftPeak, run);
            p.pitch = engine::lerp(-toeOff, heelUp, smoothstep(0.3f, 0.92f, s));
            p.weight = std::max(1.0f - smoothstep(0.0f, 0.2f, s), smoothstep(0.75f, 1.0f, s));
        }
        return p;
    };
    std::array<Plant, 2> plants;
    for (std::size_t i = 0; i < 2; ++i) {
        const float side = legs[i].side;
        const bool left = side < 0.0f;
        Plant still{side * limbs.hipX * 1.04f, (left ? 0.012f : -0.008f) * leg, 0.0f, 0.0f, 0.12f, 1.0f};
        // The combat stance: the left foot ahead, the right behind and turned out, wide.
        const Plant stance = left ? Plant{-(limbs.hipX + 0.07f * leg), 0.34f * leg, 0.0f, 0.0f, 0.1f, 1.0f}
                                  : Plant{limbs.hipX + 0.1f * leg, -0.3f * leg, 0.0f, 0.0f, 0.45f, 1.0f};
        still = mix(still, stance, readyFeet);
        Plant p = mix(still, cycle(frac(u + (left ? 0.0f : 0.5f)), side), w);
        // Braking: the front foot plants ahead on its heel, the other pushes on its ball.
        const Plant stop = left ? Plant{-limbs.hipX, 0.45f * leg, 0.25f, 0.0f, 0.05f, 1.0f}
                                : Plant{limbs.hipX, -0.2f * leg, -0.25f, 0.0f, 0.1f, 1.0f};
        p = mix(p, stop, brake);
        // Landing: the feet spread a little.
        const Plant landed = left ? Plant{-(limbs.hipX + 0.05f * leg), 0.14f * leg, 0.0f, 0.0f, 0.12f, 1.0f}
                                  : Plant{limbs.hipX + 0.05f * leg, -0.08f * leg, 0.0f, 0.0f, 0.12f, 1.0f};
        plants[i] = mix(p, landed, land);
    }
    std::array<Vec3, 2> ankles;
    std::array<Mat4, 2> frames;
    const GroundPatch slope = groundSlope(ground, 0.5f * leg);
    for (std::size_t i = 0; i < 2; ++i) {
        const Plant& p = plants[i];
        GroundPatch g = slope;
        g.height = ground ? ground(p.x, -p.f) : 0.0f;
        g.height *= 1.0f - air;  // in the air the legs reach for flat ground under the body
        g.rightRise *= 1.0f - air;
        g.forwardRise *= 1.0f - air;
        footPose(limbs, p, g, legs[i].side, ankles[i], frames[i]);
    }

    // --- the pelvis: twisting with the legs, dropping on the free side, banking ---
    const float lean = w * (0.05f + 0.37f * run + 0.15f * sprint) + 0.3f * accel * std::max(speedish, 0.4f) -
                       0.25f * brake;  // forward (+)
    const float twist = w * (engine::lerp(0.14f, 0.22f, run) + 0.06f * sprint);
    const float pelvisYaw = -twist * wave(u - 0.03f);  // the forward leg's hip leads
    const float hipDrop = w * engine::lerp(0.07f, 0.035f, run);
    const float pelvisRoll = -hipDrop * swing(u - 0.05f) + 0.03f * idle * drift;  // the free side drops
    const Vec3 rootRot{-0.5f * lean * run + 0.08f * readyFeet, pelvisYaw, pelvisRoll + bank};
    // Weight over the standing foot; banking pivots at the feet, not the hips.
    const float shift = -w * engine::lerp(0.02f, 0.006f, run) * k * swing(u - 0.06f) + 0.012f * k * idle * drift;
    Vec3 offset{shift - hipH * std::sin(bank), -hipH * (1.0f - std::cos(bank)), 0.02f * leg * brake};

    // How low the pelvis wants to be: soft knees, the run's bounce (lowest over each
    // planted foot, highest in the flight between steps), the stances.
    const float lowY = -0.012f * leg + 0.004f * k * breath;
    // (At a fixed phase, a run's typical mid-stance: tied to beta it would lurch as the pace changes.)
    const float bounce = -std::cos(engine::kTwoPi * (2.0f * u - 0.16f));  // -1 mid-stance, 1 mid-flight
    const float moveY = -0.05f * leg + run * ((0.06f + 0.02f * sprint) * leg * bounce - 0.05f * leg);
    float wantY = engine::lerp(lowY, moveY, w);
    wantY += readyFeet * (-0.15f * leg + 0.008f * k * (0.5f + 0.5f * std::sin(t * engine::kTwoPi * 1.6f)));
    wantY -= 0.12f * leg * brake + 0.3f * leg * land + 0.14f * hipH * crouch;
    // ...but never higher than the planted legs reach (a smooth limit: whichever leg it
    // comes from, it doesn't kink the bob).
    float y = wantY;
    Mat4 root = rootFrame(rig, b.root, rootRot, {offset.x, 0.0f, offset.z});
    if (haveLegs) {
        const Mat4& root0 = root;
        float limit = wantY;
        for (std::size_t i = 0; i < 2; ++i) {
            const float reach = reachLimit(rig, legs[i], root0, ankles[i], kReach * leg);
            limit = smoothMin(limit, engine::lerp(wantY, reach, plants[i].weight), 0.05f * leg);
        }
        y = std::max(engine::lerp(limit, wantY, air), -0.45f * hipH);
    }
    offset.y += y;
    set(pose, b.root, rootRot);
    pose.rootOffset = offset;

    // --- the legs: IK to the planted feet ---
    if (haveLegs) {
        root.at(1, 3) += offset.y;  // the pelvis at its height
        for (std::size_t i = 0; i < 2; ++i) solveLeg(rig, legs[i], root, ankles[i], frames[i], pose);
    }
    if (placed) {
        placed->ankle = ankles;
        placed->frame = frames;
        placed->planted = {plants[0].weight, plants[1].weight};
    }

    // --- the upper body: the spine counter-twists and bends, squash and stretch ---
    // (Less once the arms sweep back: they stay behind the body.)
    const float shoulders = w * (engine::lerp(0.1f, 0.2f, run) + 0.08f * sprint) * (1.0f - 0.55f * armTrail(m)) * wave(u - 0.07f);
    const float spineTurn = shoulders - pelvisYaw;
    set(pose, b.body, {-(lean + 0.16f * readyUpper) + 0.5f * lean * run + 0.012f * breath, 0.45f * spineTurn + 0.12f * bank,
                       -0.55f * pelvisRoll - 0.35f * bank});
    set(pose, b.chest, {-0.02f * w * wave(2.0f * u - 0.15f) + 0.008f * breath, 0.55f * spineTurn,
                        -0.3f * pelvisRoll + 0.25f * hipDrop * swing(u - 0.13f)});
    // Squashed over the planted foot, stretched in the flight, a beat behind the bounce.
    const float squash =
        -0.06f * land - run * (0.035f + 0.02f * sprint) * std::cos(engine::kTwoPi * (2.0f * u - 0.2f));
    scale(pose, b.body, {1.0f - 0.5f * squash, 1.0f + squash, 1.0f - 0.5f * squash});
    // The head looks ahead: it takes back most of the lean, the twist and the tilt, and
    // nods softly a beat behind the steps.
    const Vec3 below = rotationOf(pose, b.root) + rotationOf(pose, b.body) + rotationOf(pose, b.chest);
    const float nod = w * 0.035f * (1.0f - 0.4f * run) * swing(2.0f * u - 0.2f);
    set(pose, b.head, {0.02f * std::sin(t * 0.9f) * (1.0f - w) + 0.6f * lean + nod + 0.06f * readyUpper + 0.12f * land,
                       -0.85f * (below.y - 0.12f * bank), -0.7f * (below.z - bank) - 0.25f * bank});

    // --- arms ---
    // Walking, they hang a little away from the body (the elbows out, the hands clearing
    // the hips as they pass) and swing against the legs a beat behind, further forward than
    // back, the forearms following through. Running, they straighten and sweep back behind
    // the body, trailing low behind the hips (a ninja run), fluttering with the steps.
    const float lag = engine::lerp(0.07f, 0.03f, run);
    const float sw = wave(u - lag);              // 1: the right arm forward (the left foot ahead)
    const float follow = wave(u - lag - 0.09f);  // the forearm trails the upper arm
    const float flutter = w * 0.06f * swing(2.0f * u - 0.12f);  // the run's, with each step
    const ArmDrive arms = armDrive(m);
    for (const bool left : {false, true}) {
        const float side = left ? -1.0f : 1.0f;
        Vec3 arm;
        float elbow = 0.0f;
        armPose(arms, left, side * sw, side * follow, flutter, false, arm, elbow);
        set(pose, left ? b.armL : b.armR, left ? mirrorRotation(arm) : arm);
        set(pose, left ? b.forearmL : b.forearmR, {elbow, 0.0f, 0.0f});
    }

    // --- the jump: crouch, stretch on takeoff, tuck at the apex, reach down falling ---
    if (air > 0.001f || m.takeoff > 0.001f) {
        const float vy = m.verticalSpeed;
        const float rising = smoothstep(1.0f, 6.0f, vy);
        const float falling = smoothstep(1.0f, 7.0f, -vy);
        const float apex = std::max(0.0f, 1.0f - rising - falling);
        engine::Pose up = pose;  // the air pose of the legs, arms and torso; the rest stays
        const auto mix3 = [&](Vec3 a, Vec3 top, Vec3 down) { return a * rising + top * apex + down * falling; };
        set(up, b.legL, mix3({-0.1f, 0.0f, -0.04f}, {1.4f, 0.0f, -0.1f}, {0.45f, 0.0f, -0.06f}));
        set(up, b.shinL, mix3({-0.15f, 0.0f, 0.0f}, {-1.95f, 0.0f, 0.0f}, {-0.45f, 0.0f, 0.0f}));
        set(up, b.footL, mix3({-0.45f, 0.0f, 0.0f}, {0.25f, 0.0f, 0.0f}, {0.05f, 0.0f, 0.0f}));
        set(up, b.legR, mix3({-0.35f, 0.0f, 0.04f}, {1.0f, 0.0f, 0.1f}, {-0.05f, 0.0f, 0.06f}));
        set(up, b.shinR, mix3({-0.3f, 0.0f, 0.0f}, {-1.75f, 0.0f, 0.0f}, {-0.35f, 0.0f, 0.0f}));
        set(up, b.footR, mix3({-0.5f, 0.0f, 0.0f}, {0.3f, 0.0f, 0.0f}, {0.1f, 0.0f, 0.0f}));
        set(up, b.armL, mix3({1.5f, 0.0f, -0.35f}, {0.55f, 0.0f, -0.75f}, {0.25f, 0.0f, -1.35f}));
        set(up, b.armR, mix3({1.5f, 0.0f, 0.35f}, {0.55f, 0.0f, 0.75f}, {0.25f, 0.0f, 1.35f}));
        set(up, b.forearmL, mix3({0.3f, 0.0f, 0.0f}, {0.7f, 0.0f, 0.0f}, {0.45f, 0.0f, 0.0f}));
        set(up, b.forearmR, mix3({0.3f, 0.0f, 0.0f}, {0.7f, 0.0f, 0.0f}, {0.45f, 0.0f, 0.0f}));
        set(up, b.body, mix3({0.1f, 0.0f, 0.0f}, {-0.18f, 0.0f, 0.0f}, {0.05f, 0.0f, 0.0f}));
        set(up, b.chest, {});
        set(up, b.head, mix3({-0.12f, 0.0f, 0.0f}, {0.1f, 0.0f, 0.0f}, {0.12f, 0.0f, 0.0f}));
        const float stretch = 0.1f * rising - 0.04f * apex;
        scale(up, b.body, {1.0f - 0.5f * stretch, 1.0f + stretch, 1.0f - 0.5f * stretch});
        engine::blendPose(pose, up, clamp01(std::max(air, 0.6f * m.takeoff)));

        // Takeoff: for a few frames a crouch (the legs still pushing), then the stretch.
        const float spring = m.takeoff * (1.0f - crouch);
        if (crouch > 0.0f) {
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
        add(pose, b.forearmR, {(0.75f + 0.3f * std::sin(t * 3.1f - 0.6f)) * g, 0.0f, 0.0f});
        add(pose, b.armL, {-0.1f * g, 0.0f, -0.05f * g});
        add(pose, b.forearmL, {0.2f * g, 0.0f, 0.0f});
        add(pose, b.head, {0.05f * std::sin(t * 4.7f) * g, 0.0f, 0.04f * std::sin(t * 1.9f) * g});
    }

    // --- head look ---
    add(pose, b.head, {engine::clamp(m.lookPitch, -0.5f, 0.5f), engine::clamp(m.lookYaw, -1.1f, 1.1f), 0.0f});

    // --- secondary motion: ears, tail, wings, cape and hair trail the body, a beat behind ---
    const float phase = m.walkPhase;
    const float still = 1.0f - 0.6f * w;
    const float sway = swing(u - 0.15f) * w;
    const float rush = clamp01(0.6f * run + 0.4f * sprint + 0.5f * air);
    if (b.earR >= 0) {
        const float twitch = std::pow(std::max(0.0f, std::sin(t * 1.3f)), 24.0f);  // a quick flick now and then
        const float earSway = 0.06f * std::sin(t * 2.1f) * still;
        const float back = 0.2f * w + 0.25f * rush - 0.3f * land + 0.05f * std::sin(2.0f * phase - 1.0f) * w;
        const float bunny = shape.ears == EarShape::Bunny ? 1.6f : 1.0f;
        set(pose, b.earR, {back * bunny, 0.0f, (earSway + 0.25f * twitch) * bunny});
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
                               0.15f * w * swing(u - 0.15f - 0.06f * static_cast<float>(i)) - 0.25f * bank;
            const float rise = (lizard ? 0.03f : 0.08f) * std::sin(tphase * 0.5f + 1.0f) - 0.15f * air -
                               (lizard ? 0.1f : 0.3f) * rush + 0.2f * land;
            set(pose, bone, {rise, side, 0.0f});
        }
    }
    if (b.wingR >= 0) {
        const bool fairy = shape.wings == WingShape::Fairy;
        // Fixed rates blended by amounts: a rate that followed the pace would turn t * rate
        // into a phase racing ahead (a buzz) whenever the pace changes.
        const float beat = fairy ? engine::lerp(0.18f * (1.0f + 0.6f * run) * (0.5f + 0.5f * std::sin(t * 6.0f)),
                                                0.5f * (0.5f + 0.5f * std::sin(t * 22.0f)), smoothstep(0.1f, 0.6f, air))
                                 : 0.08f * (0.5f + 0.5f * std::sin(t * 1.6f));
        const float flap = beat + (fairy ? 0.05f : 0.1f) * w + 0.2f * rush;
        set(pose, b.wingR, {0.0f, -flap, 0.0f});
        set(pose, b.wingL, {0.0f, flap, 0.0f});
    }
    if (b.cape >= 0) {
        const float move = std::min(m.speed / 7.0f, 1.0f);
        set(pose, b.cape, {-(0.05f + 0.3f * move + 0.3f * air + 0.2f * rush) -
                               0.04f * std::sin(t * 4.0f + phase) * (0.3f + move) + 0.3f * land,
                           0.0f, 0.04f * sway - 0.2f * bank});
    }
    if (b.hair >= 0) {
        const float move = std::min(m.speed / 7.0f, 1.0f);
        set(pose, b.hair, {-0.3f * move - 0.3f * air + 0.03f * std::sin(t * 1.7f) + 0.25f * land, 0.0f,
                           0.18f * sway + 0.05f * std::sin(t * 1.1f) * still - 0.2f * bank});
    }

    // --- the face ---
    poseFace(b, faceOf(m), pose);
}

FeetPlacement feetOf(const CharacterShape& shape, const engine::Rig& rig, const engine::Pose& pose) {
    FeetPlacement out;
    const std::array<Leg, 2> legs = legsOf(shape.bones);
    if (!legs[0].valid() || !legs[1].valid()) return out;
    std::vector<Mat4> transforms(rig.size());
    engine::boneTransforms(rig, pose, transforms);
    for (std::size_t i = 0; i < 2; ++i) {
        const Mat4& foot = transforms[static_cast<std::size_t>(legs[i].foot)];
        out.ankle[i] = origin(foot);
        Mat4 frame = foot;  // the rotation alone (bones below the pelvis aren't scaled)
        frame.at(0, 3) = frame.at(1, 3) = frame.at(2, 3) = 0.0f;
        out.frame[i] = frame;
    }
    return out;
}

void keepFeet(const CharacterShape& shape, const engine::Rig& rig, const engine::Pose& base, const FeetPlacement& feet,
              engine::Pose& pose, std::array<float, 2> keep) {
    const HumanoidBones& b = shape.bones;
    const std::array<Leg, 2> legs = legsOf(b);
    if (!legs[0].valid() || !legs[1].valid() || b.root < 0) return;
    const Mat4 root = rootFrame(rig, b.root, rotationOf(pose, b.root), pose.rootOffset);
    // The feet turn with the pelvis's yaw about its spot (spins carry them round).
    const Vec3 pivot = origin(rootFrame(rig, b.root, rotationOf(base, b.root), base.rootOffset));
    const Mat4 turn = engine::rotationY(rotationOf(pose, b.root).y - rotationOf(base, b.root).y);
    const FeetPlacement layered = feetOf(shape, rig, pose);
    for (std::size_t i = 0; i < 2; ++i) {
        const Leg& leg = legs[i];
        const float kept = clamp01(keep[i]);
        engine::Pose solved = pose;
        if (kept > 0.0f) {
            const Vec3 center{pivot.x, 0.0f, pivot.z};
            solveLeg(rig, leg, root, center + engine::transformDir(turn, feet.ankle[i] - center), turn * feet.frame[i],
                     solved);
        }
        engine::Pose own = pose;  // the layered leg, lifted out of the ground if it sinks
        const Vec3 ankle = layered.ankle[i];
        if (kept < 1.0f && ankle.y < shape.limbs.ankle) {
            solveLeg(rig, leg, root, {ankle.x, shape.limbs.ankle, ankle.z}, layered.frame[i], own);
        }
        for (const int bone : {leg.thigh, leg.shin, leg.foot}) {
            const auto j = static_cast<std::size_t>(bone);
            pose.rotation[j] = engine::lerp(own.rotation[j], solved.rotation[j], kept);
        }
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
    if (bones.chest >= 0) mask[static_cast<std::size_t>(bones.chest)] = 1.0f;
    if (bones.head >= 0) mask[static_cast<std::size_t>(bones.head)] = 0.5f;
    return mask;
}

}  // namespace rpg
