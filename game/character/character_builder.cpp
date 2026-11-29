#include "game/character/character_builder.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <initializer_list>
#include <span>
#include <string>
#include <vector>

#include "engine/math/mat4.h"
#include "engine/math/scalar.h"
#include "game/character/head_shape.h"

namespace rpg {
namespace {

using engine::Mat4;
using engine::MeshData;
using engine::Surface;
using engine::Vec2;
using engine::Vec3;

constexpr float kHumanHeight = 1.45f;  // the figure below, before the race's scale
constexpr std::uint8_t kDetail = engine::kVertexNoOutline;

// --- body plan ---------------------------------------------------------------------------
//
// The figure is laid out in "human units" (the human figure is 1.45 m: big head, small
// body, stubby limbs), shaped by the race's proportions, then scaled to its height.

// The torso is one soft shape: a superellipse "egg" (fuller sides than an ellipse, a
// little wider low than high) from the crotch to the neck, its depth a share of its width.
constexpr float kTorsoPower = 2.3f;   // 2: an ellipse; higher: fuller, squarer sides
constexpr float kTorsoPear = 0.06f;   // > 0: wider toward the hips
constexpr float kTorsoDepth = 0.86f;  // depth / width

float torsoCurve(float t) {  // t: -1 bottom .. 1 top; unnormalized half width
    const float a = std::clamp(std::fabs(t), 0.0f, 1.0f);
    return std::pow(std::max(0.0f, 1.0f - std::pow(a, kTorsoPower)), 1.0f / kTorsoPower) * (1.0f - kTorsoPear * t);
}

float torsoCurveMax() {
    static const float widest = [] {
        float m = 0.0f;
        for (int i = 0; i <= 200; ++i) m = std::max(m, torsoCurve(-1.0f + 2.0f * static_cast<float>(i) / 200.0f));
        return m;
    }();
    return widest;
}

struct Body {
    float hs = 1, tw = 1, th = 1, lg = 1, ar = 1, lt = 1;
    float hipY = 0.36f, hipX = 0.1f;
    Vec3 torsoC, torsoR;  // the torso's middle, and its widest half width, half height and deepest half depth
    float torsoBottom = 0.285f, torsoTop = 0.8f, torsoCap = 0.82f;  // the crotch, the shoulder line, the closed top
    float shoulderY = 0.69f, shoulderX = 0.17f;
    float armLen = 0.27f;     // shoulder pivot to the middle of the hand
    float upperArm = 0.125f;  // shoulder pivot to the elbow
    float elbowY = 0.565f, wristY = 0.47f, armR = 0.06f;
    float ankleY = 0.085f, kneeY = 0.22f, thighR = 0.082f;
    Vec3 headC;
    float headR = 0.35f;  // the head's nominal radius: hair and hats reach about this far
    HeadShape skull;      // the skin of the head
    float top = 1.45f;

    // The torso's half width (x) at height y, 0 above or below it; its half depth is
    // kTorsoDepth of that.
    float torsoHalfWidth(float y) const {
        const float t = (y - torsoC.y) / torsoR.y;
        return std::fabs(t) >= 1.0f ? 0.0f : torsoR.x * torsoCurve(t) / torsoCurveMax();
    }
    // Roughly how far p is outside the torso's surface (negative: inside), in meters.
    float torsoDistance(Vec3 p) const {
        const float w = torsoHalfWidth(p.y);
        return w <= 0.0f ? 1.0f : std::hypot(p.x, p.z / kTorsoDepth) - w;
    }
    // Where the face's skin is at (x, y), pushed `sink` meters inside.
    Vec3 onFace(float x, float y, float sink) const { return skull.point(skull.frontDir(x, y), -sink); }
};

Body makeBody(const RaceDef& r) {
    Body b;
    b.hs = r.head;
    b.tw = r.torsoWidth;
    b.th = r.torsoHeight;
    b.lg = r.legs;
    b.ar = r.arms;
    b.lt = r.limbs;
    b.hipY = 0.36f * b.lg;
    b.hipX = 0.1f * std::max(0.85f, b.tw);
    b.torsoTop = b.hipY + 0.44f * b.th;
    b.torsoBottom = b.hipY - 0.075f;
    b.torsoCap = b.torsoTop + 0.02f;
    b.torsoC = {0.0f, (b.torsoBottom + b.torsoCap) * 0.5f, 0.0f};
    b.torsoR = {0.2f * b.tw, (b.torsoCap - b.torsoBottom) * 0.5f, 0.2f * b.tw * kTorsoDepth};
    b.shoulderY = b.hipY + 0.33f * b.th;
    b.armR = 0.06f * b.lt;
    // Just inside the torso's edge: the top of the arm rounds the shoulder off.
    b.shoulderX = b.torsoHalfWidth(b.shoulderY) - 0.2f * b.armR;
    b.armLen = 0.27f * b.ar;
    b.upperArm = 0.125f * b.ar;
    b.elbowY = b.shoulderY - b.upperArm;
    b.wristY = b.shoulderY - b.armLen + 0.048f * b.lt;
    b.ankleY = 0.085f;
    b.kneeY = (b.hipY + b.ankleY) * 0.5f;
    b.thighR = 0.082f * b.lt;
    b.headR = 0.35f * b.hs;
    b.headC = {0.0f, b.torsoTop + 0.30f * b.hs, 0.0f};
    b.skull = HeadShape{b.headC, b.hs};
    b.top = b.headC.y + b.headR;
    return b;
}

// --- small geometry helpers ----------------------------------------------------------------

// A frame whose +Y points along `dir` and whose +Z leans toward `facing`, at `base`.
Mat4 orient(Vec3 base, Vec3 dir, Vec3 facing = {0.0f, 0.0f, -1.0f}) {
    const Vec3 y = engine::normalize(dir);
    Vec3 z = facing - y * engine::dot(facing, y);
    if (engine::length(z) < 1e-4f) z = engine::cross({1.0f, 0.0f, 0.0f}, y);
    z = engine::normalize(z);
    const Vec3 x = engine::cross(y, z);
    Mat4 m;
    m.at(0, 0) = x.x, m.at(1, 0) = x.y, m.at(2, 0) = x.z;
    m.at(0, 1) = y.x, m.at(1, 1) = y.y, m.at(2, 1) = y.z;
    m.at(0, 2) = z.x, m.at(1, 2) = z.y, m.at(2, 2) = z.z;
    m.at(0, 3) = base.x, m.at(1, 3) = base.y, m.at(2, 3) = base.z;
    return m;
}

Vec3 mirrorX(Vec3 v) {
    return {-v.x, v.y, v.z};
}

int segmentsFor(float radius) {
    return radius > 0.25f ? 20 : (radius > 0.12f ? 16 : (radius > 0.06f ? 12 : 8));
}

// A cone or a tapered tube along +Y from y = 0 (radius r0) to y = length (radius r1;
// 0 = a point), closed and rounded at both ends, for addLathe.
std::vector<Vec2> taperProfile(float length, float r0, float r1) {
    std::vector<Vec2> p;
    if (r1 <= 0.0f) {
        p.push_back({0.0f, length});
    } else {
        p.push_back({0.0f, length + r1 * 0.3f});
        p.push_back({r1 * 0.75f, length + r1 * 0.2f});
        p.push_back({r1, length});
    }
    for (const float t : {0.75f, 0.5f, 0.25f}) p.push_back({engine::lerp(r0, r1, t), length * t});
    p.push_back({r0, 0.0f});
    p.push_back({r0 * 0.7f, -r0 * 0.25f});
    p.push_back({0.0f, -r0 * 0.35f});
    return p;
}

// A dome: a half ellipsoid of radius 1 above y = 0, closed underneath.
std::vector<Vec2> domeProfile() {
    std::vector<Vec2> p;
    for (int i = 0; i <= 6; ++i) {
        const float a = engine::kPi * 0.5f * static_cast<float>(i) / 6.0f;
        p.push_back({std::sin(a), std::cos(a)});
    }
    p.push_back({0.96f, -0.04f});
    p.push_back({0.0f, -0.05f});
    return p;
}

// --- the builder ---------------------------------------------------------------------------

class Builder {
public:
    Builder(const CharacterDb& db, const Appearance& a, const MaterialLookup& layerOf) : a_(a), layerOf_(layerOf) {
        race_ = db.race(a.race);
        if (!race_ && !db.races().empty()) race_ = &db.races().front();
        style_ = db.hairStyle(a.hairStyle);
        if (!style_ && !db.hairStyles().empty()) style_ = &db.hairStyles().front();
        outfit_ = resolveOutfit(db, a);
        brows_ = db.browColor(a.hairColor);
        if (race_) b_ = makeBody(*race_);
    }

    CharacterBuild build() {
        skeleton();
        torso();
        arms();
        legs();
        head();
        hair();
        features();
        headPiece();
        backPiece();
        finish();
        return std::move(out_);
    }

private:
    // --- paints ---
    Surface flat(Pal c) const { return engine::flatSurface(engine::toRgba8(color(c))); }
    Surface material(const std::string& name, float tile, Pal fallback) const {
        const int layer = layerOf_ ? layerOf_(name) : -1;
        return layer >= 0 ? engine::texturedSurface(layer, tile) : flat(fallback);
    }
    Surface hairSurface() const { return material(a_.hairColor, 0.6f, Pal::Bark); }
    Surface paint(const Dye& p, float tile = 0.5f) const {
        switch (p.kind) {
            case Dye::Kind::Color: return flat(p.color);
            case Dye::Kind::Material: return material(p.material, tile, Pal::Stone);
            case Dye::Kind::Skin: return flat(a_.skin);
            case Dye::Kind::Hair: return hairSurface();
        }
        return flat(Pal::Stone);
    }
    Surface skin() const { return flat(a_.skin); }
    const WornPiece& worn(Slot slot) const { return outfit_[static_cast<std::size_t>(slot)]; }
    PieceKind wornKind(Slot slot) const { return worn(slot).kind; }

    // --- appending ---
    void add(int bone, const MeshData& part, const Mat4& transform = {}, std::uint8_t flags = 0) {
        out_.mesh.append(part, transform, bone, flags);
    }
    void ellipsoid(int bone, Vec3 c, Vec3 r, const Surface& s, std::uint8_t flags = 0, int segments = 0) {
        MeshData m;
        const float big = std::max({r.x, r.y, r.z});
        const int seg = segments > 0 ? segments : segmentsFor(big);
        m.addEllipsoid(c, r, s, seg, std::max(6, seg * 2 / 3));
        add(bone, m, {}, flags);
    }
    // An ellipsoid turned by `rotation` around its center.
    void ellipsoid(int bone, Vec3 c, Vec3 r, const Mat4& rotation, const Surface& s, std::uint8_t flags = 0) {
        MeshData m;
        const int seg = segmentsFor(std::max({r.x, r.y, r.z}));
        m.addEllipsoid({}, r, s, seg, std::max(6, seg * 2 / 3));
        add(bone, m, engine::translation(c) * rotation, flags);
    }
    // A capsule-like ellipsoid from a to b.
    void limb(int bone, Vec3 a, Vec3 b, float radius, const Surface& s, std::uint8_t flags = 0) {
        const Vec3 d = b - a;
        const float len = engine::length(d);
        MeshData m;
        const int seg = segmentsFor(std::max(radius, len * 0.5f));
        m.addEllipsoid({}, {radius, len * 0.5f + radius * 0.6f, radius}, s, seg, std::max(6, seg * 2 / 3));
        add(bone, m, orient((a + b) * 0.5f, d), flags);
    }
    // A tapered cone from `base` along `dir`, flattened across `facing` by `flatten`.
    void taper(int bone, Vec3 base, Vec3 dir, float length, float r0, float r1, const Surface& s,
               Vec3 facing = {0.0f, 0.0f, -1.0f}, float flatten = 1.0f, std::uint8_t flags = 0) {
        MeshData m;
        const std::vector<Vec2> profile = taperProfile(length, r0, r1);
        m.addLathe(profile, s, segmentsFor(r0) - 2);
        add(bone, m, orient(base, dir, facing) * engine::scaling({1.0f, 1.0f, flatten}), flags);
    }
    // The same pair on both sides: built for the right (+x) with `right`, mirrored on the
    // left, every bone moved to its mirror (arm_r -> arm_l, forearm_r -> forearm_l...).
    template <typename Fn>
    void bothSides(int boneR, Fn build) {
        const std::size_t first = out_.mesh.vertices.size();
        const std::size_t firstIndex = out_.mesh.indices.size();
        build(boneR);
        const std::size_t last = out_.mesh.vertices.size(), lastIndex = out_.mesh.indices.size();
        const auto offset = static_cast<std::uint32_t>(last - first);
        const auto mirrored = [&](std::uint8_t b) {
            return b < mirror_.size() ? static_cast<std::uint8_t>(mirror_[b]) : b;
        };
        for (std::size_t i = first; i < last; ++i) {
            engine::SkinnedVertex v = out_.mesh.vertices[i];
            v.position.x = -v.position.x;
            v.normal.x = -v.normal.x;
            v.bone = mirrored(v.bone);
            v.bone2 = mirrored(v.bone2);
            out_.mesh.vertices.push_back(v);
        }
        for (std::size_t i = firstIndex; i + 2 < lastIndex; i += 3) {  // a mirror flips the winding back
            out_.mesh.indices.push_back(out_.mesh.indices[i] + offset);
            out_.mesh.indices.push_back(out_.mesh.indices[i + 2] + offset);
            out_.mesh.indices.push_back(out_.mesh.indices[i + 1] + offset);
        }
    }
    // Each bone's mirror image by name (x_r <-> x_l; others are their own).
    void mirrorTable() {
        const engine::Rig& rig = out_.rig;
        mirror_.resize(rig.size());
        for (std::size_t i = 0; i < rig.size(); ++i) {
            mirror_[i] = static_cast<int>(i);
            const std::string& name = rig.bones[i].name;
            if (name.size() > 2 && name[name.size() - 2] == '_' && (name.back() == 'r' || name.back() == 'l')) {
                std::string other = name;
                other.back() = name.back() == 'r' ? 'l' : 'r';
                const int found = rig.bone(other);
                if (found >= 0) mirror_[i] = found;
            }
        }
    }

