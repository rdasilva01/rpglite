#include <doctest/doctest.h>

#include <cmath>
#include <vector>

#include "engine/anim/rig.h"
#include "engine/math/mat4.h"
#include "engine/math/scalar.h"

using namespace engine;

namespace {

void checkNear(Vec3 a, Vec3 b, float eps = 1e-4f) {
    CHECK(a.x == doctest::Approx(b.x).epsilon(eps).scale(1.0));
    CHECK(a.y == doctest::Approx(b.y).epsilon(eps).scale(1.0));
    CHECK(a.z == doctest::Approx(b.z).epsilon(eps).scale(1.0));
}

void checkNear(const Mat4& a, const Mat4& b, float eps = 1e-5f) {
    for (int i = 0; i < 16; ++i) CHECK(a.m[i] == doctest::Approx(b.m[i]).epsilon(eps).scale(1.0));
}

// A small biped: root at the hips, a torso, two arms hanging from the shoulders.
Rig biped() {
    Rig rig;
    const int root = rig.addBone("root", -1, {0.0f, 1.0f, 0.0f});
    const int body = rig.addBone("body", root, {0.0f, 0.1f, 0.0f});
    rig.addBone("arm_l", body, {-0.3f, 0.4f, 0.0f});
    rig.addBone("arm_r", body, {0.3f, 0.4f, 0.0f});
    rig.addBone("leg_l", root, {-0.1f, 0.0f, 0.0f});
    rig.addSocket("hand_l", rig.bone("arm_l"), {0.0f, -0.5f, 0.0f});
    rig.addSocket("hand_r", rig.bone("arm_r"), {0.0f, -0.5f, 0.0f});
    return rig;
}

}  // namespace

TEST_CASE("rig: eulerRotation is Rz * Ry * Rx") {
    for (const Vec3 e : {Vec3{0.3f, 0.0f, 0.0f}, Vec3{0.0f, -0.7f, 0.0f}, Vec3{0.0f, 0.0f, 1.1f}, Vec3{0.4f, -0.9f, 0.25f}}) {
        checkNear(eulerRotation(e), rotationZ(e.z) * rotationY(e.y) * rotationX(e.x));
    }
}

TEST_CASE("rig: bones find their names, rest pivots add up, and the rest pose skins nothing") {
    const Rig rig = biped();
    CHECK(rig.size() == 5);
    CHECK(rig.bone("arm_r") == 3);
    CHECK(rig.bone("tail") == -1);
    CHECK(rig.socket("hand_r") == 1);
    checkNear(rig.restPivot(rig.bone("arm_r")), {0.3f, 1.5f, 0.0f});

    Pose pose(rig.size());
    std::vector<Mat4> transforms(rig.size()), skin(rig.size());
    boneTransforms(rig, pose, transforms);
    skinMatrices(rig, transforms, skin);
    for (const Mat4& m : skin) checkNear(m, Mat4{});
    checkNear(transformPoint(transforms[3], {}), {0.3f, 1.5f, 0.0f});
}

TEST_CASE("rig: a child follows its parent, and the root offset moves everything") {
    const Rig rig = biped();
    Pose pose(rig.size());
    pose.rotation[static_cast<std::size_t>(rig.bone("body"))] = {0.0f, kPi * 0.5f, 0.0f};  // turn the torso left 90 degrees
    pose.rootOffset = {0.0f, 0.2f, 0.0f};
    std::vector<Mat4> transforms(rig.size()), skin(rig.size());
    boneTransforms(rig, pose, transforms);
    skinMatrices(rig, transforms, skin);
    // The right shoulder (x +0.3) swings round to z +0.3 (rotationY: +x goes to -z... check by matrix).
    const Vec3 expected = Vec3{0.0f, 1.3f, 0.0f} + transformDir(rotationY(kPi * 0.5f), {0.3f, 0.4f, 0.0f});
    checkNear(transformPoint(transforms[3], {}), expected);
    // A rest-pose vertex on the right hand lands where the posed hand is.
    const Vec3 restHand{0.3f, 1.0f, 0.0f};
    checkNear(transformPoint(skin[3], restHand), transformPoint(socketTransform(rig, transforms, rig.socket("hand_r")), {}));
    // The leg hangs off the root only: it just rises with the offset.
    checkNear(transformPoint(skin[4], {-0.1f, 0.5f, 0.0f}), {-0.1f, 0.7f, 0.0f});
}

TEST_CASE("rig: mirrored rotations on mirrored limbs give mirrored hands") {
    const Rig rig = biped();
    for (const Vec3 swing : {Vec3{0.6f, 0.0f, 0.18f}, Vec3{-0.4f, 0.3f, 0.5f}, Vec3{1.2f, -0.8f, -0.2f}}) {
        Pose pose(rig.size());
        pose.rotation[static_cast<std::size_t>(rig.bone("arm_r"))] = swing;
        pose.rotation[static_cast<std::size_t>(rig.bone("arm_l"))] = mirrorRotation(swing);
        const Mat4 right = socketTransform(rig, pose, rig.socket("hand_r"));
        const Mat4 left = socketTransform(rig, pose, rig.socket("hand_l"));
        const Vec3 r = transformPoint(right, {}), l = transformPoint(left, {});
        checkNear(l, {-r.x, r.y, r.z});
        // Orientation mirrors too: the hand's "forward" axis.
        const Vec3 rf = transformDir(right, {0.0f, 0.0f, -1.0f}), lf = transformDir(left, {0.0f, 0.0f, -1.0f});
        checkNear(lf, {-rf.x, rf.y, rf.z});
    }
    // A positive z splay moves the right hand out (+x) and a positive x swing moves it forward (-z).
    Pose pose(rig.size());
    pose.rotation[3] = {0.0f, 0.0f, 0.3f};
    CHECK(transformPoint(socketTransform(rig, pose, 1), {}).x > 0.3f);
    pose.rotation[3] = {0.5f, 0.0f, 0.0f};
    CHECK(transformPoint(socketTransform(rig, pose, 1), {}).z < -0.1f);
}

