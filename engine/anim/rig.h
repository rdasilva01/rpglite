#pragma once

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "engine/math/mat4.h"
#include "engine/math/vec.h"

namespace engine {

// --- skeletons ---------------------------------------------------------------------------
//
// A rig is a small list of bones, parents before children. Every mesh vertex follows one
// bone, or a blend of two around a joint (see SkinnedVertex), and is stored where it sits
// in the rest pose, in model space. A bone's frame is its pivot (the joint it turns around); at rest every
// bone is unrotated, so the rest frame of a bone is just a translation to its pivot.
// Humanoids and quadrupeds alike: only the bone list differs.

struct Bone {
    std::string name;
    int parent = -1;  // an earlier bone, or -1 for a root
    Vec3 pivot;       // rest position of the joint: relative to the parent's pivot (model space for a root)
};

// An attachment point (weapon grip, shield arm, back, head top...). Its frame follows the
// bone: at rest its axes are the model's (x right, y up, the character faces -Z), turned
// by `rotation`.
struct Socket {
    std::string name;
    int bone = 0;
    Vec3 offset;    // from the bone's pivot, in the bone's frame
    Vec3 rotation;  // Euler angles, as eulerRotation
};

struct Rig {
    std::vector<Bone> bones;
    std::vector<Socket> sockets;

    // Appends a bone (the parent must exist already) and returns its index.
    int addBone(std::string name, int parent, Vec3 pivot);
    int addSocket(std::string name, int bone, Vec3 offset, Vec3 rotation = {});
    int bone(std::string_view name) const;    // -1 if there's none
    int socket(std::string_view name) const;  // -1 if there's none
    std::size_t size() const { return bones.size(); }
    // The bone's pivot in model space, at rest.
    Vec3 restPivot(int bone) const;
};

// Rotation from Euler angles in radians, applied X first, then Y, then Z
// (Rz * Ry * Rx). For a limb hanging down, x swings it forward and back and z splays it
// sideways; for a head, x nods and y turns.
Mat4 eulerRotation(Vec3 euler);

// The same rotation for the mirrored side (x -> -x): use it for the other arm or ear.
constexpr Vec3 mirrorRotation(Vec3 euler) {
    return {euler.x, -euler.y, -euler.z};
}

// --- poses -------------------------------------------------------------------------------

// Every bone's local rotation and scale, plus an offset of the root (bob, crouch).
// Scale applies in the bone's own frame around its pivot, after the rotation, and carries
// to its children (squash and stretch: a squashed body keeps its eyes on it). Bones
// without an entry, or with 1, aren't scaled.
struct Pose {
    std::vector<Vec3> rotation;  // one per bone
    std::vector<Vec3> scale;     // one per bone, 1 = none (may be empty: all 1)
    Vec3 rootOffset;

    Pose() = default;
    explicit Pose(std::size_t bones) : rotation(bones), scale(bones, Vec3{1.0f, 1.0f, 1.0f}) {}
    // Back to rest, sized for a rig.
    void reset(std::size_t bones);
};

// Model-space frame of every bone in a pose (pivot, orientation and scale). `out` needs
// rig.size() entries.
void boneTransforms(const Rig& rig, const Pose& pose, std::span<Mat4> out);
// Skinning matrices: they move rest-pose model-space vertices to the pose
// (transforms[b] * translation(-restPivot(b))). `out` needs rig.size() entries.
void skinMatrices(const Rig& rig, std::span<const Mat4> transforms, std::span<Mat4> out);
// A rest-pose normal moved by a skinning matrix, unnormalized: the cofactor of its 3x3
// part (det * inverse transpose), so scaled bones still shade right. character.vert and
// character_outline.vert do the same.
Vec3 skinNormal(const Mat4& skin, Vec3 normal);
// A socket's model-space frame, from boneTransforms' result.
Mat4 socketTransform(const Rig& rig, std::span<const Mat4> transforms, int socket);
// The same, computing the bone transforms itself.
Mat4 socketTransform(const Rig& rig, const Pose& pose, int socket);

// --- layering ----------------------------------------------------------------------------
//
// Animation is built in layers: a base (idle, walk) and layers on top (an attack swing
// on the arms and torso, a head turn). A mask gives each bone a weight 0..1; an empty
// mask means 1 for every bone.

using BoneMask = std::vector<float>;

// 1 on `root` and (withChildren) everything below it, 0 elsewhere. Several calls can be
// combined with maskUnion.
BoneMask subtreeMask(const Rig& rig, int root, bool withChildren = true);
// Per-bone maximum of two masks of the same rig.
BoneMask maskUnion(const BoneMask& a, const BoneMask& b);

// Override: each bone's rotation and scale move toward the layer's by weight * mask[b]
// (linear on the Euler angles: fine for the small, same-signed angles of poses). The root
// offset blends by `weight`.
void blendPose(Pose& base, const Pose& layer, float weight, std::span<const float> mask = {});
// Additive: adds the layer's rotations times weight * mask[b], and its scales' difference
// from 1 the same way (and its root offset times weight). For layers authored as offsets
// from rest, such as a recoil, a lean or a squash.
void addPose(Pose& base, const Pose& layer, float weight, std::span<const float> mask = {});

}  // namespace engine