    int bone(const char* name, int parent, Vec3 modelPivot) {
        const Vec3 parentPivot = parent >= 0 ? out_.rig.restPivot(parent) : Vec3{};
        return out_.rig.addBone(name, parent, modelPivot - parentPivot);
    }

    bool hasFeature(FeatureKind kind, const Feature** found = nullptr) const {
        if (!race_) return false;
        for (std::size_t i = 0; i < race_->features.size(); ++i) {
            const Feature& f = race_->features[i];
            if (f.kind != kind) continue;
            if (i < 32 && !(a_.features & (1u << i))) continue;
            if (found) *found = &f;
            return true;
        }
        return false;
    }

    bool hasHairPiece(HairPieceKind kind) const {
        if (!style_) return false;
        return std::any_of(style_->pieces.begin(), style_->pieces.end(), [&](const HairPiece& p) { return p.kind == kind; });
    }

    // --- skeleton ---
    void skeleton() {
        HumanoidBones& bones = out_.shape.bones;
        bones.root = bone("root", -1, {0.0f, b_.hipY, 0.0f});
        bones.body = bone("body", bones.root, {0.0f, b_.hipY + 0.06f * b_.th, 0.0f});
        bones.chest = bone("chest", bones.body, {0.0f, b_.hipY + 0.24f * b_.th, 0.0f});
        bones.head = bone("head", bones.chest, {0.0f, b_.torsoTop - 0.03f, 0.0f});
        bones.armL = bone("arm_l", bones.chest, {-b_.shoulderX, b_.shoulderY, 0.0f});
        bones.armR = bone("arm_r", bones.chest, {b_.shoulderX, b_.shoulderY, 0.0f});
        bones.forearmL = bone("forearm_l", bones.armL, {-b_.shoulderX, b_.shoulderY - b_.upperArm, 0.0f});
        bones.forearmR = bone("forearm_r", bones.armR, {b_.shoulderX, b_.shoulderY - b_.upperArm, 0.0f});
        bones.legL = bone("leg_l", bones.root, {-b_.hipX, b_.hipY, 0.0f});
        bones.legR = bone("leg_r", bones.root, {b_.hipX, b_.hipY, 0.0f});
        bones.shinL = bone("shin_l", bones.legL, {-b_.hipX, b_.kneeY, 0.0f});
        bones.shinR = bone("shin_r", bones.legR, {b_.hipX, b_.kneeY, 0.0f});
        bones.footL = bone("foot_l", bones.shinL, {-b_.hipX, b_.ankleY, 0.0f});
        bones.footR = bone("foot_r", bones.shinR, {b_.hipX, b_.ankleY, 0.0f});

        const Feature* f = nullptr;
        if (hasFeature(FeatureKind::Ears, &f) && static_cast<EarShape>(f->shape) != EarShape::Round) {
            const Vec3 pivot = earPivot(static_cast<EarShape>(f->shape));
            bones.earL = bone("ear_l", bones.head, mirrorX(pivot));
            bones.earR = bone("ear_r", bones.head, pivot);
        }
        const bool hood = wornKind(Slot::Head) == PieceKind::Hood;
        if (!hood && (hasHairPiece(HairPieceKind::Ponytail) || hasHairPiece(HairPieceKind::Braids))) {
            bones.hair = bone("hair", bones.head, ponytailRoot());
        }
        const PieceKind back = wornKind(Slot::Back);
        if (back == PieceKind::Cape || back == PieceKind::Cloak) {
            bones.cape = bone("cape", bones.chest, {0.0f, b_.torsoTop - 0.06f, b_.torsoR.z * 0.75f});
        }
        if (hasFeature(FeatureKind::Wings, &f)) {
            const Vec3 pivot{0.06f * b_.tw, b_.shoulderY - 0.03f, b_.torsoR.z * 0.75f};
            bones.wingL = bone("wing_l", bones.chest, mirrorX(pivot));
            bones.wingR = bone("wing_r", bones.chest, pivot);
        }
        if (hasFeature(FeatureKind::Tail, &f)) {
            const std::array<Vec3, 4> points = tailPoints(static_cast<TailShape>(f->shape), f->size);
            const int segments = static_cast<TailShape>(f->shape) == TailShape::Bunny ? 1 : 3;
            int parent = bones.root;
            for (int i = 0; i < segments; ++i) {
                static constexpr const char* kNames[] = {"tail_1", "tail_2", "tail_3"};
                parent = bone(kNames[i], parent, points[static_cast<std::size_t>(i)]);
                bones.tail[static_cast<std::size_t>(i)] = parent;
            }
        }

        // The face's moving parts, each on a bone of its own (poseFace shows, hides and
        // squashes them). The eyes' bones turn about points inside the head, so a hidden
        // part collapses out of sight; the open eyes squash toward their lower lid, the
        // brows turn about their outer ends, the mouth opens down from the smile.
        const FaceLayout layout = faceLayout();
        const float inside = b_.headC.z;
        bones.eyes = bone("eyes", bones.head, {0.0f, layout.eyeY - 0.3f * layout.eyeH, inside});
        bones.eyesShut = bone("eyes_shut", bones.head, {0.0f, layout.eyeY, inside});
        bones.eyesSqueezed = bone("eyes_squeezed", bones.head, {0.0f, layout.eyeY, inside});
        bones.eyesX = bone("eyes_x", bones.head, {0.0f, layout.eyeY, inside});
        bones.browL = bone("brow_l", bones.head, mirrorX(layout.browPivot));
        bones.browR = bone("brow_r", bones.head, layout.browPivot);
        bones.mouth = bone("mouth", bones.head, b_.onFace(0.0f, layout.mouthY, 0.0f));

        // Sockets.
        const float forearm = b_.armLen - b_.upperArm;
        out_.rig.addSocket(std::string(kSocketRightHand), bones.forearmR, {0.0f, -forearm, 0.0f});
        out_.rig.addSocket(std::string(kSocketLeftHand), bones.forearmL, {0.0f, -forearm, 0.0f});
        const Vec3 chestPivot = out_.rig.restPivot(bones.chest);
        out_.rig.addSocket(std::string(kSocketBack), bones.chest,
                           Vec3{0.0f, b_.shoulderY - 0.05f, b_.torsoR.z + 0.04f} - chestPivot);
        out_.rig.addSocket(std::string(kSocketHeadTop), bones.head, b_.headC + Vec3{0.0f, b_.headR, 0.0f} -
                                                                         out_.rig.restPivot(bones.head));
        mirrorTable();
    }

    Vec3 earPivot(EarShape shape) const {
        const Vec3 h = b_.headC;
        const float s = b_.hs;
        switch (shape) {
            case EarShape::Round: return h + Vec3{0.33f, -0.08f, 0.03f} * s;
            case EarShape::Pointed: return h + Vec3{0.3f, -0.07f, 0.03f} * s;
            case EarShape::Cat: return h + Vec3{0.19f, 0.26f, 0.0f} * s;
            case EarShape::Fox: return h + Vec3{0.18f, 0.26f, 0.0f} * s;
            case EarShape::Bunny: return h + Vec3{0.11f, 0.3f, 0.04f} * s;
            case EarShape::Goat: return h + Vec3{0.3f, 0.02f, 0.03f} * s;
        }
        return h;
    }

    // Tail joints (model space): the base, two joints and the tip.
    std::array<Vec3, 4> tailPoints(TailShape shape, float size) const {
        const Vec3 base{0.0f, b_.hipY + 0.01f, b_.torsoR.z * 0.8f};
        const auto chain = [&](Vec3 d1, Vec3 d2, Vec3 d3) {
            const Vec3 p1 = base + d1 * size, p2 = p1 + d2 * size;
            return std::array<Vec3, 4>{base, p1, p2, p2 + d3 * size};
        };
        switch (shape) {
            case TailShape::Cat: return chain({0.0f, 0.0f, 0.17f}, {0.0f, 0.14f, 0.08f}, {0.0f, 0.13f, -0.03f});
            case TailShape::Fox: return chain({0.0f, 0.05f, 0.17f}, {0.0f, 0.16f, 0.11f}, {0.0f, 0.15f, -0.01f});
            case TailShape::Lizard: return chain({0.0f, -0.1f, 0.2f}, {0.0f, -0.07f, 0.2f}, {0.0f, 0.0f, 0.2f});
            case TailShape::Bunny: return {base, base, base, base};
        }
        return {base, base, base, base};
    }

    // --- body ---
    //
    // The body is a few soft shapes that run into each other: the torso (one loft from the
    // crotch to the neck), arms and legs (continuous tapered tubes from the shoulder to the
    // wrist and the hip to the ankle), mitten hands and round shoes. Clothes are the same
    // shapes, thickened and painted where they cover them, with a step at their edges, so
    // sleeves and trouser legs bend with the elbows and knees. Where a limb runs into the
    // torso it blends into the torso's bone and its outline fades, so joints show no seam.
    Surface chestSurface() const {
        const WornPiece& c = worn(Slot::Chest);
        return c.kind == PieceKind::None ? flat(Pal::Cream) : paint(c.main);
    }
    static float smooth01(float x) {
        x = engine::clamp(x, 0.0f, 1.0f);
        return x * x * (3.0f - 2.0f * x);
    }

    // Skin weights of the torso at rest: the hips follow the pelvis (root) and, low on each
    // side, a share of that thigh; the belly blends into the waist (body), the chest into
    // the chest bone.
    engine::SkinWeights torsoWeights(Vec3 p) const {
        const HumanoidBones& bn = out_.shape.bones;
        const float yA0 = b_.hipY + 0.03f * b_.th, yA1 = b_.hipY + 0.12f * b_.th;
        const float yB0 = b_.hipY + 0.17f * b_.th, yB1 = b_.hipY + 0.28f * b_.th;
        if (p.y < b_.hipY) {
            const float down = smooth01((b_.hipY - p.y) / (b_.hipY - b_.torsoBottom));
            const float side = smooth01(std::fabs(p.x) / (1.2f * b_.hipX));
            return {bn.root, p.x > 0.0f ? bn.legR : bn.legL, 0.3f * down * side, 1.0f};
        }
        if (p.y < yA1) return {bn.root, bn.body, smooth01((p.y - yA0) / (yA1 - yA0)), 1.0f};
        if (p.y < yB0) return {bn.body, -1, 0.0f, 1.0f};
        return {bn.body, bn.chest, smooth01((p.y - yB0) / (yB1 - yB0)), 1.0f};
    }
    // A band lying on the torso (collars, belts): skinned like it, without an outline of
    // its own: it stands out less than the torso's ink reaches, so its silhouette is inked
    // anyway, and its edges draw no dashed seam where they tuck into the body.
    engine::SkinWeights tuckedWeights(Vec3 p) const {
        engine::SkinWeights w = torsoWeights(p);
        w.outline = 0.0f;
        return w;
    }
    // The ink outline near a limb's root fades where the limb is inside the torso, so the
    // joint draws no seam; the limb's own silhouette keeps it.
    float jointOutline(Vec3 p, Vec3 pivot, float reach) const {
        const float far = smooth01((engine::length(p - pivot) - 0.75f * reach) / (0.25f * reach));
        return std::max(far, smooth01((b_.torsoDistance(p) + 0.008f) / 0.024f));
    }
    // A right arm vertex: the shoulder blends from the chest into the arm, the elbow from
    // the upper arm into the forearm.
    engine::SkinWeights armWeights(Vec3 p) const {
        const HumanoidBones& bn = out_.shape.bones;
        const float zone = 0.045f * b_.ar;
        const float outline = jointOutline(p, {b_.shoulderX, b_.shoulderY, 0.0f}, 2.2f * b_.armR);
        if (p.y > b_.elbowY + zone) {
            return {bn.chest, bn.armR, smooth01((b_.shoulderY + 0.035f - p.y) / 0.09f), outline};
        }
        return {bn.armR, bn.forearmR, smooth01((b_.elbowY + zone - p.y) / (2.0f * zone)), outline};
    }
    // A right leg vertex: the top of the thigh blends from the pelvis, the knee from the
    // thigh into the shin.
    engine::SkinWeights legWeights(Vec3 p) const {
        const HumanoidBones& bn = out_.shape.bones;
        const float zone = 0.042f * b_.lg;
        const float outline = jointOutline(p, {b_.hipX, b_.hipY, 0.0f}, 2.2f * b_.thighR);
        if (p.y > b_.kneeY + zone) return {bn.root, bn.legR, smooth01((b_.hipY + 0.03f - p.y) / 0.08f), outline};
        return {bn.legR, bn.shinR, smooth01((b_.kneeY + zone - p.y) / (2.0f * zone)), outline};
    }

