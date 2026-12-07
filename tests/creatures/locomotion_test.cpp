#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "engine/anim/rig.h"
#include "engine/core/file.h"
#include "engine/math/scalar.h"
#include "game/character/character_anim.h"
#include "game/creatures/creature_anim.h"
#include "game/creatures/creature_builder.h"
#include "game/creatures/creature_db.h"
#include "game/creatures/genome.h"
#include "game/creatures/locomotion.h"
#include "game/creatures/skeleton.h"
#include "game/player/player.h"

using namespace rpg;
using engine::Mat4;
using engine::Vec3;

namespace {

const CreatureDb& gameDb() {
    static const CreatureDb db = [] {
        CreatureDb out;
        std::vector<std::string> errors;
        const std::optional<std::string> text = engine::readTextFile(RPGLITE_ASSET_DIR "/data/creatures.txt");
        REQUIRE(text);
        REQUIRE(CreatureDb::parse(*text, out, errors));
        return out;
    }();
    return db;
}

SkeletonPlan spineOf(int bones, float length, float width, float height) {
    SkeletonPlan p;
    p.spine = bones;
    p.rumpWidth = width, p.rumpHeight = height;
    for (int i = 0; i < bones; ++i) p.bones[static_cast<std::size_t>(i)] = {length, 0.0f, width, height};
    p.muzzle = 0.0f;
    return p;
}
// Its last bone a skull of that section, with a muzzle that long.
void headOn(SkeletonPlan& p, float length, float width, float height, float muzzle) {
    p.bones[static_cast<std::size_t>(p.spine - 1)] = {length, 0.0f, width, height};
    p.muzzle = muzzle, p.muzzleWidth = 0.7f * width, p.muzzleHeight = 0.6f * height, p.nose = 0.7f, p.muzzleSet = -0.15f;
}

// Bodies nobody wrote a family for.
// A snake: five spine bones and four of tail, thin, no limbs.
SkeletonPlan snakePlan() {
    SkeletonPlan p = spineOf(5, 0.22f, 0.05f, 0.045f);
    headOn(p, 0.1f, 0.07f, 0.055f, 0.06f);
    p.tail = 4, p.tailLength = 0.8f;
    p.tailThick = {0.05f, 0.045f, 0.035f, 0.025f, 0.01f};
    return p;
}
// A slug: the same girth, a third as long.
SkeletonPlan slugPlan() {
    SkeletonPlan p = spineOf(3, 0.11f, 0.06f, 0.055f);
    headOn(p, 0.11f, 0.07f, 0.065f, 0.0f);
    return p;
}
// A frog: a squat body, long hind legs folded up tight, short straight front ones.
SkeletonPlan frogPlan() {
    SkeletonPlan p = spineOf(2, 0.09f, 0.08f, 0.06f);
    p.bones[0].bend = 25.0f;
    p.bones[1] = {0.05f, -10.0f, 0.075f, 0.055f};
    p.limbs = 2;
    p.limb[0] = {LimbKind::Leg, 0, 3, 0.8f, -0.3f, {0.11f, 0.11f, 0.07f}, {0.04f, 0.03f, 0.02f, 0.02f}, {80.0f, -110.0f}, 0.0f, 1.6f};
    p.limb[1] = {LimbKind::Leg, 1, 2, 0.6f, -0.5f, {0.045f, 0.045f, 0.0f}, {0.022f, 0.018f, 0.016f, 0.0f}, {-8.0f, 4.0f}, 0.0f, 1.2f};
    return p;
}
// A six-legger: three pairs of thin legs under a long back.
SkeletonPlan beetlePlan() {
    SkeletonPlan p = spineOf(3, 0.12f, 0.09f, 0.07f);
    headOn(p, 0.09f, 0.08f, 0.07f, 0.03f);
    p.limbs = 3;
    for (int k = 0; k < 3; ++k) {
        p.limb[static_cast<std::size_t>(k)] = {LimbKind::Leg, k, 2, 0.7f, -0.4f, {0.08f, 0.08f, 0.0f}, {0.026f, 0.02f, 0.018f, 0.0f}, {20.0f, -30.0f}, 0.0f, 0.9f};
    }
    return p;
}
// A lizard: a long low spine, short legs rooted out at its sides.
SkeletonPlan lizardPlan() {
    SkeletonPlan p = spineOf(4, 0.13f, 0.06f, 0.05f);
    headOn(p, 0.1f, 0.07f, 0.058f, 0.08f);
    p.tail = 4, p.tailLength = 0.5f;
    p.tailThick = {0.045f, 0.04f, 0.03f, 0.02f, 0.008f};
    p.limbs = 2;
    p.limb[0] = {LimbKind::Leg, 0, 2, 1.0f, 0.1f, {0.05f, 0.05f, 0.0f}, {0.03f, 0.024f, 0.02f, 0.0f}, {25.0f, -35.0f}, 0.0f, 1.2f};
    p.limb[1] = {LimbKind::Leg, 3, 2, 1.0f, 0.1f, {0.05f, 0.05f, 0.0f}, {0.03f, 0.024f, 0.02f, 0.0f}, {-25.0f, 35.0f}, 0.0f, 1.2f};
    return p;
}
// An upright thing on two long legs, with arms.
SkeletonPlan bipedPlan() {
    SkeletonPlan p = spineOf(2, 0.2f, 0.11f, 0.1f);
    p.bones[0].bend = 80.0f;
    p.headBend = -80.0f;
    p.limbs = 2;
    p.limb[0] = {LimbKind::Leg, 0, 2, 0.6f, -0.6f, {0.2f, 0.2f, 0.0f}, {0.06f, 0.045f, 0.04f, 0.0f}, {12.0f, -16.0f}, 0.0f, 1.2f};
    p.limb[1] = {LimbKind::Arm, 1, 2, 0.9f, 0.2f, {0.13f, 0.12f, 0.0f}, {0.035f, 0.03f, 0.028f, 0.0f}, {-10.0f, 10.0f}, 0.0f, 1.0f};
    return p;
}
// The same, its legs folded like a kangaroo's.
SkeletonPlan kangarooPlan() {
    SkeletonPlan p = bipedPlan();
    p.bones[0].bend = 55.0f;
    p.tail = 3, p.tailLength = 0.5f, p.tailRaise = -30.0f;
    p.limb[0] = {LimbKind::Leg, 0, 3, 0.7f, -0.5f, {0.16f, 0.17f, 0.12f}, {0.08f, 0.045f, 0.03f, 0.03f}, {100.0f, -140.0f}, 0.0f, 1.5f};
    return p;
}

std::string describe(const Locomotion& m) {
    std::string out = std::string(mannerName(m.manner));
    const auto put = [&](const char* name, float v) {
        char text[48];
        std::snprintf(text, sizeof(text), " %s %.2f", name, static_cast<double>(v));
        out += text;
    };
    put("hop", m.hop), put("waddle", m.waddle), put("upright", m.upright), put("sprawl", m.sprawl), put("scuttle", m.scuttle);
    put("bounce", m.bounce), put("slither", m.slither), put("inch", m.inch);
    put("heavy", m.heavy), put("spring", m.spring), put("flutter", m.flutter);
    put("| leg", m.leg), put("travel", m.travel), put("length", m.length), put("hopHeight", m.hopHeight), put("pace", m.pace);
    return out;
}

// The hand-typed bodies, by name.
std::vector<std::pair<const char*, SkeletonPlan>> madeBodies() {
    return {{"snake", snakePlan()},   {"slug", slugPlan()},   {"frog", frogPlan()},        {"beetle", beetlePlan()},
            {"lizard", lizardPlan()}, {"biped", bipedPlan()}, {"kangaroo", kangarooPlan()}};
}

Locomotion movesLike(const SkeletonPlan& plan) {
    return locomotionOf(buildSkeleton(plan));
}

const CreatureDef& family(const char* id) {
    const CreatureDb& db = gameDb();
    const int index = db.indexOf(id);
    REQUIRE(index >= 0);
    return db.species()[static_cast<std::size_t>(index)];
}

// A body nobody wrote a family for, built: a family's looks (and nothing on its head) over
// the skeleton. A coarse skin: only its rig and shape are looked at.
CreatureBuild buildBody(const SkeletonPlan& plan) {
    Genome g = baseGenome(family(plan.limbs > 0 ? "fox" : "slime"));
    setSkeleton(g, plan);
    g[Gene::Ears] = 0;
    return buildCreature(g, gameDb(), {}, 600.0f);
}

// --- a body driven the way the simulation drives one (Creatures::tick) ---
struct Stretch {
    float seconds;
    float speed;  // meters a second; 0: it stands
};

// What one rendered frame shows: when, where the body is (it goes toward -Z) and its bones.
struct Shown {
    float time = 0.0f;
    Vec3 position;
    const engine::Pose* pose = nullptr;
    const BoneMatrices* transforms = nullptr;  // each bone's frame, its pivot at the origin
    const BoneMatrices* skin = nullptr;        // what moves a rest-pose point
};

// stepPlayer on flat ground at each stretch's speed, the motion made from the body as
// Creatures::tick makes it (the run and the stride eased the same way), posed four times
// a tick, blended between ticks, as the renderer does.
template <typename See>
void drive(const CreatureBuild& b, std::span<const Stretch> stretches, See&& see) {
    const Locomotion& mv = b.shape.move;
    const GroundFn flat = [](float, float) { return 0.0f; };
    const float dt = 1.0f / 60.0f;
    PlayerState body, prevBody;
    CreatureMotion motion, prevMotion;
    float stride = b.shape.stride, time = 0.0f;
    engine::Pose pose;
    BoneMatrices transforms, skin;
    for (const Stretch& s : stretches) {
        for (int tick = 0; tick < static_cast<int>(s.seconds * 60.0f + 0.5f); ++tick) {
            prevBody = body, prevMotion = motion;
            PlayerTuning t;
            t.walkSpeed = t.sprintSpeed = std::max(s.speed, 0.1f);
            t.groundAccel = 16.0f;
            t.jumpSpeed = 0.0f;
            t.strideLength = stride;
            t.radius = b.shape.radius, t.height = b.shape.height;
            PlayerInput in;
            in.forward = s.speed > 0.0f ? 1.0f : 0.0f;
            stepPlayer(body, in, 0.0f, dt, flat, {}, t);
            if (body.walkPhase > engine::kTwoPi) {
                body.walkPhase -= engine::kTwoPi, prevBody.walkPhase -= engine::kTwoPi, prevMotion.walkPhase -= engine::kTwoPi;
            }
            motion.walkPhase = body.walkPhase, motion.walkAmount = body.walkAmount;
            const float speed = std::hypot(body.velocity.x, body.velocity.z);
            motion.run += (runAt(mv, speed) - motion.run) * std::min(1.0f, 8.0f * dt);
            const float want = strideAt(mv, speed);
            stride += (want - stride) * std::min(1.0f, (want > stride ? 30.0f : 8.0f) * dt);
            motion.stride = stride;
            motion.time += dt;
            for (int a = 1; a <= 4; ++a) {
                const float alpha = static_cast<float>(a) / 4.0f;
                animateCreature(b.shape, b.rig, blendCreatureMotion(prevMotion, motion, alpha), pose);
                poseMatrices(b.rig, pose, transforms, skin);
                Shown shown;
                shown.time = time + alpha * dt;
                shown.position = prevBody.position + (body.position - prevBody.position) * alpha;
                shown.pose = &pose, shown.transforms = &transforms, shown.skin = &skin;
                see(shown);
            }
            time += dt;
        }
    }
}

// How smoothly it moves, as the characters' gait test measures it: the worst second
// difference (meters a frame, frames 1/240 s apart) of every bone's pivot and of a point
// off it (so turns count), and how often something shook (went, came back and went again
// within three frames, by more than `shake` meters each).
struct Smoothness {
    float jerk = 0.0f;
    int shakes = 0;
    std::string worst, shook;
};

Smoothness smoothness(const CreatureBuild& b, std::span<const Stretch> stretches, float shake) {
    std::vector<std::vector<Vec3>> frames;
    std::vector<float> times;
    const float size = std::max(b.shape.height, b.shape.length);
    drive(b, stretches, [&](const Shown& f) {
        std::vector<Vec3> points;
        for (std::size_t i = 0; i < b.rig.size(); ++i) {
            const Mat4& m = (*f.transforms)[i];
            points.push_back(engine::transformPoint(m, {}));
            points.push_back(engine::transformPoint(m, Vec3{0.0f, -0.05f, -0.05f} * size));
        }
        frames.push_back(std::move(points));
        times.push_back(f.time);
    });
    Smoothness s;
    for (std::size_t c = 0; c < frames.front().size(); ++c) {
        for (int axis = 0; axis < 3; ++axis) {
            const auto at = [&](std::size_t i) {
                const Vec3 p = frames[i][c];
                return axis == 0 ? p.x : axis == 1 ? p.y : p.z;
            };
            for (std::size_t i = 1; i + 2 < frames.size(); ++i) {
                const float d0 = at(i) - at(i - 1), d1 = at(i + 1) - at(i), d2 = at(i + 2) - at(i + 1);
                const std::string where = b.rig.bones[c / 2].name + (c % 2 ? " tip " : " ") + "xyz"[axis] + " at " + std::to_string(times[i]);
                if (std::fabs(d1 - d0) > s.jerk) s.jerk = std::fabs(d1 - d0), s.worst = where;
                if (d0 * d1 < 0.0f && d1 * d2 < 0.0f && std::min({std::fabs(d0), std::fabs(d1), std::fabs(d2)}) > shake) {
                    ++s.shakes, s.shook = where + " by " + std::to_string(std::fabs(d1));
                }
            }
        }
    }
    return s;
}

// How well its feet hold the ground. A planted foot moves back under the body as fast as
// the body goes, for the share of the cycle its leg reaches (footTravel over the stride),
// so in the world it stays where it is. Of every foot's frames, the stillest half of that
// share: how far the foot moves over the ground in them, against what the body covers
// (`slide`, the worst foot's), and how high above its standing height it gets (`above`).
struct Footing {
    float slide = 0.0f, above = 0.0f;
    float share = 1.0f;  // of the cycle a foot is down for, as its leg reaches (the least)
    std::string worst;
};

Footing footing(const CreatureBuild& b, float speed) {
    struct Foot {
        int bone;
        Vec3 rest;
        float share;
        std::string name;
        std::vector<Vec3> at;  // in the world, a frame each
    };
    std::vector<Foot> feet;
    const Locomotion& mv = b.shape.move;
    for (int k = 0; k < b.shape.limbCount; ++k) {
        const SkeletonLimb& l = b.shape.limbs[static_cast<std::size_t>(k)];
        if (l.kind != LimbKind::Leg) continue;
        const std::size_t last = static_cast<std::size_t>(l.segments - 1);
        const Vec3 end = l.joint[static_cast<std::size_t>(l.segments)];
        // Leapers stay down for less: they push off and are gone.
        const float share = std::clamp(engine::lerp(1.0f, 0.6f, mv.hop) * footTravel(l) / strideAt(mv, speed), 0.06f, 0.65f);
        feet.push_back({l.right[last], end, share, "leg " + std::to_string(k) + " right", {}});
        feet.push_back({l.left[last], {-end.x, end.y, end.z}, share, "leg " + std::to_string(k) + " left", {}});
    }
    std::vector<Vec3> body;
    // Up to speed first; then a few seconds of it.
    const std::array<Stretch, 2> stretches = {Stretch{1.5f, speed}, Stretch{3.0f, speed}};
    drive(b, stretches, [&](const Shown& f) {
        if (f.time < 1.5f) return;
        body.push_back(f.position);
        for (Foot& foot : feet) {
            foot.at.push_back(f.position + engine::transformPoint((*f.skin)[static_cast<std::size_t>(foot.bone)], foot.rest));
        }
    });
    Footing out;
    for (const Foot& foot : feet) {
        struct Moved {
            float went, covered, height;
        };
        std::vector<Moved> moved;
        for (std::size_t i = 1; i < foot.at.size(); ++i) {
            moved.push_back({std::hypot(foot.at[i].x - foot.at[i - 1].x, foot.at[i].z - foot.at[i - 1].z),
                             std::hypot(body[i].x - body[i - 1].x, body[i].z - body[i - 1].z),
                             std::max(foot.at[i].y, foot.at[i - 1].y) - foot.rest.y});
        }
        std::sort(moved.begin(), moved.end(), [](const Moved& a, const Moved& c) { return a.went < c.went; });
        moved.resize(std::max<std::size_t>(1, static_cast<std::size_t>(0.5f * foot.share * static_cast<float>(moved.size()))));
        float went = 0.0f, covered = 0.0f, above = 0.0f;
        for (const Moved& m : moved) went += m.went, covered += m.covered, above = std::max(above, m.height);
        const float slide = covered > 0.0f ? went / covered : 0.0f;
        if (slide > out.slide) out.slide = slide, out.worst = foot.name;
        out.above = std::max(out.above, above);
        out.share = std::min(out.share, foot.share);
    }
    return out;
}

}  // namespace

