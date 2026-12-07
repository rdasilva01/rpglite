#include "game/creatures/creature_anim.h"

#include <algorithm>
#include <array>
#include <cmath>

#include "engine/anim/ik.h"
#include "engine/core/sort.h"
#include "engine/math/scalar.h"

namespace rpg {
namespace {

using engine::Mat4;
using engine::Vec3;

void add(engine::Pose& pose, int bone, Vec3 rotation) {
    if (bone >= 0 && bone < static_cast<int>(pose.rotation.size())) pose.rotation[static_cast<std::size_t>(bone)] += rotation;
}
void set(engine::Pose& pose, int bone, Vec3 rotation) {
    if (bone >= 0 && bone < static_cast<int>(pose.rotation.size())) pose.rotation[static_cast<std::size_t>(bone)] = rotation;
}
void scale(engine::Pose& pose, int bone, Vec3 s) {
    if (bone >= 0 && bone < static_cast<int>(pose.scale.size())) pose.scale[static_cast<std::size_t>(bone)] = s;
}
// The same rotation on a right-side bone and, mirrored, on its left twin.
void addPair(engine::Pose& pose, int right, int left, Vec3 rotation) {
    add(pose, right, rotation);
    add(pose, left, engine::mirrorRotation(rotation));
}

float ease(float t) {
    t = engine::clamp(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}
float fract(float v) {
    return v - std::floor(v);
}

// A quick flick now and then: mostly 0, briefly up to 1.
float twitch(float t, float rate, float offset) {
    return std::pow(std::max(0.0f, std::sin(t * rate + offset)), 28.0f);
}

// Squash or stretch along y, keeping the volume.
Vec3 squash(float y) {
    const float xz = 1.0f / std::sqrt(std::max(0.1f, y));
    return {xz, y, xz};
}

Mat4 rotationOf(const Mat4& m) {
    Vec3 x{m.at(0, 0), m.at(1, 0), m.at(2, 0)}, y{m.at(0, 1), m.at(1, 1), m.at(2, 1)};
    x = normalize(x);
    y = normalize(y - x * dot(x, y));
    return engine::basis(x, y, cross(x, y));
}

// The rotation that turns the frame (x0, y0) into (x1, y1): both pairs unit and at right angles.
Mat4 between(Vec3 x0, Vec3 y0, Vec3 x1, Vec3 y1) {
    return engine::basis(x1, y1, cross(x1, y1)) * engine::transposedRotation(engine::basis(x0, y0, cross(x0, y0)));
}
Vec3 across(Vec3 normal, Vec3 direction, Vec3 fallback) {
    const Vec3 v = direction - normal * dot(direction, normal);
    return length(v) > 1e-4f ? normalize(v) : fallback;
}

// A foot's place in its step: `z` from -0.5 (as far ahead as it lands) to 0.5 (where it
// leaves the ground behind) while it's planted, then back ahead through the air, `lift`
// 0..1..0.
struct Step {
    float z = 0.0f, lift = 0.0f;
};
Step stepAt(float p, float planted) {
    Step s;
    if (p < planted) {
        s.z = p / planted - 0.5f;
    } else {
        const float w = (p - planted) / (1.0f - planted);
        s.z = 0.5f - ease(w);
        s.lift = std::sin(w * engine::kPi);
    }
    return s;
}

// At a gallop the left foot of a pair comes down this share of the cycle ahead of the right one.
constexpr float kGallopLead = 0.14f;

// The share of a leaper's cycle this leg's foot is down for: it pushes off and is gone, so
// less of what the leg reaches than a step takes.
float leapShare(const SkeletonLimb& l, float stride) {
    return engine::clamp(kLeapReach * footTravel(l) / stride, 0.06f, 0.5f);
}

// Puts a leg's end joint on `target` (model space): the first two segments by two-bone IK,
// their joint on the side it bends to at rest; a third (the foot of a leg that stands on
// its toes) keeps its direction, turned `tilt` about the body's side axis. A one-segment
// leg just points at the target. `parent` is the frame of the bone it hangs from.
void solveLeg(const SkeletonLimb& l, bool left, const Mat4& parent, Vec3 parentRest, Vec3 target, float tilt, float loose,
              engine::Pose& pose) {
    const std::array<int, kMaxLimbSegments>& bones = left ? l.left : l.right;
    std::array<Vec3, kMaxLimbSegments + 1> j = l.joint;
    if (left) {
        for (Vec3& p : j) p.x = -p.x;
    }
    const Mat4 body = rotationOf(parent);
    const Vec3 hip = transformPoint(parent, j[0] - parentRest);
    // (A sprawled leg's joint points where it was built to, out to the side.)
    const Vec3 poleRest = l.sprawl > 0.0f ? Vec3{left ? -l.pole.x : l.pole.x, l.pole.y, l.pole.z} : Vec3{0.0f, 0.0f, l.bend[0] >= 0.0f ? -1.0f : 1.0f};
    const Vec3 side{1.0f, 0.0f, 0.0f};
    const Vec3 d0 = normalize(j[1] - j[0]);
    if (l.segments == 1) {
        const Vec3 e0 = length(target - hip) > 1e-5f ? normalize(target - hip) : transformDir(body, d0);
        const Vec3 x0 = across(d0, side, {0.0f, 0.0f, 1.0f}), x1 = across(e0, transformDir(body, side), transformDir(body, x0));
        set(pose, bones[0], engine::eulerFromRotation(engine::transposedRotation(body) * between(x0, d0, x1, e0)));
        // One bone has no knee to take up the difference: the stub gives a little instead,
        // so its foot stays where it stepped while the body rolls over it.
        const float give = std::clamp(length(target - hip) / std::max(l.length[0], 1e-4f), 0.75f, 1.3f);
        scale(pose, bones[0], {give, give, give});
        return;
    }
    // Where the two-bone part has to end: the target, or the top of the foot segment.
    Vec3 end = target, e2;
    if (l.segments == 3) {
        const Vec3 d2 = normalize(j[3] - j[2]);
        const float c = std::cos(tilt), s = std::sin(tilt);
        e2 = normalize(lerp(Vec3{d2.x, d2.y * c - d2.z * s, d2.y * s + d2.z * c}, transformDir(body, d2), loose));
        end = target - e2 * l.length[2];
    }
    const float upper = l.length[0], lower = l.length[1];
    const Vec3 chordRest = normalize(j[2] - j[0]);
    const Vec3 kneeRest = across(chordRest, poleRest, {0.0f, 0.0f, -1.0f});
    const Vec3 planeRest = cross(chordRest, kneeRest);
    Vec3 chord = end - hip;
    // Short of its whole length the leg stops stretching, softly: pulled quite straight, its
    // knee would snap about with every little change in where the foot is.
    const float most = (upper + lower) * 0.992f, eases = (upper + lower) * 0.95f;
    float stretched = length(chord);
    if (stretched > eases) stretched = most - (most - eases) * std::exp(-(stretched - eases) / (most - eases));
    const float reach = std::max(stretched, std::fabs(upper - lower) + 1e-4f);
    chord = length(chord) > 1e-5f ? normalize(chord) : transformDir(body, chordRest);
    // The knee stays on the side of the leg it bends to at rest, however the leg swings in
    // its plane: a hinge. (Aiming it at a pole would flip a sharply folded leg, whose ankle
    // passes the height of its hip when the body crouches.)
    Vec3 plane = across(chord, transformDir(body, planeRest), transformDir(body, side));
    Vec3 knee = cross(plane, chord);
    const float a = (upper * upper - lower * lower + reach * reach) / (2.0f * reach);
    const float h = std::sqrt(std::max(upper * upper - a * a, 0.0f));
    // A folded leg whose foot is far behind (or ahead of) its hip would put its knee into
    // the ground: there the knee turns out to the side instead, about the line from hip to
    // foot, the nearer the ground it would come the farther (softly: it begins before it
    // must, and only a knee that points down has anything to gain).
    {
        const float size = upper + lower;
        const float clear = hip.y + chord.y * a + h * knee.y - 0.8f * l.thick[1];  // its height above where it may be
        const float soft = 0.12f * size;
        const float lift = soft * std::log1p(std::exp(std::min(-clear / soft, 30.0f)));  // how far it should come up
        const float turn = 0.5f * engine::kPi * ease(lift / (0.35f * size)) * ease(-knee.y / 0.3f);
        if (turn > 1e-5f) {
            const Vec3 out = plane * ((plane.x < 0.0f) == left ? 1.0f : -1.0f);
            knee = normalize(knee * std::cos(turn) + out * std::sin(turn));
            plane = cross(chord, knee);
        }
    }
    const Vec3 middle = hip + chord * a + knee * h;
    const Vec3 e0 = normalize(middle - hip), e1 = normalize(hip + chord * reach - middle);
    const Vec3 d1 = normalize(j[2] - j[1]);
    const Mat4 r0 = between(planeRest, d0, plane, e0);
    const Mat4 r1 = between(planeRest, d1, plane, e1);
    set(pose, bones[0], engine::eulerFromRotation(engine::transposedRotation(body) * r0));
    set(pose, bones[1], engine::eulerFromRotation(engine::transposedRotation(r0) * r1));
    if (l.segments == 3) {
        // The foot points where it was told to, its side as near the leg's as that allows
        // (the knee may have turned the leg out from under it).
        const Vec3 d2 = normalize(j[3] - j[2]);
        const Mat4 r2 = between(across(d2, planeRest, side), d2, across(e2, plane, transformDir(body, side)), e2);
        set(pose, bones[2], engine::eulerFromRotation(engine::transposedRotation(r1) * r2));
    }
}

}  // namespace

WindingLine windingLine(const CreatureShape& sh, const engine::Rig& rig, const CreatureMotion& m, float wind) {
    WindingLine line;
    const int n = sh.spineBones, tails = sh.tailBones;
    // The joints at rest, from the tail's tip to the skull (z only: the body lies along it).
    std::array<float, kMaxWindingJoints> rest{};
    int count = 0;
    if (tails > 0) {
        std::array<float, kMaxTailBones + 1> tail{};
        for (int i = 0; i < tails; ++i) tail[static_cast<std::size_t>(i)] = rig.restPivot(sh.tail[static_cast<std::size_t>(i)]).z;
        // (The last bone is about as long as the one before it, and ends inside the body's bounds.)
        const float last = tails > 1 ? tail[static_cast<std::size_t>(tails - 1)] - tail[static_cast<std::size_t>(tails - 2)]
                                     : std::max(sh.boundsMax.z - tail[0], 0.02f);
        tail[static_cast<std::size_t>(tails)] = tail[static_cast<std::size_t>(tails - 1)] + std::max(last, 0.01f);
        for (int i = tails; i >= 0; --i) rest[static_cast<std::size_t>(count++)] = tail[static_cast<std::size_t>(i)];
    }
    line.rump = count;
    for (int i = 0; i <= n; ++i) rest[static_cast<std::size_t>(count++)] = sh.joints[static_cast<std::size_t>(i)].z;
    line.count = count;
    // (Joints must run forward: a tail that curls back over the body is taken as it lies.)
    for (int i = 1; i < count; ++i) {
        rest[static_cast<std::size_t>(i)] = std::min(rest[static_cast<std::size_t>(i)], rest[static_cast<std::size_t>(i - 1)] - 1e-3f);
    }
    const float back = rest[0], front = rest[static_cast<std::size_t>(count - 1)];
    const float whole = std::max(back - front, 1e-3f);
    const float wave = std::max(m.stride > 0.0f ? m.stride : sh.move.wave, 0.25f * whole);
    // As wide as a tenth of the wave going along, deeper lying still (a lazy S); wary, and
    // gathering to strike, it draws its curves tighter (hurt, it coils); striking, it
    // straightens out of them.
    const float amount = engine::clamp(m.walkAmount, 0.0f, 1.0f);
    const float gather = m.windup > 0.001f ? ease(engine::clamp(m.windup, 0.0f, 1.0f)) : 0.0f;
    const float dart = m.strike > 0.001f ? std::sin(engine::clamp(m.strike, 0.0f, 1.0f) * engine::kPi) : 0.0f;
    const float tight = 1.0f + 0.2f * engine::clamp(m.alert, 0.0f, 1.0f) + 0.3f * gather;
    const float wide = wave * wind * (engine::lerp(kWindRest, kWindWidth, amount) * tight + 0.5f * kWindWidth * engine::clamp(m.hurt, 0.0f, 1.0f)) *
                       (1.0f - 0.9f * dart);
    // The path's bend: both ends lie toward the inside of the turn, no further than a
    // quarter turn of the whole body.
    const float bend = engine::clamp(m.bend, -1.0f, 1.0f) * (0.5f * engine::kPi / whole) * wind;
    const auto at = [&](float z) {
        // The head keeps nearer the line it goes along than the body behind it.
        const float along = (z - front) / whole;  // 0 at the skull .. 1 at the tail's tip
        const float share = kWindHead + (1.0f - kWindHead) * ease(engine::clamp(along / 0.3f, 0.0f, 1.0f));
        const float reach = std::min(std::fabs(z), whole);
        return wide * share * std::sin(m.walkPhase - engine::kTwoPi * z / wave) - 0.5f * bend * reach * reach;
    };
    // From the joint nearest the creature's own place (the model's origin), both ways.
    int middle = 0;
    for (int i = 1; i < count; ++i) {
        if (std::fabs(rest[static_cast<std::size_t>(i)]) < std::fabs(rest[static_cast<std::size_t>(middle)])) middle = i;
    }
    const auto put = [&](int i, float z) {
        line.z[static_cast<std::size_t>(i)] = z;
        line.x[static_cast<std::size_t>(i)] = at(z);
    };
    put(middle, rest[static_cast<std::size_t>(middle)]);
    const auto march = [&](int from, int to) {
        const float span = std::fabs(rest[static_cast<std::size_t>(to)] - rest[static_cast<std::size_t>(from)]);
        const float z0 = line.z[static_cast<std::size_t>(from)], x0 = line.x[static_cast<std::size_t>(from)];
        const float way = to > from ? -1.0f : 1.0f;
        float step = span;
        for (int k = 0; k < 4; ++k) {
            const float dx = at(z0 + way * step) - x0;
            step = span * step / std::max(std::sqrt(step * step + dx * dx), 1e-5f);
        }
        put(to, z0 + way * std::max(step, 0.2f * span));
    };
    for (int i = middle + 1; i < count; ++i) march(i - 1, i);
    for (int i = middle - 1; i >= 0; --i) march(i + 1, i);
    if (dart > 0.0f) {
        // Straightened, it is longer from end to end: the tail's tip stays where it lay
        // and all of that goes forward.
        CreatureMotion coiled = m;
        coiled.strike = 0.0f;
        const float slack = line.z[0] - windingLine(sh, rig, coiled, wind).z[0];
        for (int i = 0; i < count; ++i) line.z[static_cast<std::size_t>(i)] -= slack;
    }
    return line;
}

namespace {

// A winding body lying dead: along the line it wound in, turned over onto its side by `roll`,
// every stretch of it about itself, its raised front sunk to the ground. Adds `weight` of
// that pose's rotations to `pose` (the caller fades its own by as much) and returns where
// the root lies then, from its place at rest.
Vec3 lieWound(const CreatureShape& sh, const engine::Rig& rig, const WindingLine& line, float roll, float weight, engine::Pose& pose) {
    const int n = sh.spineBones, tails = sh.tailBones, rump = line.rump;
    const Vec3 side{1.0f, 0.0f, 0.0f}, up{0.0f, 1.0f, 0.0f};
    // The frame of a stretch that lay along `rest` and now lies along `dir`, rolled about itself.
    const auto turned = [&](Vec3 rest, Vec3 dir) {
        const Vec3 flat = across(dir, engine::cross(dir, up), side);
        const Vec3 over = flat * std::cos(roll) + engine::cross(flat, dir) * std::sin(roll);
        return between(across(rest, side, side), rest, over, dir);
    };
    const auto lies = [&](int k, float y) {
        return Vec3{line.x[static_cast<std::size_t>(k)], y, line.z[static_cast<std::size_t>(k)]};
    };
    const auto put = [&](int bone, const Mat4& parent, const Mat4& frame) {
        add(pose, bone, engine::eulerFromRotation(engine::transposedRotation(parent) * frame) * weight);
    };
    // The root: level, along the line at the rump.
    const int a = tails > 0 ? rump - 1 : rump, b = tails > 0 ? rump : rump + 1;
    const Vec3 lead = lies(b, 0.0f) - lies(a, 0.0f);
    const Vec3 ahead{0.0f, 0.0f, -1.0f};
    const Mat4 base = turned(ahead, engine::length(lead) > 1e-5f ? normalize(lead) : ahead);
    put(sh.rootBone, Mat4{}, base);
    // The spine: every joint as high as the body is wide there.
    Mat4 parent = base;
    for (int i = 0; i < n; ++i) {
        const auto j = static_cast<std::size_t>(i);
        const Vec3 rest = sh.joints[j + 1] - sh.joints[j];
        const Vec3 dir = lies(rump + i + 1, sh.girth[j + 1]) - lies(rump + i, sh.girth[j]);
        if (engine::length(rest) < 1e-5f || engine::length(dir) < 1e-5f) continue;
        const Mat4 frame = turned(normalize(rest), normalize(dir));
        put(sh.spine[j], parent, frame);
        parent = frame;
    }
    // The tail, as high as it lay.
    parent = base;
    for (int i = 0; i < tails; ++i) {
        const Vec3 from = rig.restPivot(sh.tail[static_cast<std::size_t>(i)]);
        const Vec3 to = i + 1 < tails ? rig.restPivot(sh.tail[static_cast<std::size_t>(i + 1)]) : from + Vec3{0.0f, 0.0f, 1.0f};
        const Vec3 rest = from - to;  // (toward the head, like the spine's)
        const Vec3 dir = lies(rump - 1 - i, from.y) - lies(rump - 2 - i, i + 1 < tails ? to.y : from.y);
        if (engine::length(rest) < 1e-5f || engine::length(dir) < 1e-5f) continue;
        const Mat4 frame = turned(normalize(rest), normalize(dir));
        put(sh.tail[static_cast<std::size_t>(i)], parent, frame);
        parent = frame;
    }
    return Vec3{line.x[static_cast<std::size_t>(rump)], sh.girth[0] - sh.bodyY, line.z[static_cast<std::size_t>(rump)] - sh.joints[0].z};
}

}  // namespace

CreatureMotion blendCreatureMotion(const CreatureMotion& from, const CreatureMotion& to, float t) {
    CreatureMotion m = to;
    m.walkPhase = engine::lerp(from.walkPhase, to.walkPhase, t);
    m.walkAmount = engine::lerp(from.walkAmount, to.walkAmount, t);
    m.run = engine::lerp(from.run, to.run, t);
    m.air = engine::lerp(from.air, to.air, t);
    m.time = to.time >= from.time ? engine::lerp(from.time, to.time, t) : to.time;  // no blend across a wrap
    m.graze = engine::lerp(from.graze, to.graze, t);
    m.alert = engine::lerp(from.alert, to.alert, t);
    m.lookYaw = engine::lerp(from.lookYaw, to.lookYaw, t);
    m.windup = engine::lerp(from.windup, to.windup, t);
    m.strike = engine::lerp(from.strike, to.strike, t);
    m.hurt = engine::lerp(from.hurt, to.hurt, t);
    m.dead = engine::lerp(from.dead, to.dead, t);
    m.swim = engine::lerp(from.swim, to.swim, t);
    m.stride = engine::lerp(from.stride, to.stride, t);
    m.bend = engine::lerp(from.bend, to.bend, t);
    m.roar = engine::lerp(from.roar, to.roar, t);
    return m;
}

void animateCreature(const CreatureShape& sh, const engine::Rig& rig, const CreatureMotion& m, engine::Pose& pose) {
    pose.reset(rig.size());
    const Locomotion& mv = sh.move;
    const float t = m.time, phase = m.walkPhase, amount = m.walkAmount, run = m.run;
    const float cycle = phase / engine::kTwoPi;
    const int root = sh.rootBone, head = sh.headBone;
    const int n = sh.spineBones;
    const bool legged = sh.legPairs > 0;
    const float pep = engine::clamp(m.pep, 0.6f, 1.6f);
    // How it goes, read from its body (locomotion.h): shares that blend.
    const float leap = mv.leaps();                       // leaving the ground with every cycle
    const float steps = legged ? 1.0f - mv.hop : 0.0f;   // stepping
    const float wind = legged ? 0.0f : mv.slither;       // winding along
    const float inch = legged ? 0.0f : mv.inch;          // gathering and reaching
    // A waddler that carries its head ahead of it pumps it with its steps, and pecks.
    const float bird = sh.legPairs == 1 ? mv.waddle * (1.0f - mv.upright) : 0.0f;
    const bool soft = !legged && mv.bounce > 0.5f;       // a blob: it takes things by squashing, and splats
    const float light = 1.0f - mv.heavy;
    const float windup = m.windup > 0.001f ? ease(m.windup) : 0.0f;
    const float strike = m.strike > 0.001f ? std::sin(engine::clamp(m.strike, 0.0f, 1.0f) * engine::kPi) : 0.0f;
    const float land = 1.0f - m.swim;
    const auto spine = [&](int i) { return i >= 0 && i < n ? sh.spine[static_cast<std::size_t>(i)] : -1; };
    const int neck = std::clamp(sh.neckFrom, 0, std::max(n - 1, 0));

    // What the cycle covers: the simulation's, or (a pose made by hand) what such a run takes.
    const float stride = std::max(m.stride > 0.0f ? m.stride : strideAt(mv, speedAt(mv, run)), 1e-3f);

    // Leg pairs front to back: who steps with whom follows from their order.
    std::array<int, kMaxLimbPairs> order{};
    int pairs = 0;
    for (int k = 0; k < sh.limbCount; ++k) {
        if (sh.limbs[static_cast<std::size_t>(k)].kind == LimbKind::Leg) order[static_cast<std::size_t>(pairs++)] = k;
    }
    engine::sortFew(order.begin(), order.begin() + pairs, [&](int a, int b) {
        return sh.limbs[static_cast<std::size_t>(a)].joint[0].z < sh.limbs[static_cast<std::size_t>(b)].joint[0].z;
    });
    // A heavy body keeps to its trot longer before it bounds.
    const float gallop = pairs == 2 ? ease(run) * (1.0f - 0.45f * mv.heavy) : 0.0f;
    // A gallop is front pair, flight, hind pair, flight. After the front feet have pushed
    // off the body is gathered: its back arched, the front legs folded back under it and
    // the hind ones swinging ahead past them. After the hind feet have, it is stretched
    // out: the back hollow, the front legs reaching ahead, the hind ones trailing. The
    // lighter the body, the more of both, and the higher it flies between.
    // (Legs out at its sides don't bound: such a body keeps to its scuttle.)
    const float bounding = gallop * steps * amount * land * (0.3f + 0.7f * light) * (1.0f - mv.sprawl);
    float flightAt = 0.0f, flightUp = 0.0f;  // the gathered flight's place in the cycle (radians); how high the body is now
    if (bounding > 0.0f) {
        const auto down = [&](int o) {
            return engine::clamp(footTravel(sh.limbs[static_cast<std::size_t>(order[static_cast<std::size_t>(o)])]) / stride, 0.06f, 0.65f);
        };
        // A flight lasts from a pair's last foot leaving the ground to the other pair's
        // first foot landing; the longer it lasts, the higher it goes. With a foot down the
        // body is where its legs hold it.
        const auto arc = [&](float from, float to) {
            const float span = to - from, at = fract(cycle - from);
            if (span <= 0.02f || at >= span) return 0.0f;
            const float up = std::sin(engine::kPi * at / span), k = std::min(1.0f, (span - 0.02f) / 0.25f);
            return up * up * k * k * (3.0f - 2.0f * k);
        };
        const float front = down(0), hind = down(1);
        flightAt = engine::kPi * (front + 0.5f - kGallopLead);
        flightUp = 0.34f * sh.legLength * pep * bounding * gallop *
                   (arc(front, 0.5f - kGallopLead) + arc(0.5f + hind, 1.0f - kGallopLead));
    }

    // --- the body: how it carries itself through its cycle ---
    const float s = std::sin(phase), c = std::cos(phase);
    // A leaper is on the ground for as long as its pushing legs reach under it at this
    // stride, and in the air for the rest of the cycle (a body without legs: half and
    // half). Its leap has a phase of its own: 0..pi through the air, pi..2 pi down,
    // landing at the cycle's half.
    float grounded = 0.5f;
    if (legged && leap > 0.0f) {
        grounded = 0.0f;
        for (int k = 0; k < sh.limbCount; ++k) {
            const SkeletonLimb& l = sh.limbs[static_cast<std::size_t>(k)];
            if (l.kind == LimbKind::Leg) grounded = std::max(grounded, leapShare(l, stride));
        }
    }
    const float landed = fract(cycle + 0.5f);
    const float leapPhase = landed < grounded ? engine::kPi * (1.0f + landed / grounded) : engine::kPi * (landed - grounded) / (1.0f - grounded);
    const float airborne = std::max(0.0f, std::sin(leapPhase)) * amount * leap;
    const float contact = std::max(0.0f, -std::sin(leapPhase)) * amount * leap;
    float squashY = 1.0f;
    if (leap > 0.0f) {
        // Up through the air; down, and gathering for the next, on the ground: the springier
        // its legs, the deeper it crouches before it goes, as far as the time it is down
        // for lets it (it sinks no faster than it came down).
        const float height = leapHeight(mv, run) * pep;
        pose.rootOffset.y += airborne * height;
        if (legged) {
            const float crouch = std::min((0.06f + 0.3f * mv.spring) * sh.legLength, 0.5f * sh.clearance);
            pose.rootOffset.y -= contact * std::min(crouch, height * grounded / (1.0f - grounded));
        }
        add(pose, root, {(legged ? 0.28f : -0.14f) * std::cos(leapPhase) * amount * leap, 0.0f, 0.0f});
        squashY += -0.26f * contact + 0.14f * airborne;
    }
    if (steps > 0.0f) {
        const float w = steps * amount * land;
        const float beat = std::fabs(s);  // two steps a cycle
        // It sinks a little into its stride and rises over each planted leg; at a run a
        // light body leaves the ground, a heavy one hardly.
        pose.rootOffset.y += (-kStrideSink * sh.legLength + beat * 0.02f * sh.height * (1.0f + 1.5f * run * light) * pep) * w;
        if (sh.legPairs == 1) {
            // On two legs the weight goes over each planted foot (the right one while the
            // cycle's first half runs): short legs under a wide body roll it there, a
            // waddle; an upright body leans into its stride instead.
            const float roll = 0.04f + 0.12f * mv.waddle + 0.04f * mv.heavy;
            add(pose, root, {(-0.05f - (0.01f + 0.1f * run) * (1.0f - mv.waddle)) * w, 0.0f, -roll * s * w});
            pose.rootOffset.x += (0.15f + 0.3f * std::max(mv.waddle, mv.heavy)) * sh.radius * 0.5f * s * w;
        } else {
            // More legs: a gallop rocks; a trot's shoulders and hips sway against each other.
            add(pose, root, {0.1f * std::sin(phase + 0.4f) * run * w * (0.4f + 0.6f * light), 0.05f * s * w * (1.0f - run), 0.0f});
            for (int i = 0; i < n; ++i) {
                add(pose, spine(i), {-0.06f * std::sin(phase + 0.9f) * run * w, -0.1f * s * w * (1.0f - run) / static_cast<float>(n), 0.0f});
            }
            if (bounding > 0.0f) {
                // The flights, and the back between them: the rump and the chest tip toward
                // each other (gathered) and away (stretched out), the neck keeping the head level.
                pose.rootOffset.y += flightUp;
                if (neck > 0) {
                    const float arch = 0.26f * bounding * std::cos(phase - flightAt);
                    const auto carried = static_cast<float>(n - neck + 1);
                    add(pose, root, {arch, 0.0f, 0.0f});
                    for (int i = 0; i < neck; ++i) add(pose, spine(i), {-2.0f * arch / static_cast<float>(neck), 0.0f, 0.0f});
                    for (int i = neck; i < n; ++i) add(pose, spine(i), {arch / carried, 0.0f, 0.0f});
                    add(pose, head, {arch / carried, 0.0f, 0.0f});
                }
            }
            // Weight: the hips roll over the planted hind foot and the shoulders the other
            // way over the front one, the head staying level.
            const float shift = (0.05f * mv.heavy + 0.11f * mv.waddle) * (1.0f - 0.6f * run) * s * w;
            if (neck > 0) {
                add(pose, root, {0.0f, 0.0f, shift});
                add(pose, spine(neck - 1), {0.0f, 0.0f, -2.0f * shift});
                add(pose, spine(neck), {0.0f, 0.0f, shift});
            }
            // Legs out at its sides: the hips turn one way and the shoulders the other with
            // every step, the spine bending between them and the neck straightening it out.
            // (The first spine bone leaves the rump with the hips' turn, the last one before
            // the shoulders arrives with theirs: the shoulders stay over the line it walks.)
            if (mv.sprawl > 0.0f && neck > 1) {
                const float bend = 0.34f * mv.sprawl * c * w;
                add(pose, root, {0.0f, -bend, 0.0f});
                for (int i = 1; i < neck; ++i) add(pose, spine(i), {0.0f, 2.0f * bend / static_cast<float>(neck - 1), 0.0f});
                for (int i = neck; i < n; ++i) add(pose, spine(i), {0.0f, -bend / static_cast<float>(n - neck), 0.0f});
            }
        }
    }
    float reachZ = 1.0f;  // an incher's stretch along itself
    std::array<float, kMaxTailBones> tailWind{};  // a winding body's tail: each bone's turn
    if (!legged) {
        // No legs. A long body winds along a track: a wave that lies still on the ground,
        // one to a cycle (the cycle covers `stride`, so that is the wave's length), which
        // every joint from the skull to the tail's tip follows. So the body goes where its
        // head went and nothing slides sideways; standing, it lies in the curve it stopped
        // in, deeper (a lazy S), drawn tighter when it is wary, and it strikes by
        // straightening out of it (windingLine). Turning, the track bends with the path
        // (`bend`). The joints are put on it one bone's length apart, from the one nearest
        // the creature's own place both ways.
        if (wind > 0.0f) {
            const WindingLine line = windingLine(sh, rig, m, wind);
            const int tails = sh.tailBones;
            // The turn of each stretch between two joints, rump to skull and rump to tail tip.
            const auto turnOf = [&](int a, int b) {  // (b ahead of a)
                const auto i = static_cast<std::size_t>(a), j = static_cast<std::size_t>(b);
                return std::atan2(-(line.x[j] - line.x[i]), -(line.z[j] - line.z[i]));
            };
            const int rump = line.rump;
            // The root carries both the spine and the tail: it turns with the stretch between their roots.
            const float lead = tails > 0 ? turnOf(rump - 1, rump) : turnOf(rump, rump + 1);
            add(pose, root, {0.0f, lead, 0.0f});
            pose.rootOffset.x += line.x[static_cast<std::size_t>(rump)];
            pose.rootOffset.z += line.z[static_cast<std::size_t>(rump)] - sh.joints[0].z;
            float turned = lead;
            for (int i = 0; i < n; ++i) {
                const float here = turnOf(rump + i, rump + i + 1);
                add(pose, spine(i), {0.0f, here - turned, 0.0f});
                turned = here;
            }
            // (The head looks a little straighter ahead than its neck lies.)
            add(pose, head, {0.0f, -0.35f * turned, 0.0f});
            turned = lead;
            for (int i = 0; i < tails; ++i) {
                const float here = turnOf(rump - 2 - i, rump - 1 - i);
                tailWind[static_cast<std::size_t>(i)] = here - turned;
                turned = here;
            }
        }
        // In between it inches: it gathers itself up and reaches out again.
        if (inch > 0.0f) {
            const float w = inch * amount;
            reachZ = 1.0f + 0.2f * s * w;
            for (int i = 0; i < n && n > 1; ++i) {
                add(pose, spine(i), {0.2f * std::sin(phase - engine::kTwoPi * static_cast<float>(i) / static_cast<float>(n)) * w, 0.0f, 0.0f});
            }
        }
    }
    pose.rootOffset.y += 0.012f * sh.height * std::sin(t * 2.7f) * m.swim;
    add(pose, root, {0.0f, 0.0f, 0.04f * std::sin(t * 1.9f) * m.swim});

    // --- the neck and the head: grazing, alert, looking ---
    const auto bones = static_cast<float>(n - neck + 1);  // the neck's, and the head
    const float peck = bird * std::pow(std::max(0.0f, std::sin(t * 5.5f)), 3.0f);
    const float down = sh.graze * m.graze * (1.0f - 0.3f * peck) / bones;
    const float chew = 0.05f * std::sin(t * 9.0f) * m.graze;
    const float look = engine::clamp(m.lookYaw, -1.0f, 1.0f) * (1.0f - m.graze);
    if (soft) {
        add(pose, root, {0.0f, 0.4f * look, 0.0f});
    } else {
        for (int i = neck; i < n; ++i) {
            add(pose, spine(i), {-down + (0.15f * m.alert - 0.1f * run * amount) / (bones - 1.0f), 0.3f * look / (bones - 1.0f), 0.0f});
        }
        add(pose, head, {-down + chew + (0.03f + 0.2f * bird) * std::sin(2.0f * phase) * amount + 0.02f * std::sin(t * 0.7f),
                         0.7f * look + 0.3f * bird * twitch(t, 0.8f, 0.5f), 0.0f});
    }

    // --- attacks and hits: gather back and low, lunge with the head up, recoil ---
    float lunge = 0.0f;  // how far the lunge carries the body, for the feet to follow some of it
    if (soft) {
        squashY += 0.04f * std::sin(t * 3.2f) * (1.0f - amount) + 0.08f * m.alert - 0.32f * windup + 0.28f * strike - 0.3f * m.hurt;
        pose.rootOffset += Vec3{0.0f, 0.0f, 0.1f * sh.length} * windup + Vec3{0.0f, 0.45f * sh.height, -0.5f * sh.length} * strike;
    } else {
        // (A winding body doesn't tip as a whole: its tail would leave the ground.)
        const float whole = 1.0f - wind;
        lunge = (0.1f * windup - 0.22f * strike + 0.08f * m.hurt) * sh.length * (0.5f + 0.5f * whole);
        pose.rootOffset += Vec3{0.0f, (-0.05f * windup + 0.04f * strike) * sh.height * whole, lunge};
        add(pose, root, Vec3{0.12f * windup - 0.15f * strike + 0.2f * m.hurt, 0.0f, 0.0f} * whole);
        add(pose, spine(neck), Vec3{-0.35f * windup + 0.3f * strike, 0.0f, 0.0f} * whole);
        add(pose, head, {0.25f * strike * whole + 0.25f * m.hurt * (1.0f - 0.6f * wind), 0.0f, 0.0f});
        if (wind > 0.0f && n > 1) {
            // It rears its front up instead, the head held level over it: a little when it
            // is wary, high to strike; then it darts out flat.
            const float rear = wind * std::max({windup, 0.45f * m.alert, 0.5f * m.hurt}) * (1.0f - strike) * (1.0f - m.swim);
            const int front = std::max(1, (n + 1) / 3);
            const float each = 1.15f * rear / static_cast<float>(front);
            for (int i = n - front; i < n; ++i) add(pose, spine(i), {each, 0.0f, 0.0f});
            add(pose, head, {-0.85f * each * static_cast<float>(front), 0.0f, 0.0f});
        }
    }

    // --- a roar: the chest out, the neck and the head up and forward; and the jaw, which
    // also opens to bite (wide as it gathers and lunges, shut on the blow) and to cry out ---
    const float roar = m.roar > 0.001f ? ease(m.roar) : 0.0f;
    if (roar > 0.0f && !soft) {
        const float whole = 1.0f - wind;
        add(pose, root, Vec3{0.1f * roar, 0.0f, 0.0f} * whole);
        pose.rootOffset += Vec3{0.0f, 0.02f * sh.height * roar * whole, -0.03f * sh.length * roar};
        // The neck rears up and the head comes down on it again, so the muzzle ends kRoarAim
        // above level wherever it points at rest: forward and a little up, the face showing
        // over the open jaws to whoever it roars at.
        constexpr float kRoarNeck = 0.4f;
        const float rest = std::atan2(sh.forward.y, -sh.forward.z);
        const float need = engine::clamp(kRoarAim - rest, -0.7f, 0.9f) - 0.1f * whole;
        for (int i = neck; i < n; ++i) add(pose, spine(i), {kRoarNeck * roar / (bones - 1.0f), 0.0f, 0.0f});
        // (It shakes with it.)
        add(pose, head, {(need - (n > neck ? kRoarNeck : 0.0f) + 0.02f * std::sin(t * 31.0f)) * roar, 0.03f * std::sin(t * 23.0f) * roar, 0.0f});
    }
    if (sh.jawBone >= 0) {
        const float bite = m.strike > 0.001f ? engine::clamp(1.0f - m.strike / 0.5f, 0.0f, 1.0f) : 0.0f;
        const float gape = engine::clamp(std::max({roar * (0.92f + 0.08f * std::sin(t * 27.0f)), 0.7f * windup * (m.strike > 0.001f ? 0.0f : 1.0f), 0.85f * bite,
                                                   0.45f * m.hurt * (1.0f - std::min(m.dead, 1.0f))}),
                                         0.0f, 1.0f);
        add(pose, sh.jawBone, {-kJawGape * sh.jawOpen * gape, 0.0f, 0.0f});
    }

    // --- squash and stretch: the first spine bone carries the whole body ---
    bool legsOnRoot = true;
    for (int k = 0; k < sh.limbCount; ++k) legsOnRoot = legsOnRoot && sh.limbs[static_cast<std::size_t>(k)].at == 0;
    const float splat = soft && m.dead > 0.001f ? ease(m.dead) : 0.0f;
    if (!legged || (leap > 0.0f && legsOnRoot)) {
        if (legged) squashY = 1.0f + 0.5f * (squashY - 1.0f) + 0.025f * std::sin(t * 2.6f) * std::min(1.0f, 4.0f * leap);
        squashY = engine::lerp(squashY, 0.14f, splat);
        Vec3 sc = squash(squashY);
        sc.x += 0.25f * splat, sc.z += 0.25f * splat;
        sc = {sc.x / std::sqrt(reachZ), sc.y / std::sqrt(reachZ), sc.z * reachZ};
        scale(pose, spine(0), sc);
        if (!legged) {
            // Scaled about the rump: keep its underside on the ground and its middle in place.
            const Vec3 middle = (sh.joints[static_cast<std::size_t>(n)] - sh.joints[0]) * 0.5f;
            pose.rootOffset += Vec3{0.0f, -sh.bodyY * (1.0f - sc.y), -middle.z * (sc.z - 1.0f)};
        }
    }

    // --- the tail: a lazy wag, raised when running or alert; a bird's quick waggle; a winding
    // body's carries its wave on; an upright strider's swings against its steps ---
    const float wagging = std::max(0.0f, 1.0f - bird - wind);
    for (int i = 0; i < sh.tailBones; ++i) {
        const auto k = static_cast<float>(i);
        const int bone = sh.tail[static_cast<std::size_t>(i)];
        const float share = 1.0f / std::sqrt(static_cast<float>(sh.tailBones));
        Vec3 turn{};
        if (bird > 0.0f) {
            turn += Vec3{i == 0 ? 0.05f * std::sin(t * 1.7f) : 0.0f, 0.2f * std::sin(t * 4.0f - 0.8f * k) * (0.4f + amount), 0.0f} * bird;
        }
        if (wind > 0.0f) {
            // (Lying still, the tail's end stirs.)
            const float stir = 0.07f * std::sin(t * 1.4f - 0.7f * k) * (k + 1.0f) / static_cast<float>(sh.tailBones) * (1.0f - amount);
            turn += Vec3{0.0f, tailWind[static_cast<std::size_t>(i)] + stir * wind, 0.0f};
        }
        if (wagging > 0.0f) {
            const float wag = 0.32f * std::sin(t * 2.6f - 0.9f * k) * (0.6f + 0.4f * amount) * share + (i == 0 ? 0.5f * twitch(t, 0.9f, 1.0f) : 0.0f);
            const float raise = i == 0 ? -0.35f * run - 0.25f * m.alert + 0.04f * std::sin(t * 1.3f) : -0.1f * run * share;
            turn += Vec3{raise + 0.12f * std::sin(2.0f * phase - 0.8f * k) * amount * share, wag, 0.0f} * wagging;
        }
        turn.y += 0.3f * mv.upright * s * amount * steps * share;
        add(pose, bone, turn);
    }

    // --- ears: flicks, pricked when alert, pinned back when running or hurt ---
    const float back = 0.35f * run + 0.6f * m.hurt + 0.4f * windup - 0.2f * m.alert + 0.25f * airborne;
    add(pose, sh.earR, {back, 0.0f, -0.25f * twitch(t, 1.3f, 0.0f) + 0.04f * std::sin(t * 2.1f)});
    add(pose, sh.earL, engine::mirrorRotation({back, 0.0f, -0.25f * twitch(t, 1.1f, 2.0f) + 0.04f * std::sin(t * 2.3f)}));

    // --- wings and arms ---
    // Big wings on a light body beat with every leap and at a run.
    const float flap = engine::clamp(run * amount + m.air + m.hurt + mv.flutter * std::max(airborne, 0.5f * run * amount), 0.0f, 1.0f);
    for (int k = 0; k < sh.limbCount; ++k) {
        const SkeletonLimb& l = sh.limbs[static_cast<std::size_t>(k)];
        if (l.kind == LimbKind::Wing) {
            // Folded along the body; they shiver open now and then, half open when it's alert
            // or gathering to strike, and open wide and beat when it runs or is thrown.
            const float shiver = twitch(t, 0.55f, 1.7f + static_cast<float>(k));
            if (l.membrane) {
                // A dragon's: it lies folded on the flank like a screen, opens wide to warn
                // (alert, gathering to strike) and holds there, and beats slow and deep when
                // it runs or is thrown. batWingPose unfolds the arm and opens the fan of the
                // hand and the sail between hand, arm and flank with it.
                const float show = std::max({0.9f * m.alert, windup, 0.8f * strike, roar});
                // (Carried wings stand raised over the back instead of lying folded: batWingPose.)
                const float carried = l.carry * (1.0f - engine::clamp(m.dead, 0.0f, 1.0f));
                const float open = engine::clamp(std::max({flap, show, 0.22f * shiver * (1.0f - carried)}), 0.0f, 1.0f);
                const float beating = engine::clamp(std::max(flap, 0.2f * show), 0.0f, 1.0f);
                const float rate = 9.0f * (1.0f - 0.35f * mv.heavy);
                const float beat = std::sin(t * rate + 0.6f * static_cast<float>(k));
                const BatWingPose wing = batWingPose(l, ease(open), carried);
                const int hand = l.segments - 1;
                for (int i = 0; i < l.segments; ++i) {
                    Vec3 turn = wing.turn[static_cast<std::size_t>(i)];
                    if (i == 0) turn.z += kWingBeat * beat * beating - 0.3f * strike;
                    // The hand trails the beat, rolling about its leading finger (under the
                    // wing's scale, which would take most of a plain roll out again).
                    if (i == hand && i > 0) turn.z += std::atan(wing.scale.y * std::tan(0.14f * std::sin(t * rate - 0.9f) * beating));
                    addPair(pose, l.right[static_cast<std::size_t>(i)], l.left[static_cast<std::size_t>(i)], turn);
                }
                scale(pose, l.right[0], wing.scale);
                scale(pose, l.left[0], wing.scale);
                if (hand > 0) {
                    scale(pose, l.right[static_cast<std::size_t>(hand)], wing.hand);
                    scale(pose, l.left[static_cast<std::size_t>(hand)], wing.hand);
                }
                continue;
            }
            const float open = engine::clamp(std::max({flap, 0.6f * shiver + 0.3f * m.alert + 0.5f * windup, 0.8f * roar}), 0.0f, 1.0f);
            const float beat = std::sin(t * engine::lerp(17.0f, 26.0f, bird));
            addPair(pose, l.right[0], l.left[0], {0.0f, 0.95f * open, open * (0.25f + 0.45f * beat)});
            if (l.segments > 1) addPair(pose, l.right[1], l.left[1], {0.0f, -0.35f * open, 0.0f});
        } else if (l.kind == LimbKind::Arm) {
            // Arms swing against the legs and come up to strike.
            const float swing = (0.5f + 0.3f * mv.upright) * s * amount * steps;
            const float tuck = 0.5f * contact - 0.4f * airborne;
            add(pose, l.right[0], {swing + tuck + 0.5f * windup + 0.9f * strike, 0.0f, 0.0f});
            add(pose, l.left[0], {-swing + tuck + 0.5f * windup + 0.9f * strike, 0.0f, 0.0f});
            if (l.segments > 1) addPair(pose, l.right[1], l.left[1], {0.25f * amount + 0.4f * windup, 0.0f, 0.0f});
        }
    }

    // --- death: it falls onto its side (the soft ones splat instead) ---
    float fall = 0.0f;
    if (m.dead > 0.001f && !soft) {
        const float d = engine::clamp(m.dead, 0.0f, 1.0f);
        fall = std::min(ease(d) + 0.08f * std::sin(d * engine::kPi * 2.0f) * d, 1.05f);  // it bounces a little at the end
        const float lain = std::min(fall, 1.0f);
        for (Vec3& r : pose.rotation) r = r * (1.0f - lain);
        for (Vec3& sc : pose.scale) sc = lerp(sc, Vec3{1.0f, 1.0f, 1.0f}, lain);
        if (wind > 0.5f) {
            // A winding body stays in the curve it lay in and turns over where it is.
            const Vec3 lying = lieWound(sh, rig, windingLine(sh, rig, m, wind), m.deadSide * 1.45f * fall, lain, pose);
            pose.rootOffset = pose.rootOffset * (1.0f - lain) + lying * lain;
        } else {
            pose.rootOffset = pose.rootOffset * (1.0f - lain) + Vec3{0.0f, -sh.lieDrop * fall, 0.0f};
            add(pose, root, {0.0f, 0.0f, m.deadSide * 1.45f * fall});
            add(pose, spine(neck), {-0.15f * fall, 0.0f, 0.0f});
        }
        addPair(pose, sh.earR, sh.earL, {0.5f * fall, 0.0f, -0.3f * fall});
    }

    // --- legs: every foot goes where its step puts it, and the leg reaches for it ---
    if (!legged) return;
    std::array<Mat4, kMaxCreatureBones> frames;
    if (rig.size() > frames.size()) return;
    engine::boneTransforms(rig, pose, std::span<Mat4>(frames.data(), rig.size()));
    // Feet either step or push off together: a body between the two ways of going takes
    // the one it has more of (blending the two would plant no foot anywhere), so the
    // change from one to the other is quick, though never a switch.
    const float pushing = engine::clamp((mv.hop - 0.35f) / 0.3f, 0.0f, 1.0f);
    const float together = pushing * pushing * (3.0f - 2.0f * pushing);
    const float loose = engine::clamp(std::max({std::min(fall, 1.0f), 0.85f * m.air, m.swim}), 0.0f, 1.0f);
    for (int o = 0; o < pairs; ++o) {
        const SkeletonLimb& l = sh.limbs[static_cast<std::size_t>(order[static_cast<std::size_t>(o)])];
        const Mat4& parent = frames[static_cast<std::size_t>(l.parent)];
        const Vec3 parentRest = rig.restPivot(l.parent);
        const float hipHeight = std::max(l.joint[0].y, 0.02f);
        // A planted foot moves back under the body exactly as fast as the body goes, for as
        // long as its leg reaches: that is the share of the cycle it stays down. What the
        // body covers beyond it, it covers with that foot in the air.
        const float travel = footTravel(l);
        const float plantedStep = engine::clamp(travel / stride, 0.06f, 0.65f);
        const float plantedLeap = leapShare(l, stride);
        for (int side = 0; side < 2; ++side) {
            const bool left = side == 1;
            Vec3 foot = l.joint[static_cast<std::size_t>(l.segments)];
            if (left) foot.x = -foot.x;
            // In the air, afloat or dead it hangs as the body carries it (paddling in the water).
            Vec3 hanging = transformPoint(parent, foot - parentRest);
            hanging.z += 0.3f * hipHeight * std::sin(t * 6.0f + (left ? engine::kPi : 0.0f)) * m.swim;
            Vec3 target = foot;
            float tilt = 0.0f;
            if (together < 1.0f) {
                // When this foot steps: two legs alternate; four trot in diagonal pairs and
                // gallop front pair then hind pair; six go in tripods.
                float when = 0.0f;
                if (pairs == 2) {
                    const float trot = (o == 0) == left ? 0.5f : 0.0f;
                    const float bound = (o == 0 ? 0.0f : 0.5f) + (left ? kGallopLead : 0.0f);
                    when = engine::lerp(trot == 0.0f && bound > 0.5f ? 1.0f : trot, bound, gallop);
                } else {
                    when = (o % 2 == 1 ? 0.5f : 0.0f) + (left ? 0.5f : 0.0f);
                }
                const float at = fract(cycle + when);
                const Step step = stepAt(at, plantedStep);
                float lift = step.lift * (0.18f + 0.14f * run + 0.2f * bounding) * (1.0f - 0.35f * mv.heavy) * hipHeight * amount;
                float reach = 0.0f;
                if (bounding > 0.0f && at > plantedStep) {
                    // Bounding, a foot in the air does more than come forward: it trails on
                    // behind where it pushed off, then reaches out ahead of where it will
                    // land and comes back to meet the ground; and it flies with the body.
                    const float w = (at - plantedStep) / (1.0f - plantedStep);
                    const float trail = std::sin(engine::kPi * std::min(2.0f * w, 1.0f)), ahead = std::sin(engine::kPi * std::max(2.0f * w - 1.0f, 0.0f));
                    reach = travel * bounding * ((o == 0 ? 0.35f : 0.55f) * trail * trail - (o == 0 ? 0.55f : 0.35f) * ahead * ahead);
                    lift += flightUp * ease(std::min(1.0f, 3.0f * step.lift));
                }
                target = foot + Vec3{0.0f, lift, step.z * plantedStep * stride * amount + reach + 0.6f * lunge};
                tilt = -0.5f * step.z - 0.45f * step.lift;
            }
            if (together > 0.0f) {
                // Leapers come down on every foot at once and push off, the front pair a
                // moment ahead (it only catches the landing): each foot is planted for as long
                // as its own leg reaches. Off the ground the feet are carried: they trail a
                // little behind, then come forward for the landing.
                const float ahead = pairs > 1 && o == 0 ? std::min(0.08f, 0.75f * plantedLeap) : 0.0f;
                const Step step = stepAt(fract(cycle + 0.5f + ahead), plantedLeap);
                const float reach = plantedLeap * stride * amount;
                Vec3 leaping = foot + Vec3{0.0f, step.lift * 0.2f * hipHeight * amount, step.z * reach + 0.6f * lunge};
                const float carried = 0.85f * ease(std::min(1.0f, 1.3f * step.lift * amount * leap));
                leaping = lerp(leaping, hanging + Vec3{0.0f, 0.0f, 0.6f * step.z * reach}, carried);
                target = lerp(target, leaping, together);
                // (Down, the foot lies as it stands: it has no time to roll from heel to toe.)
                tilt = engine::lerp(tilt, -(0.45f + 0.5f * step.z) * step.lift, together);
            }
            target = lerp(target, hanging, loose);
            solveLeg(l, left, parent, parentRest, target, tilt * amount * (1.0f - loose), loose, pose);
        }
        if (fall > 0.0f) addPair(pose, l.right[0], l.left[0], {(o == 0 ? 0.25f : -0.25f) * fall, 0.0f, 0.2f * fall});
    }
}

engine::Mat4 creatureWorld(Vec3 position, float yaw, float scale) {
    return engine::translation(position) * engine::rotationY(yaw) * engine::scaling({scale, scale, scale});
}

float creatureInkBack(const CreatureShape& shape, float scale) {
    float thin = shape.girth[0];
    for (int i = 1; i <= shape.spineBones; ++i) thin = std::min(thin, shape.girth[static_cast<std::size_t>(i)]);
    return std::min(kCreatureInkBack, kInkBackLow * (shape.clearance + kInkBackEdge * thin) * scale);
}

CreatureShadow creatureShadow(const CreatureShape& shape) {
    const float round = std::max(shape.radius, 0.3f * shape.length) * 1.1f;
    const float across = std::max(-shape.boundsMin.x, shape.boundsMax.x), along = 0.5f * (shape.boundsMax.z - shape.boundsMin.z);
    CreatureShadow s;
    s.halfLength = std::max(round, 0.82f * along);
    s.halfWidth = std::clamp(0.9f * across, 0.55f * round, round);
    // (A winding body is all length: its shadow is as wide as it winds.)
    if (shape.legPairs == 0 && shape.move.slither > 0.5f) s.halfWidth = std::min(s.halfWidth, 1.2f * across + 0.5f * kWindRest * shape.move.wave);
    // (A body about as long as it is wide keeps its disc where it was.)
    s.center = s.halfLength > round ? 0.5f * (shape.boundsMin.z + shape.boundsMax.z) : 0.0f;
    return s;
}

int creatureShadows(const CreatureShape& shape, const engine::Rig& rig, const CreatureMotion& motion,
                    std::array<CreatureShadow, kMaxCreatureShadows>& out) {
    out[0] = creatureShadow(shape);
    if (shape.legPairs > 0 || shape.move.slither <= 0.5f) return 1;
    const WindingLine line = windingLine(shape, rig, motion, shape.move.slither);
    const int last = line.count - 1;
    if (last < 1) return 1;
    const auto at = [&](int i) { return Vec3{line.x[static_cast<std::size_t>(i)], 0.0f, line.z[static_cast<std::size_t>(i)]}; };
    // How far to each side of the straight line from joint a to joint b the body winds between them.
    struct Winding {
        float chord = 0.0f, left = 0.0f, right = 0.0f;
    };
    const auto winding = [&](int a, int b) {
        Winding w;
        const Vec3 d = at(b) - at(a);
        w.chord = length(d);
        if (w.chord < 1e-4f) return w;
        for (int i = a + 1; i < b; ++i) {
            const Vec3 p = at(i) - at(a);
            const float off = (p.x * d.z - p.z * d.x) / w.chord;
            w.left = std::min(w.left, off), w.right = std::max(w.right, off);
        }
        return w;
    };
    // The body's half width at a joint of the line: the tail thins to its tip.
    const auto girth = [&](int i) {
        if (i >= line.rump) return shape.girth[static_cast<std::size_t>(std::min(i - line.rump, shape.spineBones))];
        return shape.girth[0] * engine::lerp(0.35f, 1.0f, static_cast<float>(i) / static_cast<float>(std::max(line.rump, 1)));
    };
    // The more it winds, the more pieces: each lies under its own stretch of the body, from
    // joint to joint, so the shadow follows the bends and not the ground they go round.
    const Winding whole = winding(0, last);
    if (whole.chord < 1e-4f) return 1;
    const int pieces = std::clamp(1 + static_cast<int>(std::lround(7.0f * (whole.right - whole.left) / whole.chord)), 1, std::min(kMaxCreatureShadows, last));
    int count = 0;
    for (int k = 0; k < pieces; ++k) {
        const int a = k * last / pieces, b = (k + 1) * last / pieces;
        const Winding w = winding(a, b);
        if (b <= a || w.chord < 1e-4f) continue;
        float thick = 0.0f;
        for (int i = a; i <= b; ++i) thick += girth(i);
        thick /= static_cast<float>(b - a + 1);
        const Vec3 d = (at(b) - at(a)) * (1.0f / w.chord);
        const float middle = 0.5f * (w.left + w.right);
        // (An ellipse ends in a point: each reaches into its neighbor, and a little past the
        // body's own ends: the tail's tip, and the skull, whose head looks its own way.)
        const float before = a == 0 ? 0.6f * girth(0) : 0.15f * w.chord, after = b == last ? 0.6f * girth(last) : 0.15f * w.chord;
        const Vec3 center = (at(a) + at(b)) * 0.5f + Vec3{d.z, 0.0f, -d.x} * middle + d * (0.5f * (after - before));
        CreatureShadow& s = out[static_cast<std::size_t>(count++)];
        s.halfLength = 0.5f * (w.chord + before + after);
        s.halfWidth = 1.25f * thick + 0.35f * (w.right - w.left);
        s.center = center.z, s.aside = center.x;
        s.turn = std::atan2(-d.x, -d.z);
    }
    if (count == 0) out[0] = creatureShadow(shape);
    return std::max(count, 1);
}

}  // namespace rpg
