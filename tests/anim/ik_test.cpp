#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <vector>

#include "engine/anim/ik.h"
#include "engine/anim/rig.h"
#include "engine/gfx/skinned_mesh.h"
#include "engine/math/mat4.h"
#include "engine/math/scalar.h"

using namespace engine;

namespace {

void checkNear(Vec3 a, Vec3 b, float eps = 1e-4f) {
    CHECK(a.x == doctest::Approx(b.x).epsilon(eps).scale(1.0));
    CHECK(a.y == doctest::Approx(b.y).epsilon(eps).scale(1.0));
    CHECK(a.z == doctest::Approx(b.z).epsilon(eps).scale(1.0));
}

// Where the end of a two-bone limb lands for a solution: the upper bone turned by
// `upper` at the root, the lower by `lower` at the joint (forward kinematics).
Vec3 limbEnd(Vec3 root, const TwoBoneIk& ik, float a, float b) {
    const Mat4 upper = translation(root) * eulerRotation(ik.upper);
    const Mat4 lower = upper * translation({0.0f, -a, 0.0f}) * eulerRotation(ik.lower);
    return transformPoint(lower, {0.0f, -b, 0.0f});
}
Vec3 limbJoint(Vec3 root, const TwoBoneIk& ik, float a) {
    return transformPoint(translation(root) * eulerRotation(ik.upper), {0.0f, -a, 0.0f});
}

}  // namespace

TEST_CASE("ik: eulerFromRotation inverts eulerRotation") {
    for (const Vec3 e : {Vec3{0.3f, 0.0f, 0.0f}, Vec3{0.0f, -0.7f, 0.0f}, Vec3{0.0f, 0.0f, 1.1f}, Vec3{0.4f, -0.9f, 0.25f},
                         Vec3{-1.2f, 0.5f, -2.0f}, Vec3{2.5f, 1.2f, 0.1f}}) {
        const Mat4 r = eulerRotation(e);
        const Mat4 back = eulerRotation(eulerFromRotation(r));
        for (int i = 0; i < 16; ++i) CHECK(back.m[i] == doctest::Approx(r.m[i]).epsilon(1e-4).scale(1.0));
    }
    // A frame built from axes is that rotation.
    const Mat4 r = eulerRotation({0.2f, 0.4f, -0.3f});
    const Mat4 b = basis(transformDir(r, {1, 0, 0}), transformDir(r, {0, 1, 0}), transformDir(r, {0, 0, 1}));
    for (int i = 0; i < 16; ++i) CHECK(b.m[i] == doctest::Approx(r.m[i]).epsilon(1e-5).scale(1.0));
    // Transposing a rotation inverts it.
    const Mat4 identity = transposedRotation(r) * r;
    for (int i = 0; i < 16; ++i) CHECK(identity.m[i] == doctest::Approx(Mat4{}.m[i]).epsilon(1e-5).scale(1.0));
}

TEST_CASE("ik: slerpRotation turns the shortest way, at an even pace, half turns too") {
    const auto angleBetween = [](const Mat4& a, const Mat4& b) {
        const Mat4 d = transposedRotation(a) * b;
        return std::acos(std::clamp((d.at(0, 0) + d.at(1, 1) + d.at(2, 2) - 1.0f) * 0.5f, -1.0f, 1.0f));
    };
    const Mat4 a = eulerRotation({0.3f, -0.5f, 0.2f}), b = eulerRotation({-1.1f, 0.4f, 0.9f});
    for (int i = 0; i < 16; ++i) {
        CHECK(slerpRotation(a, b, 0.0f).m[i] == doctest::Approx(a.m[i]).epsilon(1e-4).scale(1.0));
        CHECK(slerpRotation(a, b, 1.0f).m[i] == doctest::Approx(b.m[i]).epsilon(1e-4).scale(1.0));
    }
    const float whole = angleBetween(a, b);
    for (const float t : {0.25f, 0.5f, 0.8f}) {
        const Mat4 m = slerpRotation(a, b, t);
        CHECK(angleBetween(a, m) == doctest::Approx(t * whole).epsilon(1e-3));
        CHECK(angleBetween(m, b) == doctest::Approx((1.0f - t) * whole).epsilon(1e-3));
    }
    // A half turn about Y: halfway is a quarter turn about Y.
    const Mat4 half = slerpRotation(Mat4{}, rotationY(kPi), 0.5f);
    CHECK(std::fabs(transformDir(half, {0.0f, 1.0f, 0.0f}).y - 1.0f) < 1e-3f);
    CHECK(angleBetween(Mat4{}, half) == doctest::Approx(0.5f * kPi).epsilon(1e-3));
}