TEST_CASE("locomotion: the families' ways of going fall out of their skeletons") {
    const auto of = [](const char* id) { return creatureShape(family(id)).move; };
    // Folded, stout hind legs: it hops.
    CHECK(of("rabbit").manner == Manner::Hop);
    CHECK(of("rabbit").hop > 0.9f);
    CHECK(of("rabbit").spring > 0.4f);
    // One pair of short legs under a wide body: they waddle.
    for (const char* id : {"duck", "chicken"}) {
        INFO(id);
        CHECK(of(id).legs == 1);
        CHECK(of(id).manner == Manner::Waddle);
        CHECK(of(id).waddle > 0.6f);
        CHECK(of(id).flutter > 0.3f);  // and their wings are big for them
    }
    // The shroomling's is upright over its two feet: it toddles.
    CHECK(of("shroomling").legs == 1);
    CHECK(of("shroomling").manner == Manner::Waddle);
    CHECK(of("shroomling").upright > 0.8f);
    CHECK(of("shroomling").flutter == 0.0f);
    // No legs under a short round body: it bounces.
    CHECK(of("slime").legs == 0);
    CHECK(of("slime").manner == Manner::Bounce);
    CHECK(of("slime").bounce > 0.9f);
    // Four straight legs: they walk, trot and gallop, each in its own way.
    for (const char* id : {"sheep", "cow", "deer", "fox", "boar", "wolf", "goat"}) {
        INFO(id);
        const Locomotion m = of(id);
        CHECK(m.legs == 2);
        CHECK(m.manner == Manner::Walk);
        CHECK(m.hop < 0.05f);
        CHECK(m.sprawl < 0.05f);
        CHECK(m.spring < 0.3f);
    }
    // A cow and a boar lumber, a sheep is in between, a deer, a fox, a wolf and a goat are light.
    for (const char* heavy : {"cow", "boar"}) {
        CHECK(of(heavy).heavy > 0.6f);
        CHECK(of(heavy).heavy > of("sheep").heavy);
        for (const char* light : {"deer", "fox", "wolf", "goat"}) {
            INFO(heavy << " against " << light);
            CHECK(of(light).heavy < 0.15f);
            CHECK(of("sheep").heavy > of(light).heavy + 0.3f);
            CHECK(of(light).pace > of(heavy).pace * 0.98f);
        }
    }
    // Long legs take long strides: at their runs a deer covers more ground a cycle than a fox,
    // a fox than a sheep, and a duck patters.
    const auto reach = [&](const char* id) { return strideAt(of(id), family(id).runSpeed); };
    CHECK(reach("deer") > reach("fox"));
    CHECK(reach("fox") > reach("sheep"));
    CHECK(reach("sheep") > 2.0f * reach("duck"));
    // Leaps: a rabbit's carry it higher for its size than a fox's bound does.
    CHECK(leapHeight(of("rabbit"), 1.0f) / of("rabbit").leg > 1.5f * leapHeight(of("fox"), 1.0f) / of("fox").leg);
}

