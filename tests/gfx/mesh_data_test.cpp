#include <doctest/doctest.h>

#include <cmath>
#include <map>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "engine/gfx/mesh_data.h"
#include "engine/math/mat4.h"
#include "engine/math/scalar.h"

using namespace engine;

TEST_CASE("MeshData: addBox makes 6 flat faces, all wound counter-clockwise and facing outward") {
    MeshData mesh;
    const Vec3 center{1, 2, 3};
    mesh.addBox(center, {0.5f, 1.0f, 2.0f}, {});
    REQUIRE(mesh.vertices.size() == 24);
    REQUIRE(mesh.indices.size() == 36);

    for (std::size_t t = 0; t < mesh.indices.size(); t += 3) {
        const LitVertex& a = mesh.vertices[mesh.indices[t]];
        const LitVertex& b = mesh.vertices[mesh.indices[t + 1]];
        const LitVertex& c = mesh.vertices[mesh.indices[t + 2]];
        // Winding (counter-clockwise = front) agrees with the stored normal...
        const Vec3 windingNormal = normalize(cross(b.position - a.position, c.position - a.position));
        CHECK(dot(windingNormal, a.normal) == doctest::Approx(1.0f));
        // ...and the normal points away from the box center.
        const Vec3 triangleCenter = (a.position + b.position + c.position) / 3.0f;
        CHECK(dot(a.normal, triangleCenter - center) > 0.0f);
        // Flat shading: all three corners share the face normal.
        CHECK(dot(a.normal, b.normal) == doctest::Approx(1.0f));
        CHECK(dot(a.normal, c.normal) == doctest::Approx(1.0f));
    }
}

TEST_CASE("MeshData: addEllipsoid is closed, wound outward, with unit normals pointing out") {
    MeshData mesh;
    const Vec3 center{1, 2, 3};
    const Vec3 radii{0.5f, 1.0f, 0.3f};
    mesh.addEllipsoid(center, radii, {}, 12, 8);
    REQUIRE(mesh.vertices.size() == 13u * 9u);
    REQUIRE(mesh.indices.size() == 12u * 8u * 6u);

    for (const LitVertex& v : mesh.vertices) {
        const Vec3 local = v.position - center;
        // On the surface: (x/a)^2 + (y/b)^2 + (z/c)^2 = 1.
        const float k = local.x * local.x / (radii.x * radii.x) + local.y * local.y / (radii.y * radii.y) +
                        local.z * local.z / (radii.z * radii.z);
        REQUIRE(k == doctest::Approx(1.0f).epsilon(1e-4));
        REQUIRE(length(v.normal) == doctest::Approx(1.0f));
        REQUIRE(dot(v.normal, local) > 0.0f);
    }

    int checked = 0;
    for (std::size_t t = 0; t < mesh.indices.size(); t += 3) {
        const Vec3 a = mesh.vertices[mesh.indices[t]].position;
        const Vec3 b = mesh.vertices[mesh.indices[t + 1]].position;
        const Vec3 c = mesh.vertices[mesh.indices[t + 2]].position;
        const Vec3 n = cross(b - a, c - a);
        if (length(n) < 1e-6f) continue;  // zero-area triangle at a pole
        const Vec3 triangleCenter = (a + b + c) / 3.0f;
        REQUIRE(dot(n, triangleCenter - center) > 0.0f);  // counter-clockwise from outside
        ++checked;
    }
    CHECK(checked >= 12 * 8 * 2 - 2 * 12);  // everything except the pole triangles
}

TEST_CASE("MeshData: quad UVs keep textures upright and repeat every tileSize units") {
    MeshData mesh;
    // A 3 x 2 wall facing +Z, textured at 1 repeat per 0.5 units.
    mesh.addQuad({0, 0, 0}, {3, 0, 0}, {3, 2, 0}, {0, 2, 0}, texturedSurface(4, 0.5f));
    REQUIRE(mesh.vertices.size() == 4);
    const auto uv = [&](int i) { return mesh.vertices[static_cast<std::size_t>(i)].uv; };
    // Top-left corner (d) is v = 0, the image's top row. Bottom edge is v = 2 / 0.5 = 4.
    CHECK(uv(3).x == 0.0f);
    CHECK(uv(3).y == 0.0f);
    CHECK(uv(0).y == doctest::Approx(4.0f));
    CHECK(uv(1).x == doctest::Approx(6.0f));
    CHECK(mesh.vertices[0].layer == 4.0f);
}

