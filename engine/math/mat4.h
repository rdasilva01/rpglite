#pragma once

#include <cmath>

#include "engine/math/vec.h"

namespace engine {

// 4x4 float matrix, column-major (the layout OpenGL expects). Default-constructs to
// identity. Conventions: right-handed, the camera looks down -Z, and clip-space z runs
// from -1 to 1 (GL default). Transforms compose right to left: (T * R) applies R first.
struct Mat4 {
    float m[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

    constexpr float& at(int row, int col) { return m[col * 4 + row]; }
    constexpr float at(int row, int col) const { return m[col * 4 + row]; }
    const float* data() const { return m; }
};

constexpr Mat4 operator*(const Mat4& a, const Mat4& b) {
    Mat4 r;
    for (int col = 0; col < 4; ++col) {
        for (int row = 0; row < 4; ++row) {
            float sum = 0.0f;
            for (int k = 0; k < 4; ++k) {
                sum += a.at(row, k) * b.at(k, col);
            }
            r.at(row, col) = sum;
        }
    }
    return r;
}

constexpr Vec4 operator*(const Mat4& a, Vec4 v) {
    return {
        a.at(0, 0) * v.x + a.at(0, 1) * v.y + a.at(0, 2) * v.z + a.at(0, 3) * v.w,
        a.at(1, 0) * v.x + a.at(1, 1) * v.y + a.at(1, 2) * v.z + a.at(1, 3) * v.w,
        a.at(2, 0) * v.x + a.at(2, 1) * v.y + a.at(2, 2) * v.z + a.at(2, 3) * v.w,
        a.at(3, 0) * v.x + a.at(3, 1) * v.y + a.at(3, 2) * v.z + a.at(3, 3) * v.w,
    };
}

// Point (w = 1) through an affine transform. Does no perspective divide.
constexpr Vec3 transformPoint(const Mat4& a, Vec3 p) {
    const Vec4 r = a * Vec4{p.x, p.y, p.z, 1.0f};
    return {r.x, r.y, r.z};
}

// Direction (w = 0), so translation is ignored.
constexpr Vec3 transformDir(const Mat4& a, Vec3 d) {
    const Vec4 r = a * Vec4{d.x, d.y, d.z, 0.0f};
    return {r.x, r.y, r.z};
}

constexpr Mat4 translation(Vec3 t) {
    Mat4 r;
    r.at(0, 3) = t.x;
    r.at(1, 3) = t.y;
    r.at(2, 3) = t.z;
    return r;
}

constexpr Mat4 scaling(Vec3 s) {
    Mat4 r;
    r.at(0, 0) = s.x;
    r.at(1, 1) = s.y;
    r.at(2, 2) = s.z;
    return r;
}

inline Mat4 rotationX(float radians) {
    const float c = std::cos(radians), s = std::sin(radians);
    Mat4 r;
    r.at(1, 1) = c;
    r.at(1, 2) = -s;
    r.at(2, 1) = s;
    r.at(2, 2) = c;
    return r;
}

inline Mat4 rotationY(float radians) {
    const float c = std::cos(radians), s = std::sin(radians);
    Mat4 r;
    r.at(0, 0) = c;
    r.at(0, 2) = s;
    r.at(2, 0) = -s;
    r.at(2, 2) = c;
    return r;
}

inline Mat4 rotationZ(float radians) {
    const float c = std::cos(radians), s = std::sin(radians);
    Mat4 r;
    r.at(0, 0) = c;
    r.at(0, 1) = -s;
    r.at(1, 0) = s;
    r.at(1, 1) = c;
    return r;
}

// Rotation about an arbitrary axis (normalized here), counter-clockwise looking down the axis.
inline Mat4 rotationAxis(Vec3 axis, float radians) {
    const Vec3 a = normalize(axis);
    const float c = std::cos(radians), s = std::sin(radians), t = 1.0f - c;
    Mat4 r;
    r.at(0, 0) = t * a.x * a.x + c;
    r.at(0, 1) = t * a.x * a.y - s * a.z;
    r.at(0, 2) = t * a.x * a.z + s * a.y;
    r.at(1, 0) = t * a.x * a.y + s * a.z;
    r.at(1, 1) = t * a.y * a.y + c;
    r.at(1, 2) = t * a.y * a.z - s * a.x;
    r.at(2, 0) = t * a.x * a.z - s * a.y;
    r.at(2, 1) = t * a.y * a.z + s * a.x;
    r.at(2, 2) = t * a.z * a.z + c;
    return r;
}

// Perspective projection. A point at distance zNear in front of the camera maps to clip
// z = -1, and one at zFar maps to +1.
inline Mat4 perspective(float fovYRadians, float aspect, float zNear, float zFar) {
    const float f = 1.0f / std::tan(fovYRadians * 0.5f);
    Mat4 r;
    r.at(0, 0) = f / aspect;
    r.at(1, 1) = f;
    r.at(2, 2) = (zFar + zNear) / (zNear - zFar);
    r.at(2, 3) = 2.0f * zFar * zNear / (zNear - zFar);
    r.at(3, 2) = -1.0f;
    r.at(3, 3) = 0.0f;
    return r;
}

// Orthographic projection. For 2D in window pixels with y pointing down, use
// orthographic(0, width, height, 0, -1, 1).
constexpr Mat4 orthographic(float left, float right, float bottom, float top, float zNear, float zFar) {
    Mat4 r;
    r.at(0, 0) = 2.0f / (right - left);
    r.at(1, 1) = 2.0f / (top - bottom);
    r.at(2, 2) = -2.0f / (zFar - zNear);
    r.at(0, 3) = -(right + left) / (right - left);
    r.at(1, 3) = -(top + bottom) / (top - bottom);
    r.at(2, 3) = -(zFar + zNear) / (zFar - zNear);
    return r;
}

// View matrix: moves the eye to the origin, looking down -Z toward target.
inline Mat4 lookAt(Vec3 eye, Vec3 target, Vec3 up) {
    const Vec3 f = normalize(target - eye);
    const Vec3 s = normalize(cross(f, up));
    const Vec3 u = cross(s, f);
    Mat4 r;
    r.at(0, 0) = s.x;
    r.at(0, 1) = s.y;
    r.at(0, 2) = s.z;
    r.at(0, 3) = -dot(s, eye);
    r.at(1, 0) = u.x;
    r.at(1, 1) = u.y;
    r.at(1, 2) = u.z;
    r.at(1, 3) = -dot(u, eye);
    r.at(2, 0) = -f.x;
    r.at(2, 1) = -f.y;
    r.at(2, 2) = -f.z;
    r.at(2, 3) = dot(f, eye);
    return r;
}

}  // namespace engine