TEST_CASE("ik: a limb eases into full extension instead of snapping straight") {
    const Vec3 hip{0.0f, 0.5f, 0.0f};
    const float thigh = 0.15f, shin = 0.15f;
    float lastBend = 0.0f, lastStep = 0.0f;
    for (int i = 0; i <= 40; ++i) {
        // The target goes straight down from 95% to 105% of the leg's length.
        const float d = (thigh + shin) * (0.95f + 0.1f * static_cast<float>(i) / 40.0f);
        const TwoBoneIk ik = solveTwoBone(hip, hip - Vec3{0.0f, d, 0.0f}, thigh, shin, {0.0f, 0.0f, -1.0f}, false);
        const float bend = -ik.lower.x;
        CHECK(bend >= 0.0f);
        if (i > 0) {
            const float step = lastBend - bend;
            CHECK(step >= -1e-5f);                       // straightening all the way
            if (i > 1) CHECK(step < lastStep + 0.01f);    // ...ever more slowly, never a snap
            lastStep = step;
        }
        lastBend = bend;
    }
}

TEST_CASE("ik: a two-bone leg reaches its target with the knee forward, and stretches toward far ones") {
    const Vec3 hip{0.1f, 0.4f, 0.0f};
    const float thigh = 0.16f, shin = 0.15f;
    const Vec3 forward{0.0f, 0.0f, -1.0f};
    for (const Vec3 target : {Vec3{0.1f, 0.15f, -0.08f}, Vec3{0.12f, 0.2f, 0.12f}, Vec3{0.05f, 0.25f, -0.15f},
                              Vec3{0.1f, 0.12f, 0.0f}, Vec3{0.2f, 0.3f, 0.05f}}) {
        INFO(target.x << " " << target.y << " " << target.z);
        const TwoBoneIk ik = solveTwoBone(hip, target, thigh, shin, forward, false);
        CHECK(ik.reached);
        checkNear(limbEnd(hip, ik, thigh, shin), target, 1e-3f);
        checkNear(limbJoint(hip, ik, thigh), ik.joint, 1e-3f);
        // The knee bends back (x < 0) and points forward: in front of the hip-ankle line.
        CHECK(ik.lower.x < 0.0f);
        const Vec3 mid = (hip + target) * 0.5f;
        CHECK(ik.joint.z < mid.z);
        CHECK(ik.lower.y == 0.0f);
    }
    // Out of reach: straight toward it, just short of full length, not reached.
    const TwoBoneIk far = solveTwoBone(hip, {0.1f, -0.5f, 0.0f}, thigh, shin, forward, false);
    CHECK_FALSE(far.reached);
    const Vec3 end = limbEnd(hip, far, thigh, shin);
    CHECK(length(end - hip) == doctest::Approx((thigh + shin) * 0.999f).epsilon(1e-3));
    CHECK(end.y < hip.y);
    CHECK(std::fabs(end.x - hip.x) < 1e-3f);
    // At rest (the target straight below at nearly full length) the limb barely bends.
    const TwoBoneIk rest = solveTwoBone(hip, hip - Vec3{0.0f, (thigh + shin) * 0.99f, 0.0f}, thigh, shin, forward, false);
    CHECK(std::fabs(rest.upper.y) < 1e-3f);
    CHECK(std::fabs(rest.upper.z) < 1e-3f);
    CHECK(rest.lower.x > -0.4f);
}

