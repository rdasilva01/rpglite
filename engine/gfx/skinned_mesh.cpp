#include "engine/gfx/skinned_mesh.h"

#include <algorithm>

namespace engine {

void SkinnedMeshData::append(const MeshData& part, const Mat4& transform, int bone, std::uint8_t flags) {
    MeshData moved;
    moved.append(part, transform);
    const auto base = static_cast<std::uint32_t>(vertices.size());
    const auto boneByte = static_cast<std::uint8_t>(std::clamp(bone, 0, 255));
    vertices.reserve(vertices.size() + moved.vertices.size());
    for (const LitVertex& v : moved.vertices) {
        SkinnedVertex s;
        s.position = v.position;
        s.normal = v.normal;
        s.uv = v.uv;
        s.layer = v.layer;
        s.color = {v.color.r, v.color.g, v.color.b, 0};
        s.bone = boneByte;
        s.flags = flags;
        vertices.push_back(s);
    }
    indices.reserve(indices.size() + moved.indices.size());
    for (const std::uint32_t i : moved.indices) indices.push_back(base + i);
}

void SkinnedMeshData::bounds(Vec3& min, Vec3& max) const {
    if (vertices.empty()) {
        min = max = {};
        return;
    }
    min = max = vertices.front().position;
    for (const SkinnedVertex& v : vertices) {
        min = {std::min(min.x, v.position.x), std::min(min.y, v.position.y), std::min(min.z, v.position.z)};
        max = {std::max(max.x, v.position.x), std::max(max.y, v.position.y), std::max(max.z, v.position.z)};
    }
}

void SkinnedMeshData::clear() {
    vertices.clear();
    indices.clear();
}

}  // namespace engine