    // What covers a stretch of a limb: from `top` down to `bottom`, painted with
    // surfaces[surface] and `thick` proud of the bare limb.
    struct Cover {
        float top, bottom;
        int surface;
        float thick;
    };
    // Loft rings down a limb whose bare profile is `knots` ((y, radius), top to bottom,
    // the ends radius 0): each height takes the last cover over it, or the bare surface 0,
    // with a step at every cover's edge.
    static std::vector<engine::LoftRing> limbRings(std::span<const Vec2> knots, std::span<const Cover> covers) {
        std::vector<float> ys;
        for (const Vec2& k : knots) ys.push_back(k.x);
        const float yTop = knots.front().x, yBottom = knots.back().x;
        for (const Cover& c : covers) {
            for (const float y : {c.top, c.bottom}) {
                if (y < yTop && y > yBottom) ys.push_back(y);
            }
        }
        std::sort(ys.begin(), ys.end(), std::greater<>());
        ys.erase(std::unique(ys.begin(), ys.end(), [](float a, float b) { return std::fabs(a - b) < 1e-5f; }), ys.end());
        const auto radius = [&](float y) {
            for (std::size_t i = 0; i + 1 < knots.size(); ++i) {
                const Vec2 a = knots[i], b = knots[i + 1];
                if (y <= a.x && y >= b.x) return a.x - b.x > 1e-6f ? engine::lerp(b.y, a.y, (y - b.x) / (a.x - b.x)) : a.y;
            }
            return 0.0f;
        };
        const auto coverAt = [&](float y) {
            const Cover* found = nullptr;
            for (const Cover& c : covers) {
                if (y < c.top && y > c.bottom) found = &c;
            }
            return found;
        };
        std::vector<engine::LoftRing> rings;
        for (const float y : ys) {
            const float r = radius(y);
            const auto ring = [&](const Cover* c) {
                const float rr = r > 0.0f ? r + (c ? c->thick : 0.0f) : 0.0f;
                rings.push_back({y, rr, rr, c ? c->surface : 0});
            };
            const Cover* above = coverAt(y + 1e-4f);
            const Cover* below = coverAt(y - 1e-4f);
            ring(above);
            if (above != below && r > 0.0f) ring(below);
        }
        return rings;
    }
    // Knots of a tube's round end: a half sphere of radius r around y, from the pole down
    // to the equator (top) or from the equator down to the pole (bottom).
    static void capKnots(std::vector<Vec2>& knots, float y, float r, bool top) {
        static constexpr float kAngles[] = {0.0f, 0.45f, 0.85f, 1.2f};
        if (top) {
            for (const float a : kAngles) knots.push_back({y + r * std::cos(a), r * std::sin(a)});
        } else {
            for (int i = 3; i >= 0; --i) knots.push_back({y - r * std::cos(kAngles[i]), r * std::sin(kAngles[i])});
        }
    }

    // The torso: one loft from the neck down to the crotch, painted `upper` above `splitY`
    // and `lower` below.
    void torsoShape(const Surface& upper, const Surface& lower, float splitY) {
        std::vector<engine::LoftRing> rings;
        constexpr int kRings = 22;
        float lastY = 1e9f;
        for (int k = 0; k <= kRings; ++k) {
            const float t = std::cos(engine::kPi * static_cast<float>(k) / kRings);  // 1 top .. -1 bottom
            const float y = b_.torsoC.y + t * b_.torsoR.y;
            if (lastY > splitY && y <= splitY) {  // the color edge
                const float w = b_.torsoHalfWidth(splitY);
                rings.push_back({splitY, w, w * kTorsoDepth, 0});
                rings.push_back({splitY, w, w * kTorsoDepth, 1});
            }
            const float w = (k == 0 || k == kRings) ? 0.0f : b_.torsoHalfWidth(y);
            rings.push_back({y, w, w * kTorsoDepth, y > splitY ? 0 : 1});
            lastY = y;
        }
        MeshData m;
        const Surface surfaces[] = {upper, lower};
        m.addLoft(rings, surfaces, 22);
        out_.mesh.append(m, {}, [this](Vec3 p) { return torsoWeights(p); });
    }
    // A band around the torso from y0 up to y1, `out` meters proud of it (collars, belts),
    // its edges tucked back into the body.
    void torsoBand(float y0, float y1, float out, const Surface& s, std::uint8_t flags = 0) {
        std::vector<engine::LoftRing> rings;
        const auto ring = [&](float y, float extra) {
            const float w = b_.torsoHalfWidth(y);
            rings.push_back({y, std::max(0.0f, w + extra), std::max(0.0f, w * kTorsoDepth + extra), 0});
        };
        ring(y1 + 0.004f, -0.012f);
        for (int i = 0; i <= 4; ++i) ring(engine::lerp(y1, y0, static_cast<float>(i) / 4.0f), out);
        ring(y0 - 0.004f, -0.012f);
        MeshData m;
        m.addLoft(rings, std::span(&s, 1), 22);
        out_.mesh.append(m, {}, [this](Vec3 p) { return tuckedWeights(p); }, flags);
    }
    // A bell hanging from the torso (robes, dresses, skirts, a tunic's hem): tucked in at
    // `topY`, flaring to `r1` at `bottomY` with a `hem` band, closed underneath. Its sides
    // follow the thighs by up to `follow`, so the legs stay under it as they swing.
    void bell(float topY, float bottomY, float r1, const Surface& s, const Surface& hem, float follow) {
        std::vector<engine::LoftRing> rings;
        const float w0 = b_.torsoHalfWidth(topY) + 0.012f;
        const auto ring = [&](float y, float r, int surface) {
            const float body = b_.torsoHalfWidth(y);
            const float rx = std::max(r, body > 0.0f ? body + 0.012f : 0.0f);
            const float rz = std::max(r * kTorsoDepth, body > 0.0f ? body * kTorsoDepth + 0.012f : 0.0f);
            rings.push_back({y, rx, rz, surface});
        };
        rings.push_back({topY + 0.006f, w0 - 0.02f, (w0 - 0.02f) * kTorsoDepth, 0});
        for (int i = 0; i <= 5; ++i) {
            const float f = static_cast<float>(i) / 5.0f;
            ring(engine::lerp(topY, bottomY + 0.03f, f), engine::lerp(w0, r1, std::sqrt(f)), 0);
        }
        ring(bottomY + 0.03f, r1, 1);
        ring(bottomY + 0.004f, r1 + 0.003f, 1);
        rings.push_back({bottomY, r1 * 0.9f, r1 * 0.9f * kTorsoDepth, 1});
        rings.push_back({bottomY - 0.002f, 0.0f, 0.0f, 1});
        MeshData m;
        const Surface surfaces[] = {s, hem};
        m.addLoft(rings, surfaces, 22);
        const HumanoidBones& bn = out_.shape.bones;
        out_.mesh.append(m, {}, [&](Vec3 p) {
            const float down = smooth01((topY - p.y) / std::max(0.05f, topY - bottomY));
            const float side = smooth01(std::fabs(p.x) / (1.6f * b_.hipX));
            const float outline = p.y > topY - 0.03f ? smooth01((b_.torsoDistance(p) - 0.002f) / 0.01f) : 1.0f;
            return engine::SkinWeights{bn.root, p.x > 0.0f ? bn.legR : bn.legL, follow * down * side, outline};
        });
    }

    void torso() {
        const WornPiece& c = worn(Slot::Chest);
        const WornPiece& l = worn(Slot::Legs);
        const float waistY = b_.hipY + 0.07f * b_.th;  // where trousers meet a shirt
        const float beltY = b_.hipY + 0.085f * b_.th;
        const float collarY = b_.torsoTop - 0.06f * b_.th;
        const bool longTop = c.kind == PieceKind::Tunic || c.kind == PieceKind::Padded || c.kind == PieceKind::Robe ||
                             c.kind == PieceKind::Dress;
        const bool trousers = l.kind == PieceKind::Pants || l.kind == PieceKind::Shorts;
        const Surface upper = chestSurface();
        torsoShape(upper, !longTop && trousers ? paint(l.main) : upper, waistY);
        if (c.kind == PieceKind::None) return;

        const auto collar = [&](float scale, const Surface& s) {
            torsoBand(collarY - 0.03f * scale, collarY + 0.025f * scale, 0.016f * scale, s);
        };
        const auto belt = [&](float y, const Surface& s) { torsoBand(y - 0.024f, y + 0.024f, 0.014f, s); };
        const auto buckle = [&](float y, const Surface& s) {
            const float z = -b_.torsoHalfWidth(y) * kTorsoDepth - 0.016f;
            ellipsoid(out_.shape.bones.body, {0.0f, y, z}, {0.035f, 0.03f, 0.014f}, s, kDetail);
        };
        // A short skirt below the belt: a tunic's or a jacket's hem over the hips.
        const auto hem = [&](float flare, const Surface& s, const Surface& edge) {
            bell(beltY - 0.01f, b_.torsoBottom + 0.005f, b_.torsoR.x + flare, s, edge, 0.25f);
        };
        switch (c.kind) {
            case PieceKind::Shirt:
                collar(1.0f, paint(c.trim));
                break;
            case PieceKind::Tunic:
                collar(1.0f, paint(c.trim));
                hem(0.03f, paint(c.main), paint(c.main));
                belt(beltY, paint(c.accent));
                break;
            case PieceKind::Padded:
                collar(1.25f, paint(c.trim));
                hem(0.04f, paint(c.main), paint(c.trim));
                belt(beltY, paint(c.trim));
                buckle(beltY, paint(c.accent));
                break;
            case PieceKind::Vest: {
                // The shirt shows down the front, between the vest's sides.
                const float top = b_.torsoC.y + 0.2f * b_.th, bottom = b_.hipY - 0.01f;
                std::vector<engine::LoftRing> rings;
                for (int i = 0; i <= 6; ++i) {
                    const float y = engine::lerp(top, bottom, static_cast<float>(i) / 6.0f);
                    const float w = b_.torsoHalfWidth(y);
                    rings.push_back({y, w + 0.004f, w * kTorsoDepth + 0.004f, 0});
                }
                MeshData panel;
                const Surface shirt = paint(c.trim);
                panel.addLoft(rings, std::span(&shirt, 1), 6, 1.5f * engine::kPi - 0.42f, 1.5f * engine::kPi + 0.42f);
                out_.mesh.append(panel, {}, [this](Vec3 p) { return torsoWeights(p); }, kDetail);
                collar(0.95f, paint(c.trim));
                hem(0.02f, paint(c.main), paint(c.main));
                for (const float y : {0.08f, -0.02f}) {
                    const float at = b_.torsoC.y + y * b_.th;
                    const float z = -b_.torsoHalfWidth(at) * kTorsoDepth - 0.006f;
                    ellipsoid(out_.shape.bones.chest, {0.0f, at, z}, {0.018f, 0.018f, 0.01f}, paint(c.accent), kDetail);
                }
                break;
            }
            case PieceKind::Robe:
                collar(1.0f, paint(c.trim));
                bell(beltY - 0.01f, engine::lerp(b_.hipY, 0.05f, std::min(c.length, 1.0f)),
                     0.27f * b_.tw * std::max(1.0f, c.length), paint(c.main), paint(c.trim), 0.35f);
                belt(beltY + 0.01f, paint(c.accent));
                break;
            case PieceKind::Dress:
                collar(1.0f, paint(c.trim));
                bell(beltY - 0.01f, engine::lerp(b_.hipY, 0.05f, std::min(0.62f * c.length, 1.0f)), 0.27f * b_.tw,
                     paint(c.main), paint(c.trim), 0.35f);
                belt(beltY + 0.015f, paint(c.accent));
                break;
            case PieceKind::Apron: {
                collar(1.0f, paint(c.trim));
                // The apron: a panel down the front from the chest to the knees, tied at the waist.
                const float top = b_.hipY + 0.27f * b_.th;
                const float bottom = b_.kneeY - 0.01f;
                std::vector<engine::LoftRing> rings;
                for (int i = 0; i <= 8; ++i) {
                    const float y = engine::lerp(top, bottom, static_cast<float>(i) / 8.0f);
                    const float body = b_.torsoHalfWidth(std::max(y, b_.hipY - 0.02f));
                    const float away = 0.03f * smooth01((b_.hipY - y) / 0.1f);  // hangs clear of the knees
                    rings.push_back({y, body + 0.012f, body * kTorsoDepth + 0.012f + away, 0});
                }
                MeshData panel;
                const Surface s = engine::doubleSided(paint(c.accent));
                panel.addLoft(rings, std::span(&s, 1), 8, 1.5f * engine::kPi - 0.62f, 1.5f * engine::kPi + 0.62f);
                out_.mesh.append(panel, {}, [this](Vec3 p) { return torsoWeights(p); }, kDetail);
                belt(beltY, paint(c.accent));
                break;
            }
            default:
                break;
        }
    }

    // A mitten hand around `c`: a soft ball a little flat across the palm, the thumb forward.
    void hand(int bone, Vec3 c, const Surface& s) {
        const float k = b_.lt;
        ellipsoid(bone, c, Vec3{0.046f, 0.056f, 0.05f} * k, s);
        ellipsoid(bone, c + Vec3{-0.024f, 0.008f, -0.034f} * k, Vec3{0.02f, 0.03f, 0.021f} * k,
                  engine::rotationX(0.55f) * engine::rotationZ(0.35f), s);
    }