TEST_CASE("locomotion: bodies nobody wrote a family for move as their skeletons say") {
    const Locomotion snake = movesLike(snakePlan()), slug = movesLike(slugPlan()), frog = movesLike(frogPlan());
    const Locomotion beetle = movesLike(beetlePlan()), lizard = movesLike(lizardPlan()), biped = movesLike(bipedPlan());
    const Locomotion kangaroo = movesLike(kangarooPlan());
    // A long spine with no legs winds along.
    CHECK(snake.legs == 0);
    CHECK(snake.manner == Manner::Slither);
    CHECK(snake.slither > 0.9f);
    // A short one inches; the three legless shares always make one whole.
    CHECK(slug.manner == Manner::Inch);
    for (const Locomotion& m : {snake, slug, creatureShape(family("slime")).move}) {
        CHECK(m.bounce + m.slither + m.inch == doctest::Approx(1.0f).epsilon(0.001));
    }
    // Long hind legs folded up tight behind short front ones: a frog hops.
    CHECK(frog.legs == 2);
    CHECK(frog.manner == Manner::Hop);
    CHECK(frog.spring > 0.4f);
    // Three pairs: tripods.
    CHECK(beetle.legs == 3);
    CHECK(beetle.manner == Manner::Scuttle);
    CHECK(beetle.scuttle > 0.9f);
    // Legs out at the sides of a long low spine: it walks, bending from side to side.
    CHECK(lizard.manner == Manner::Walk);
    CHECK(lizard.sprawl > 0.5f);
    CHECK(lizard.hop < 0.05f);
    // An upright spine over one pair of long legs strides; fold those legs and it hops.
    CHECK(biped.legs == 1);
    CHECK(biped.manner == Manner::Stride);
    CHECK(biped.upright > 0.9f);
    CHECK(biped.waddle < 0.1f);
    CHECK(kangaroo.manner == Manner::Hop);
    CHECK(kangaroo.hop > 0.7f);
    CHECK(kangaroo.upright > 0.4f);
    // Arms are no legs.
    CHECK(buildSkeleton(bipedPlan()).limbs.size() == 2);
}

