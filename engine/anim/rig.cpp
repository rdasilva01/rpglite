#include "engine/anim/rig.h"

#include <algorithm>
#include <utility>

namespace engine {
namespace {

float maskAt(std::span<const float> mask, std::size_t bone) {
    return mask.empty() ? 1.0f : (bone < mask.size() ? mask[bone] : 0.0f);
}

// a * b for affine matrices (bottom rows 0 0 0 1): the same as the full product, a third
// cheaper. Bone frames are all affine.
Mat4 affineProduct(const Mat4& a, const Mat4& b) {
    Mat4 r;
    for (int col = 0; col < 4; ++col) {
        for (int row = 0; row < 3; ++row) {
            float sum = a.at(row, 0) * b.at(0, col) + a.at(row, 1) * b.at(1, col) + a.at(row, 2) * b.at(2, col);
            if (col == 3) sum += a.at(row, 3);
            r.at(row, col) = sum;
        }
    }
    return r;
}

}  // namespace

int Rig::addBone(std::string name, int parent, Vec3 pivot) {
    if (parent >= static_cast<int>(bones.size())) parent = -1;
    bones.push_back({std::move(name), parent, pivot});
    return static_cast<int>(bones.size()) - 1;
}

int Rig::addSocket(std::string name, int boneIndex, Vec3 offset, Vec3 rotation) {
    sockets.push_back({std::move(name), boneIndex, offset, rotation});
    return static_cast<int>(sockets.size()) - 1;
}

int Rig::bone(std::string_view name) const {
    for (std::size_t i = 0; i < bones.size(); ++i) {
        if (bones[i].name == name) return static_cast<int>(i);
    }
    return -1;
}

int Rig::socket(std::string_view name) const {
    for (std::size_t i = 0; i < sockets.size(); ++i) {
        if (sockets[i].name == name) return static_cast<int>(i);
    }
    return -1;
}

Vec3 Rig::restPivot(int index) const {
    Vec3 p;
    while (index >= 0 && index < static_cast<int>(bones.size())) {
        const Bone& b = bones[static_cast<std::size_t>(index)];
        p += b.pivot;
        index = b.parent;
    }
    return p;
}

Mat4 eulerRotation(Vec3 e) {
    // Rz * Ry * Rx, written out.
    const float cx = std::cos(e.x), sx = std::sin(e.x);
    const float cy = std::cos(e.y), sy = std::sin(e.y);
    const float cz = std::cos(e.z), sz = std::sin(e.z);
    Mat4 r;
    r.at(0, 0) = cz * cy;
    r.at(0, 1) = cz * sy * sx - sz * cx;
    r.at(0, 2) = cz * sy * cx + sz * sx;
    r.at(1, 0) = sz * cy;
    r.at(1, 1) = sz * sy * sx + cz * cx;
    r.at(1, 2) = sz * sy * cx - cz * sx;
    r.at(2, 0) = -sy;
    r.at(2, 1) = cy * sx;
    r.at(2, 2) = cy * cx;
    return r;
}

void Pose::reset(std::size_t bones) {
    rotation.assign(bones, Vec3{});
    scale.assign(bones, Vec3{1.0f, 1.0f, 1.0f});
    rootOffset = {};
}

void boneTransforms(const Rig& rig, const Pose& pose, std::span<Mat4> out) {
    const std::size_t n = std::min(rig.bones.size(), out.size());
    for (std::size_t i = 0; i < n; ++i) {
        const Bone& b = rig.bones[i];
        const Vec3 rotation = i < pose.rotation.size() ? pose.rotation[i] : Vec3{};
        // translation(pivot) * eulerRotation(rotation) * scaling(scale), written out.
        Mat4 local = eulerRotation(rotation);
        const Vec3 at = b.parent < 0 ? b.pivot + pose.rootOffset : b.pivot;
        local.at(0, 3) = at.x, local.at(1, 3) = at.y, local.at(2, 3) = at.z;
        if (i < pose.scale.size()) {
            const Vec3 s = pose.scale[i];
            if (s.x != 1.0f || s.y != 1.0f || s.z != 1.0f) {
                for (int row = 0; row < 3; ++row) {
                    local.at(row, 0) *= s.x;
                    local.at(row, 1) *= s.y;
                    local.at(row, 2) *= s.z;
                }
            }
        }
        out[i] = b.parent < 0 ? local : affineProduct(out[static_cast<std::size_t>(b.parent)], local);
    }
}

Vec3 skinNormal(const Mat4& m, Vec3 n) {
    const Vec3 c0{m.at(0, 0), m.at(1, 0), m.at(2, 0)};
    const Vec3 c1{m.at(0, 1), m.at(1, 1), m.at(2, 1)};
    const Vec3 c2{m.at(0, 2), m.at(1, 2), m.at(2, 2)};
    return cross(c1, c2) * n.x + cross(c2, c0) * n.y + cross(c0, c1) * n.z;
}

void skinMatrices(const Rig& rig, std::span<const Mat4> transforms, std::span<Mat4> out) {
    const std::size_t n = std::min({rig.bones.size(), transforms.size(), out.size()});
    // Rest pivots in one pass (parents come first), then transforms[i] * translation(-rest).
    constexpr std::size_t kSmall = 64;
    Vec3 small[kSmall];
    std::vector<Vec3> large(n > kSmall ? n : 0);
    Vec3* rest = n > kSmall ? large.data() : small;
    for (std::size_t i = 0; i < n; ++i) {
        const Bone& b = rig.bones[i];
        rest[i] = b.parent >= 0 && static_cast<std::size_t>(b.parent) < i ? rest[b.parent] + b.pivot : b.pivot;
        const Mat4& m = transforms[i];
        const Vec3 p = rest[i];
        Mat4 s = m;
        for (int row = 0; row < 3; ++row) {
            s.at(row, 3) = m.at(row, 3) - (m.at(row, 0) * p.x + m.at(row, 1) * p.y + m.at(row, 2) * p.z);
        }
        out[i] = s;
    }
}

Mat4 socketTransform(const Rig& rig, std::span<const Mat4> transforms, int socket) {
    if (socket < 0 || socket >= static_cast<int>(rig.sockets.size())) return {};
    const Socket& s = rig.sockets[static_cast<std::size_t>(socket)];
    if (s.bone < 0 || s.bone >= static_cast<int>(transforms.size())) return {};
    return transforms[static_cast<std::size_t>(s.bone)] * translation(s.offset) * eulerRotation(s.rotation);
}

Mat4 socketTransform(const Rig& rig, const Pose& pose, int socket) {
    std::vector<Mat4> transforms(rig.size());
    boneTransforms(rig, pose, transforms);
    return socketTransform(rig, transforms, socket);
}

BoneMask subtreeMask(const Rig& rig, int root, bool withChildren) {
    BoneMask mask(rig.size(), 0.0f);
    if (root < 0 || root >= static_cast<int>(rig.size())) return mask;
    mask[static_cast<std::size_t>(root)] = 1.0f;
    if (!withChildren) return mask;
    // Parents come before children, so one pass finds the whole subtree.
    for (std::size_t i = static_cast<std::size_t>(root) + 1; i < rig.size(); ++i) {
        const int parent = rig.bones[i].parent;
        if (parent >= 0 && mask[static_cast<std::size_t>(parent)] > 0.0f) mask[i] = 1.0f;
    }
    return mask;
}

BoneMask maskUnion(const BoneMask& a, const BoneMask& b) {
    BoneMask out(std::max(a.size(), b.size()), 0.0f);
    for (std::size_t i = 0; i < out.size(); ++i) {
        out[i] = std::max(i < a.size() ? a[i] : 0.0f, i < b.size() ? b[i] : 0.0f);
    }
    return out;
}

void blendPose(Pose& base, const Pose& layer, float weight, std::span<const float> mask) {
    const std::size_t n = std::min(base.rotation.size(), layer.rotation.size());
    for (std::size_t i = 0; i < n; ++i) {
        const float w = weight * maskAt(mask, i);
        if (w != 0.0f) base.rotation[i] = lerp(base.rotation[i], layer.rotation[i], w);
    }
    const std::size_t scales = std::min(base.scale.size(), layer.scale.size());
    for (std::size_t i = 0; i < scales; ++i) {
        const float w = weight * maskAt(mask, i);
        if (w != 0.0f) base.scale[i] = lerp(base.scale[i], layer.scale[i], w);
    }
    base.rootOffset = lerp(base.rootOffset, layer.rootOffset, weight);
}

void addPose(Pose& base, const Pose& layer, float weight, std::span<const float> mask) {
    const std::size_t n = std::min(base.rotation.size(), layer.rotation.size());
    for (std::size_t i = 0; i < n; ++i) {
        const float w = weight * maskAt(mask, i);
        if (w != 0.0f) base.rotation[i] += layer.rotation[i] * w;
    }
    const std::size_t scales = std::min(base.scale.size(), layer.scale.size());
    for (std::size_t i = 0; i < scales; ++i) {
        const float w = weight * maskAt(mask, i);
        if (w != 0.0f) base.scale[i] += (layer.scale[i] - Vec3{1.0f, 1.0f, 1.0f}) * w;
    }
    base.rootOffset += layer.rootOffset * weight;
}

}  // namespace engine