    void arms() {
        const WornPiece& c = worn(Slot::Chest);
        const WornPiece& g = worn(Slot::Hands);
        // Sleeves: the vest's shirt, a dress's short puffs, plain undershirt with nothing on.
        Surface sleeve = chestSurface();
        if (c.kind == PieceKind::Vest) sleeve = paint(c.trim);
        const float r = b_.armR;
        const float top = b_.shoulderY, elbow = b_.elbowY, wrist = b_.wristY;
        std::vector<Vec2> knots;
        capKnots(knots, top, r, true);
        knots.push_back({top - 0.04f * b_.ar, r * 0.96f});
        knots.push_back({elbow + 0.03f, r * 0.88f});
        knots.push_back({elbow, r * 0.84f});
        knots.push_back({elbow - 0.03f, r * 0.86f});
        knots.push_back({wrist + 0.025f, r * 0.76f});
        knots.push_back({wrist, r * 0.72f});
        knots.push_back({wrist - 0.02f, r * 0.55f});
        knots.push_back({wrist - 0.032f, 0.0f});

        // Surfaces: 0 skin, 1 sleeve, 2 sleeve trim, 3 glove, 4 glove cuff.
        const bool gloves = g.kind == PieceKind::Gloves;
        const Surface surfaces[] = {skin(), sleeve, paint(c.trim), gloves ? paint(g.main) : skin(),
                                    gloves ? paint(g.trim) : skin()};
        std::vector<Cover> covers;
        switch (c.kind) {
            case PieceKind::Dress:  // a short puffed sleeve
                covers.push_back({top + r * 2.0f, top - 0.075f * b_.ar, 1, 0.022f});
                break;
            case PieceKind::Robe:  // under the wide sleeve (below)
                covers.push_back({top + r * 2.0f, wrist + 0.02f, 1, 0.006f});
                break;
            default:
                covers.push_back({top + r * 2.0f, wrist + 0.012f, 1, 0.008f});
                break;
        }
        if (gloves) {
            covers.push_back({wrist + 0.055f * b_.ar, wrist - 0.1f, 3, 0.009f});
            covers.push_back({wrist + 0.07f * b_.ar, wrist + 0.045f * b_.ar, 4, 0.016f});
        }
        const std::vector<engine::LoftRing> rings = limbRings(knots, covers);
        const Mat4 place = engine::translation({b_.shoulderX, 0.0f, 0.0f});
        const auto weights = [this](Vec3 p) { return armWeights(p); };

        bothSides(out_.shape.bones.armR, [&](int) {
            MeshData m;
            m.addLoft(rings, surfaces, 12);
            out_.mesh.append(m, place, weights);
            if (c.kind == PieceKind::Robe) {
                // A wide sleeve: from the elbow it flares open toward the wrist.
                std::vector<engine::LoftRing> wide;
                const float y0 = elbow + 0.02f, y1 = wrist + 0.01f;
                wide.push_back({y0 + 0.004f, r * 0.8f, r * 0.8f, 0});
                for (int i = 0; i <= 4; ++i) {
                    const float f = static_cast<float>(i) / 4.0f;
                    const float rr = engine::lerp(r * 0.95f, r * 1.45f, f * f);
                    wide.push_back({engine::lerp(y0, y1, f), rr, rr, 0});
                }
                wide.push_back({y1, r * 1.45f, r * 1.45f, 1});
                wide.push_back({y1 - 0.022f, r * 1.5f, r * 1.5f, 1});
                wide.push_back({y1 - 0.026f, r * 0.75f, r * 0.75f, 1});
                MeshData w;
                const Surface ws[] = {sleeve, paint(c.trim)};
                w.addLoft(wide, ws, 12);
                out_.mesh.append(w, place, weights);
            }
            hand(out_.shape.bones.forearmR, {b_.shoulderX, b_.shoulderY - b_.armLen, 0.0f}, gloves ? paint(g.main) : skin());
            if (c.kind == PieceKind::Padded) {  // shoulder pads
                ellipsoid(out_.shape.bones.armR, {b_.shoulderX + 0.012f, b_.shoulderY + 0.02f, 0.0f},
                          Vec3{0.1f, 0.07f, 0.095f} * b_.lt, paint(c.accent));
            }
        });
    }

    // A round shoe (or a bare foot) on the foot bone: toes forward, the sole flat on the
    // ground.
    void shoe(int bone, bool bare, const Surface& s) {
        const float k = b_.lt;
        const Vec3 c{b_.hipX, bare ? 0.042f : 0.048f, bare ? -0.03f : -0.036f};
        const Vec3 r = bare ? Vec3{0.064f * k, 0.064f, 0.1f * k} : Vec3{0.075f * k, 0.072f, 0.118f * k};
        MeshData m;
        m.addEllipsoid(c, r, s, 16, 12);
        const float squash = c.y / r.y;  // the lower half flattened so the sole sits on y = 0
        for (engine::LitVertex& v : m.vertices) {
            if (v.position.y >= c.y) continue;
            v.position.y = c.y + (v.position.y - c.y) * squash;
            v.normal = engine::normalize(Vec3{v.normal.x, v.normal.y / squash, v.normal.z});
        }
        add(bone, m);
    }

    void legs() {
        const WornPiece& l = worn(Slot::Legs);
        const WornPiece& f = worn(Slot::Feet);
        const float k = b_.lt;
        const float hip = b_.hipY, knee = b_.kneeY, ankle = b_.ankleY;
        std::vector<Vec2> knots;
        capKnots(knots, hip, b_.thighR, true);
        knots.push_back({engine::lerp(hip, knee, 0.4f), b_.thighR * 0.96f});
        knots.push_back({knee + 0.04f, 0.07f * k});
        knots.push_back({knee, 0.066f * k});
        knots.push_back({knee - 0.035f, 0.067f * k});
        knots.push_back({engine::lerp(knee, ankle, 0.6f), 0.06f * k});
        knots.push_back({ankle + 0.02f, 0.054f * k});
        knots.push_back({ankle - 0.01f, 0.05f * k});
        knots.push_back({ankle - 0.03f, 0.035f * k});
        knots.push_back({ankle - 0.042f, 0.0f});

        // Surfaces: 0 skin, 1 trousers, 2 boot, 3 boot cuff.
        const Surface surfaces[] = {skin(), paint(l.main), paint(f.main), paint(f.trim)};
        std::vector<Cover> covers;
        if (l.kind == PieceKind::Pants) covers.push_back({hip + 1.0f, ankle + 0.04f, 1, 0.009f});
        if (l.kind == PieceKind::Shorts) covers.push_back({hip + 1.0f, knee + 0.03f * b_.lg, 1, 0.012f});
        if (f.kind == PieceKind::Boots) {
            const float shaftTop = std::min(hip - 0.07f, ankle + 0.155f);
            covers.push_back({shaftTop, ankle - 0.1f, 2, 0.014f});
            covers.push_back({shaftTop + 0.004f, shaftTop - 0.024f, 3, 0.02f});
        }
        const std::vector<engine::LoftRing> rings = limbRings(knots, covers);
        const bool bare = f.kind == PieceKind::None;
        bothSides(out_.shape.bones.legR, [&](int) {
            MeshData m;
            m.addLoft(rings, surfaces, 12);
            out_.mesh.append(m, engine::translation({b_.hipX, 0.0f, 0.0f}), [this](Vec3 p) { return legWeights(p); });
            shoe(out_.shape.bones.footR, bare, bare ? skin() : paint(f.main));
        });
        if (l.kind == PieceKind::Skirt) {
            const float topY = b_.hipY + 0.1f * b_.th;
            const float bottomY = b_.hipY * engine::lerp(1.0f, 0.42f, std::min(l.length, 1.5f));
            bell(topY, bottomY, 0.25f * b_.tw, paint(l.main), paint(l.main), 0.4f);
        }
    }

    // --- head ---
    //
    // The head is the skull (HeadShape: wider than tall, full cheeks, a small chin) in skin,
    // with the face's small parts lying on it and the hair over it: a cap that covers the
    // crown, the back and the sides down to a hairline around the face, and locks.
    void head() {
        const int head = out_.shape.bones.head;
        HeadShell skull;
        skull.top = [](float) { return 0.0f; };
        skull.bottom = [](float) { return engine::kPi; };
        skull.lift = [](float, float) { return 0.0f; };
        for (int i = 0; i <= 20; ++i) skull.rows.push_back(static_cast<float>(i) / 20.0f);
        skull.columns = 28;
        add(head, buildShell(b_.skull, skull, skin()));
        face();
    }

    // --- the face ---
    //
    // Small flat parts lying on the skin, none outlined: eyes with a shine (and an iris
    // where the race has colored eyes), brows in a shade of the hair, a little smile and
    // blushing cheeks. The parts that move or change sit on the face bones (skeleton()).

    // Where the face's parts go (model space, before the race's scale).
    struct FaceLayout {
        float eyeX = 0.0f, eyeY = 0.0f, eyeW = 0.0f, eyeH = 0.0f;  // the right eye's middle, half width and height
        float browY = 0.0f;                                       // the brows' middle height
        Vec3 browPivot;                                           // the right brow turns about its outer end
        float mouthY = 0.0f, mouthW = 0.0f;                       // the smile's middle and half width
        float cheekX = 0.0f, cheekY = 0.0f;
    };
    FaceLayout faceLayout() const {
        const float s = b_.hs, c = b_.headC.y;
        FaceLayout f;
        f.eyeX = 0.128f * s;
        f.eyeY = c - 0.055f * s;
        f.eyeW = 0.038f * s;
        f.eyeH = 0.056f * s;
        f.browY = f.eyeY + 0.1f * s;
        f.browPivot = b_.onFace(0.165f * s, f.browY, 0.0f);
        f.mouthY = c - 0.185f * s;
        f.mouthW = 0.032f * s;
        f.cheekX = 0.205f * s;
        f.cheekY = c - 0.148f * s;
        return f;
    }

    // A frame lying on the face at (x, y): x across the face to the right, y up it, z into
    // the head, its origin on the skin; `roll` turns x toward y.
    Mat4 faceFrame(float x, float y, float roll = 0.0f) const {
        const Vec3 dir = b_.skull.frontDir(x, y);
        const Vec3 n = b_.skull.normal(dir);
        Vec3 right = engine::normalize(engine::cross(n, {0.0f, 1.0f, 0.0f}));
        Vec3 up = engine::cross(right, n);
        if (roll != 0.0f) {
            const Vec3 r = right * std::cos(roll) + up * std::sin(roll);
            up = up * std::cos(roll) - right * std::sin(roll);
            right = r;
        }
        const Vec3 o = b_.skull.point(dir);
        Mat4 m;
        m.at(0, 0) = right.x, m.at(1, 0) = right.y, m.at(2, 0) = right.z;
        m.at(0, 1) = up.x, m.at(1, 1) = up.y, m.at(2, 1) = up.z;
        m.at(0, 2) = -n.x, m.at(1, 2) = -n.y, m.at(2, 2) = -n.z;
        m.at(0, 3) = o.x, m.at(1, 3) = o.y, m.at(2, 3) = o.z;
        return m;
    }
    // A small flat oval on the face around (x, y): half sizes rx, ry across it, standing
    // `lift` proud of the skin.
    void decal(int bone, float x, float y, float rx, float ry, const Surface& s, float lift, int segments = 10) {
        const float depth = 0.3f * std::min(rx, ry);
        MeshData m;
        m.addEllipsoid({}, {rx, ry, depth}, s, segments, std::max(6, segments * 2 / 3));
        add(bone, m, faceFrame(x, y) * engine::translation({0.0f, 0.0f, depth - lift}), kDetail);
    }
    // A stroke drawn on the face through points (x, y), `width` half wide with tapered
    // ends, standing `lift` proud of the skin.
    void stroke(int bone, std::initializer_list<Vec2> points, float width, const Surface& s, float lift) {
        std::vector<LockKnot> knots;
        const std::size_t n = points.size();
        std::size_t i = 0;
        for (const Vec2 p : points) {
            const Vec3 dir = b_.skull.frontDir(p.x, p.y);
            const float w = i == 0 || i + 1 == n ? 0.6f * width : width;
            knots.push_back({b_.skull.point(dir, lift - 0.4f * w), b_.skull.normal(dir), w, 0.4f * w});
            ++i;
        }
        addLock(bone, knots, s, 0.0f, 0.0f, n > 2 ? 6 : 3, 6, kDetail, 1);
    }

    void face() {
        const HumanoidBones& bn = out_.shape.bones;
        const FaceLayout f = faceLayout();
        const float s = b_.hs;
        const Surface ink = flat(Pal::Black), shine = flat(Pal::Cream);
        const float lid = 0.0045f * s;  // how far eyes and strokes stand off the skin
        for (const float side : {1.0f, -1.0f}) {
            const float x = side * f.eyeX;
            // Open: a tall black oval, an iris in its lower half, a big shine up and a small
            // one down (on the same side for both eyes: the light comes from one side).
            decal(bn.eyes, x, f.eyeY, f.eyeW, f.eyeH, ink, lid, 10);
            if (a_.eyes != Pal::Black) {
                decal(bn.eyes, x, f.eyeY - 0.017f * s, 0.029f * s, 0.034f * s, flat(a_.eyes), lid + 0.0016f * s, 8);
            }
            decal(bn.eyes, x + 0.012f * s, f.eyeY + 0.021f * s, 0.0135f * s, 0.016f * s, shine, lid + 0.0032f * s, 8);
            decal(bn.eyes, x - 0.013f * s, f.eyeY - 0.025f * s, 0.0065f * s, 0.0065f * s, shine, lid + 0.0032f * s, 6);
            // Shut: a soft arc where the lower lid was.
            const float w = 1.05f * f.eyeW;
            stroke(bn.eyesShut, {{x - w, f.eyeY - 0.006f * s}, {x, f.eyeY - 0.019f * s}, {x + w, f.eyeY - 0.006f * s}},
                   0.0075f * s, ink, lid);
            // Squeezed: > <, pointing at the nose.
            const Vec2 tip{x - side * 0.03f * s, f.eyeY - 0.004f * s};
            stroke(bn.eyesSqueezed, {tip, {x + side * 0.036f * s, f.eyeY + 0.028f * s}}, 0.0075f * s, ink, lid);
            stroke(bn.eyesSqueezed, {tip, {x + side * 0.036f * s, f.eyeY - 0.034f * s}}, 0.0075f * s, ink, lid);
            // Knocked out: X.
            const float a = 0.033f * s;
            stroke(bn.eyesX, {{x - a, f.eyeY + a}, {x + a, f.eyeY - a}}, 0.0075f * s, ink, lid);
            stroke(bn.eyesX, {{x - a, f.eyeY - a}, {x + a, f.eyeY + a}}, 0.0075f * s, ink, lid);
            // Cheeks.
            decal(bn.head, side * f.cheekX, f.cheekY, 0.052f * s, 0.03f * s, flat(blush()), 0.003f * s, 8);
        }
        // Brows, a little arched.
        bothSides(bn.browR, [&](int bone) {
            stroke(bone, {{0.082f * s, f.browY - 0.004f * s}, {0.122f * s, f.browY + 0.006f * s}, {0.166f * s, f.browY - 0.002f * s}},
                   0.0085f * s, flat(brows_), lid);
        });
        // The mouth: a small smile, and under it the open mouth (a dark half oval with the
        // tongue) that the mouth bone opens.
        stroke(bn.head, {{-f.mouthW, f.mouthY + 0.007f * s}, {0.0f, f.mouthY - 0.004f * s}, {f.mouthW, f.mouthY + 0.007f * s}},
               0.006f * s, ink, lid);
        {
            const float depth = 0.008f * s;
            const std::vector<Vec2> profile = {{0.0f, 1.0f}, {0.5f, 0.87f}, {0.87f, 0.5f}, {1.0f, 0.0f}, {0.0f, 0.0f}};
            MeshData m;
            m.addLathe(profile, ink, 12);
            // The half oval hangs from the smile's middle: its axis down the face, flat
            // across it.
            const Mat4 frame = faceFrame(0.0f, f.mouthY);
            const Mat4 hang = engine::translation({0.0f, 0.003f * s, depth - lid}) * engine::rotationZ(engine::kPi) *
                              engine::scaling({1.12f * f.mouthW, 0.056f * s, depth});
            add(bn.mouth, m, frame * hang, kDetail);
            decal(bn.mouth, 0.0f, f.mouthY - 0.04f * s, 0.022f * s, 0.011f * s, flat(Pal::Rose), lid + 0.002f * s, 8);
        }
    }

