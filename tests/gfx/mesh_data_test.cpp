#include <doctest/doctest.h>

#include "engine/gfx/mesh_data.h"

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