TEST_CASE("locomotion: reading a body is pure, and its shares follow the body without jumps") {
    for (const auto& [name, plan] : madeBodies()) {
        INFO(name);
        CHECK(describe(movesLike(plan)) == describe(movesLike(plan)));
    }
    for (const CreatureDef& def : gameDb().species()) {
        INFO(def.id);
        CHECK(describe(creatureShape(def).move) == describe(locomotionOf(buildSkeleton(formOf(baseGenome(def)).skeleton))));
    }
    const auto shares = [](const Locomotion& m) {
        return std::array<float, 11>{m.hop, m.waddle, m.upright, m.sprawl, m.scuttle, m.bounce, m.slither, m.inch, m.heavy, m.spring, m.flutter};
    };
    // Morphing one body into another in two hundred steps, no share moves by more than a
    // twelfth a step: there is no switch anywhere. And the two ends do move differently:
    // some share changes by `least`.
    const auto morph = [&](const char* what, const SkeletonPlan& from, const SkeletonPlan& to, float least) {
        INFO(std::string(what));
        REQUIRE(from.spine == to.spine);
        REQUIRE(from.limbs == to.limbs);
        const auto mix = [](float a, float b, float t) { return a + (b - a) * t; };
        std::array<float, 11> last{};
        float moved = 0.0f;
        for (int step = 0; step <= 200; ++step) {
            const float t = static_cast<float>(step) / 200.0f;
            SkeletonPlan p = from;
            for (std::size_t i = 0; i < p.bones.size(); ++i) {
                p.bones[i].length = mix(from.bones[i].length, to.bones[i].length, t);
                p.bones[i].bend = mix(from.bones[i].bend, to.bones[i].bend, t);
                p.bones[i].width = mix(from.bones[i].width, to.bones[i].width, t);
                p.bones[i].height = mix(from.bones[i].height, to.bones[i].height, t);
            }
            p.rumpWidth = mix(from.rumpWidth, to.rumpWidth, t), p.rumpHeight = mix(from.rumpHeight, to.rumpHeight, t);
            for (std::size_t k = 0; k < p.limb.size(); ++k) {
                p.limb[k].side = mix(from.limb[k].side, to.limb[k].side, t);
                p.limb[k].set = mix(from.limb[k].set, to.limb[k].set, t);
                p.limb[k].foot = mix(from.limb[k].foot, to.limb[k].foot, t);
                for (std::size_t i = 0; i < p.limb[k].length.size(); ++i) p.limb[k].length[i] = mix(from.limb[k].length[i], to.limb[k].length[i], t);
                for (std::size_t i = 0; i < p.limb[k].thick.size(); ++i) p.limb[k].thick[i] = mix(from.limb[k].thick[i], to.limb[k].thick[i], t);
                for (std::size_t i = 0; i < p.limb[k].bend.size(); ++i) p.limb[k].bend[i] = mix(from.limb[k].bend[i], to.limb[k].bend[i], t);
            }
            const std::array<float, 11> now = shares(movesLike(p));
            if (step > 0) {
                for (std::size_t i = 0; i < now.size(); ++i) {
                    CHECK(std::fabs(now[i] - last[i]) < 1.0f / 12.0f);
                    moved = std::max(moved, std::fabs(now[i] - shares(movesLike(from))[i]));
                }
            }
            last = now;
        }
        CHECK(moved > least);
    };
    // A walker's hind legs growing long and folding up under it: a hopper's.
    SkeletonPlan walker = frogPlan();
    walker.limb[0].length = {0.035f, 0.035f, 0.02f};
    walker.limb[0].bend = {10.0f, -14.0f};
    walker.limb[0].thick = {0.022f, 0.018f, 0.016f, 0.016f};
    morph("hind legs growing long", walker, frogPlan(), 0.2f);
    // A slug growing as long as a snake (the same count of bones: the wave needs them).
    SkeletonPlan stub = snakePlan();
    for (int i = 0; i < stub.spine; ++i) stub.bones[static_cast<std::size_t>(i)].length = 0.04f;
    stub.tailLength = 0.05f;
    SkeletonPlan stubTo = snakePlan();
    morph("a legless body growing long", stub, stubTo, 0.5f);
    // A lizard's legs coming in under it.
    SkeletonPlan under = lizardPlan();
    for (int k = 0; k < 2; ++k) under.limb[static_cast<std::size_t>(k)].side = 0.5f, under.limb[static_cast<std::size_t>(k)].set = -0.6f;
    morph("legs coming in under the body", lizardPlan(), under, 0.5f);
}