    // The cheeks' color: the race's blush for the skin.
    Pal blush() const {
        if (!race_ || race_->blush.empty()) return Pal::Pink;
        for (std::size_t i = 0; i < race_->skins.size(); ++i) {
            if (race_->skins[i] == a_.skin && i < race_->blush.size()) return race_->blush[i];
        }
        return race_->blush.front();
    }

    // --- hair ---
    //
    // The cap: a shell over the crown, the back and the sides, thicker on top, whose lower
    // edge (the hairline) runs across the forehead, down the temples and the sides of the
    // face and round the nape, rounded and tucked into the skin.
    float hairline(float psi) const {
        const float a = std::fabs(psi);
        const float front = 0.31f * engine::kPi, side = 0.62f * engine::kPi, nape = 0.86f * engine::kPi;
        return front + (side - front) * smooth01((a - 0.45f) / 0.75f) + (nape - side) * smooth01((a - 1.35f) / 1.2f);
    }
    // How far the cap stands off the skull (meters, before the race's scale), at a point of
    // it: fuller on the crown (less under a hat) and a little at the back.
    float hairThickness(float psi, float theta) const {
        const float crown = smooth01(1.0f - theta / 1.25f);
        const float back = std::max(0.0f, -std::cos(psi)) * smooth01(theta / 1.2f);
        return (0.028f + (hatOn() ? 0.004f : 0.026f) * crown * crown + 0.008f * back) * b_.hs;
    }
    bool hatOn() const {
        const PieceKind hat = wornKind(Slot::Head);
        return hat == PieceKind::Cap || hat == PieceKind::Helmet || hat == PieceKind::StrawHat || hat == PieceKind::WizardHat;
    }
    // How much hair lies under clothes on the head at a point: the cap's thickness (as
    // far down as it reaches), none on a bald head.
    float underHat(float psi, float theta) const {
        return hasHairPiece(HairPieceKind::Cap) ? hairThickness(psi, std::min(theta, hairline(psi))) : 0.0f;
    }
    // A point on the cap's surface, `extra` further out.
    Vec3 hairPoint(float psi, float theta, float extra = 0.0f) const {
        return b_.skull.point(psi, theta, hairThickness(psi, theta) + extra);
    }

    // A lock through knots on the cap: (psi, theta) on it, `extra` further out (negative:
    // sunk into it), the half width and half thickness there.
    struct HairKnot {
        float psi, theta, extra, width, thick;
    };
    LockKnot onCap(const HairKnot& k) const {
        const float s = b_.hs;
        const Vec3 dir = headDir(k.psi, k.theta);
        return {hairPoint(k.psi, k.theta, k.extra * s), b_.skull.normal(dir), k.width * s, k.thick * s};
    }
    // Appends a lock, its ink outline fading in from `outlineFrom` to `outlineTo` of the way
    // from the root (the root lies over other hair: no seam where it leaves it).
    void addLock(int bone, std::span<const LockKnot> knots, const Surface& s, float outlineFrom = 0.0f,
                 float outlineTo = 0.0f, int samples = 8, int sides = 8, std::uint8_t flags = 0, int caps = 3) {
        const LockMesh lock = buildLock(knots, s, samples, sides, caps);
        const std::size_t first = out_.mesh.vertices.size();
        add(bone, lock.mesh, {}, flags);
        for (std::size_t i = 0; i < lock.along.size(); ++i) {
            const float outline = outlineTo > outlineFrom ? smooth01((lock.along[i] - outlineFrom) / (outlineTo - outlineFrom)) : 1.0f;
            out_.mesh.vertices[first + i].color.a = static_cast<std::uint8_t>(std::lround(255.0f * (1.0f - outline)));
        }
    }

    // The frame of the cap at a point: its outward normal, and the horizontal direction
    // around the head (toward +psi).
    Vec3 capNormal(float psi, float theta) const { return b_.skull.normal(headDir(psi, theta)); }
    static Vec3 aroundOf(Vec3 n) {
        const Vec3 a = engine::cross({0.0f, 1.0f, 0.0f}, n);
        return engine::length(a) > 1e-4f ? engine::normalize(a) : Vec3{1.0f, 0.0f, 0.0f};
    }
    // A small tie (a band where hair is gathered) around `at`, facing along `axis`.
    void tieBand(int bone, Vec3 at, Vec3 axis, float radius) {
        MeshData m;
        m.addEllipsoid({}, Vec3{radius, 0.45f * radius, radius}, flat(Pal::Rose), 12, 8);
        add(bone, m, orient(at, axis));
    }

    void hairCap(const Surface& h, const HairPiece& piece) {
        constexpr float kLip = 0.1f;
        HeadShell cap;
        cap.top = [](float) { return 0.0f; };
        cap.bottom = [this](float psi) { return hairline(psi); };
        cap.lift = [this](float psi, float t) {
            const float theta = t * hairline(psi);
            return lipLift(t, hairThickness(psi, theta), kLip, 0.006f * b_.hs);
        };
        cap.rows = shellRows(12, 5, kLip);
        cap.columns = 32;
        const int head = out_.shape.bones.head;
        add(head, buildShell(b_.skull, cap, h));
        // Side locks: from the temples down beside the face; below the cheekbones they fall
        // straight, curling in a little at the ends. With a bob, only the front one, over
        // the edge of the bob.
        const float s = b_.hs;
        const bool bob = hasHairPiece(HairPieceKind::Bob) && !hairHidden(HairPieceKind::Bob);
        bothSides(head, [&](int bone) {
            for (const float psi : {1.02f, 1.3f}) {
                const bool front = psi < 1.1f;
                if (bob && !front) continue;
                const float out = bob ? 0.02f : 0.0f;
                const float drop = (front ? 0.2f : 0.15f) * piece.length * s;
                const LockKnot root = onCap({psi - 0.04f, 0.95f, -0.03f, 0.042f, 0.014f});
                const LockKnot upper = onCap({psi, 1.42f, 0.0f + out, 0.05f, 0.017f});
                const LockKnot mid = onCap({psi + 0.02f, 1.75f, -0.006f + out, 0.044f, 0.016f});
                // Toward the face's middle line and a little forward: the ends curl in.
                const Vec3 in{mid.at.x > 0.0f ? -1.0f : 1.0f, 0.0f, -0.6f};
                LockKnot low = mid, tip = mid;
                low.at = mid.at + Vec3{0.0f, -0.55f * drop, 0.0f} + in * (0.006f * s);
                low.width = 0.038f * s;
                tip.at = mid.at + Vec3{0.0f, -drop, 0.0f} + in * (0.022f * s);
                tip.width = 0.014f * s;
                tip.thick = 0.01f * s;
                const LockKnot knots[] = {root, upper, mid, low, tip};
                addLock(bone, knots, h, 0.25f, 0.45f);
            }
        });
    }

    // Bangs: rounded locks from the crown down over the forehead, the middle ones longest,
    // the outer ones sweeping outward.
    void fringe(const Surface& h, const HairPiece& piece) {
        const int count = piece.count > 0 ? piece.count : 5;
        const float front = hairline(0.0f);
        for (int i = 0; i < count; ++i) {
            const float u = count > 1 ? static_cast<float>(i) / static_cast<float>(count - 1) * 2.0f - 1.0f : 0.0f;  // -1 .. 1
            const float psi = 0.78f * u * piece.size;
            const float reach = (0.38f - 0.1f * u * u) * piece.length;  // radians below the hairline
            const float lean = 0.12f * u;
            // A hat or a band presses the roots down (they come out from under it).
            const float under = hatOn() || wornKind(Slot::Head) == PieceKind::Bandana ? -0.018f : 0.0f;
            const LockKnot knots[] = {
                onCap({psi * 0.6f, front - 0.45f, -0.025f + under, 0.06f, 0.016f}),
                onCap({psi * 0.85f, front - 0.12f, 0.006f + under, 0.075f, 0.02f}),
                onCap({psi + lean * 0.5f, front + reach * 0.55f, 0.006f, 0.062f, 0.018f}),
                onCap({psi + lean, front + reach, -0.004f, 0.022f, 0.012f}),
            };
            addLock(out_.shape.bones.head, knots, h, 0.42f, 0.56f);
        }
    }

    // A tuft on the crown: one thin lock standing up and curling over to the side.
    void tuft(const Surface& h, const HairPiece& piece) {
        const float s = b_.hs * piece.size;
        const float psi = 0.3f, theta = 0.22f;
        const Vec3 p = hairPoint(psi, theta);
        const Vec3 n = capNormal(psi, theta);
        const Vec3 side{1.0f, 0.0f, 0.0f}, back{0.0f, 0.0f, 1.0f};
        const float l = piece.length;
        const LockKnot knots[] = {
            {p - n * (0.03f * s), back, 0.026f * s, 0.011f * s},
            {p + n * (0.035f * s * l), back, 0.028f * s, 0.011f * s},
            {p + n * (0.075f * s * l) + side * (0.025f * s * l), back, 0.022f * s, 0.01f * s},
            {p + n * (0.06f * s * l) + side * (0.065f * s * l), back, 0.006f * s, 0.005f * s},
        };
        addLock(out_.shape.bones.head, knots, h, 0.15f, 0.3f, 8, 6);
    }

    // A bob: hair to the jaw all round the sides and the back, flaring a little and
    // curling under at its ends, open in front for the face.
    void bob(const Surface& h, const HairPiece& piece) {
        constexpr float kLip = 0.2f, kTop = 1.0f;
        const float s = b_.hs;
        const float bottom = 2.25f + 0.25f * (piece.length - 1.0f);
        HeadShell shell;
        shell.top = [](float) { return kTop; };
        shell.bottom = [bottom](float psi) {
            return engine::lerp(kTop, bottom, smooth01((std::fabs(psi) - 0.92f) / 0.2f));
        };
        const float size = piece.size;
        shell.lift = [this, s, bottom, size](float psi, float t) {
            const float theta = engine::lerp(kTop, bottom, t);
            const float emerge = engine::lerp(-0.012f, 0.01f, smooth01(t / 0.3f)) * s;
            const float flare = 0.04f * s * size * smooth01((theta - 1.5f) / 0.8f);
            return lipLift(t, hairThickness(psi, theta) + emerge + flare, kLip, 0.004f * s);
        };
        shell.rows = shellRows(10, 6, kLip);
        shell.columns = 32;
        add(out_.shape.bones.head, buildShell(b_.skull, shell, h));
    }

    // Long hair: a curtain from behind one ear round the back to the other, lying over the
    // back of the head, then falling straight down behind the shoulders to a hem of soft
    // points, shorter at the sides.
    void longHair(const Surface& h, const HairPiece& piece) {
        const float s = b_.hs;
        const float backZ = b_.torsoR.z + 0.04f;
        const float endY = b_.headC.y - (0.32f + 0.36f * piece.length) * s;
        constexpr int kColumns = 17;
        constexpr float kEdge = 1.45f;  // the curtain spans psi kEdge .. 2 pi - kEdge, round the back
        std::vector<CurtainColumn> columns;
        for (int j = 0; j < kColumns; ++j) {
            const float u = static_cast<float>(j) / (kColumns - 1);
            const float psi = engine::lerp(kEdge, engine::kTwoPi - kEdge, u);
            const float edge = std::min(u, 1.0f - u);  // 0 at the sides .. 0.5 in the middle
            const float thick = 0.024f * s * piece.size * smooth01(edge / 0.1f);
            const float hem = endY + 0.1f * s * (1.0f - smooth01(edge / 0.35f)) -
                              0.035f * s * (0.5f + 0.5f * std::cos(engine::kTwoPi * 3.5f * u));
            CurtainColumn c;
            const auto onHead = [&](float theta, float extra) {
                c.center.push_back(hairPoint(psi, theta, extra));
                c.out.push_back(capNormal(psi, theta));
                c.thick.push_back(thick);
            };
            onHead(0.8f, -0.04f * s);
            onHead(1.25f, 0.002f * s);
            onHead(1.7f, 0.006f * s + thick);
            const Vec3 top = c.center.back();
            const float side = std::fabs(top.x) / (0.35f * s);  // 1 at the ears
            for (const float f : {0.3f, 0.6f, 0.85f, 1.0f}) {
                const Vec3 at{top.x * (1.0f - 0.25f * f * side), engine::lerp(top.y, hem, f),
                              engine::lerp(top.z, std::max(backZ + thick, top.z - 0.12f * s), smooth01(f * 1.6f))};
                c.center.push_back(at);
                c.out.push_back(engine::normalize(Vec3{at.x, 0.0f, at.z - (backZ - 0.2f * s)}));
                c.thick.push_back(thick * (f < 0.95f ? 1.0f : 0.8f));
            }
            columns.push_back(std::move(c));
        }
        add(out_.shape.bones.head, buildCurtain(columns, h, 5));
    }

