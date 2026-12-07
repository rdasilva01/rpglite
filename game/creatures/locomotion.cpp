#include "game/creatures/locomotion.h"

#include <algorithm>
#include <cmath>

#include "engine/math/scalar.h"
#include "game/player/player.h"

namespace rpg {
namespace {

using engine::Vec3;

constexpr float kGravity = 9.8f;

float smooth(float lo, float hi, float v) {
    const float t = engine::clamp((v - lo) / (hi - lo), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// A leg's measures: its hip above the ground, and its spring: how far it is folded at rest
// (its standing length against its length stretched out), more for a stout one.
struct LegRead {
    float hip = 0.0f, spring = 0.0f, travel = 0.0f;
    float z = 0.0f;  // where its hip is along the body
};
LegRead readLeg(const SkeletonLimb& l) {
    LegRead r;
    float full = 0.0f;
    for (int i = 0; i < l.segments; ++i) full += l.length[static_cast<std::size_t>(i)];
    const float standing = length(l.joint[static_cast<std::size_t>(l.segments)] - l.joint[0]);
    // (On a body with a leg bent outward: as it would stand without that, Skeleton's `fold`.)
    const float fold = l.fold >= 0.0f ? l.fold : (full > 1e-5f ? engine::clamp(1.0f - standing / full, 0.0f, 1.0f) : 0.0f);
    const float stout = full > 1e-5f ? 0.5f * (l.thick[0] + l.thick[1]) / full : 0.2f;
    r.hip = std::max(l.joint[0].y, 0.02f);
    r.spring = fold * engine::clamp(std::sqrt(stout / 0.2f), 0.7f, 1.3f);
    r.travel = footTravel(l);
    r.z = l.joint[0].z;
    return r;
}

// The pace of a walk in units of sqrt(g * leg) (the square root of the Froude number).
float paceOf(const Locomotion& m, float speed, float scale) {
    const float reach = m.legs > 0 ? m.leg : 0.35f * m.length;
    return std::max(speed, 0.0f) / std::sqrt(kGravity * std::max(reach * scale, 0.02f));
}
constexpr float kWalkPace = 0.6f, kRunPace = 1.7f;  // where a run starts, and where it is flat out

}  // namespace

std::string_view mannerName(Manner manner) {
    switch (manner) {
        case Manner::Walk: return "walk";
        case Manner::Stride: return "stride";
        case Manner::Waddle: return "waddle";
        case Manner::Hop: return "hop";
        case Manner::Scuttle: return "scuttle";
        case Manner::Bounce: return "bounce";
        case Manner::Slither: return "slither";
        case Manner::Inch: return "inch";
    }
    return "walk";
}

float footTravel(const SkeletonLimb& l) {
    // A foot goes no farther on the ground than its leg reaches with the hip where it walks
    // (kStrideSink lower than it stands: a body sinks into its stride). A leg that stands
    // folded has more to give, but only unfolds halfway; the foot of one that stands on its
    // toes counts half.
    float full = 0.0f;
    for (int i = 0; i < l.segments; ++i) full += l.length[static_cast<std::size_t>(i)] * (i == 2 ? 0.5f : 1.0f);
    const float standing = length(l.joint[static_cast<std::size_t>(l.segments)] - l.joint[0]);
    const float hip = std::max(l.joint[0].y, 0.02f);
    const float down = std::max((1.0f - kStrideSink) * hip - l.sole, 0.0f);  // hip to ankle, straight down
    const float working = std::max(0.5f * (std::min(standing, full) + full), hip - l.sole);
    return 1.8f * std::sqrt(std::max(working * working - down * down, 0.0f));
}

Locomotion locomotionOf(const Skeleton& sk) {
    Locomotion m;
    const SkinChain& body = sk.chains[0];
    const int spine = sk.spineBones;
    const auto section = [&](int joint, float* w, float* h) {
        if (joint >= spine || joint >= static_cast<int>(body.joints.size())) {
            *w = sk.skullWidth, *h = sk.skullHeight;
        } else {
            *w = body.joints[static_cast<std::size_t>(joint)].w, *h = body.joints[static_cast<std::size_t>(joint)].h;
        }
    };
    const auto jointAt = [&](int i) { return sk.joints[static_cast<std::size_t>(std::clamp(i, 0, static_cast<int>(sk.joints.size()) - 1))]; };

    // The legs, front to back.
    LegRead front, hind;
    float wings = 0.0f;
    int trunkEnd = 0;  // the foremost spine joint a leg or an arm hangs from
    float side = 0.0f, set = -1.0f;  // how far out and how high on the body the legs' roots sit, at most
    for (const SkeletonLimb& l : sk.limbs) {
        if (l.kind == LimbKind::Wing) {
            float reach = 0.0f;
            for (int i = 0; i < l.segments; ++i) reach += l.length[static_cast<std::size_t>(i)];
            wings = std::max(wings, reach);
            continue;
        }
        trunkEnd = std::max(trunkEnd, std::min(l.at, spine));
        if (l.kind != LimbKind::Leg) continue;
        const LegRead r = readLeg(l);
        if (m.legs == 0 || r.z < front.z) front = r;
        if (m.legs == 0 || r.z > hind.z) hind = r;
        m.leg = m.legs == 0 ? r.hip : std::min(m.leg, r.hip);
        m.travel = m.legs == 0 ? r.travel : std::min(m.travel, r.travel);
        m.push = std::max(m.push, r.travel);
        float w = 0.1f, h = 0.1f;
        section(l.at, &w, &h);
        side = std::max(side, l.joint[0].x / std::max(w, 1e-4f));
        set = std::max(set, (l.joint[0].y - jointAt(l.at).y) / std::max(h, 1e-4f));
        ++m.legs;
    }
    if (m.legs == 0) trunkEnd = spine;  // all of it is trunk

    // The trunk: how wide and deep it is, how long, how it is pitched.
    float wide = 0.0f, deep = 0.0f, trunk = 0.0f, whole = 0.0f;
    for (int i = 0; i <= spine; ++i) {
        float w = 0.1f, h = 0.1f;
        section(i, &w, &h);
        if (i <= trunkEnd) wide = std::max(wide, w), deep = std::max(deep, h);
        if (i < spine) {
            const float bone = length(jointAt(i + 1) - jointAt(i));
            whole += bone;
            if (i < trunkEnd) trunk += bone;
        }
    }
    const float bulk = std::sqrt(std::max(wide * deep, 1e-6f));
    float tail = 0.0f;
    for (std::size_t i = 0; i + 1 < sk.tailJoints.size(); ++i) tail += length(sk.tailJoints[i + 1] - sk.tailJoints[i]);
    if (!sk.tailJoints.empty()) tail += length(sk.tailJoints[0] - jointAt(0));
    float rumpW = 0.1f, rumpH = 0.1f;
    section(0, &rumpW, &rumpH);
    m.length = whole + std::min(rumpW, rumpH) + sk.skullLength;

    if (m.legs > 0) {
        // Spring: the hind legs' against the front ones' (one pair: its own).
        m.spring = hind.spring;
        m.hop = m.legs == 1 ? smooth(0.28f, 0.42f, hind.spring) : smooth(0.2f, 0.34f, hind.spring - front.spring);
        // Weight: the trunk's girth against the legs under it, and how big it is at all.
        m.heavy = smooth(0.45f, 0.95f, bulk / m.leg) * (0.35f + 0.65f * smooth(0.15f, 0.3f, bulk));
        // Short legs under a wide body: on one pair it rolls from foot to foot; more pairs hold it steadier.
        const float under = m.leg / std::max(2.0f * wide, 1e-4f);
        m.waddle = (1.0f - smooth(0.4f, 0.95f, under)) * (m.legs == 1 ? 1.0f : (m.legs == 2 ? 0.4f : 0.15f)) * (1.0f - m.hop);
        // Posture: an upright trunk over one pair.
        const Vec3 along = jointAt(std::max(trunkEnd, 1)) - jointAt(0);
        const float pitch = std::atan2(along.y, -along.z);
        m.upright = m.legs == 1 ? smooth(0.7f, 1.15f, pitch) : 0.0f;
        // Splay: legs rooted out at the body's sides, not under it, along a spine longer than they are
        // (a stubby lizard's trunk is about twice its hip's height).
        m.sprawl = m.legs >= 2 ? smooth(0.75f, 1.0f, side) * smooth(-0.3f, 0.3f, set) * smooth(1.0f, 2.0f, trunk / m.leg) : 0.0f;
        m.scuttle = m.legs >= 3 ? 1.0f : 0.0f;
        m.hopHeight = (0.18f + 0.55f * m.spring) * (jointAt(0).y + deep);
        m.pace = std::sqrt(m.leg) * (1.0f - 0.2f * m.heavy) * (1.0f + 0.3f * m.hop * m.spring);
    } else {
        // How long it is for its girth, and whether it has the bones to wind with.
        const float all = whole + tail + std::min(rumpW, rumpH) + sk.skullLength;
        const float lank = all / std::max(2.0f * bulk, 1e-4f);
        const int bones = spine + sk.tailBones;
        m.length = all;
        m.bounce = 1.0f - smooth(1.5f, 2.6f, lank);
        m.slither = smooth(3.2f, 5.0f, lank) * (bones >= 3 ? 1.0f : (bones == 2 ? 0.5f : 0.0f));
        m.inch = std::max(0.0f, 1.0f - m.bounce - m.slither);
        m.heavy = 0.35f * smooth(0.15f, 0.3f, bulk);
        m.spring = 0.5f * m.bounce;
        m.hopHeight = 0.76f * deep;
        m.wave = (0.9f * m.slither + 0.35f * m.inch + 0.6f * m.bounce) * all;
        m.pace = std::sqrt(0.35f * all) * (0.75f + 0.25f * m.slither);
    }
    m.flutter = wings > 0.0f ? smooth(0.8f, 1.6f, wings / bulk) * (1.0f - m.heavy) : 0.0f;

    if (m.legs == 0) {
        m.manner = m.bounce >= m.slither && m.bounce >= m.inch ? Manner::Bounce : (m.slither >= m.inch ? Manner::Slither : Manner::Inch);
    } else if (m.hop > 0.5f) {
        m.manner = Manner::Hop;
    } else if (m.legs >= 3 || m.sprawl > 0.5f) {
        m.manner = Manner::Scuttle;  // tripods, or a lizard's legs out at its sides
    } else if (m.waddle > 0.5f) {
        m.manner = Manner::Waddle;
    } else if (m.legs == 1 && m.upright > 0.5f) {
        m.manner = Manner::Stride;
    } else {
        m.manner = Manner::Walk;
    }
    return m;
}

float runAt(const Locomotion& m, float speed, float scale) {
    return smooth(kWalkPace, kRunPace, paceOf(m, speed, scale));
}

float speedAt(const Locomotion& m, float run, float scale) {
    // smooth() the other way round (bisected: it's monotonic).
    float lo = 0.0f, hi = 1.0f;
    run = engine::clamp(run, 0.0f, 1.0f);
    for (int i = 0; i < 20; ++i) {
        const float mid = 0.5f * (lo + hi);
        (mid * mid * (3.0f - 2.0f * mid) < run ? lo : hi) = mid;
    }
    const float pace = kWalkPace + (kRunPace - kWalkPace) * 0.5f * (lo + hi);
    const float reach = m.legs > 0 ? m.leg : 0.35f * m.length;
    return pace * std::sqrt(kGravity * std::max(reach * scale, 0.02f));
}

float leapHeight(const Locomotion& m, float run) {
    return m.hopHeight * (0.55f + 0.45f * engine::clamp(run, 0.0f, 1.0f));
}

float strideAt(const Locomotion& m, float speed, float scale) {
    const float run = runAt(m, speed, scale);
    float steps = m.wave * scale;
    if (m.legs > 0) {
        // Steps: the pendulum's, but a foot has to stay down for a share of the cycle (half
        // of it walking, a twelfth flat out) and can only go so far while it does. Legs that
        // can't reach take shorter, quicker steps.
        // On four legs a light body bounds at a run: the flight between its pairs carries it
        // half as far again.
        const float least = engine::lerp(0.5f, 0.08f, run);
        const float bound = m.legs >= 2 ? 1.0f + 0.5f * run * (1.0f - m.heavy) : 1.0f;
        steps = std::min(strideFor(speed, m.leg * scale) * bound, m.travel * scale / least);
        steps = std::max(steps, 0.5f * m.travel * scale);
    }
    const float leap = m.leaps();
    if (leap <= 0.0f) return std::max(steps, 0.02f * scale);
    // Leaps: as far as the leap carries it, up and down, and then as far as its pushing
    // legs reach under it while it gathers on the ground (kLeapReach of what they would
    // in a step: it pushes off and is gone). Without legs: about as long again on the
    // ground, less of that at a run.
    const float air = 2.0f * std::sqrt(2.0f * leapHeight(m, run) * scale / kGravity);
    const float carried = m.legs > 0 ? speed * air + kLeapReach * m.push * scale : speed * air * engine::lerp(2.0f, 1.2f, run);
    const float leaps = std::max(carried, 0.25f * m.length * scale);
    return std::max(engine::lerp(steps, leaps, leap), 0.02f * scale);
}

}  // namespace rpg