TEST_CASE("ik: an arm bends its elbow forward, the joint pointing back") {
    const Vec3 shoulder{0.2f, 0.7f, 0.0f};
    const float upper = 0.12f, fore = 0.14f;
    const Vec3 hand{0.22f, 0.62f, -0.15f};  // up in front of the chest
    const TwoBoneIk ik = solveTwoBone(shoulder, hand, upper, fore, {0.0f, 0.0f, 1.0f}, true);
    CHECK(ik.reached);
    checkNear(limbEnd(shoulder, ik, upper, fore), hand, 1e-3f);
    CHECK(ik.lower.x > 0.5f);
    CHECK(ik.joint.z > (shoulder.z + hand.z) * 0.5f);
}

TEST_CASE("ik: a planted foot stays put while the hip moves over it") {
    // Over a stance the hip travels forward and bobs; re-solving every step keeps the
    // ankle exactly on the planted spot and the knee always forward.
    const Vec3 ankle{0.1f, 0.08f, 0.0f};
    const float thigh = 0.15f, shin = 0.15f;
    for (int i = 0; i <= 20; ++i) {
        const float t = static_cast<float>(i) / 20.0f;
        const Vec3 hip{0.1f, 0.34f + 0.015f * std::sin(t * kPi), engine::lerp(0.12f, -0.12f, t)};
        const TwoBoneIk ik = solveTwoBone(hip, ankle, thigh, shin, {0.0f, 0.0f, -1.0f}, false);
        CHECK(ik.reached);
        checkNear(limbEnd(hip, ik, thigh, shin), ankle, 1e-3f);
        CHECK(ik.lower.x <= 0.0f);
    }
}

TEST_CASE("skinning: vertices blend two bones by weight, and rigid ones follow one") {
    Rig rig;
    const int upper = rig.addBone("upper", -1, {0.0f, 1.0f, 0.0f});
    const int lower = rig.addBone("lower", upper, {0.0f, -0.5f, 0.0f});
    MeshData part;
    part.addEllipsoid({0.0f, 0.5f, 0.0f}, {0.1f, 0.5f, 0.1f}, flatSurface({200, 200, 200, 255}), 8, 8);
    SkinnedMeshData mesh;
    mesh.append(part, Mat4{}, [&](Vec3 p) {
        const float w = clamp((0.6f - p.y) / 0.2f, 0.0f, 1.0f);
        return SkinWeights{upper, lower, w, p.y > 0.9f ? 0.0f : 1.0f};
    });
    SkinnedMeshData rigid;
    rigid.append(part, lower);
    for (const SkinnedVertex& v : rigid.vertices) {
        CHECK(v.bone == lower);
        CHECK(v.bone2 == lower);
        CHECK(v.weight == 0);
        CHECK(v.color.a == 0);  // full outline
    }

    Pose pose(rig.size());
    pose.rotation[static_cast<std::size_t>(lower)] = {kPi * 0.5f, 0.0f, 0.0f};  // the elbow bends 90 degrees
    std::vector<Mat4> transforms(rig.size()), skin(rig.size());
    boneTransforms(rig, pose, transforms);
    skinMatrices(rig, transforms, skin);
    int blended = 0;
    for (const SkinnedVertex& v : mesh.vertices) {
        const Vec3 p = skinnedPosition(v, skin);
        if (v.position.y > 0.6f) {
            checkNear(p, v.position);  // above the joint's zone: the upper bone, unmoved
            CHECK(v.weight == 0);
        } else if (v.position.y < 0.4f) {
            // Below it: carried by the lower bone, around the joint at y = 0.5.
            checkNear(p, transformPoint(skin[static_cast<std::size_t>(lower)], v.position));
            CHECK(v.weight == 255);
        } else {
            ++blended;
            const Vec3 a = v.position, b = transformPoint(skin[static_cast<std::size_t>(lower)], v.position);
            const float w = static_cast<float>(v.weight) / 255.0f;
            checkNear(p, a * (1.0f - w) + b * w, 1e-4f);
        }
        if (v.position.y > 0.9f) CHECK(v.color.a == 255);  // no outline there
    }
    CHECK(blended > 0);
}