    // Where a ponytail or braids are tied (the hair bone's pivot), at the back of the head.
    Vec3 ponytailRoot() const { return hairPoint(engine::kPi, 1.25f); }

    void ponytail(const Surface& h, const HairPiece& piece, int bone) {
        const float s = b_.hs, z = piece.size, l = piece.length;
        const Vec3 p = ponytailRoot();
        const Vec3 n = capNormal(engine::kPi, 1.25f);
        const Vec3 back{0.0f, 0.0f, 1.0f}, down{0.0f, -1.0f, 0.0f}, x{1.0f, 0.0f, 0.0f};
        tieBand(bone, p + n * (0.014f * s), n, 0.058f * s * z);
        // Out from the tie, then a full tail falling behind the shoulders.
        const LockKnot knots[] = {
            {p - n * (0.02f * s), x, 0.046f * s * z, 0.042f * s * z},
            {p + back * (0.075f * s) - down * (0.01f * s), x, 0.072f * s * z, 0.06f * s * z},
            {p + back * (0.13f * s) + down * (0.12f * s * l), x, 0.08f * s * z, 0.066f * s * z},
            {p + back * (0.12f * s) + down * (0.27f * s * l), x, 0.06f * s * z, 0.05f * s * z},
            {p + back * (0.07f * s) + down * (0.4f * s * l), x, 0.014f * s * z, 0.012f * s * z},
        };
        addLock(bone, knots, h, 0.0f, 0.0f, 12, 10);
    }

    void bun(const Surface& h, const HairPiece& piece) {
        const float s = b_.hs, z = piece.size;
        const float psi = engine::kPi, theta = 0.42f;
        const Vec3 p = hairPoint(psi, theta);
        const Vec3 n = capNormal(psi, theta);
        const int head = out_.shape.bones.head;
        MeshData ball;
        ball.addEllipsoid({}, Vec3{0.125f, 0.115f, 0.125f} * (s * z), h, 16, 12);
        add(head, ball, orient(p + n * (0.085f * s * z), n));
        tieBand(head, p + n * (0.012f * s), n, 0.095f * s * z);
    }

    // Spikes all over the cap, combed back a little.
    void spikes(const Surface& h, const HairPiece& piece) {
        static constexpr Vec2 kSpots[] = {{0.0f, 0.25f},  {0.75f, 0.55f}, {-0.75f, 0.55f}, {1.6f, 0.85f},  {-1.6f, 0.85f},
                                          {2.5f, 0.85f},  {-2.5f, 0.85f}, {3.14f, 0.55f},  {1.9f, 1.35f}, {-1.9f, 1.35f},
                                          {3.14f, 1.25f}, {0.0f, 0.75f}};
        const int count = std::clamp(piece.count > 0 ? piece.count : 9, 1, static_cast<int>(std::size(kSpots)));
        const float s = b_.hs;
        for (int i = 0; i < count; ++i) {
            const Vec2 spot = kSpots[static_cast<std::size_t>(i)];
            const Vec3 base = hairPoint(spot.x, spot.y);
            const Vec3 n = capNormal(spot.x, spot.y);
            const Vec3 axis = engine::normalize(n + Vec3{0.0f, 0.25f, 0.45f});
            const Vec3 across = aroundOf(n);
            const float l = 0.17f * s * piece.length;
            const float w = 0.075f * s * piece.size;
            const LockKnot knots[] = {
                {base - n * (0.035f * s), across, w * 0.9f, w * 0.5f},
                {base + axis * (0.01f * s), across, w, w * 0.55f},
                {base + axis * (0.55f * l) + Vec3{0.0f, 0.0f, 0.02f * s}, across, w * 0.5f, w * 0.3f},
                {base + axis * l + Vec3{0.0f, 0.0f, 0.05f * s}, across, 0.0f, 0.0f},
            };
            addLock(out_.shape.bones.head, knots, h, 0.12f, 0.25f, 6, 6);
        }
    }

    // Two braids from behind the ears down behind the shoulders, tied at the ends.
    void braids(const Surface& h, const HairPiece& piece, int bone) {
        const float s = b_.hs, z = piece.size, l = piece.length;
        bothSides(bone, [&](int b) {
            const Vec3 start = hairPoint(2.35f, 1.75f, -0.01f * s);
            for (int i = 0; i < 5; ++i) {
                const float f = static_cast<float>(i);
                const float r = (0.064f - 0.006f * f) * s * z;
                const Vec3 at = start + Vec3{-0.01f * f * s, -0.085f * f * s * l, 0.012f * f * s};
                ellipsoid(b, at, {r, r * 1.1f, r}, h);
            }
            tieBand(b, start + Vec3{-0.05f * s, -0.4f * s * l, 0.06f * s}, {0.0f, 1.0f, 0.0f}, 0.04f * s);
        });
    }

    // Two bunches tied at the upper sides of the head, behind the ears: each springs out
    // sideways, then falls outside the head down past the jaw.
    void pigtails(const Surface& h, const HairPiece& piece) {
        const float s = b_.hs, z = piece.size, l = piece.length;
        bothSides(out_.shape.bones.head, [&](int bone) {
            const float psi = 1.85f, theta = 1.02f;
            const Vec3 p = hairPoint(psi, theta);
            const Vec3 n = capNormal(psi, theta);
            const Vec3 out = engine::normalize(Vec3{n.x, 0.0f, n.z});
            const Vec3 up{0.0f, 1.0f, 0.0f}, back{0.0f, 0.0f, 1.0f};
            const Vec3 across = engine::normalize(back - out * engine::dot(back, out) + up * 0.2f);
            tieBand(bone, p + n * (0.012f * s), n, 0.05f * s * z);
            const LockKnot knots[] = {
                {p - n * (0.02f * s), across, 0.04f * s * z, 0.036f * s * z},
                {p + out * (0.07f * s) + up * (0.03f * s), across, 0.064f * s * z, 0.052f * s * z},
                {p + out * (0.15f * s) - up * (0.05f * s * l), across, 0.072f * s * z, 0.056f * s * z},
                {p + out * (0.17f * s) - up * (0.21f * s * l) + back * (0.02f * s), across, 0.055f * s * z, 0.045f * s * z},
                {p + out * (0.13f * s) - up * (0.37f * s * l) + back * (0.03f * s), across, 0.012f * s * z, 0.011f * s * z},
            };
            addLock(bone, knots, h, 0.0f, 0.0f, 12, 10);
        });
    }

    // A crest from the forehead over the crown to the nape, on a bare skull: overlapping
    // locks flattened sideways, combed back.
    void mohawk(const Surface& h, const HairPiece& piece) {
        const float s = b_.hs;
        constexpr int kCount = 8;
        for (int i = 0; i < kCount; ++i) {
            const float f = static_cast<float>(i) / (kCount - 1);
            const float beta = engine::lerp(-0.7f, 2.15f, f);  // < 0: in front of the crown
            const float psi = beta < 0.0f ? 0.0f : engine::kPi, theta = std::fabs(beta);
            const Vec3 dir = headDir(psi, theta);
            const Vec3 n = b_.skull.normal(dir);
            const Vec3 base = b_.skull.point(dir);
            const Vec3 axis = engine::normalize(n + Vec3{0.0f, 0.1f, 0.7f});
            const float l = (0.13f + 0.05f * std::sin(engine::kPi * f)) * s * piece.length;  // tallest over the crown
            const float w = 0.075f * s * piece.size;
            const Vec3 x{1.0f, 0.0f, 0.0f};
            const LockKnot knots[] = {
                {base - n * (0.03f * s), x, w * 0.9f, 0.026f * s},
                {base + axis * (0.015f * s), x, w, 0.028f * s},
                {base + axis * (0.6f * l) + Vec3{0.0f, 0.0f, 0.025f * s}, x, w * 0.6f, 0.02f * s},
                {base + axis * l + Vec3{0.0f, 0.0f, 0.06f * s}, x, 0.0f, 0.0f},
            };
            addLock(out_.shape.bones.head, knots, h, 0.12f, 0.25f, 6, 6);
        }
    }

    // Hair pieces a hat would hide.
    bool hairHidden(HairPieceKind kind) const {
        const PieceKind hat = wornKind(Slot::Head);
        if (hat == PieceKind::Hood) return kind != HairPieceKind::Fringe;  // the hood is the head's shell
        const bool top = kind == HairPieceKind::Tuft || kind == HairPieceKind::Bun || kind == HairPieceKind::Spikes ||
                         kind == HairPieceKind::Mohawk;
        if (top && (hat == PieceKind::WizardHat || hat == PieceKind::Cap || hat == PieceKind::Helmet ||
                    hat == PieceKind::StrawHat)) {
            return true;
        }
        if (kind == HairPieceKind::Pigtails && hat == PieceKind::Helmet) return true;
        return false;
    }

    void hair() {
        if (!style_) return;
        const int head = out_.shape.bones.head;
        const int hairBone = out_.shape.bones.hair >= 0 ? out_.shape.bones.hair : head;
        const Surface h = hairSurface();
        for (const HairPiece& piece : style_->pieces) {
            if (hairHidden(piece.kind)) continue;
            switch (piece.kind) {
                case HairPieceKind::Cap: hairCap(h, piece); break;
                case HairPieceKind::Tuft: tuft(h, piece); break;
                case HairPieceKind::Fringe: fringe(h, piece); break;
                case HairPieceKind::Bob: bob(h, piece); break;
                case HairPieceKind::Long: longHair(h, piece); break;
                case HairPieceKind::Ponytail: ponytail(h, piece, hairBone); break;
                case HairPieceKind::Bun: bun(h, piece); break;
                case HairPieceKind::Spikes: spikes(h, piece); break;
                case HairPieceKind::Braids: braids(h, piece, hairBone); break;
                case HairPieceKind::Pigtails: pigtails(h, piece); break;
                case HairPieceKind::Mohawk: mohawk(h, piece); break;
                case HairPieceKind::Count: break;
            }
        }
    }

    // --- features ---
    void features() {
        if (!race_) return;
        for (std::size_t i = 0; i < race_->features.size(); ++i) {
            if (i < 32 && !(a_.features & (1u << i))) continue;
            const Feature& f = race_->features[i];
            switch (f.kind) {
                case FeatureKind::Ears: ears(f); break;
                case FeatureKind::Horns: horns(f); break;
                case FeatureKind::Tail: tail(f); break;
                case FeatureKind::Wings: wings(f); break;
                case FeatureKind::Tusks: tusks(f); break;
                case FeatureKind::Beard: beard(f); break;
                case FeatureKind::Count: break;
            }
        }
    }

    void ears(const Feature& f) {
        const auto shape = static_cast<EarShape>(f.shape);
        out_.shape.hasEars = true;
        out_.shape.ears = shape;
        const Surface outer = paint(f.paint, 0.6f);
        const Surface inner = paint(f.accent);
        const float s = b_.hs * f.size;
        const Vec3 pivot = earPivot(shape);
        const int head = out_.shape.bones.head;
        const int boneR = out_.shape.bones.earR >= 0 ? out_.shape.bones.earR : head;
        bothSides(boneR, [&](int bone) {
            // A flattened cone from the pivot, with a smaller inner ear in front of it.
            const auto cone = [&](Vec3 dir, float length, float radius, float flatten, Vec3 facing) {
                taper(bone, pivot, dir, length * s, radius * s, 0.0f, outer, facing, flatten);
                const Vec3 forward = engine::normalize(facing - engine::normalize(dir) * engine::dot(facing, engine::normalize(dir)));
                taper(bone, pivot + forward * (0.022f * s) + engine::normalize(dir) * (0.03f * s), dir, length * s * 0.78f,
                      radius * s * 0.6f, 0.0f, inner, facing, flatten * 0.6f, kDetail);
            };
            switch (shape) {
                case EarShape::Round:
                    ellipsoid(bone, pivot + Vec3{0.02f, 0.0f, 0.0f} * s, Vec3{0.05f, 0.08f, 0.045f} * s, outer);
                    break;
                case EarShape::Pointed: cone({1.0f, 0.5f, 0.28f}, 0.3f, 0.07f, 0.42f, {0.0f, 0.0f, -1.0f}); break;
                case EarShape::Cat: cone({0.45f, 1.0f, 0.05f}, 0.2f, 0.11f, 0.5f, {0.0f, 0.0f, -1.0f}); break;
                case EarShape::Fox: cone({0.5f, 1.0f, 0.08f}, 0.27f, 0.13f, 0.5f, {0.0f, 0.0f, -1.0f}); break;
                case EarShape::Bunny: {
                    const float l = 0.44f * s;
                    const std::vector<Vec2> profile = {{0.0f, l},          {0.045f * s, l * 0.94f}, {0.075f * s, l * 0.7f},
                                                       {0.075f * s, l * 0.3f}, {0.05f * s, 0.02f},     {0.0f, -0.02f}};
                    MeshData m;
                    m.addLathe(profile, outer, 12);
                    const Vec3 dir{0.22f, 1.0f, 0.22f};
                    add(bone, m, orient(pivot, dir) * engine::scaling({1.0f, 1.0f, 0.5f}));
                    const std::vector<Vec2> in = {{0.0f, l * 0.9f}, {0.04f * s, l * 0.7f}, {0.045f * s, l * 0.35f},
                                                  {0.0f, l * 0.15f}};
                    MeshData mi;
                    mi.addLathe(in, inner, 10);
                    add(bone, mi, orient(pivot + Vec3{0.0f, 0.0f, -0.025f} * s, dir) * engine::scaling({1.0f, 1.0f, 0.4f}),
                        kDetail);
                    break;
                }
                case EarShape::Goat: cone({1.0f, -0.35f, 0.15f}, 0.21f, 0.075f, 0.45f, {0.0f, 1.0f, -0.6f}); break;
            }
        });
    }