TEST_CASE("rig: masks pick subtrees, layers blend and add per bone") {
    const Rig rig = biped();
    const BoneMask arm = subtreeMask(rig, rig.bone("arm_r"));
    CHECK(arm == BoneMask{0, 0, 0, 1, 0});
    const BoneMask body = subtreeMask(rig, rig.bone("body"));
    CHECK(body == BoneMask{0, 1, 1, 1, 0});
    CHECK(subtreeMask(rig, rig.bone("body"), false) == BoneMask{0, 1, 0, 0, 0});
    CHECK(maskUnion(arm, subtreeMask(rig, rig.bone("leg_l"))) == BoneMask{0, 0, 0, 1, 1});

    Pose base(rig.size());
    base.rotation[3] = {0.2f, 0.0f, 0.1f};
    base.rotation[2] = {-0.2f, 0.0f, -0.1f};
    Pose swing(rig.size());
    swing.rotation[3] = {-1.0f, 0.0f, 0.5f};
    swing.rotation[2] = {9.0f, 9.0f, 9.0f};  // masked out

    Pose half = base;
    blendPose(half, swing, 0.5f, arm);
    checkNear(half.rotation[3], {-0.4f, 0.0f, 0.3f});
    checkNear(half.rotation[2], base.rotation[2]);

    Pose full = base;
    blendPose(full, swing, 1.0f, arm);
    checkNear(full.rotation[3], swing.rotation[3]);

    Pose added = base;
    addPose(added, swing, 0.5f, arm);
    checkNear(added.rotation[3], {-0.3f, 0.0f, 0.35f});
    checkNear(added.rotation[2], base.rotation[2]);

    Pose all = base;  // no mask: every bone
    blendPose(all, swing, 1.0f);
    checkNear(all.rotation[2], swing.rotation[2]);
}

TEST_CASE("rig: per-bone scale squashes around the pivot, carries to children, and keeps normals right") {
    // A blob: root at the ground, a body above it, an eye bone on the body's front.
    Rig rig;
    const int root = rig.addBone("root", -1, {0.0f, 0.0f, 0.0f});
    const int body = rig.addBone("body", root, {0.0f, 0.0f, 0.0f});
    const int eye = rig.addBone("eye", body, {0.0f, 0.5f, -0.5f});
    Pose pose(rig.size());
    CHECK(pose.scale.size() == rig.size());
    pose.scale[static_cast<std::size_t>(body)] = {1.25f, 0.64f, 1.25f};  // squashed
    std::vector<Mat4> transforms(rig.size()), skin(rig.size());
    boneTransforms(rig, pose, transforms);
    skinMatrices(rig, transforms, skin);
    // Points scale around the body's pivot (the ground); the eye rides along.
    checkNear(transformPoint(skin[static_cast<std::size_t>(body)], {0.4f, 1.0f, 0.0f}), {0.5f, 0.64f, 0.0f});
    checkNear(transformPoint(transforms[static_cast<std::size_t>(eye)], {}), {0.0f, 0.32f, -0.625f});

    // Normals: perpendicular to the squashed surface. On a unit sphere around the origin a
    // point's normal is the point p; scaled by s, the point is s * p on the ellipsoid
    // x^2/sx^2 + ..., whose gradient there is p / s.
    const Vec3 p = normalize(Vec3{0.6f, 0.5f, -0.3f});
    const Vec3 s = pose.scale[static_cast<std::size_t>(body)];
    const Vec3 expected = normalize(Vec3{p.x / s.x, p.y / s.y, p.z / s.z});
    // ...which is perpendicular to the surface's tangents, moved by the same matrix.
    const Vec3 tangent = normalize(cross(p, Vec3{0.0f, 1.0f, 0.0f}));
    CHECK(dot(skinNormal(skin[static_cast<std::size_t>(body)], p),
              transformDir(skin[static_cast<std::size_t>(body)], tangent)) == doctest::Approx(0.0f).epsilon(1e-5).scale(1.0));
    checkNear(normalize(skinNormal(skin[static_cast<std::size_t>(body)], p)), expected);
    // Rigid matrices keep normals as they are (rotated).
    const Mat4 r = rotationY(0.7f) * translation({1.0f, 2.0f, 3.0f});
    checkNear(normalize(skinNormal(r, p)), transformDir(r, p));

    // Layers blend scales, and add their difference from 1.
    Pose base(rig.size()), layer(rig.size());
    layer.scale[1] = {2.0f, 0.5f, 1.0f};
    blendPose(base, layer, 0.5f);
    checkNear(base.scale[1], {1.5f, 0.75f, 1.0f});
    Pose added(rig.size());
    addPose(added, layer, 0.5f);
    checkNear(added.scale[1], {1.5f, 0.75f, 1.0f});
    addPose(added, layer, 1.0f);
    checkNear(added.scale[1], {2.5f, 0.25f, 1.0f});
    // A pose without scales (default-constructed, then rotation only) still works.
    Pose bare;
    bare.rotation.assign(rig.size(), Vec3{});
    boneTransforms(rig, bare, transforms);
    checkNear(transformPoint(transforms[static_cast<std::size_t>(eye)], {}), {0.0f, 0.5f, -0.5f});
}