TEST_CASE("MeshData: shapes append, with indices offset past existing vertices") {
    MeshData mesh;
    mesh.addQuad({0, 0, 0}, {1, 0, 0}, {1, 0, -1}, {0, 0, -1}, {});
    mesh.addBox({}, {1, 1, 1}, {});
    CHECK(mesh.vertices.size() == 4 + 24);
    CHECK(mesh.indices.size() == 6 + 36);
    CHECK(mesh.indices[6] == 4);
    CHECK(mesh.vertices[0].normal.y == doctest::Approx(1.0f));  // floor quad faces up
}

namespace {

// Every triangle: counter-clockwise winding agrees with the stored (flat) normal, and
// faces away from `inside`. Returns the number of non-degenerate triangles.
int checkFlatAndOutward(const MeshData& mesh, Vec3 inside) {
    int count = 0;
    for (std::size_t t = 0; t < mesh.indices.size(); t += 3) {
        const LitVertex& a = mesh.vertices[mesh.indices[t]];
        const LitVertex& b = mesh.vertices[mesh.indices[t + 1]];
        const LitVertex& c = mesh.vertices[mesh.indices[t + 2]];
        const Vec3 n = cross(b.position - a.position, c.position - a.position);
        if (length(n) < 1e-7f) continue;
        REQUIRE(dot(normalize(n), a.normal) == doctest::Approx(1.0f).epsilon(1e-3));
        REQUIRE(dot(a.normal, b.normal) == doctest::Approx(1.0f).epsilon(1e-4));
        REQUIRE(dot(a.normal, c.normal) == doctest::Approx(1.0f).epsilon(1e-4));
        const Vec3 centroid = (a.position + b.position + c.position) / 3.0f;
        REQUIRE(dot(a.normal, centroid - inside) > 0.0f);
        ++count;
    }
    return count;
}

// A closed surface uses every edge exactly once in each direction.
bool isClosed(const MeshData& mesh) {
    const auto key = [](Vec3 p) {
        return std::to_string(std::lround(p.x * 1e4f)) + "," + std::to_string(std::lround(p.y * 1e4f)) + "," +
               std::to_string(std::lround(p.z * 1e4f));
    };
    std::map<std::pair<std::string, std::string>, int> edges;
    for (std::size_t t = 0; t < mesh.indices.size(); t += 3) {
        for (std::size_t e = 0; e < 3; ++e) {
            const Vec3 a = mesh.vertices[mesh.indices[t + e]].position;
            const Vec3 b = mesh.vertices[mesh.indices[t + (e + 1) % 3]].position;
            ++edges[{key(a), key(b)}];
        }
    }
    for (const auto& [edge, count] : edges) {
        const auto reverse = edges.find({edge.second, edge.first});
        if (count != 1 || reverse == edges.end() || reverse->second != 1) return false;
    }
    return true;
}

}  // namespace

TEST_CASE("MeshData: addCylinder makes a closed, flat-shaded, outward prism") {
    MeshData mesh;
    const Vec3 base{2, 1, -3};
    mesh.addCylinder(base, 0.5f, 0.3f, 2.0f, 6, {});
    CHECK(checkFlatAndOutward(mesh, base + Vec3{0, 1, 0}) == 6 * 2 + 4 + 4);  // sides + two hexagon caps
    CHECK(isClosed(mesh));
    for (const LitVertex& v : mesh.vertices) {
        CHECK(v.position.y >= base.y - 1e-5f);
        CHECK(v.position.y <= base.y + 2.0f + 1e-5f);
    }

    MeshData open;
    open.addCylinder(base, 0.5f, 0.5f, 1.0f, 5, {}, false);
    CHECK(open.indices.size() == 5u * 6u);  // sides only
}

TEST_CASE("MeshData: addCone and addDisc") {
    MeshData cone;
    cone.addCone({0, 0, 0}, 1.0f, 2.0f, 7, {});
    CHECK(checkFlatAndOutward(cone, {0, 0.5f, 0}) == 7 + 5);  // sides + heptagon bottom
    CHECK(isClosed(cone));

    MeshData disc;
    disc.addDisc({1, 2, 3}, 0.5f, 5, {});
    CHECK(disc.vertices.size() == 5u);
    CHECK(disc.indices.size() == 3u * 3u);
    for (const LitVertex& v : disc.vertices) CHECK(v.normal.y == doctest::Approx(1.0f));
}