    void horns(const Feature& f) {
        const int head = out_.shape.bones.head;
        const Surface s = paint(f.paint);
        const float k = b_.hs * f.size;
        const Vec3 c = b_.headC;
        const auto shape = static_cast<HornShape>(f.shape);
        bothSides(head, [&](int bone) {
            // A chain of tapering segments, with a ball at each bend.
            const auto chain = [&](Vec3 base, std::initializer_list<Vec3> dirs, std::initializer_list<float> lengths, float r0) {
                Vec3 p = base;
                float r = r0;
                const std::size_t n = dirs.size();
                for (std::size_t i = 0; i < n; ++i) {
                    const Vec3 d = engine::normalize(dirs.begin()[i]);
                    const float l = lengths.begin()[i] * k;
                    const float rNext = i + 1 == n ? 0.0f : r * 0.72f;
                    taper(bone, p, d, l, r, rNext, s);
                    p = p + d * l;
                    if (i + 1 < n) ellipsoid(bone, p, Vec3{rNext, rNext, rNext} * 1.02f, s);
                    r = rNext;
                }
            };
            switch (shape) {
                case HornShape::Nubs:
                    chain(c + Vec3{0.12f, 0.22f, -0.2f} * b_.hs, {{0.15f, 1.0f, -0.35f}}, {0.11f}, 0.045f * k);
                    break;
                case HornShape::Swept:
                    chain(c + Vec3{0.14f, 0.26f, -0.08f} * b_.hs, {{0.25f, 0.8f, 0.55f}, {0.15f, 0.25f, 1.0f}}, {0.15f, 0.14f},
                          0.055f * k);
                    break;
                case HornShape::Curved:
                    chain(c + Vec3{0.14f, 0.25f, -0.12f} * b_.hs, {{0.3f, 1.0f, 0.3f}, {0.35f, 0.25f, 1.0f}, {0.3f, -0.85f, 0.55f}},
                          {0.12f, 0.12f, 0.1f}, 0.05f * k);
                    break;
                case HornShape::Antlers: {
                    const Vec3 base = c + Vec3{0.15f, 0.27f, -0.03f} * b_.hs;
                    chain(base, {{0.45f, 1.0f, 0.15f}, {0.85f, 0.7f, 0.25f}}, {0.17f, 0.12f}, 0.032f * k);
                    const Vec3 fork = base + engine::normalize(Vec3{0.45f, 1.0f, 0.15f}) * (0.1f * k);
                    taper(bone, fork, {0.05f, 1.0f, -0.45f}, 0.11f * k, 0.022f * k, 0.0f, s);
                    break;
                }
            }
        });
    }

    void tail(const Feature& f) {
        const auto shape = static_cast<TailShape>(f.shape);
        out_.shape.hasTail = true;
        out_.shape.tail = shape;
        const std::array<Vec3, 4> p = tailPoints(shape, f.size);
        const std::array<int, 3>& bones = out_.shape.bones.tail;
        const Surface s = paint(f.paint, 0.6f);
        const float k = f.size;
        switch (shape) {
            case TailShape::Cat:
                for (int i = 0; i < 3; ++i) {
                    const float r = (0.042f - 0.004f * static_cast<float>(i)) * k;
                    limb(bones[static_cast<std::size_t>(i)], p[static_cast<std::size_t>(i)], p[static_cast<std::size_t>(i) + 1], r, s);
                }
                ellipsoid(bones[2], p[3], Vec3{0.04f, 0.04f, 0.04f} * k, paint(f.accent, 0.6f));
                break;
            case TailShape::Fox: {
                const float radii[] = {0.085f, 0.125f, 0.11f};
                for (int i = 0; i < 3; ++i) {
                    const auto u = static_cast<std::size_t>(i);
                    const Vec3 a = p[u], b = p[u + 1];
                    const Vec3 d = b - a;
                    const float half = engine::length(d) * 0.5f + radii[i] * 0.5f * k;
                    const Surface paintHere = i == 2 ? paint(f.accent, 0.6f) : s;
                    MeshData m;
                    m.addEllipsoid({}, {radii[i] * k, half, radii[i] * k * 0.95f}, paintHere, 14, 10);
                    add(bones[u], m, orient((a + b) * 0.5f + (i == 2 ? d * 0.12f : Vec3{}), d));
                }
                // The tip's base in the tail's color, so the white reads as a tip.
                limb(bones[2], p[2], p[2] + (p[3] - p[2]) * 0.45f, 0.112f * k, s);
                break;
            }
            case TailShape::Lizard: {
                const float radii[] = {0.085f, 0.064f, 0.042f, 0.0f};
                for (int i = 0; i < 3; ++i) {
                    const auto u = static_cast<std::size_t>(i);
                    const Vec3 d = p[u + 1] - p[u];
                    taper(bones[u], p[u], d, engine::length(d) + (i < 2 ? radii[i + 1] * 0.5f : 0.0f), radii[i] * k,
                          radii[i + 1] * k, s, {0.0f, 1.0f, 0.0f}, 0.92f);
                    // Little spines along the top, in the accent color.
                    const Vec3 mid = p[u] + d * 0.5f + Vec3{0.0f, radii[i] * k * 0.75f, 0.0f};
                    taper(bones[u], mid, {0.0f, 1.0f, 0.35f}, 0.05f * k, 0.022f * k, 0.0f, paint(f.accent), {0.0f, 0.0f, 1.0f},
                          0.5f, kDetail);
                }
                break;
            }
            case TailShape::Bunny:
                ellipsoid(bones[0], p[0] + Vec3{0.0f, 0.02f, 0.05f}, Vec3{0.075f, 0.075f, 0.07f} * k, s);
                break;
        }
    }

    void wings(const Feature& f) {
        const auto shape = static_cast<WingShape>(f.shape);
        out_.shape.hasWings = true;
        out_.shape.wings = shape;
        const float k = f.size;
        const Vec3 pivot{0.06f * b_.tw, b_.shoulderY - 0.03f, b_.torsoR.z * 0.75f};
        bothSides(out_.shape.bones.wingR, [&](int bone) {
            if (shape == WingShape::Fairy) {
                const Surface s = paint(f.paint, 0.4f);
                ellipsoid(bone, pivot + Vec3{0.2f, 0.15f, 0.07f} * k, Vec3{0.21f, 0.12f, 0.012f} * k,
                          engine::rotationY(-0.35f) * engine::rotationZ(0.55f), s);
                ellipsoid(bone, pivot + Vec3{0.15f, -0.07f, 0.06f} * k, Vec3{0.13f, 0.085f, 0.012f} * k,
                          engine::rotationY(-0.35f) * engine::rotationZ(-0.5f), s);
            } else {
                const Surface arm = paint(f.paint);
                const Surface membrane = paint(f.accent);
                // A fan of three pointed membranes from the shoulder blade, each with a bone
                // (a finger) along its middle: a bat's wing, folded half open.
                const Vec3 dirs[] = {{1.0f, 0.85f, 0.35f}, {1.0f, 0.2f, 0.4f}, {0.75f, -0.45f, 0.4f}};
                const float lengths[] = {0.42f, 0.36f, 0.27f};
                for (int i = 0; i < 3; ++i) {
                    const float l = lengths[i] * k, w = 0.1f * k;
                    const std::vector<Vec2> leaf = {{0.0f, l}, {w * 0.35f, l * 0.88f}, {w, l * 0.55f},
                                                    {w * 0.75f, l * 0.2f}, {0.0f, 0.0f}};
                    MeshData m;
                    m.addLathe(leaf, membrane, 12);
                    add(bone, m, orient(pivot, dirs[i], {0.0f, 0.0f, 1.0f}) * engine::scaling({1.0f, 1.0f, 0.14f}));
                    taper(bone, pivot, dirs[i], l * 0.95f, 0.022f * k, 0.008f * k, arm, {0.0f, 0.0f, 1.0f}, 1.0f, kDetail);
                }
                ellipsoid(bone, pivot, Vec3{0.045f, 0.045f, 0.045f} * k, arm);
            }
        });
    }

    void tusks(const Feature& f) {
        const int head = out_.shape.bones.head;
        const float s = b_.hs;
        const float length = (f.shape == static_cast<int>(TuskShape::Long) ? 0.1f : 0.065f) * f.size * s;
        const FaceLayout face = faceLayout();
        bothSides(head, [&](int bone) {
            // From the lower jaw beside the mouth's corners, pointing up.
            const Vec3 base = b_.onFace(face.mouthW + 0.03f * s, face.mouthY - 0.022f * s, 0.008f * s);
            taper(bone, base, {0.15f, 1.0f, -0.35f}, length, 0.024f * s * f.size, 0.0f, paint(f.paint), {0.0f, 0.0f, -1.0f},
                  1.0f, kDetail);
        });
    }

    // A beard: a thick curtain along the jaw from ear to ear, starting under the mouth in
    // front and hanging below the chin to a soft-pointed hem, and a mustache of two locks
    // over the mouth (which stays free to talk). Braided beards end in a braid.
    void beard(const Feature& f) {
        const int head = out_.shape.bones.head;
        const Surface h = paint(f.paint, 0.6f);
        const float s = b_.hs, k = f.size;
        const auto shape = static_cast<BeardShape>(f.shape);
        const bool small = shape == BeardShape::Short;
        const FaceLayout face = faceLayout();
        const float hemY = b_.headC.y - (small ? 0.3f : 0.4f) * s * k;
        constexpr int kColumns = 15;
        constexpr float kEdge = 1.4f;  // from beside one ear round the chin to the other
        std::vector<CurtainColumn> columns;
        for (int j = 0; j < kColumns; ++j) {
            const float u = static_cast<float>(j) / (kColumns - 1);
            const float psi = engine::lerp(-kEdge, kEdge, u);
            const float edge = std::min(u, 1.0f - u);
            const float side = std::fabs(psi) / kEdge;  // 0 in front .. 1 at the ears
            const float thick = (small ? 0.026f : 0.034f) * s * k * smooth01(edge / 0.12f);
            const float top = engine::lerp(2.36f, 1.9f, side * side);  // under the mouth in front, up the cheeks
            CurtainColumn c;
            const auto onSkin = [&](float theta, float lift) {
                const Vec3 dir = headDir(psi, theta);
                c.center.push_back(b_.skull.point(dir, lift));
                c.out.push_back(b_.skull.normal(dir));
                c.thick.push_back(thick);
            };
            onSkin(top - 0.08f, -thick - 0.004f * s);
            onSkin(top + 0.08f, 0.6f * thick);
            onSkin(top + 0.3f, thick + 0.004f * s);
            const Vec3 jaw = c.center.back();
            const float hem = hemY + (0.12f * s * k) * side * side - 0.03f * s * k * (0.5f + 0.5f * std::cos(engine::kTwoPi * 2.0f * u));
            for (const float fall : {0.45f, 1.0f}) {
                const Vec3 at{jaw.x * (1.0f - 0.2f * fall), engine::lerp(jaw.y, std::min(hem, jaw.y - 0.02f * s), fall),
                              jaw.z - 0.02f * s * fall};
                c.center.push_back(at);
                c.out.push_back(engine::normalize(Vec3{at.x, 0.0f, at.z - b_.headC.z}));
                c.thick.push_back(thick * (fall < 0.9f ? 1.0f : 0.75f));
            }
            columns.push_back(std::move(c));
        }
        add(head, buildCurtain(columns, h, 4));
        // The mustache: from the middle over the mouth out to the cheeks, the ends turned down.
        bothSides(head, [&](int bone) {
            const float y = face.mouthY + 0.026f * s;
            const auto at = [&](float x, float dy, float lift) {
                const Vec3 dir = b_.skull.frontDir(x * s, y + dy * s);
                return std::pair{b_.skull.point(dir, lift * s), b_.skull.normal(dir)};
            };
            const auto [p0, n0] = at(0.008f, 0.004f, 0.006f);
            const auto [p1, n1] = at(0.045f, 0.0f, 0.016f);
            const auto [p2, n2] = at(0.08f, -0.022f, 0.012f);
            const auto [p3, n3] = at(0.09f, -0.05f, 0.004f);
            const LockKnot knots[] = {{p0, n0, 0.02f * s * k, 0.012f * s * k},
                                      {p1, n1, 0.026f * s * k, 0.015f * s * k},
                                      {p2, n2, 0.02f * s * k, 0.012f * s * k},
                                      {p3, n3, 0.008f * s * k, 0.006f * s * k}};
            addLock(bone, knots, h, 0.0f, 0.0f, 6, 6);
        });
        if (shape == BeardShape::Braided) {
            const Vec3 start = b_.skull.point(headDir(0.0f, 2.6f), 0.02f * s) + Vec3{0.0f, -0.12f * s * k, -0.04f * s};
            for (int i = 0; i < 3; ++i) {
                const float r = (0.05f - 0.008f * static_cast<float>(i)) * s * k;
                ellipsoid(head, start + Vec3{0.0f, -0.075f * static_cast<float>(i) * s * k, 0.0f}, {r, r * 1.1f, r}, h);
            }
            tieBand(head, start + Vec3{0.0f, -0.2f * s * k, 0.0f}, {0.0f, 1.0f, 0.0f}, 0.03f * s * k);
        }
    }