TEST_CASE("locomotion: planted feet don't slide, walking or running, on any body with legs") {
    struct Body {
        std::string name;
        CreatureBuild build;
        float walk, run;
    };
    std::vector<Body> bodies;
    for (const CreatureDef& def : gameDb().species()) {
        CreatureBuild b = buildCreature(baseGenome(def), gameDb(), {}, 600.0f);
        if (b.shape.legPairs > 0) bodies.push_back({def.id, std::move(b), def.walkSpeed, def.runSpeed});
    }
    for (const auto& [name, plan] : madeBodies()) {
        CreatureBuild b = buildBody(plan);
        if (b.shape.legPairs == 0) continue;
        const float walk = speedAt(b.shape.move, 0.1f), run = speedAt(b.shape.move, 0.9f);
        bodies.push_back({name, std::move(b), walk, run});
    }
    CHECK(bodies.size() == 16);
    for (const Body& body : bodies) {
        for (const float speed : {body.walk, body.run}) {
            const Footing f = footing(body.build, speed);
            const float leg = body.build.shape.legLength;
            INFO(body.name << " at " << speed << " m/s: slide " << f.slide << " (" << f.worst << "), " << f.above / leg << " of a leg up, down for " << f.share);
            CHECK(f.slide < 0.08f);          // the foot stays where it is
            CHECK(f.above < 0.05f * leg);    // and it is on the ground then
        }
    }
}