TEST_CASE("MeshData: addIcosphere is closed and outward, and its jitter is deterministic") {
    const Vec3 center{1, 2, 3};
    for (int subdivisions = 0; subdivisions <= 2; ++subdivisions) {
        MeshData mesh;
        mesh.addIcosphere(center, {1.0f, 0.7f, 1.2f}, {}, subdivisions, 0.2f, 99);
        const int faces = 20 * (1 << (2 * subdivisions));
        CHECK(mesh.indices.size() == static_cast<std::size_t>(faces) * 3u);
        CHECK(checkFlatAndOutward(mesh, center) == faces);
        CHECK(isClosed(mesh));
    }

    MeshData a, b, c;
    a.addIcosphere({}, {1, 1, 1}, {}, 1, 0.25f, 7);
    b.addIcosphere({}, {1, 1, 1}, {}, 1, 0.25f, 7);
    c.addIcosphere({}, {1, 1, 1}, {}, 1, 0.25f, 8);
    bool same = true, different = false;
    for (std::size_t i = 0; i < a.vertices.size(); ++i) {
        same = same && a.vertices[i].position.x == b.vertices[i].position.x &&
               a.vertices[i].position.y == b.vertices[i].position.y;
        different = different || a.vertices[i].position.x != c.vertices[i].position.x;
    }
    CHECK(same);
    CHECK(different);
}

TEST_CASE("MeshData: double-sided surfaces add a mirrored back face") {
    MeshData mesh;
    mesh.addTriangle({0, 0, 0}, {1, 0, 0}, {0, 1, 0}, doubleSided(Surface{}));
    REQUIRE(mesh.vertices.size() == 6u);
    REQUIRE(mesh.indices.size() == 6u);
    CHECK(mesh.vertices[0].normal.z == doctest::Approx(1.0f));
    CHECK(mesh.vertices[3].normal.z == doctest::Approx(-1.0f));
    const auto winding = [&](std::size_t t) {
        const Vec3 a = mesh.vertices[mesh.indices[t]].position;
        const Vec3 b = mesh.vertices[mesh.indices[t + 1]].position;
        const Vec3 c = mesh.vertices[mesh.indices[t + 2]].position;
        return normalize(cross(b - a, c - a));
    };
    CHECK(winding(0).z == doctest::Approx(1.0f));
    CHECK(winding(3).z == doctest::Approx(-1.0f));
}

TEST_CASE("MeshData: append transforms positions and normals, and keeps mirrored meshes outward") {
    MeshData prop;
    prop.addBox({0, 0.5f, 0}, {0.5f, 0.5f, 0.5f}, texturedSurface(3, 0.5f));

    // Rotate 90 degrees about Y, scale non-uniformly, then move.
    const Mat4 m = translation({10, 0, 5}) * rotationY(kPi * 0.5f) * scaling({2, 1, 1});
    MeshData world;
    world.addQuad({0, 0, 0}, {1, 0, 0}, {1, 0, -1}, {0, 0, -1}, {});
    world.append(prop, m);
    REQUIRE(world.vertices.size() == 4u + prop.vertices.size());
    CHECK(world.indices[6] == 4u);  // offset past the existing quad
    for (std::size_t i = 0; i < prop.vertices.size(); ++i) {
        const LitVertex& in = prop.vertices[i];
        const LitVertex& out = world.vertices[4 + i];
        const Vec3 expected = transformPoint(m, in.position);
        CHECK(out.position.x == doctest::Approx(expected.x));
        CHECK(out.position.y == doctest::Approx(expected.y));
        CHECK(out.position.z == doctest::Approx(expected.z));
        CHECK(length(out.normal) == doctest::Approx(1.0f));
        CHECK(out.uv.x == in.uv.x);
        CHECK(out.layer == 3.0f);
    }
    MeshData moved;
    moved.append(prop, m);
    CHECK(checkFlatAndOutward(moved, {10, 0.5f, 5}) == 12);

    // A mirror (negative scale) would turn the box inside out; append flips it back.
    MeshData mirrored;
    mirrored.append(prop, scaling({-1, 1, 1}));
    CHECK(checkFlatAndOutward(mirrored, {0, 0.5f, 0}) == 12);

    // Non-uniform scale: a 45-degree ramp squashed to half height must get the normal of
    // the shallower slope, not just the old normal squashed.
    MeshData ramp;
    ramp.addQuad({0, 0, 0}, {0, 0, -1}, {1, 1, -1}, {1, 1, 0}, {});
    MeshData squashed;
    squashed.append(ramp, scaling({1, 0.5f, 1}));
    const Vec3 a = squashed.vertices[0].position, b = squashed.vertices[1].position, c = squashed.vertices[2].position;
    const Vec3 trueNormal = normalize(cross(b - a, c - a));
    CHECK(dot(trueNormal, squashed.vertices[0].normal) == doctest::Approx(1.0f));
}

