#include "engine/gfx/skinned_mesh.h"

#include <algorithm>
#include <cmath>

namespace engine {
namespace {

std::uint8_t boneByte(int bone) {
    return static_cast<std::uint8_t>(std::clamp(bone, 0, 255));
}

std::uint8_t unitByte(float v) {
    return static_cast<std::uint8_t>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f));
}

}  // namespace

void SkinnedMeshData::append(const MeshData& part, const Mat4& transform, int bone, std::uint8_t flags) {
    const SkinWeights rigid{bone, -1, 0.0f, 1.0f};
    append(part, transform, [&](Vec3) { return rigid; }, flags);
}

void SkinnedMeshData::append(const MeshData& part, const Mat4& transform, const WeightFn& weights, std::uint8_t flags) {
    MeshData moved;
    moved.append(part, transform);
    const auto base = static_cast<std::uint32_t>(vertices.size());
    vertices.reserve(vertices.size() + moved.vertices.size());
    for (const LitVertex& v : moved.vertices) {
        const SkinWeights w = weights(v.position);
        SkinnedVertex s;
        s.position = v.position;
        s.normal = v.normal;
        s.uv = v.uv;
        s.layer = v.layer;
        s.color = {v.color.r, v.color.g, v.color.b, unitByte(1.0f - w.outline)};
        s.bone = boneByte(w.bone);
        s.flags = flags;
        s.bone2 = w.bone2 >= 0 ? boneByte(w.bone2) : s.bone;
        s.weight = w.bone2 >= 0 ? unitByte(w.weight) : 0;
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

Mat4 vertexSkin(const SkinnedVertex& v, std::span<const Mat4> skin) {
    const Mat4 a = v.bone < skin.size() ? skin[v.bone] : Mat4{};
    if (v.weight == 0 || v.bone2 == v.bone) return a;
    const Mat4 b = v.bone2 < skin.size() ? skin[v.bone2] : Mat4{};
    const float w = static_cast<float>(v.weight) / 255.0f;
    Mat4 m;
    for (int i = 0; i < 16; ++i) m.m[i] = a.m[i] * (1.0f - w) + b.m[i] * w;
    return m;
}

Vec3 skinnedPosition(const SkinnedVertex& v, std::span<const Mat4> skin) {
    return transformPoint(vertexSkin(v, skin), v.position);
}

}  // namespace engine
