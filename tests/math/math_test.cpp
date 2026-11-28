#include <doctest/doctest.h>

#include "engine/math/mat4.h"
#include "engine/math/scalar.h"
#include "engine/math/vec.h"

using namespace engine;

namespace {

void checkVec(Vec3 actual, Vec3 expected) {
    CHECK(actual.x == doctest::Approx(expected.x).epsilon(1e-5));
    CHECK(actual.y == doctest::Approx(expected.y).epsilon(1e-5));
    CHECK(actual.z == doctest::Approx(expected.z).epsilon(1e-5));
}

void checkMat(const Mat4& actual, const Mat4& expected) {
    for (int i = 0; i < 16; ++i) {
        CHECK(actual.m[i] == doctest::Approx(expected.m[i]).epsilon(1e-5));
    }
}

}  // namespace

TEST_CASE("Vec3: cross product follows the right-hand rule") {
    checkVec(cross(Vec3{1, 0, 0}, Vec3{0, 1, 0}), Vec3{0, 0, 1});
    checkVec(cross(Vec3{0, 1, 0}, Vec3{0, 0, 1}), Vec3{1, 0, 0});
}

TEST_CASE("Vec3: normalize gives unit length and leaves zero alone") {
    CHECK(length(normalize(Vec3{3, -4, 12})) == doctest::Approx(1.0f));
    checkVec(normalize(Vec3{}), Vec3{});
}

TEST_CASE("Mat4: identity is the multiplicative identity") {
    const Mat4 m = translation({1, 2, 3}) * rotationY(0.7f);
    checkMat(Mat4{} * m, m);
    checkMat(m * Mat4{}, m);
}

TEST_CASE("Mat4: composition applies the right-hand matrix first") {
    // Rotate +X by 90 degrees about Y (giving -Z), then translate.
    const Mat4 m = translation({10, 0, 0}) * rotationY(radians(90));
    checkVec(transformPoint(m, {1, 0, 0}), Vec3{10, 0, -1});
}

TEST_CASE("Mat4: transformDir ignores translation") {
    checkVec(transformDir(translation({5, 5, 5}), {0, 1, 0}), Vec3{0, 1, 0});
}

TEST_CASE("Mat4: axis rotations are counter-clockwise looking down the axis") {
    checkVec(transformPoint(rotationX(radians(90)), {0, 1, 0}), Vec3{0, 0, 1});
    checkVec(transformPoint(rotationY(radians(90)), {0, 0, 1}), Vec3{1, 0, 0});
    checkVec(transformPoint(rotationZ(radians(90)), {1, 0, 0}), Vec3{0, 1, 0});
}

TEST_CASE("Mat4: rotationAxis matches the single-axis rotations") {
    checkMat(rotationAxis({0, 1, 0}, 1.1f), rotationY(1.1f));
    checkMat(rotationAxis({2, 0, 0}, -0.4f), rotationX(-0.4f));
}

TEST_CASE("Mat4: perspective maps the near and far planes to clip z -1 and +1") {
    const Mat4 p = perspective(radians(60), 16.0f / 9.0f, 0.1f, 500.0f);
    const Vec4 nearPoint = p * Vec4{0, 0, -0.1f, 1};
    const Vec4 farPoint = p * Vec4{0, 0, -500.0f, 1};
    CHECK(nearPoint.z / nearPoint.w == doctest::Approx(-1.0f));
    CHECK(farPoint.z / farPoint.w == doctest::Approx(1.0f));
}

TEST_CASE("Mat4: lookAt puts the eye at the origin and the target on -Z") {
    const Vec3 eye{3, 2, 4};
    const Vec3 target{0, 0.5f, 0};
    const Mat4 v = lookAt(eye, target, {0, 1, 0});
    checkVec(transformPoint(v, eye), Vec3{0, 0, 0});
    checkVec(transformPoint(v, target), Vec3{0, 0, -length(target - eye)});
}