TEST_CASE("MeshData: sway lives in the vertex alpha, and plain surfaces are rigid") {
    MeshData mesh;
    mesh.addBox({}, {1, 1, 1}, flatSurface({10, 20, 30, 255}));
    mesh.addEllipsoid({}, {1, 1, 1}, texturedSurface(2));
    for (const LitVertex& v : mesh.vertices) CHECK(v.color.a == 0);  // the color's own alpha is ignored
    CHECK(mesh.vertices[0].color.r == 10);

    MeshData grass;
    grass.addTriangle({-0.1f, 0, 0}, {0.1f, 0, 0}, {0, 1, 0}, swaying(Surface{}, 1.0f));
    CHECK(grass.vertices[2].color.a == 255);
    grass.fadeSwayToBase(1.0f);
    CHECK(grass.vertices[0].color.a == 0);    // the root stays still
    CHECK(grass.vertices[2].color.a == 255);  // the tip sways fully

    grass.blendNormals({0, 1, 0}, 1.0f);
    CHECK(grass.vertices[0].normal.y == doctest::Approx(1.0f));
}

TEST_CASE("MeshData: addLoft makes a closed, smooth, outward body with each ring's paint") {
    // An egg-ish body: poles at both ends, an elliptical middle, a color edge at y = 0.4.
    const Surface top = flatSurface({255, 0, 0, 255}), bottom = flatSurface({0, 0, 255, 255});
    const Surface surfaces[] = {top, bottom};
    const LoftRing rings[] = {{1.0f, 0.0f, 0.0f, 0}, {0.9f, 0.3f, 0.25f, 0}, {0.6f, 0.45f, 0.35f, 0},
                              {0.4f, 0.5f, 0.4f, 0}, {0.4f, 0.5f, 0.4f, 1},   {0.2f, 0.45f, 0.35f, 1},
                              {0.05f, 0.25f, 0.2f, 1}, {0.0f, 0.0f, 0.0f, 1}};
    MeshData mesh;
    mesh.addLoft(rings, surfaces, 16);
    REQUIRE(mesh.vertices.size() == 8u * 17u);
    REQUIRE(mesh.indices.size() == 7u * 16u * 6u);
    const Vec3 center{0.0f, 0.5f, 0.0f};
    for (std::size_t i = 0; i < mesh.vertices.size(); ++i) {
        const LitVertex& v = mesh.vertices[i];
        CHECK(length(v.normal) == doctest::Approx(1.0f));
        CHECK(dot(v.normal, v.position - center) > 0.0f);  // outward
        const std::size_t ring = i / 17;
        CHECK(v.color.r == (ring <= 3 ? 255 : 0));  // each ring's own paint
    }
    // The ring at the color edge is doubled; both share the smooth normal.
    for (std::size_t j = 0; j <= 16; ++j) {
        CHECK(dot(mesh.vertices[3 * 17 + j].normal, mesh.vertices[4 * 17 + j].normal) == doctest::Approx(1.0f));
    }
    int checked = 0;
    for (std::size_t t = 0; t < mesh.indices.size(); t += 3) {
        const Vec3 a = mesh.vertices[mesh.indices[t]].position;
        const Vec3 b = mesh.vertices[mesh.indices[t + 1]].position;
        const Vec3 c = mesh.vertices[mesh.indices[t + 2]].position;
        const Vec3 n = cross(b - a, c - a);
        if (length(n) < 1e-7f) continue;  // poles and the doubled ring
        CHECK(dot(n, (a + b + c) / 3.0f - center) > 0.0f);  // counter-clockwise from outside
        ++checked;
    }
    CHECK(checked > 150);
    // An open panel spans only its arc.
    MeshData panel;
    panel.addLoft(std::span(rings + 2, 3), std::span(surfaces, 1), 4, 1.5f * kPi - 0.4f, 1.5f * kPi + 0.4f);
    for (const LitVertex& v : panel.vertices) CHECK(v.position.z < 0.0f);  // on the front
}

