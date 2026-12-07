#pragma once

#include <algorithm>
#include <cstdint>
#include <span>
#include <vector>

#include "engine/gfx/color.h"
#include "engine/gfx/iso_surface.h"
#include "engine/gfx/skinned_mesh.h"
#include "engine/math/vec.h"

namespace rpg {

// --- one skin over a skeleton ----------------------------------------------------------------
//
// A creature's body is one closed surface: the smooth union of its chains. A chain is a
// row of joints (the spine with the head, the tail, a limb, an ear...), each with a cross
// section (half a width and half a height, so chests are deep, tails flat and heads wide);
// its skin is the envelope of those sections swept along a smooth curve through the
// joints. Where chains meet (a leg into the body, an ear into the skull) they melt into
// each other over their `blend` radius instead of intersecting.
//
// The union is an implicit surface (a field that is negative inside), meshed once with
// surface nets on the right half (x >= 0) and mirrored, so a body is exactly symmetric.
// Everything below y = 0 is cut away flat: soles, and bellies resting on the ground.
// Model space is the creatures': meters, feet at the origin, facing -Z, x to its right.

struct SkinJoint {
    engine::Vec3 at;
    float w = 0.1f;  // half the section's width (along the chain's `side`)
    float h = 0.1f;  // half its height (across the chain and its side)
};

// The paint of a chain from a place along it on (`from` counts joints: 1.5 is halfway
// between the second and the third), and of its underside if that differs.
struct SkinZone {
    float from = 0.0f;
    int paint = 0;
    int belly = -1;  // -1: the same all round
};

struct SkinChain {
    std::vector<SkinJoint> joints;  // one or more
    std::vector<int> bones;         // the bone each span between joints follows (joints - 1; one joint: one bone)
    engine::Vec3 side{1.0f, 0.0f, 0.0f};  // the direction widths are measured along
    bool paired = false;   // built on the right (x > 0) and mirrored; else it lies in the x = 0 plane
    float smooth = 1.0f;   // how far its corners are rounded: 0 straight spans, 1 a curve through the joints
    float blend = 0.04f;   // the radius of the fillet where it meets the chains before it, meters
    float grip = 0.3f;     // the share of a span, each side of a joint, over which the skin passes to the next bone
    std::vector<SkinZone> zones;  // by `from`, ascending; none: paint 0
    float belly = 2.2f;    // where the underside starts, radians round the section from its top
    int partOf = -1;       // an earlier chain whose skin this one's is a part of (its paint and texture run on
                           // over it, with no line between them: a fleece's puffs on its coat); -1: its own
    bool yields = false;   // its skin is cut away inside the skin's clear spots (SkinClear)
};

// A spot the chains marked `yields` keep out of, so what lies under them shows there (the
// eyes under a fleece, a mane or a cap): a ball, or with `to` the round-ended stretch from
// `at` to it (out from an eye, so nothing stands in front of it either). On the right half
// (x >= 0): the left is its mirror.
struct SkinClear {
    engine::Vec3 at;
    float radius = 0.05f;
    engine::Vec3 to = at;
    // How deep inside it a point is (negative: outside).
    float depth(engine::Vec3 p) const {
        const engine::Vec3 along = to - at;
        const float l2 = engine::dot(along, along);
        const float t = l2 > 0.0f ? std::clamp(engine::dot(p - at, along) / l2, 0.0f, 1.0f) : 0.0f;
        return radius - engine::length(p - (at + along * t));
    }
};

// What a zone is painted with: a flat color, or a material's layer (strands run along the
// chain: u goes round it, v along it).
struct SkinPaint {
    engine::Rgba8 color{255, 255, 255, 255};
    int layer = -1;
    float tile = 0.5f;  // meters per repeat
};

// A mark painted into the skin (a cow's patch, a stripe): the skin inside an oval takes the
// mark's paint, with a clean line round it like the zones'. The oval lies on the skin at
// `at`, its half axes `x` and `y` at right angles, and reaches `depth` in and out of it. A
// mark is where it's put: one on the right flank isn't on the left, and one over the back
// runs across the middle. Later marks cover earlier ones. Marks should be a few cells
// across, or their outline is the mesh's.
struct SkinMark {
    engine::Vec3 at;
    engine::Vec3 x{0.05f, 0.0f, 0.0f}, y{0.0f, 0.05f, 0.0f};
    float depth = 0.05f;
    int paint = 0;
    int chain = -1;  // only this chain's skin (-1: whatever is inside)
};

// A flap of the skin that opens (a lower jaw). The skin of one chain is cut along a plane, and
// what lies under the plane and ahead of a hinge line in it follows `bone` instead of the bone
// it followed (`base`: only skin that is all that bone's opens), more and more over `ease`
// from the hinge on. The two sides of the cut share no vertices, so nothing shows at rest and
// the cut opens from the hinge forward when the bone turns. Under the plane, ahead of the
// hinge, the chain's skin wears its underside's paint right up to the cut. The plane and the
// hinge are the same on both sides of the body (the hinge runs along x).
struct SkinFlap {
    int chain = 0;
    int bone = -1;  // -1: no flap
    int base = -1;
    engine::Vec3 hinge;                      // a point of the hinge line
    engine::Vec3 up{0.0f, 1.0f, 0.0f};       // the plane's normal, away from the flap
    engine::Vec3 forward{0.0f, 0.0f, -1.0f}; // the way the flap runs from the hinge, in the plane
    float ease = 0.05f;   // meters from the hinge to where the flap follows its bone wholly
    float from = 0.0f;    // only the chain's skin from here on (in joints), eased in over `fade` more
    float fade = 0.5f;

