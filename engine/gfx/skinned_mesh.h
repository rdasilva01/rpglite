#pragma once

#include <cstdint>
#include <vector>

#include "engine/gfx/color.h"
#include "engine/gfx/mesh_data.h"
#include "engine/math/mat4.h"
#include "engine/math/vec.h"

namespace engine {

// Vertex flags (SkinnedVertex::flags).
inline constexpr std::uint8_t kVertexNoOutline = 1;  // the ink outline skips it (eyes, cheeks, small details)

// A LitVertex bound rigidly to one bone of a rig: 44 bytes. Attribute locations are the
// lit ones (0 position, 1 normal, 2 color, 3 uv, 4 layer) plus 5 = (bone, flags), as two
// unnormalized bytes. Positions and normals are in model space, in the rig's rest pose.
struct SkinnedVertex {
    Vec3 position;
    Vec3 normal;
    Vec2 uv;
    float layer;  // texture array layer, or -1 to use `color`
    Rgba8 color;  // rgb: sRGB palette color; a: unused (characters don't sway)
    std::uint8_t bone = 0;
    std::uint8_t flags = 0;
    std::uint8_t pad[2] = {0, 0};
};
static_assert(sizeof(SkinnedVertex) == 44);

// CPU-side skinned geometry: pieces built with MeshData's shapes, each appended with the
// bone it follows. No GL calls (Mesh::upload sends it to the GPU).
struct SkinnedMeshData {
    std::vector<SkinnedVertex> vertices;
    std::vector<std::uint32_t> indices;

    // Appends `part` moved by `transform` (normals by the inverse transpose, mirrors keep
    // their winding, like MeshData::append), every vertex bound to `bone`.
    void append(const MeshData& part, const Mat4& transform, int bone, std::uint8_t flags = 0);
    void append(const MeshData& part, int bone, std::uint8_t flags = 0) { append(part, Mat4{}, bone, flags); }

    // Axis-aligned bounds of the rest pose (both zero when empty).
    void bounds(Vec3& min, Vec3& max) const;
    void clear();
};

}  // namespace engine