TEST_CASE("MeshData: addSweep makes a closed, smooth, outward body along any curve, either way round") {
    // A bent body: from a pole up an arc and forward, like a rump, a back, a neck and a nose.
    const Surface fur = flatSurface({255, 0, 0, 255}), skin = flatSurface({0, 0, 255, 255});
    const Surface surfaces[] = {fur, skin};
    const auto build = [&](bool mirrored, int segments) {
        std::vector<SweepRing> rings;
        const int n = 12;
        for (int i = 0; i < n; ++i) {
            const float t = static_cast<float>(i) / static_cast<float>(n - 1);
            const float a = 1.6f * t;  // the curve turns by 1.6 radians, in the y-z plane
            SweepRing r;
            r.center = {0.0f, 1.2f * std::sin(a), -1.2f * (1.0f - std::cos(a)) - 0.5f * t};
            r.right = {mirrored ? -1.0f : 1.0f, 0.0f, 0.0f};
            r.up = {0.0f, std::cos(a), std::sin(a)};
            const float size = i == 0 || i == n - 1 ? 0.0f : std::sin(kPi * t);
            r.halfWidth = 0.3f * size, r.top = 0.2f * size, r.bottom = 0.35f * size;
            r.round = 2.5f;
            r.surface = i >= 8 ? 1 : 0;
            rings.push_back(r);
        }
        MeshData mesh;
        mesh.addSweep(rings, surfaces, segments);
        return std::pair(mesh, rings);
    };
    for (const bool mirrored : {false, true}) {
        const auto [mesh, rings] = build(mirrored, 16);
        REQUIRE(mesh.vertices.size() == 12u * 17u);
        REQUIRE(mesh.indices.size() == 11u * 16u * 6u);
        for (std::size_t i = 0; i < mesh.vertices.size(); ++i) {
            const LitVertex& v = mesh.vertices[i];
            const SweepRing& ring = rings[i / 17];
            CHECK(length(v.normal) == doctest::Approx(1.0f));
            CHECK(v.color.r == (i / 17 >= 8 ? 0 : 255));  // each ring's own paint
            // On the ring's plane, and the normal leans away from the ring's center.
            CHECK(std::fabs(dot(v.position - ring.center, cross(ring.right, ring.up))) < 1e-5f);
            if (i / 17 != 0 && i / 17 != 11) CHECK(dot(v.normal, v.position - ring.center) > 0.0f);
        }
        // Counter-clockwise from outside: every face's normal agrees with its corners' normals.
        int checked = 0;
        std::map<std::string, int> edges;
        const auto key = [](Vec3 a, Vec3 b) {
            const auto word = [](Vec3 q) {
                return std::to_string(std::lround(q.x * 1e4f)) + "," + std::to_string(std::lround(q.y * 1e4f)) + "," +
                       std::to_string(std::lround(q.z * 1e4f));
            };
            return word(a) + ">" + word(b);
        };
        float volume = 0.0f;
        for (std::size_t t = 0; t < mesh.indices.size(); t += 3) {
            const LitVertex& a = mesh.vertices[mesh.indices[t]];
            const LitVertex& b = mesh.vertices[mesh.indices[t + 1]];
            const LitVertex& c = mesh.vertices[mesh.indices[t + 2]];
            const Vec3 n = cross(b.position - a.position, c.position - a.position);
            volume += dot(a.position, cross(b.position, c.position)) / 6.0f;
            if (length(n) < 1e-9f) continue;  // the poles' slivers
            CHECK(dot(n, a.normal + b.normal + c.normal) > 0.0f);
            ++edges[key(a.position, b.position)], ++edges[key(b.position, c.position)], ++edges[key(c.position, a.position)];
            ++checked;
        }
        CHECK(checked == 11 * 16 * 2 - 2 * 16);  // all but the poles' slivers
        CHECK(volume > 0.05f);
        // Closed: every edge is walked once each way (the seam's doubled vertices share places).
        for (const auto& [edge, count] : edges) {
            const std::size_t arrow = edge.find('>');
            CHECK(count == 1);
            CHECK(edges.count(edge.substr(arrow + 1) + ">" + edge.substr(0, arrow)) == 1);
        }
        // u runs around and v along.
        CHECK(mesh.vertices[5 * 17 + 16].uv.x > mesh.vertices[5 * 17].uv.x);
        CHECK(mesh.vertices[6 * 17].uv.y > mesh.vertices[5 * 17].uv.y);
        CHECK(mesh.vertices[5 * 17 + 16].position.x == doctest::Approx(mesh.vertices[5 * 17].position.x));
    }
    // A ring's outline: its four extremes, and a boxier one reaches further into the corners.
    SweepRing ring;
    ring.halfWidth = 2.0f, ring.top = 1.0f, ring.bottom = 3.0f;
    CHECK(ring.point(0.0f).x == doctest::Approx(2.0f));
    CHECK(ring.point(0.5f * kPi).y == doctest::Approx(1.0f));
    CHECK(ring.point(1.5f * kPi).y == doctest::Approx(-3.0f));
    SweepRing boxy = ring;
    boxy.round = 4.0f;
    CHECK(boxy.point(0.25f * kPi).x > ring.point(0.25f * kPi).x);
}

