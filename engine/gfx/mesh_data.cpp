#include "engine/gfx/mesh_data.h"

namespace engine {

void MeshData::addQuad(Vec3 a, Vec3 b, Vec3 c, Vec3 d, const Surface& surface) {
    const Vec3 normal = normalize(cross(b - a, c - a));
    const float u = length(b - a) / surface.tileSize;
    const float v = length(d - a) / surface.tileSize;
    const auto layer = static_cast<float>(surface.layer);
    const auto base = static_cast<std::uint32_t>(vertices.size());
    vertices.push_back({a, normal, {0.0f, v}, layer, surface.color});
    vertices.push_back({b, normal, {u, v}, layer, surface.color});
    vertices.push_back({c, normal, {u, 0.0f}, layer, surface.color});
    vertices.push_back({d, normal, {0.0f, 0.0f}, layer, surface.color});
    for (std::uint32_t i : {0u, 1u, 2u, 0u, 2u, 3u}) {
        indices.push_back(base + i);
    }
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

void MeshData::clear() {
    vertices.clear();
    indices.clear();
}

}  // namespace engine
