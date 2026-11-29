#include <doctest/doctest.h>

#include "engine/math/frustum.h"
#include "engine/math/scalar.h"

using namespace engine;

namespace {

// Camera at the origin looking down -Z, 90 degree vertical FOV, square, near 1, far 100.
Frustum testFrustum() {
    return Frustum::fromViewProj(perspective(radians(90), 1.0f, 1.0f, 100.0f) *
                                 lookAt({0, 0, 0}, {0, 0, -1}, {0, 1, 0}));
}

bool boxAt(const Frustum& f, Vec3 center, float half = 0.5f) {
    return f.intersectsBox(center - Vec3{half, half, half}, center + Vec3{half, half, half});
}

}  // namespace

TEST_CASE("Frustum: boxes in front are visible, behind and beyond are not") {
    const Frustum f = testFrustum();
    CHECK(boxAt(f, {0, 0, -10}));
    CHECK_FALSE(boxAt(f, {0, 0, 10}));     // behind the camera
    CHECK_FALSE(boxAt(f, {0, 0, -150}));   // past the far plane
    CHECK_FALSE(boxAt(f, {30, 0, -10}));   // far off to the right (FOV edge at x = 10)
    CHECK_FALSE(boxAt(f, {0, -30, -10}));  // far below
    CHECK(boxAt(f, {9.8f, 0, -10}));       // just inside the right edge
}

TEST_CASE("Frustum: a box straddling a plane still counts as visible") {
    const Frustum f = testFrustum();
    CHECK(boxAt(f, {0, 0, -100}, 2.0f));  // half past the far plane
    CHECK(boxAt(f, {0, 0, 0}, 2.0f));     // around the camera itself
}
