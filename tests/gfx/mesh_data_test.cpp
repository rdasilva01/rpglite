#include <doctest/doctest.h>

#include <cmath>
#include <map>
#include <span>
#include <string>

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
