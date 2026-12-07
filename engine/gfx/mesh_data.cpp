#include "engine/gfx/mesh_data.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <utility>

#include "engine/math/hash.h"
#include "engine/math/scalar.h"

namespace engine {
namespace {

// Texture coordinates by box mapping: projected along the axis the normal points most
// toward. On side faces the image's top points up (v grows downward).
Vec2 boxUv(Vec3 p, Vec3 n, float tileSize) {
    const float ax = std::fabs(n.x), ay = std::fabs(n.y), az = std::fabs(n.z);
    Vec2 uv;
    if (ay >= ax && ay >= az) {
        uv = {p.x, p.z};
    } else if (ax >= az) {
        uv = {p.z, -p.y};
    } else {
        uv = {p.x, -p.y};
    }
    return uv / tileSize;
}

// Newell's method: robust even when two corners coincide.
Vec3 polygonNormal(const Vec3* p, int n) {
    Vec3 sum;
    for (int i = 0; i < n; ++i) {
        const Vec3 a = p[i];
        const Vec3 b = p[(i + 1) % n];
        sum.x += (a.y - b.y) * (a.z + b.z);
        sum.y += (a.z - b.z) * (a.x + b.x);
        sum.z += (a.x - b.x) * (a.y + b.y);
    }
    return normalize(sum);
}

// One flat convex polygon (corners counter-clockwise from the front), fan-triangulated.
// Its corners share one normal, so they can share vertices. A double-sided surface also
// gets the mirrored back face. Null uvs means box mapping.
void emitPolygon(MeshData& mesh, const Vec3* p, const Vec2* uvs, int n, const Surface& surface) {
    const Vec3 normal = polygonNormal(p, n);
    const Rgba8 color = vertexColor(surface);
    const auto layer = static_cast<float>(surface.layer);
    for (int side = 0; side < (surface.doubleSided ? 2 : 1); ++side) {
        const Vec3 faceNormal = side == 0 ? normal : -normal;
        const auto base = static_cast<std::uint32_t>(mesh.vertices.size());
        for (int i = 0; i < n; ++i) {
            const Vec2 uv = uvs ? uvs[i] : boxUv(p[i], normal, surface.tileSize);
            mesh.vertices.push_back({p[i], faceNormal, uv, layer, color});
        }
        for (int i = 1; i + 1 < n; ++i) {
            const auto b = static_cast<std::uint32_t>(i);
            if (side == 0) {
                mesh.indices.insert(mesh.indices.end(), {base, base + b, base + b + 1});
            } else {
                mesh.indices.insert(mesh.indices.end(), {base, base + b + 1, base + b});
            }
        }
    }
}

std::uint8_t swayByte(float sway) {
    return static_cast<std::uint8_t>(clamp(sway, 0.0f, 1.0f) * 255.0f + 0.5f);
}

}  // namespace

Rgba8 vertexColor(const Surface& surface) {
    return {surface.color.r, surface.color.g, surface.color.b, swayByte(surface.sway)};
}

void MeshData::addQuad(Vec3 a, Vec3 b, Vec3 c, Vec3 d, const Surface& surface) {
    const float u = length(b - a) / surface.tileSize;
    const float v = length(d - a) / surface.tileSize;
    const Vec3 corners[4] = {a, b, c, d};
    const Vec2 uvs[4] = {{0.0f, v}, {u, v}, {u, 0.0f}, {0.0f, 0.0f}};
    emitPolygon(*this, corners, uvs, 4, surface);
}

void MeshData::addTriangle(Vec3 a, Vec3 b, Vec3 c, const Surface& surface) {
    const Vec3 corners[3] = {a, b, c};
    emitPolygon(*this, corners, nullptr, 3, surface);
}

void MeshData::addPolygon(std::span<const Vec3> corners, const Surface& surface) {
    if (corners.size() < 3) return;
    emitPolygon(*this, corners.data(), nullptr, static_cast<int>(corners.size()), surface);
}

void MeshData::addBox(Vec3 center, Vec3 h, const Surface& surface) {
    const float x0 = center.x - h.x, x1 = center.x + h.x;
    const float y0 = center.y - h.y, y1 = center.y + h.y;
    const float z0 = center.z - h.z, z1 = center.z + h.z;
    addQuad({x0, y0, z1}, {x1, y0, z1}, {x1, y1, z1}, {x0, y1, z1}, surface);  // +Z
    addQuad({x1, y0, z0}, {x0, y0, z0}, {x0, y1, z0}, {x1, y1, z0}, surface);  // -Z
    addQuad({x1, y0, z1}, {x1, y0, z0}, {x1, y1, z0}, {x1, y1, z1}, surface);  // +X
    addQuad({x0, y0, z0}, {x0, y0, z1}, {x0, y1, z1}, {x0, y1, z0}, surface);  // -X
    addQuad({x0, y1, z1}, {x1, y1, z1}, {x1, y1, z0}, {x0, y1, z0}, surface);  // +Y
    addQuad({x0, y0, z0}, {x1, y0, z0}, {x1, y0, z1}, {x0, y0, z1}, surface);  // -Y
}

void MeshData::addEllipsoid(Vec3 center, Vec3 radii, const Surface& surface, int segments, int rings) {
    const auto base = static_cast<std::uint32_t>(vertices.size());
    const float uSpan = kTwoPi * std::max(radii.x, radii.z) / surface.tileSize;
    const float vSpan = kPi * radii.y / surface.tileSize;
    const auto layer = static_cast<float>(surface.layer);
    const Rgba8 color = vertexColor(surface);

    // (rings + 1) x (segments + 1) vertices: the seam column is duplicated so UVs don't wrap.
    for (int i = 0; i <= rings; ++i) {
        const float v = static_cast<float>(i) / static_cast<float>(rings);
        const float theta = v * kPi;  // 0 at the top pole
        for (int j = 0; j <= segments; ++j) {
            const float u = static_cast<float>(j) / static_cast<float>(segments);
            const float phi = u * kTwoPi;
            const Vec3 dir{std::sin(theta) * std::cos(phi), std::cos(theta), std::sin(theta) * std::sin(phi)};
            const Vec3 position = center + dir * radii;
            const Vec3 normal = normalize(Vec3{dir.x / radii.x, dir.y / radii.y, dir.z / radii.z});
            vertices.push_back({position, normal, {u * uSpan, v * vSpan}, layer, color});
        }
    }

    const auto at = [&](int i, int j) { return base + static_cast<std::uint32_t>(i * (segments + 1) + j); };
    for (int i = 0; i < rings; ++i) {
        for (int j = 0; j < segments; ++j) {
            const std::uint32_t a = at(i, j), b = at(i + 1, j), c = at(i + 1, j + 1), d = at(i, j + 1);
            // Counter-clockwise seen from outside. The triangles touching a pole have zero
            // area (two corners coincide); they're harmless.
            indices.insert(indices.end(), {a, d, c, a, c, b});
        }
    }
}

void MeshData::addLathe(std::span<const Vec2> profile, const Surface& surface, int segments) {
    const int n = static_cast<int>(profile.size());
    if (n < 2) return;
    segments = std::max(segments, 3);
    const auto base = static_cast<std::uint32_t>(vertices.size());
    const auto layer = static_cast<float>(surface.layer);
    const Rgba8 color = vertexColor(surface);
    float maxRadius = 0.0f;
    for (const Vec2& p : profile) maxRadius = std::max(maxRadius, p.x);
    const float uSpan = kTwoPi * maxRadius / surface.tileSize;

    float along = 0.0f;  // distance down the profile, for v
    for (int i = 0; i < n; ++i) {
        const Vec2 p = profile[static_cast<std::size_t>(i)];
        if (i > 0) along += length(p - profile[static_cast<std::size_t>(i - 1)]);
        // Normal in the (radius, y) plane: perpendicular to the profile's direction there.
        // A closed end (radius 0) points along the axis.
        Vec2 normal;
        if (p.x <= 0.0f && (i == 0 || i == n - 1)) {
            normal = {0.0f, i == 0 ? 1.0f : -1.0f};
        } else {
            const Vec2 before = profile[static_cast<std::size_t>(std::max(i - 1, 0))];
            const Vec2 after = profile[static_cast<std::size_t>(std::min(i + 1, n - 1))];
            const Vec2 d = after - before;  // runs downward
            normal = normalize(Vec2{-d.y, d.x});
        }
        for (int j = 0; j <= segments; ++j) {
            const float u = static_cast<float>(j) / static_cast<float>(segments);
            const float phi = u * kTwoPi;
            const float c = std::cos(phi), s = std::sin(phi);
            vertices.push_back({{p.x * c, p.y, p.x * s}, normalize(Vec3{normal.x * c, normal.y, normal.x * s}),
                                {u * uSpan, along / surface.tileSize}, layer, color});
        }
    }
    const auto at = [&](int i, int j) { return base + static_cast<std::uint32_t>(i * (segments + 1) + j); };
    for (int i = 0; i + 1 < n; ++i) {
        for (int j = 0; j < segments; ++j) {
            const std::uint32_t a = at(i, j), b = at(i + 1, j), c = at(i + 1, j + 1), d = at(i, j + 1);
            indices.insert(indices.end(), {a, d, c, a, c, b});  // same winding as addEllipsoid
        }
    }
}

Vec3 SweepRing::point(float phi) const {
    const float c = std::cos(phi), s = std::sin(phi);
    const float e = 2.0f / std::max(round, 0.5f);
    const float x = (c < 0.0f ? -1.0f : 1.0f) * std::pow(std::fabs(c), e) * halfWidth;
    const float y = std::pow(std::fabs(s), e) * (s < 0.0f ? -bottom : top);
    return center + right * x + up * y;
}

std::vector<SweepRing> smoothSweep(std::span<const SweepRing> keys, int perSpan) {
    const int n = static_cast<int>(keys.size());
    std::vector<SweepRing> out;
    if (n < 2 || perSpan <= 1) {
        out.assign(keys.begin(), keys.end());
        return out;
    }
    const auto isPole = [](const SweepRing& r) { return r.halfWidth <= 0.0f && r.top <= 0.0f && r.bottom <= 0.0f; };
    const auto spline = [](const auto& p0, const auto& p1, const auto& p2, const auto& p3, float t) {
        const float t2 = t * t, t3 = t2 * t;
        return (p1 * 2.0f + (p2 - p0) * t + (p0 * 2.0f - p1 * 5.0f + p2 * 4.0f - p3) * t2 + (p1 * 3.0f - p0 - p2 * 3.0f + p3) * t3) * 0.5f;
    };
    int start = 0;
    while (start < n) {
        int end = start;  // a run of keys, up to a crisp edge
        while (end + 1 < n && length(keys[static_cast<std::size_t>(end + 1)].center - keys[static_cast<std::size_t>(end)].center) > 1e-6f) ++end;
        const auto key = [&](int k) -> const SweepRing& { return keys[static_cast<std::size_t>(std::clamp(k, start, end))]; };
        for (int k = start; k <= end; ++k) {
            out.push_back(key(k));
            if (k == end) break;
            const SweepRing &a = key(k - 1), &b = key(k), &c = key(k + 1), &d = key(k + 2);
            for (int i = 1; i < perSpan; ++i) {
                const float t = static_cast<float>(i) / static_cast<float>(perSpan);
                SweepRing r = isPole(b) ? c : b;
                r.surface = b.surface;
                const auto size = [&](float SweepRing::* m) {
                    if (isPole(c)) return b.*m * std::sqrt(1.0f - t * t);
                    if (isPole(b)) return c.*m * std::sqrt(1.0f - (1.0f - t) * (1.0f - t));
                    return std::clamp(spline(a.*m, b.*m, c.*m, d.*m, t), std::min(b.*m, c.*m), std::max(b.*m, c.*m));
                };
                r.halfWidth = size(&SweepRing::halfWidth), r.top = size(&SweepRing::top), r.bottom = size(&SweepRing::bottom);
                if (isPole(b) || isPole(c)) {
                    r.center = b.center + (c.center - b.center) * t;
                } else {
                    r.center = spline(a.center, b.center, c.center, d.center, t);
                    r.round = b.round + (c.round - b.round) * t;
                    const Vec3 right = b.right + (c.right - b.right) * t, up = b.up + (c.up - b.up) * t;
                    if (length(right) > 1e-5f) r.right = normalize(right);
                    if (length(up) > 1e-5f) r.up = normalize(up);
                }
                out.push_back(r);
            }
        }
        start = end + 1;
    }
    return out;
}

void MeshData::addSweep(std::span<const SweepRing> rings, std::span<const Surface> surfaces, int segments) {
    const int n = static_cast<int>(rings.size());
    if (n < 2 || surfaces.empty()) return;
    segments = std::max(segments, 3);
    const auto base = static_cast<std::uint32_t>(vertices.size());
    const auto ringAt = [&](int i) -> const SweepRing& { return rings[static_cast<std::size_t>(std::clamp(i, 0, n - 1))]; };
    const auto pole = [&](int i) {
        const SweepRing& r = ringAt(i);
        return r.halfWidth <= 0.0f && r.top <= 0.0f && r.bottom <= 0.0f;
    };
    // Which way the rings turn as seen along the curve: decides the winding.
    float turn = 0.0f, widest = 0.0f;
    for (int i = 0; i + 1 < n; ++i) turn += dot(cross(ringAt(i).right, ringAt(i).up), ringAt(i + 1).center - ringAt(i).center);
    for (const SweepRing& r : rings) widest = std::max({widest, r.halfWidth, r.top, r.bottom});
    const bool flip = turn < 0.0f;

    std::vector<Vec3> points(static_cast<std::size_t>(n * (segments + 1)));
    const auto p = [&](int i, int j) -> Vec3& {
        return points[static_cast<std::size_t>(i * (segments + 1) + ((j % segments) + segments) % segments)];
    };
    for (int i = 0; i < n; ++i) {
        for (int j = 0; j < segments; ++j) {
            p(i, j) = ringAt(i).point(kLoftFullCircle * static_cast<float>(j) / static_cast<float>(segments));
        }
    }
    float along = 0.0f;
    for (int i = 0; i < n; ++i) {
        const SweepRing& r = ringAt(i);
        if (i > 0) along += length(r.center - ringAt(i - 1).center);
        const Surface& surface = surfaces[static_cast<std::size_t>(std::clamp(r.surface, 0, static_cast<int>(surfaces.size()) - 1))];
        const auto layer = static_cast<float>(surface.layer);
        const Rgba8 color = vertexColor(surface);
        const float uSpan = kLoftFullCircle * widest / surface.tileSize;
        // The nearest rings on either side that stand somewhere else (doubled rings are one edge).
        int before = i, after = i;
        while (before > 0 && length(ringAt(before).center - r.center) < 1e-6f) --before;
        while (after < n - 1 && length(ringAt(after).center - r.center) < 1e-6f) ++after;
        for (int j = 0; j <= segments; ++j) {
            Vec3 normal;
            if (pole(i)) {
                // A pole points away from the ring next to it.
                const Vec3 away = r.center - ringAt(i == 0 ? after : before).center;
                normal = length(away) > 1e-7f ? normalize(away) : Vec3{0.0f, 1.0f, 0.0f};
            } else {
                const Vec3 around = p(i, j + 1) - p(i, j - 1);
                const Vec3 forward = (pole(after) ? ringAt(after).center : p(after, j)) -
                                     (pole(before) ? ringAt(before).center : p(before, j));
                normal = cross(around, forward);
                if (flip) normal = normal * -1.0f;
                const Vec3 out = p(i, j) - r.center;
                normal = length(normal) > 1e-12f ? normalize(normal) : (length(out) > 1e-7f ? normalize(out) : r.up);
            }
            const float u = static_cast<float>(j) / static_cast<float>(segments);
            vertices.push_back({p(i, j), normal, {u * uSpan, along / surface.tileSize}, layer, color});
        }
    }
    const auto at = [&](int i, int j) { return base + static_cast<std::uint32_t>(i * (segments + 1) + j); };
    for (int i = 0; i + 1 < n; ++i) {
        for (int j = 0; j < segments; ++j) {
            const std::uint32_t a = at(i, j), b = at(i + 1, j), c = at(i + 1, j + 1), d = at(i, j + 1);
            if (flip) {
                indices.insert(indices.end(), {a, c, d, a, b, c});
            } else {
                indices.insert(indices.end(), {a, d, c, a, c, b});
            }
        }
    }
}

void MeshData::addLoft(std::span<const LoftRing> rings, std::span<const Surface> surfaces, int segments, float arcFrom,
                       float arcTo) {
    const int n = static_cast<int>(rings.size());
    if (n < 2 || surfaces.empty()) return;
    segments = std::max(segments, 3);
    const auto base = static_cast<std::uint32_t>(vertices.size());
    const auto surfaceOf = [&](int i) -> const Surface& {
        const int k = std::clamp(rings[static_cast<std::size_t>(i)].surface, 0, static_cast<int>(surfaces.size()) - 1);
        return surfaces[static_cast<std::size_t>(k)];
    };
    float widest = 0.0f;
    for (const LoftRing& r : rings) widest = std::max({widest, r.rx, r.rz});
    const float arc = arcTo - arcFrom;

    float along = 0.0f;  // distance down the profile, for v
    for (int i = 0; i < n; ++i) {
        const LoftRing& r = rings[static_cast<std::size_t>(i)];
        if (i > 0) {
            const LoftRing& p = rings[static_cast<std::size_t>(i - 1)];
            along += std::hypot(std::max(r.rx, r.rz) - std::max(p.rx, p.rz), r.y - p.y);
        }
        // The slope of the widths along y, from the nearest rings above and below at other
        // heights (rings sharing a height are one edge).
        int up = i, down = i;
        while (up > 0 && rings[static_cast<std::size_t>(up)].y <= r.y + 1e-6f) --up;
        while (down < n - 1 && rings[static_cast<std::size_t>(down)].y >= r.y - 1e-6f) ++down;
        const LoftRing& a = rings[static_cast<std::size_t>(up)];
        const LoftRing& b = rings[static_cast<std::size_t>(down)];
        const float dy = a.y - b.y;
        const float dx = dy > 1e-6f ? (a.rx - b.rx) / dy : 0.0f;
        const float dz = dy > 1e-6f ? (a.rz - b.rz) / dy : 0.0f;
        const bool pole = r.rx <= 0.0f && r.rz <= 0.0f;
        const Surface& surface = surfaceOf(i);
        const auto layer = static_cast<float>(surface.layer);
        const Rgba8 color = vertexColor(surface);
        const float uSpan = arc * widest / surface.tileSize;
        for (int j = 0; j <= segments; ++j) {
            const float u = static_cast<float>(j) / static_cast<float>(segments);
            const float phi = arcFrom + u * arc;
            const float c = std::cos(phi), s = std::sin(phi);
            Vec3 normal;
            if (pole) {
                normal = {0.0f, i == 0 ? 1.0f : (i == n - 1 ? -1.0f : 0.0f), 0.0f};
                if (i != 0 && i != n - 1) normal = {c, 0.0f, s};
            } else {
                // Outward normal of (rx(y) cos phi, y, rz(y) sin phi).
                const float rx = std::max(r.rx, 1e-5f), rz = std::max(r.rz, 1e-5f);
                normal = normalize(Vec3{rz * c, -(rz * dx * c * c + rx * dz * s * s), rx * s});
            }
            vertices.push_back({{r.rx * c, r.y, r.rz * s}, normal, {u * uSpan, along / surface.tileSize}, layer, color});
        }
    }
    const auto at = [&](int i, int j) { return base + static_cast<std::uint32_t>(i * (segments + 1) + j); };
    for (int i = 0; i + 1 < n; ++i) {
        for (int j = 0; j < segments; ++j) {
            const std::uint32_t a = at(i, j), b = at(i + 1, j), c = at(i + 1, j + 1), d = at(i, j + 1);
            indices.insert(indices.end(), {a, d, c, a, c, b});  // same winding as addLathe
        }
    }
}

void MeshData::addCylinder(Vec3 base, float bottomRadius, float topRadius, float height, int sides,
                           const Surface& surface, bool capped) {
    sides = std::max(sides, 3);
    // Corner k sits at angle 2*pi*k/sides, with z = -sin so increasing k runs
    // counter-clockwise seen from above (and left to right seen from outside).
    const auto corner = [&](int k, float radius, float y) {
        const float a = kTwoPi * static_cast<float>(k % sides) / static_cast<float>(sides);
        return Vec3{base.x + radius * std::cos(a), base.y + y, base.z - radius * std::sin(a)};
    };
    const float chord = 2.0f * std::sin(kPi / static_cast<float>(sides)) * 0.5f * (bottomRadius + topRadius);
    const float slant = std::hypot(height, bottomRadius - topRadius);
    const float uStep = chord / surface.tileSize;
    const float vBottom = slant / surface.tileSize;

    for (int k = 0; k < sides; ++k) {
        const float u0 = static_cast<float>(k) * uStep, u1 = u0 + uStep;
        if (topRadius <= 0.0f) {
            const Vec3 p[3] = {corner(k, bottomRadius, 0.0f), corner(k + 1, bottomRadius, 0.0f),
                               Vec3{base.x, base.y + height, base.z}};
            const Vec2 uv[3] = {{u0, vBottom}, {u1, vBottom}, {0.5f * (u0 + u1), 0.0f}};
            emitPolygon(*this, p, uv, 3, surface);
        } else {
            const Vec3 p[4] = {corner(k, bottomRadius, 0.0f), corner(k + 1, bottomRadius, 0.0f),
                               corner(k + 1, topRadius, height), corner(k, topRadius, height)};
            const Vec2 uv[4] = {{u0, vBottom}, {u1, vBottom}, {u1, 0.0f}, {u0, 0.0f}};
            emitPolygon(*this, p, uv, 4, surface);
        }
    }
    if (!capped) return;

    std::vector<Vec3> ring(static_cast<std::size_t>(sides));
    if (topRadius > 0.0f) {
        for (int k = 0; k < sides; ++k) ring[static_cast<std::size_t>(k)] = corner(k, topRadius, height);
        emitPolygon(*this, ring.data(), nullptr, sides, surface);
    }
    if (bottomRadius > 0.0f) {
        for (int k = 0; k < sides; ++k) ring[static_cast<std::size_t>(k)] = corner(sides - k, bottomRadius, 0.0f);
        emitPolygon(*this, ring.data(), nullptr, sides, surface);
    }
}

void MeshData::addCone(Vec3 base, float radius, float height, int sides, const Surface& surface, bool capped) {
    addCylinder(base, radius, 0.0f, height, sides, surface, capped);
}

void MeshData::addDisc(Vec3 center, float radius, int sides, const Surface& surface) {
    sides = std::max(sides, 3);
    std::vector<Vec3> ring(static_cast<std::size_t>(sides));
    for (int k = 0; k < sides; ++k) {
        const float a = kTwoPi * static_cast<float>(k) / static_cast<float>(sides);
        ring[static_cast<std::size_t>(k)] = {center.x + radius * std::cos(a), center.y, center.z - radius * std::sin(a)};
    }
    emitPolygon(*this, ring.data(), nullptr, sides, surface);
}

void MeshData::addIcosphere(Vec3 center, Vec3 radii, const Surface& surface, int subdivisions, float jitter,
                            std::uint32_t seed) {
    const float t = (1.0f + std::sqrt(5.0f)) * 0.5f;
    std::vector<Vec3> corners = {
        {-1, t, 0}, {1, t, 0}, {-1, -t, 0}, {1, -t, 0}, {0, -1, t}, {0, 1, t},
        {0, -1, -t}, {0, 1, -t}, {t, 0, -1}, {t, 0, 1}, {-t, 0, -1}, {-t, 0, 1},
    };
    for (Vec3& c : corners) c = normalize(c);
    using Face = std::array<std::uint32_t, 3>;
    std::vector<Face> faces = {
        {0, 11, 5}, {0, 5, 1}, {0, 1, 7}, {0, 7, 10}, {0, 10, 11}, {1, 5, 9}, {5, 11, 4},
        {11, 10, 2}, {10, 7, 6}, {7, 1, 8}, {3, 9, 4}, {3, 4, 2}, {3, 2, 6}, {3, 6, 8},
        {3, 8, 9}, {4, 9, 5}, {2, 4, 11}, {6, 2, 10}, {8, 6, 7}, {9, 8, 1},
    };

    // Split every face in four. Midpoints are shared between the two faces of an edge,
    // so jitter moves them together and the surface stays closed.
    for (int s = 0; s < subdivisions; ++s) {
        std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint32_t> midpoints;
        const auto midpoint = [&](std::uint32_t a, std::uint32_t b) {
            const std::pair<std::uint32_t, std::uint32_t> key{std::min(a, b), std::max(a, b)};
            const auto found = midpoints.find(key);
            if (found != midpoints.end()) return found->second;
            const auto index = static_cast<std::uint32_t>(corners.size());
            corners.push_back(normalize(corners[a] + corners[b]));
            midpoints.emplace(key, index);
            return index;
        };
        std::vector<Face> split;
        split.reserve(faces.size() * 4);
        for (const Face& f : faces) {
            const std::uint32_t ab = midpoint(f[0], f[1]), bc = midpoint(f[1], f[2]), ca = midpoint(f[2], f[0]);
            split.push_back({f[0], ab, ca});
            split.push_back({f[1], bc, ab});
            split.push_back({f[2], ca, bc});
            split.push_back({ab, bc, ca});
        }
        faces = std::move(split);
    }

    // Wind every face outward on the unit sphere, before jitter can bend anything.
    for (Face& f : faces) {
        const Vec3 a = corners[f[0]], b = corners[f[1]], c = corners[f[2]];
        if (dot(cross(b - a, c - a), a + b + c) < 0.0f) std::swap(f[1], f[2]);
    }

    std::vector<Vec3> points(corners.size());
    for (std::size_t i = 0; i < corners.size(); ++i) {
        const float r = 1.0f + jitter * (2.0f * unitFloat(hashCombine(seed, static_cast<std::uint32_t>(i))) - 1.0f);
        points[i] = center + corners[i] * radii * r;
    }
    for (const Face& f : faces) {
        addTriangle(points[f[0]], points[f[1]], points[f[2]], surface);
    }
}

void MeshData::append(const MeshData& other, const Mat4& m) {
    // Plain float math: chunk meshes stamp tens of thousands of vertices through here,
    // and it has to stay quick in Debug builds too.
    const float* a = m.m;  // column-major: a[col * 4 + row]
    // Inverse transpose of the 3x3 part, up to a positive factor: its columns are the
    // cross products of M's columns, times sign(det) so normals keep pointing out.
    const Vec3 c0{a[0], a[1], a[2]}, c1{a[4], a[5], a[6]}, c2{a[8], a[9], a[10]};
    const float det = dot(c0, cross(c1, c2));
    const float sign = det < 0.0f ? -1.0f : 1.0f;
    const Vec3 n0 = cross(c1, c2) * sign, n1 = cross(c2, c0) * sign, n2 = cross(c0, c1) * sign;

    // Grows by resize, not reserve(): callers append many small meshes, and exact
    // reserves would defeat the vector's geometric growth. Reserve the total up front.
    const std::size_t first = vertices.size();
    const auto base = static_cast<std::uint32_t>(first);
    vertices.resize(first + other.vertices.size());
    LitVertex* out = vertices.data() + first;
    for (const LitVertex& v : other.vertices) {
        const float px = v.position.x, py = v.position.y, pz = v.position.z;
        const float nx = v.normal.x, ny = v.normal.y, nz = v.normal.z;
        *out = v;
        out->position = {a[0] * px + a[4] * py + a[8] * pz + a[12], a[1] * px + a[5] * py + a[9] * pz + a[13],
                         a[2] * px + a[6] * py + a[10] * pz + a[14]};
        const float tx = n0.x * nx + n1.x * ny + n2.x * nz;
        const float ty = n0.y * nx + n1.y * ny + n2.y * nz;
        const float tz = n0.z * nx + n1.z * ny + n2.z * nz;
        const float len2 = tx * tx + ty * ty + tz * tz;
        const float inv = len2 > 0.0f ? 1.0f / std::sqrt(len2) : 0.0f;
        out->normal = {tx * inv, ty * inv, tz * inv};
        ++out;
    }

    const std::size_t firstIndex = indices.size();
    indices.resize(firstIndex + other.indices.size());
    std::uint32_t* idx = indices.data() + firstIndex;
    const bool flip = det < 0.0f;  // a mirror flips the winding back
    for (std::size_t i = 0; i + 2 < other.indices.size(); i += 3) {
        idx[i] = base + other.indices[i];
        idx[i + 1] = base + other.indices[flip ? i + 2 : i + 1];
        idx[i + 2] = base + other.indices[flip ? i + 1 : i + 2];
    }
}

void MeshData::append(const MeshData& other) {
    append(other, Mat4{});
}

void MeshData::fadeSwayToBase(float height, std::size_t firstVertex) {
    for (std::size_t i = firstVertex; i < vertices.size(); ++i) {
        LitVertex& v = vertices[i];
        const float f = height > 0.0f ? clamp(v.position.y / height, 0.0f, 1.0f) : 1.0f;
        v.color.a = static_cast<std::uint8_t>(static_cast<float>(v.color.a) * f + 0.5f);
    }
}

void MeshData::blendNormals(Vec3 direction, float amount, std::size_t firstVertex) {
    const Vec3 d = normalize(direction);
    for (std::size_t i = firstVertex; i < vertices.size(); ++i) {
        LitVertex& v = vertices[i];
        v.normal = normalize(v.normal * (1.0f - amount) + d * amount);
    }
}

void MeshData::clear() {
    vertices.clear();
    indices.clear();
}

}  // namespace engine