TEST_CASE("locomotion: every body moves smoothly through standing, walking, running and stopping") {
    struct Body {
        std::string name;
        CreatureBuild build;
        float walk, run;
    };
    std::vector<Body> bodies;
    for (const CreatureDef& def : gameDb().species()) {
        bodies.push_back({def.id, buildCreature(baseGenome(def), gameDb(), {}, 600.0f), def.walkSpeed, def.runSpeed});
    }
    for (const auto& [name, plan] : madeBodies()) {
        CreatureBuild b = buildBody(plan);
        const float walk = speedAt(b.shape.move, 0.1f), run = speedAt(b.shape.move, 0.9f);
        bodies.push_back({name, std::move(b), walk, run});
    }
    for (const Body& body : bodies) {
        const Locomotion& mv = body.build.shape.move;
        const float size = std::max(body.build.shape.height, body.build.shape.length);
        // A leaper is on the ground only while its legs reach under it: flat out a rabbit's
        // touch it for a tick and a half, which no pose can make smooth (as the characters'
        // test leaves out the dwarf's sprint). Leapers are taken as fast as their feet
        // still stay down two ticks.
        const bool leaper = mv.legs > 0 && mv.hop > 0.35f;  // its feet push off together, at least partly
        const float run = leaper ? std::min(body.run, kLeapReach * mv.push * 30.0f) : body.run;
        CHECK(run > body.walk);
        const std::vector<Stretch> walking = {{0.4f, 0.0f}, {3.0f, body.walk}, {1.0f, 0.0f}};
        const std::vector<Stretch> running = {{0.4f, 0.0f}, {3.0f, run}, {1.0f, 0.0f}};
        const std::vector<Stretch> paces = {{0.4f, 0.0f}, {1.5f, body.walk}, {1.5f, 0.5f * (body.walk + run)}, {1.5f, run},
                                            {1.5f, body.walk}, {1.0f, 0.0f}};
        const std::pair<const char*, const std::vector<Stretch>*> cases[] = {{"walk", &walking}, {"run", &running}, {"every pace", &paces}};
        for (const auto& [what, stretches] : cases) {
            const Smoothness s = smoothness(body.build, *stretches, 0.004f * size);
            INFO(body.name << " " << std::string(what) << ": worst " << s.worst << " " << s.jerk / size << " of its size, shook: " << s.shook);
            // No pops. (Legs that stand folded up unfold all the way and fold again within
            // every leap, their knees swinging round the short line from hip to ankle: they
            // are let move three times as abruptly as legs that step.)
            CHECK(s.jerk < (leaper ? 0.15f : 0.05f) * size);
            CHECK(s.shakes == 0);  // nothing vibrates
        }
    }
}