    // --- clothes on the head and back ---
    void headPiece() {
        const WornPiece& p = worn(Slot::Head);
        if (p.kind == PieceKind::None) return;
        const int head = out_.shape.bones.head;
        const int body = out_.shape.bones.chest;
        const Vec3 c = b_.headC;
        const float s = b_.hs;
        const float r = b_.headR;
        const Surface main = paint(p.main), trim = paint(p.trim), accent = paint(p.accent);
        const auto dome = [&](Vec3 center, Vec3 radii, const Surface& surface) {
            MeshData m;
            m.addLathe(domeProfile(), surface, 20);
            add(head, m, engine::translation(center) * engine::scaling(radii));
        };
        switch (p.kind) {
            case PieceKind::Hood: {
                // A shell over the hair, open round the face from the forehead to under the
                // chin, its edge rolled in; a point at the back.
                constexpr float kLip = 0.12f;
                HeadShell hood;
                hood.top = [](float) { return 0.0f; };
                hood.bottom = [](float psi) { return engine::lerp(0.78f, 2.95f, smooth01((std::fabs(psi) - 0.98f) / 0.28f)); };
                hood.lift = [this, s](float psi, float t) {
                    const float theta = t * engine::lerp(0.78f, 2.95f, smooth01((std::fabs(psi) - 0.98f) / 0.28f));
                    return lipLift(t, underHat(psi, theta) + 0.03f * s, kLip, 0.01f * s);
                };
                hood.rows = shellRows(14, 5, kLip);
                hood.columns = 32;
                add(head, buildShell(b_.skull, hood, main));
                taper(head, c + Vec3{0.0f, 0.12f, 0.31f} * s, {0.0f, 0.3f, 1.0f}, 0.22f * s * p.length, 0.12f * s, 0.0f,
                      main);
                ellipsoid(body, {0.0f, b_.torsoTop - 0.04f, 0.02f}, {b_.torsoR.x + 0.06f, 0.09f, b_.torsoR.z + 0.06f}, main);
                ellipsoid(body, {0.0f, b_.torsoTop - 0.09f, 0.02f}, {b_.torsoR.x + 0.065f, 0.025f, b_.torsoR.z + 0.065f},
                          trim);
                break;
            }
            case PieceKind::WizardHat: {
                const float brimY = c.y + 0.2f * s;
                ellipsoid(head, {0.0f, brimY, 0.0f}, Vec3{0.52f, 0.035f, 0.5f} * s, main, 0, 24);
                const float h0 = 0.3f * s * p.length, h1 = 0.3f * s * p.length;
                MeshData lower;
                const std::vector<Vec2> lowerProfile = {{0.0f, h0}, {0.15f * s, h0}, {0.22f * s, h0 * 0.5f},
                                                        {0.28f * s, 0.0f}, {0.0f, -0.01f}};
                lower.addLathe(lowerProfile, main, 18);
                add(head, lower, engine::translation({0.0f, brimY, 0.02f * s}));
                ellipsoid(head, {0.0f, brimY + 0.05f * s, 0.02f * s}, Vec3{0.272f, 0.045f, 0.272f} * s, trim);
                taper(head, {0.0f, brimY + h0 - 0.01f * s, 0.02f * s}, {0.0f, 1.0f, 0.55f}, h1, 0.15f * s, 0.0f, main);
                ellipsoid(head, {0.0f, brimY + 0.05f * s, -0.255f * s}, Vec3{0.04f, 0.04f, 0.02f} * s, accent, kDetail, 8);
                break;
            }
            case PieceKind::Cap:
                dome(c + Vec3{0.0f, 0.06f, 0.03f} * s, Vec3{r + 0.025f * s, 0.3f * s, r + 0.025f * s}, main);
                ellipsoid(head, c + Vec3{0.0f, 0.075f, -0.34f} * s, Vec3{0.2f, 0.022f, 0.13f} * s, engine::rotationX(-0.12f),
                          trim);
                ellipsoid(head, c + Vec3{0.0f, 0.36f, 0.03f} * s, Vec3{0.04f, 0.03f, 0.04f} * s, accent);
                break;
            case PieceKind::Bandana: {
                // A band round the hair, above the fringe in front and lower behind,
                // knotted at the back with two short tails.
                const auto band = [](float psi) { return engine::lerp(0.62f, 1.15f, 0.5f - 0.5f * std::cos(psi)); };
                HeadShell shell;
                shell.top = band;
                shell.bottom = [band](float psi) { return band(psi) + 0.3f; };
                shell.lift = [this, s, band](float psi, float t) {
                    const float theta = band(psi) + 0.3f * t;
                    const float bulge = std::sqrt(std::max(0.0f, std::sin(engine::kPi * t)));
                    return underHat(psi, theta) + (0.022f * bulge - 0.006f) * s;
                };
                for (int i = 0; i <= 8; ++i) shell.rows.push_back(static_cast<float>(i) / 8.0f);
                shell.columns = 32;
                add(head, buildShell(b_.skull, shell, main));
                // The knot, behind one ear (a long curtain of hair covers it).
                const bool covered = hasHairPiece(HairPieceKind::Long) && !hairHidden(HairPieceKind::Long);
                if (!covered) {
                    const float psi = 2.55f, knot = band(psi) + 0.15f;
                    const Vec3 at = hairPoint(psi, knot, 0.012f * s);
                    ellipsoid(head, at, Vec3{0.04f, 0.035f, 0.03f} * s, main);
                    for (const float side : {-1.0f, 1.0f}) {
                        taper(head, at, {0.4f + 0.3f * side, -0.8f, 0.5f + 0.2f * side}, 0.14f * s, 0.035f * s, 0.0f, main,
                              {0.0f, 0.0f, -1.0f}, 0.5f);
                    }
                }
                break;
            }
            case PieceKind::Helmet:
                dome(c + Vec3{0.0f, 0.03f, 0.02f} * s, Vec3{r + 0.045f * s, 0.36f * s, r + 0.045f * s}, main);
                ellipsoid(head, c + Vec3{0.0f, 0.04f, 0.02f} * s, Vec3{r + 0.055f * s, 0.035f * s, r + 0.055f * s}, trim, 0, 20);
                ellipsoid(head, b_.onFace(0.0f, c.y + 0.02f * s, -0.012f * s), Vec3{0.026f, 0.085f, 0.022f} * s, trim);
                taper(head, c + Vec3{0.0f, 0.36f, 0.04f} * s, {0.0f, 1.0f, 0.3f}, 0.12f * s, 0.06f * s, 0.0f, accent,
                      {0.0f, 0.0f, -1.0f}, 0.5f);
                break;
            case PieceKind::StrawHat:
                ellipsoid(head, c + Vec3{0.0f, 0.19f, 0.0f} * s, Vec3{0.62f, 0.03f, 0.62f} * s, main, 0, 24);
                dome(c + Vec3{0.0f, 0.19f, 0.0f} * s, Vec3{0.3f, 0.24f, 0.3f} * s, main);
                ellipsoid(head, c + Vec3{0.0f, 0.23f, 0.0f} * s, Vec3{0.305f, 0.04f, 0.305f} * s, trim);
                break;
            case PieceKind::Circlet:
                ellipsoid(head, c + Vec3{0.0f, 0.13f, 0.0f} * s, Vec3{r + 0.013f * s, 0.022f * s, r + 0.013f * s}, trim, 0, 20);
                ellipsoid(head, c + Vec3{0.0f, 0.13f, -r - 0.012f * s}, Vec3{0.035f, 0.045f, 0.022f} * s, accent, kDetail, 8);
                break;
            default:
                break;
        }
    }

    void backPiece() {
        const WornPiece& p = worn(Slot::Back);
        if (p.kind == PieceKind::None) return;
        const int body = out_.shape.bones.chest;
        const int cape = out_.shape.bones.cape >= 0 ? out_.shape.bones.cape : body;
        const Surface main = paint(p.main), trim = paint(p.trim), accent = paint(p.accent);
        const float backZ = b_.torsoR.z;
        switch (p.kind) {
            case PieceKind::Cape:
            case PieceKind::Cloak: {
                const bool cloak = p.kind == PieceKind::Cloak;
                const float topY = b_.torsoTop - 0.04f;
                const float bottomY = cloak ? engine::lerp(topY, 0.08f, std::min(p.length, 1.0f))
                                            : engine::lerp(topY, b_.hipY * 0.45f, std::min(p.length, 1.2f));
                const float length = topY - bottomY;
                // A flattened bell: narrow at the shoulders, wide at the hem, tilted back just
                // enough to clear the torso.
                const float r0 = (cloak ? 0.2f : 0.17f) * b_.tw, r1 = (cloak ? 0.34f : 0.28f) * b_.tw;
                const std::vector<Vec2> profile = {{0.0f, 0.02f},
                                                   {r0 * 0.7f, 0.015f},
                                                   {r0, 0.0f},
                                                   {engine::lerp(r0, r1, 0.55f), -length * 0.35f},
                                                   {r1 * 0.97f, -length * 0.75f},
                                                   {r1, -length + 0.03f},
                                                   {r1 * 0.9f, -length},
                                                   {0.0f, -length - 0.005f}};
                const float topZ = b_.torsoHalfWidth(topY) * kTorsoDepth + 0.04f;
                const float tilt = std::atan2(std::max(0.0f, b_.torsoR.z + 0.045f - topZ), topY - b_.torsoC.y);
                MeshData m;
                m.addLathe(profile, main, 20);
                add(cape, m, engine::translation({0.0f, topY, topZ}) * engine::rotationX(-tilt) *
                                 engine::scaling({1.0f, 1.0f, 0.17f}));
                ellipsoid(body, {0.0f, b_.torsoTop - 0.06f, 0.0f}, {b_.torsoR.x * 0.85f, 0.05f, b_.torsoR.z + 0.05f},
                          cloak ? main : trim);
                ellipsoid(body, {0.0f, b_.torsoTop - 0.07f, -b_.torsoR.z * 0.82f - 0.02f}, {0.035f, 0.035f, 0.02f}, accent,
                          kDetail, 8);
                break;
            }
            case PieceKind::Quiver: {
                const Vec3 bottom{-0.1f * b_.tw, b_.hipY + 0.04f, backZ + 0.05f};
                const Vec3 top{0.13f * b_.tw, b_.torsoTop + 0.06f, backZ + 0.08f};
                const Vec3 d = top - bottom;
                MeshData tube;
                const float r = 0.065f;
                const float l = engine::length(d);
                const std::vector<Vec2> profile = {{0.0f, l}, {r * 0.9f, l}, {r, l - 0.02f}, {r, 0.03f}, {r * 0.8f, 0.0f}, {0.0f, -0.01f}};
                tube.addLathe(profile, main, 12);
                add(body, tube, orient(bottom, d));
                ellipsoid(body, bottom + d * 0.82f, {r + 0.01f, 0.02f, r + 0.01f}, trim);
                for (int i = 0; i < 3; ++i) {
                    const Vec3 at = top + Vec3{-0.03f + 0.03f * static_cast<float>(i), 0.0f, 0.01f * static_cast<float>(i % 2)};
                    taper(body, at - engine::normalize(d) * 0.02f, d + Vec3{0.1f * static_cast<float>(i - 1), 0.0f, 0.0f}, 0.1f,
                          0.028f, 0.0f, accent, {0.0f, 0.0f, -1.0f}, 0.4f);
                }
                break;
            }
            case PieceKind::Backpack: {
                const Vec3 c{0.0f, b_.torsoC.y + 0.02f, backZ + 0.09f};
                ellipsoid(body, c, Vec3{0.17f, 0.17f, 0.1f} * b_.tw, main);
                ellipsoid(body, c + Vec3{0.0f, 0.08f, 0.02f}, Vec3{0.15f, 0.07f, 0.1f} * b_.tw, trim);
                ellipsoid(body, c + Vec3{0.0f, 0.2f, 0.01f}, Vec3{0.2f * b_.tw, 0.055f, 0.055f}, accent);
                break;
            }
            default:
                break;
        }
    }

    // Scale the figure to the race's height, and measure it.
    void finish() {
        const float scale = race_ ? race_->height / b_.top : kHumanHeight / b_.top;
        for (engine::SkinnedVertex& v : out_.mesh.vertices) v.position *= scale;
        for (engine::Bone& bone : out_.rig.bones) bone.pivot *= scale;
        for (engine::Socket& socket : out_.rig.sockets) socket.offset *= scale;
        CharacterShape& shape = out_.shape;
        shape.scale = scale;
        shape.height = b_.top * scale;
        shape.hipHeight = b_.hipY * scale;
        shape.armLength = b_.armLen * scale;
        LimbMeasures& m = shape.limbs;
        m.upperArm = b_.upperArm * scale;
        m.forearm = (b_.armLen - b_.upperArm) * scale;
        m.thigh = (b_.hipY - b_.kneeY) * scale;
        m.shin = (b_.kneeY - b_.ankleY) * scale;
        m.ankle = b_.ankleY * scale;
        m.heel = 0.05f * b_.lt * scale;
        m.toe = 0.11f * b_.lt * scale;
        m.hipX = b_.hipX * scale;
        m.shoulderX = b_.shoulderX * scale;
        shape.radius = engine::clamp(0.3f * b_.tw * scale, 0.22f, 0.4f);
        out_.mesh.bounds(shape.boundsMin, shape.boundsMax);
    }

    const Appearance& a_;
    const MaterialLookup& layerOf_;
    const RaceDef* race_ = nullptr;
    const HairStyleDef* style_ = nullptr;
    Outfit outfit_;
    Pal brows_ = Pal::Umber;
    Body b_;
    CharacterBuild out_;
    std::vector<int> mirror_;  // each bone's mirror image (bothSides)
};

}  // namespace

CharacterBuild buildCharacter(const CharacterDb& db, const Appearance& appearance, const MaterialLookup& layerOf) {
    return Builder(db, appearance, layerOf).build();
}

float characterHeight(const CharacterDb& db, const Appearance& appearance) {
    const RaceDef* race = db.race(appearance.race);
    if (!race && !db.races().empty()) race = &db.races().front();
    return race ? race->height : kHumanHeight;
}

float characterLegLength(const CharacterDb& db, const Appearance& appearance) {
    const RaceDef* race = db.race(appearance.race);
    if (!race && !db.races().empty()) race = &db.races().front();
    if (!race) return 0.36f;
    const Body b = makeBody(*race);
    return b.hipY * race->height / b.top;
}

}  // namespace rpg