    bool under(engine::Vec3 p) const { return engine::dot(p - hinge, up) < 0.0f; }
    // How much of the flap's bone the skin at a point under the plane follows, 0..1 (`u`: how
    // far along the chain the point is).
    float weight(engine::Vec3 p, float u) const {
        if (bone < 0) return 0.0f;
        const float a = std::clamp(engine::dot(p - hinge, forward) / std::max(ease, 1e-5f), 0.0f, 1.0f);
        const float b = std::clamp((u - from) / std::max(fade, 1e-5f), 0.0f, 1.0f);
        return a * a * (3.0f - 2.0f * a) * b * b * (3.0f - 2.0f * b);
    }
};

struct SkinStats {
    float cell = 0.0f;  // the mesher's cell, meters
    int samples = 0;    // field samples taken
    int vertices = 0, triangles = 0;
};

// The skin of a set of chains: its mesh, and the surface itself for whatever sits on it
// (faces, horns): where it is along a ray, its normal, the bones it follows there.
class CreatureSkin {
public:
    // `mirrorBone` maps every bone to its twin on the other side (itself on the midline).
    // `detail` is about how many vertices the skin should come out at (the mesher's cell
    // follows from the chains' surface area); parts thinner than a cell or so are fattened
    // until they show. Pure.
    void build(std::vector<SkinChain> chains, std::span<const SkinPaint> paints, std::span<const int> mirrorBone,
               float detail = 4200.0f);
    // The same in two steps, for marks that need the surface to find their place: after
    // shape() the surface can be asked (value, surface, normal, project, weights, cell);
    // finish() meshes it with the marks painted in.
    void shape(std::vector<SkinChain> chains, std::span<const int> mirrorBone, float detail = 4200.0f,
               std::span<const SkinClear> clear = {}, const SkinFlap& flap = {});
    void finish(std::span<const SkinPaint> paints, std::span<const SkinMark> marks = {});
    float cell() const { return cell_; }

    engine::SkinnedMeshData mesh;  // the whole body, both halves
    SkinStats stats;

    // The field: negative inside the body, about the distance to the skin near it.
    float value(engine::Vec3 p) const;
    // Where a ray from a point inside the body leaves it (the point itself if it isn't inside).
    engine::Vec3 surface(engine::Vec3 from, engine::Vec3 direction, float reach = 2.0f) const;
    // The skin's normal at (or near) a point on it.
    engine::Vec3 normal(engine::Vec3 at) const;
    // A point near the skin moved onto it.
    engine::Vec3 project(engine::Vec3 p) const;
    // How the skin at a point is bound to the rig (a point of a flap, under its cut: with the flap).
    engine::SkinWeights weights(engine::Vec3 p) const;
    const SkinFlap& flap() const { return flap_; }
    // The chain nearest a point, and how far along it the point is (in joints).
    int chainAt(engine::Vec3 p, float* along = nullptr) const;

private:
    struct Seg {  // a rounded cone of elliptical section between two samples of a chain
        engine::Vec3 a, axis, side, up;
        float len = 0.0f, invLen = 0.0f, slant = 0.0f;
        float wa = 0.0f, ha = 0.0f, wb = 0.0f, hb = 0.0f, ra = 0.0f, rb = 0.0f;
        float ua = 0.0f, ub = 0.0f;
        engine::Vec3 lo, hi;  // padded bounds
    };
    struct Sampled {
        std::vector<Seg> segs;
        std::vector<float> arc;  // meters along the chain at each joint
        float girth = 0.1f;      // its mean radius
        engine::Vec3 lo, hi;
    };
    struct Hit {
        float d = 0.0f, u = 0.0f, theta = 0.0f;
        float over = 0.0f;  // how far beyond its nearest piece's end the point is, along it (a joint's round end)
        bool mirrored = false;
    };
    static float distance(const Seg& s, engine::Vec3 p);
    void probe(engine::Vec3 p, Hit* out) const;
    float combine(const Hit* hits, float y) const;
    engine::SkinWeights weightsOf(const Hit* hits) const;
    engine::FieldGrid field(float cell, int* samples) const;

    std::vector<SkinChain> chains_;
    std::vector<Sampled> sampled_;
    std::vector<int> mirrorBone_;
    std::vector<SkinClear> clear_;
    SkinFlap flap_;
    float cell_ = 0.01f;
    engine::FieldGrid grid_;  // the field as shape() sampled it, for finish()
};

}  // namespace rpg
