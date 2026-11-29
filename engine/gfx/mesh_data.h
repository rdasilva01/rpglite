#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "engine/gfx/color.h"
#include "engine/math/mat4.h"
#include "engine/math/vec.h"

namespace engine {

// Standard vertex for lit, flat-shaded geometry: 40 bytes. Faces don't share vertices,
// so each face has its own normal and the shading is flat.
struct LitVertex {
    Vec3 position;
    Vec3 normal;
    Vec2 uv;      // v = 0 is the texture image's top row
    float layer;  // texture array layer, or -1 to use `color` instead
    Rgba8 color;  // rgb: sRGB palette color, used when layer < 0. a: wind sway weight (0 = rigid)
};

// How a face is painted: a texture layer, or a flat palette color when layer < 0.
struct Surface {
    Rgba8 color{255, 255, 255, 255};  // only rgb is used; vertex alpha comes from `sway`
    int layer = -1;
    float tileSize = 1.0f;  // world units per texture repeat
    // Wind sway weight, 0..1, stored in the vertex color alpha. 0 keeps the vertex still;
    // lit.vert moves vertices with weight 1 by about kSwayAmplitude (see lit.vert).
    float sway = 0.0f;
    // Also emit each face's back (flipped normal), for thin cards such as grass blades.
    // Smooth ellipsoids ignore it.
    bool doubleSided = false;
};

inline Surface flatSurface(Rgba8 color) {
    Surface s;
    s.color = color;
    return s;
}

inline Surface texturedSurface(int layer, float tileSize = 1.0f) {
    Surface s;
    s.layer = layer;
    s.tileSize = tileSize;
    return s;
}

// Copies of a surface with one field changed, for chaining: swaying(leaves, 0.4f).
inline Surface swaying(Surface s, float sway) {
    s.sway = sway;
    return s;
}
inline Surface doubleSided(Surface s) {
    s.doubleSided = true;
    return s;
}

inline constexpr float kLoftFullCircle = 6.28318530717958647692f;

// One ring of MeshData::addLoft: a horizontal ellipse at height y around the Y axis, half
// widths rx (along x) and rz (along z), painted with that loft's surfaces[surface].
// rx = rz = 0 is a pole: it closes that end.
struct LoftRing {
    float y = 0.0f;
    float rx = 0.0f;
    float rz = 0.0f;
    int surface = 0;
};

// CPU-side geometry, built with no GL calls and uploaded to the GPU later by Mesh.
// Fronts face counter-clockwise (GL default), and back faces are culled.
//
// Flat-shaded shapes (everything except addEllipsoid) give every face its own vertices.
// Unless a function says otherwise, they box-map textures: each face is projected along
// the axis its normal points most toward (like the terrain), so neighboring faces line
// up and side faces show the image upright.
struct MeshData {
    std::vector<LitVertex> vertices;
    std::vector<std::uint32_t> indices;

    // Flat quad from four corners, given counter-clockwise as seen from the front: a is
    // bottom-left, b bottom-right, c top-right, d top-left. The texture appears upright
    // and repeats every surface.tileSize world units.
    void addQuad(Vec3 a, Vec3 b, Vec3 c, Vec3 d, const Surface& surface);
    // One flat triangle, counter-clockwise as seen from the front.
    void addTriangle(Vec3 a, Vec3 b, Vec3 c, const Surface& surface);
    // A flat convex polygon (corners counter-clockwise from the front), box-mapped: faces
    // built this way in one model space share one texture grid, so walls, gables and
    // trims line up across corners.
    void addPolygon(std::span<const Vec3> corners, const Surface& surface);
    // Axis-aligned box. Its 6 faces all point outward, and textures on its sides are upright.
    void addBox(Vec3 center, Vec3 halfExtents, const Surface& surface);
    // Smooth ellipsoid (UV-sphere layout): shared vertices with smooth normals, so it
    // shades round and can be outlined. u runs around the Y axis and v from top to bottom,
    // both in world units divided by surface.tileSize.
    void addEllipsoid(Vec3 center, Vec3 radii, const Surface& surface, int segments = 16, int rings = 10);
    // Smooth surface of revolution around +Y (shared vertices, smooth normals, so it can
    // be outlined like an ellipsoid): `profile` lists (radius, y) points from top to
    // bottom. A radius of 0 closes that end to a point; end the profile with radius 0 to
    // close it (cones, horns, bells with a bottom). u runs around and v down the profile,
    // in world units divided by surface.tileSize. Orient it with append(model, transform).
    void addLathe(std::span<const Vec2> profile, const Surface& surface, int segments = 12);
    // Smooth surface through horizontal elliptical rings around +Y, listed from top to
    // bottom (shared vertices, smooth normals, outline-able): addLathe with each ring's own
    // width, depth and paint, for soft bodies and limbs. Two rings at the same height make a
    // crisp edge (a hem, a cuff, a color change). u runs around and v down, in world units
    // divided by each ring's surface's tileSize. Only the angles arcFrom..arcTo (radians
    // from +X toward +Z; the front is 3pi/2) makes an open panel.
    void addLoft(std::span<const LoftRing> rings, std::span<const Surface> surfaces, int segments = 12,
                 float arcFrom = 0.0f, float arcTo = kLoftFullCircle);

    // Flat-shaded prism standing on `base` along +Y: `sides` flat side faces (3 = triangular,
    // 6 = hexagonal...), tapering from bottomRadius to topRadius. A topRadius of 0 makes a
    // pyramid/cone. `capped` closes the ends (the top only when topRadius > 0). Side
    // textures wrap around it: u follows the perimeter, v runs down from the top.
    void addCylinder(Vec3 base, float bottomRadius, float topRadius, float height, int sides,
                     const Surface& surface, bool capped = true);
    void addCone(Vec3 base, float radius, float height, int sides, const Surface& surface, bool capped = true);
    // Flat regular polygon facing +Y (a lid, a flower head, a stump top).
    void addDisc(Vec3 center, float radius, int sides, const Surface& surface);
    // Faceted (flat-shaded) icosphere: 20 faces, times 4 per subdivision. With jitter > 0
    // each corner moves in or out by up to that fraction of the radius, picked by a hash of
    // (seed, corner): the same seed always gives the same lumpy shape, and faces never
    // crack apart. For rocks and tree canopies.
    void addIcosphere(Vec3 center, Vec3 radii, const Surface& surface, int subdivisions = 0, float jitter = 0.0f,
                      std::uint32_t seed = 0);

    // Appends another mesh moved by `transform`: positions as points, normals with the
    // inverse transpose (so non-uniform scale shades right), and the winding flipped if
    // the transform mirrors. UVs, layers and colors (with sway) are copied. Props are built
    // once in local space and stamped into chunk meshes with this; when stamping many,
    // reserve the total vertices and indices first.
    void append(const MeshData& other, const Mat4& transform);
    void append(const MeshData& other);

    // Multiplies the sway of vertices [firstVertex, end) by clamp(y / height, 0, 1), so a
    // model rooted at y = 0 stays still at its base and sways most at the top.
    void fadeSwayToBase(float height, std::size_t firstVertex = 0);
    // Blends normals of vertices [firstVertex, end) toward `direction` and renormalizes.
    // Thin cards (grass blades) bent toward +Y light like the ground they grow from.
    void blendNormals(Vec3 direction, float amount, std::size_t firstVertex = 0);

    void clear();
};

// Vertex color for a surface: its rgb, with the sway weight in alpha.
Rgba8 vertexColor(const Surface& surface);

}  // namespace engine
