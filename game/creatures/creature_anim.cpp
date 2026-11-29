#include "game/creatures/creature_anim.h"

#include <algorithm>
#include <cmath>

#include "engine/math/scalar.h"

namespace rpg {
namespace {

using engine::Vec3;

void add(engine::Pose& pose, int bone, Vec3 rotation) {
    if (bone >= 0 && bone < static_cast<int>(pose.rotation.size())) pose.rotation[static_cast<std::size_t>(bone)] += rotation;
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

// A quick flick now and then: mostly 0, briefly up to 1.
float twitch(float t, float rate, float offset) {
    return std::pow(std::max(0.0f, std::sin(t * rate + offset)), 28.0f);
}

// Squash or stretch along y, keeping the volume.
Vec3 squash(float y) {
    const float xz = 1.0f / std::sqrt(std::max(0.1f, y));
    return {xz, y, xz};
}

void quadruped(const CreatureShape& sh, const CreatureMotion& m, engine::Pose& pose) {
    const CreatureBones& b = sh.bones;
    const float t = m.time, phase = m.walkPhase, amount = m.walkAmount, run = m.run;
    const float breath = std::sin(t * engine::kTwoPi / 2.8f);
    scale(pose, b.body, {1.0f + 0.012f * breath, 1.0f + 0.02f * breath, 1.0f});

    // --- gait ---
    if (sh.gait == Gait::Hop) {
        const float s = std::sin(phase);
        const float lift = std::max(0.0f, s) * amount;
        pose.rootOffset.y += lift * sh.hopHeight;
        add(pose, b.root, {0.28f * std::cos(phase) * amount, 0.0f, 0.0f});
        // Hind legs push off and trail behind; front paws reach for the landing.
        const float hind = -0.9f * std::max(0.0f, std::sin(phase + 0.35f)) * amount;
        const float front = 0.75f * std::sin(phase - 0.5f) * amount;
        addPair(pose, b.legBR, b.legBL, {hind, 0.0f, 0.0f});
        addPair(pose, b.legFR, b.legFL, {front, 0.0f, 0.0f});
    } else {
        const float swing = (0.5f + 0.3f * run) * amount;
        // Trot: diagonal pairs together. Gallop: front pair, then back pair.
        const float fl = std::sin(phase), br = std::sin(phase);
        const float fr = std::sin(phase + engine::kPi), bl = std::sin(phase + engine::kPi);
        const float gfl = std::sin(phase), gfr = std::sin(phase + 0.6f);
        const float gbl = std::sin(phase + engine::kPi), gbr = std::sin(phase + engine::kPi + 0.6f);
        const float g = ease(run);
        add(pose, b.legFL, {engine::lerp(fl, gfl, g) * swing, 0.0f, 0.0f});
        add(pose, b.legFR, {engine::lerp(fr, gfr, g) * swing, 0.0f, 0.0f});
        add(pose, b.legBL, {engine::lerp(bl, gbl, g) * swing, 0.0f, 0.0f});
        add(pose, b.legBR, {engine::lerp(br, gbr, g) * swing, 0.0f, 0.0f});
        pose.rootOffset.y += std::fabs(std::sin(phase)) * 0.025f * sh.height * amount * (1.0f + 1.5f * run);
        add(pose, b.root, {0.1f * std::sin(phase + 0.4f) * run * amount, 0.0f, 0.0f});
    }

    // --- neck and head: grazing, alert, walking, looking ---
    const float chew = 0.05f * std::sin(t * 9.0f) * m.graze;
    add(pose, b.neck, {-sh.neckSlope * m.graze + 0.15f * m.alert - 0.1f * amount - 0.12f * run, 0.0f, 0.0f});
    add(pose, b.head, {-0.15f * m.graze + chew + 0.03f * std::sin(2.0f * phase) * amount + 0.02f * std::sin(t * 0.7f),
                       engine::clamp(m.lookYaw, -1.0f, 1.0f) * (1.0f - m.graze), 0.0f});

    // --- ears: flicks, pricked when alert, pinned back when running or hurt ---
    const float back = 0.35f * run + 0.6f * m.hurt + 0.4f * m.windup - 0.2f * m.alert;
    add(pose, b.earR, {back, 0.0f, -0.25f * twitch(t, 1.3f, 0.0f) + 0.04f * std::sin(t * 2.1f)});
    add(pose, b.earL, engine::mirrorRotation({back, 0.0f, -0.25f * twitch(t, 1.1f, 2.0f) + 0.04f * std::sin(t * 2.3f)}));

    // --- tail: a lazy wag, raised when running or alert ---
    const float wag = 0.3f * std::sin(t * 2.6f) * (0.6f + 0.4f * amount) + 0.5f * twitch(t, 0.9f, 1.0f);
    add(pose, b.tail1, {-0.35f * run - 0.25f * m.alert + 0.04f * std::sin(t * 1.3f), wag, 0.0f});
    add(pose, b.tail2, {-0.1f * run, 0.35f * std::sin(t * 2.6f - 0.9f) * (0.6f + 0.4f * amount), 0.0f});

    // --- attacks: gather back and low, then lunge with the head up ---
    if (m.windup > 0.001f) {
        const float w = ease(m.windup);
        pose.rootOffset += Vec3{0.0f, -0.05f * sh.height, 0.1f * sh.length} * w;
        add(pose, b.root, {0.12f * w, 0.0f, 0.0f});
        add(pose, b.neck, {-0.35f * w, 0.0f, 0.0f});
        addPair(pose, b.legFR, b.legFL, {0.35f * w, 0.0f, 0.0f});
        addPair(pose, b.legBR, b.legBL, {-0.3f * w, 0.0f, 0.0f});
    }
    if (m.strike > 0.001f) {
        const float s = std::sin(engine::clamp(m.strike, 0.0f, 1.0f) * engine::kPi);
        pose.rootOffset += Vec3{0.0f, 0.04f * sh.height, -0.22f * sh.length} * s;
        add(pose, b.root, {-0.15f * s, 0.0f, 0.0f});
        add(pose, b.neck, {0.3f * s, 0.0f, 0.0f});
        add(pose, b.head, {0.25f * s, 0.0f, 0.0f});
        addPair(pose, b.legFR, b.legFL, {0.7f * s, 0.0f, 0.0f});
        addPair(pose, b.legBR, b.legBL, {-0.6f * s, 0.0f, 0.0f});
    }
    if (m.hurt > 0.001f) {
        const float h = m.hurt;
        pose.rootOffset += Vec3{0.0f, 0.0f, 0.08f * sh.length} * h;
        add(pose, b.root, {0.3f * h, 0.0f, 0.0f});
        add(pose, b.head, {0.25f * h, 0.0f, 0.0f});
    }
}

void bird(const CreatureShape& sh, const CreatureMotion& m, engine::Pose& pose) {
    const CreatureBones& b = sh.bones;
    const float t = m.time, phase = m.walkPhase, amount = m.walkAmount;
    const float breath = std::sin(t * engine::kTwoPi / 2.2f);
    scale(pose, b.body, {1.0f + 0.015f * breath, 1.0f + 0.02f * breath, 1.0f});
    // Waddle: legs alternate, the body rolls side to side, the head pumps. Swimming: the
    // feet paddle under water and the body just bobs.
    const float land = 1.0f - m.swim;
    const float stride = std::sin(phase) * amount;
    add(pose, b.legFL, {0.65f * stride, 0.0f, 0.0f});
    add(pose, b.legFR, {-0.65f * stride, 0.0f, 0.0f});
    add(pose, b.root, {-0.05f * amount * land, 0.0f, 0.14f * stride * land + 0.04f * std::sin(t * 1.9f) * m.swim});
    pose.rootOffset.y += std::fabs(std::cos(phase)) * 0.025f * sh.height * amount * land +
                         0.012f * sh.height * std::sin(t * 2.7f) * m.swim;
    // Pecking: quick jabs down while grazing.
    const float peck = std::pow(std::max(0.0f, std::sin(t * 5.5f)), 3.0f);
    add(pose, b.body, {-0.3f * m.graze, 0.0f, 0.0f});
    add(pose, b.neck, {-(0.3f + 0.8f * peck) * m.graze + 0.25f * std::sin(2.0f * phase) * amount + 0.15f * m.alert, 0.0f, 0.0f});
    add(pose, b.head, {-0.2f * m.graze, engine::clamp(m.lookYaw, -1.2f, 1.2f) * (1.0f - m.graze) + 0.3f * twitch(t, 0.8f, 0.5f), 0.0f});
    // Wings: tucked, flapping when running, knocked about or hurt.
    const float flap = engine::clamp(m.run + m.air + m.hurt, 0.0f, 1.0f);
    const float wing = 0.04f + flap * (0.55f + 0.5f * std::sin(t * 26.0f));
    addPair(pose, b.wingR, b.wingL, {0.0f, 0.0f, wing});
    add(pose, b.tail1, {0.05f * std::sin(t * 1.7f), 0.2f * std::sin(t * 4.0f) * (0.4f + amount), 0.0f});

    if (m.windup > 0.001f) {
        const float w = ease(m.windup);
        add(pose, b.body, {0.2f * w, 0.0f, 0.0f});
        add(pose, b.neck, {0.35f * w, 0.0f, 0.0f});
        addPair(pose, b.wingR, b.wingL, {0.0f, 0.0f, 0.5f * w});
    }
    if (m.strike > 0.001f) {
        const float s = std::sin(engine::clamp(m.strike, 0.0f, 1.0f) * engine::kPi);
        pose.rootOffset.z -= 0.25f * sh.length * s;
        add(pose, b.body, {-0.35f * s, 0.0f, 0.0f});
        add(pose, b.neck, {-0.9f * s, 0.0f, 0.0f});
    }
    if (m.hurt > 0.001f) add(pose, b.body, {0.35f * m.hurt, 0.0f, 0.0f});
}

void blob(const CreatureShape& sh, const CreatureMotion& m, engine::Pose& pose) {
    const CreatureBones& b = sh.bones;
    const float t = m.time, phase = m.walkPhase, amount = m.walkAmount;
    const float s = std::sin(phase);
    const float air = std::max(0.0f, s) * amount, contact = std::max(0.0f, -s) * amount;
    pose.rootOffset.y += air * sh.hopHeight;
    add(pose, b.root, {-0.18f * std::cos(phase) * amount, engine::clamp(m.lookYaw, -0.8f, 0.8f) * 0.4f, 0.0f});
    float y = 1.0f + 0.04f * std::sin(t * 3.2f) * (1.0f - amount);  // idle wobble
    y += -0.3f * contact + 0.16f * air + 0.08f * m.alert;
    if (m.windup > 0.001f) {
        const float w = ease(m.windup);
        y -= 0.32f * w;
        pose.rootOffset.z += 0.1f * sh.length * w;
    }
    if (m.strike > 0.001f) {
        const float k = std::sin(engine::clamp(m.strike, 0.0f, 1.0f) * engine::kPi);
        y += 0.28f * k;
        pose.rootOffset += Vec3{0.0f, 0.45f * sh.height, -0.5f * sh.length} * k;
    }
    y -= 0.3f * m.hurt;
    const float splat = ease(m.dead);
    y = engine::lerp(y, 0.14f, splat);
    Vec3 sc = squash(y);
    sc.x += 0.25f * splat, sc.z += 0.25f * splat;
    scale(pose, b.body, sc);
}

void mushroom(const CreatureShape& sh, const CreatureMotion& m, engine::Pose& pose) {
    const CreatureBones& b = sh.bones;
    const float t = m.time, phase = m.walkPhase, amount = m.walkAmount;
    const float s = std::sin(phase);
    const float air = std::max(0.0f, s) * amount, contact = std::max(0.0f, -s) * amount;
    pose.rootOffset.y += air * sh.hopHeight;
    add(pose, b.legFL, {0.6f * std::sin(phase) * amount, 0.0f, 0.0f});
    add(pose, b.legFR, {-0.6f * std::sin(phase) * amount, 0.0f, 0.0f});
    scale(pose, b.body, squash(1.0f - 0.15f * contact + 0.06f * air + 0.025f * std::sin(t * 2.6f)));
    add(pose, b.body, {-0.3f * m.graze + 0.08f * std::cos(phase) * amount, engine::clamp(m.lookYaw, -0.8f, 0.8f) * 0.5f,
                       0.05f * std::sin(t * 1.3f)});
    add(pose, b.cap, {0.12f * std::sin(2.0f * phase) * amount + 0.03f * std::sin(t * 2.0f), 0.0f, 0.05f * std::sin(t * 1.7f)});
    if (m.windup > 0.001f) {
        const float w = ease(m.windup);
        add(pose, b.body, {0.3f * w, 0.0f, 0.0f});
        add(pose, b.cap, {0.2f * w, 0.0f, 0.0f});
    }
    if (m.strike > 0.001f) {
        const float k = std::sin(engine::clamp(m.strike, 0.0f, 1.0f) * engine::kPi);
        pose.rootOffset += Vec3{0.0f, 0.2f * sh.height, -0.35f * sh.length} * k;
        add(pose, b.body, {-0.55f * k, 0.0f, 0.0f});
    }
    if (m.hurt > 0.001f) add(pose, b.body, {0.35f * m.hurt, 0.0f, 0.0f});
}

// Lying on its side: the root rolls over and drops, legs stick out stiffly.
void fallOver(const CreatureShape& sh, const engine::Rig& rig, const CreatureMotion& m, engine::Pose& pose) {
    const CreatureBones& b = sh.bones;
    engine::Pose dead(rig.size());
    dead.rootOffset = {0.0f, -sh.lieDrop, 0.0f};
    add(dead, b.root, {0.0f, 0.0f, m.deadSide * 1.45f});
    addPair(dead, b.legFR, b.legFL, {0.25f, 0.0f, 0.2f});
    addPair(dead, b.legBR, b.legBL, {-0.25f, 0.0f, 0.2f});
    add(dead, b.neck, {-0.15f, 0.0f, 0.0f});
    addPair(dead, b.wingR, b.wingL, {0.0f, 0.0f, 0.5f});
    addPair(dead, b.earR, b.earL, {0.5f, 0.0f, -0.3f});
    // The fall itself bounces a little at the end.
    const float d = engine::clamp(m.dead, 0.0f, 1.0f);
    const float fall = ease(d) + 0.08f * std::sin(d * engine::kPi * 2.0f) * d;
    engine::blendPose(pose, dead, std::min(fall, 1.05f));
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
    return m;
}

void animateCreature(const CreatureShape& shape, const engine::Rig& rig, const CreatureMotion& m, engine::Pose& pose) {
    pose.reset(rig.size());
    switch (shape.plan) {
        case BodyPlan::Quadruped: quadruped(shape, m, pose); break;
        case BodyPlan::Bird: bird(shape, m, pose); break;
        case BodyPlan::Blob: blob(shape, m, pose); break;
        case BodyPlan::Mushroom: mushroom(shape, m, pose); break;
    }
    if (m.dead > 0.001f && shape.plan != BodyPlan::Blob) fallOver(shape, rig, m, pose);
}

engine::Mat4 creatureWorld(Vec3 position, float yaw, float scale) {
    return engine::translation(position) * engine::rotationY(yaw) * engine::scaling({scale, scale, scale});
}

}  // namespace rpg
