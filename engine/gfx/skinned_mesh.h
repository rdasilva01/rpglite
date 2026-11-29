#pragma once

#include <cstdint>
#include <functional>
#include <span>
#include <vector>

#include "engine/gfx/color.h"
#include "engine/gfx/mesh_data.h"
#include "engine/math/mat4.h"
#include "engine/math/vec.h"

namespace engine {

// Vertex flags (SkinnedVertex::flags).
inline constexpr std::uint8_t kVertexNoOutline = 1;  // the ink outline skips it (eyes, cheeks, small details)

// A LitVertex that follows one bone of a rig, or a blend of two (linear blend skinning:
// limbs that bend smoothly at the elbows and knees): 44 bytes. Attribute locations are
// the lit ones (0 position, 1 normal, 2 color, 3 uv, 4 layer) plus 5 = (bone, flags,
// bone2, weight) as four unnormalized bytes. Positions and normals are in model space, in
// the rig's rest pose.
struct SkinnedVertex {
    Vec3 position;
    Vec3 normal;
    Vec2 uv;
    float layer;  // texture array layer, or -1 to use `color`
    // rgb: sRGB palette color. a: how much thinner the ink outline is here (0: the full
    // width .. 255: none), so it fades where a limb runs into the body instead of drawing
    // a seam. Characters don't sway.
    Rgba8 color;
    std::uint8_t bone = 0;
    std::uint8_t flags = 0;
    std::uint8_t bone2 = 0;   // the second bone (equal to `bone` when there's one)
    std::uint8_t weight = 0;  // bone2's share, 0..255
};
static_assert(sizeof(SkinnedVertex) == 44);

// How a vertex is skinned: `bone`, blended toward `bone2` by `weight` (0..1), and how
// much of the outline it keeps (1: all, 0: none, without collapsing it like
// kVertexNoOutline does).
struct SkinWeights {
    int bone = 0;
    int bone2 = -1;  // -1: only `bone`
    float weight = 0.0f;
    float outline = 1.0f;
};

// CPU-side skinned geometry: pieces built with MeshData's shapes, each appended with the
// bone (or bones) it follows. No GL calls (Mesh::upload sends it to the GPU).
struct SkinnedMeshData {
    std::vector<SkinnedVertex> vertices;
    std::vector<std::uint32_t> indices;

    // Appends `part` moved by `transform` (normals by the inverse transpose, mirrors keep
    // their winding, like MeshData::append), every vertex bound to `bone`.
    void append(const MeshData& part, const Mat4& transform, int bone, std::uint8_t flags = 0);
    void append(const MeshData& part, int bone, std::uint8_t flags = 0) { append(part, Mat4{}, bone, flags); }
    // The same, each vertex skinned as `weights` says from its position (after
    // `transform`: model space, at rest). For limbs that blend from one bone into the next
    // around a joint.
    using WeightFn = std::function<SkinWeights(Vec3 position)>;
    void append(const MeshData& part, const Mat4& transform, const WeightFn& weights, std::uint8_t flags = 0);

    // Axis-aligned bounds of the rest pose (both zero when empty).
    void bounds(Vec3& min, Vec3& max) const;
    void clear();
};

// The skinning matrix of a vertex: its bones' matrices blended by its weight (what
// character.vert computes). `skin` holds one matrix per bone.
Mat4 vertexSkin(const SkinnedVertex& v, std::span<const Mat4> skin);
// A vertex's posed model-space position.
Vec3 skinnedPosition(const SkinnedVertex& v, std::span<const Mat4> skin);

}  // namespace engine