TEST_CASE("locomotion: dump" * doctest::skip()) {
    const CreatureDb& db = gameDb();
    for (const CreatureDef& def : db.species()) {
        const Locomotion m = creatureShape(def).move;
        const float walk = def.walkSpeed, run = def.runSpeed;
        char text[200];
        std::snprintf(text, sizeof(text), " || walk %.1f m/s: run %.2f stride %.2f (%.2f s)  run %.1f m/s: run %.2f stride %.2f (%.2f s)",
                      static_cast<double>(walk), static_cast<double>(runAt(m, walk)), static_cast<double>(strideAt(m, walk)),
                      static_cast<double>(strideAt(m, walk) / walk), static_cast<double>(run), static_cast<double>(runAt(m, run)),
                      static_cast<double>(strideAt(m, run)), static_cast<double>(strideAt(m, run) / run));
        MESSAGE(def.id << ": " << describe(m) << text);
        // Where its head points at rest (degrees up from level), for tuning the families.
        const Skeleton sk = buildSkeleton(formOf(baseGenome(def)).skeleton);
        std::snprintf(text, sizeof(text), "  head %.0f deg up, skull (%.2f %.2f) nose (%.2f %.2f)",
                      static_cast<double>(std::atan2(sk.forward.y, -sk.forward.z) * 180.0f / engine::kPi), static_cast<double>(-sk.skull.z),
                      static_cast<double>(sk.skull.y), static_cast<double>(-sk.nose.z), static_cast<double>(sk.nose.y));
        MESSAGE(def.id << text);
    }
    const std::vector<std::pair<const char*, SkeletonPlan>> made = madeBodies();
    for (const auto& [name, plan] : made) MESSAGE(std::string(name) << ": " << describe(locomotionOf(buildSkeleton(plan))));
    // The same bodies as genome words (for --genome): a family's looks on another skeleton.
    for (const auto& [name, plan] : made) {
        const bool legs = plan.limbs > 0;
        const int family = db.indexOf(legs ? "fox" : "slime");
        REQUIRE(family >= 0);
        Genome g = baseGenome(db.species()[static_cast<std::size_t>(family)]);
        setSkeleton(g, plan);
        g[Gene::Ears] = 0;
        MESSAGE(std::string(name) << " word: " << db.genomeWord(g));
    }
}