TEST_CASE("MeshData: smoothSweep fills in rings between keys, keeps crisp edges and rounds the ends") {
    const auto key = [](float y, float size, int surface) {
        SweepRing r;
        r.center = {0.0f, y, 0.0f};
        r.right = {1.0f, 0.0f, 0.0f}, r.up = {0.0f, 0.0f, -1.0f};
        r.halfWidth = size, r.top = size, r.bottom = size;
        r.surface = surface;
        return r;
    };
    // A leg: a pole, a thigh, a thin ankle, the same ankle again in the foot's paint, a foot, a pole.
    const std::vector<SweepRing> keys = {key(4.0f, 0.0f, 0), key(3.0f, 1.0f, 0), key(1.0f, 0.5f, 0),
                                         key(1.0f, 0.5f, 1), key(0.5f, 0.8f, 1), key(0.0f, 0.0f, 1)};
    const std::vector<SweepRing> rings = smoothSweep(keys, 4);
    REQUIRE(rings.size() == 2 * 4 + 1 + 2 * 4 + 1);  // two runs of three keys
    // The keys are all there, in order, and the crisp edge is still two rings at one place.
    CHECK(rings[0].halfWidth == 0.0f);
    CHECK(rings[4].halfWidth == doctest::Approx(1.0f));
    CHECK(rings[8].center.y == doctest::Approx(1.0f));
    CHECK(rings[9].center.y == doctest::Approx(1.0f));
    CHECK(rings[8].surface == 0);
    CHECK(rings[9].surface == 1);
    CHECK(rings.back().halfWidth == 0.0f);
    for (std::size_t i = 0; i + 1 < rings.size(); ++i) {
        CHECK(rings[i + 1].center.y <= rings[i].center.y + 1e-5f);  // they run on down, never back
        CHECK(rings[i].halfWidth <= 1.0f + 1e-5f);                  // and never swell past their keys
        CHECK(rings[i].surface == (i < 9 ? 0 : 1));
    }
    // Next to a pole the sizes follow a circle: a round end, not a cone's point.
    CHECK(rings[2].halfWidth == doctest::Approx(std::sqrt(1.0f - 0.25f)));
    CHECK(rings[15].halfWidth == doctest::Approx(0.8f * std::sqrt(1.0f - 0.25f)));
    // Between two sizes they stay between them.
    for (std::size_t i = 5; i < 8; ++i) {
        CHECK(rings[i].halfWidth < 1.0f);
        CHECK(rings[i].halfWidth > 0.5f);
    }
    // And it's a body addSweep closes.
    MeshData m;
    const Surface paints[] = {flatSurface({200, 100, 50, 255}), flatSurface({20, 20, 20, 255})};
    m.addSweep(rings, paints, 10);
    CHECK(m.vertices.size() == rings.size() * 11);
    // One key alone, or one ring a span: the keys as they are.
    CHECK(smoothSweep(keys, 1).size() == keys.size());
}
