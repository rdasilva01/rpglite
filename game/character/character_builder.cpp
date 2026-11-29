#include "game/character/character_builder.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <vector>

#include "engine/math/mat4.h"
#include "engine/math/scalar.h"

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

struct Body {
    float hs = 1, tw = 1, th = 1, lg = 1, ar = 1, lt = 1;
    float hipY = 0.36f, hipX = 0.1f;
    Vec3 torsoC, torsoR;
    float torsoTop = 0.8f;
    float shoulderY = 0.69f, shoulderX = 0.19f;
    float armLen = 0.27f;  // shoulder pivot to the middle of the hand
    Vec3 headC;
    float headR = 0.35f;
    Vec3 faceC, faceR;
    float top = 1.45f;

    // The torso's half width at height y.
    float torsoHalfWidth(float y) const {
        const float d = (y - torsoC.y) / torsoR.y;
        return torsoR.x * std::sqrt(std::max(0.0f, 1.0f - d * d));
    }
    // Where the face's surface is at (x, y), pushed `sink` meters inside.
    Vec3 onFace(float x, float y, float sink) const {
        const float dx = x / faceR.x, dy = (y - faceC.y) / faceR.y;
        const float dz = std::sqrt(std::max(0.0f, 1.0f - dx * dx - dy * dy));
        return {x, y, faceC.z - faceR.z * dz + sink};
    }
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
    b.torsoR = {0.22f * b.tw, 0.25f * b.th, 0.19f * b.tw};
    b.torsoC = {0.0f, b.hipY + 0.19f * b.th, 0.0f};
    b.torsoTop = b.torsoC.y + b.torsoR.y;
    b.shoulderY = b.torsoC.y + 0.14f * b.th;
    // On the torso's edge, so the shoulder ball always overlaps it.
    b.shoulderX = b.torsoHalfWidth(b.shoulderY) + 0.008f;
    b.armLen = 0.27f * b.ar;
    b.headR = 0.35f * b.hs;
    b.headC = {0.0f, b.torsoTop + 0.30f * b.hs, 0.0f};
    b.faceC = b.headC + Vec3{0.0f, -0.06f, -0.09f} * b.hs;
    b.faceR = Vec3{0.29f, 0.25f, 0.29f} * b.hs;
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
    Surface hairSurface() const { return material(a_.hairColor, 0.9f, Pal::Bark); }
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
    // The same pair on both sides: built for the right (+x) with `right`, mirrored on the left.
    template <typename Fn>
    void bothSides(int boneR, int boneL, Fn build) {
        const std::size_t first = out_.mesh.vertices.size();
        const std::size_t firstIndex = out_.mesh.indices.size();
        build(boneR);
        // Copy what was just added, mirrored, onto the left bone.
        engine::SkinnedMeshData right;
        right.vertices.assign(out_.mesh.vertices.begin() + static_cast<std::ptrdiff_t>(first), out_.mesh.vertices.end());
        right.indices.assign(out_.mesh.indices.begin() + static_cast<std::ptrdiff_t>(firstIndex), out_.mesh.indices.end());
        const auto base = static_cast<std::uint32_t>(out_.mesh.vertices.size());
        for (engine::SkinnedVertex v : right.vertices) {
            v.position.x = -v.position.x;
            v.normal.x = -v.normal.x;
            if (v.bone == static_cast<std::uint8_t>(boneR)) v.bone = static_cast<std::uint8_t>(boneL);
            out_.mesh.vertices.push_back(v);
        }
        const auto offset = static_cast<std::uint32_t>(base - first);
        for (std::size_t i = 0; i + 2 < right.indices.size(); i += 3) {  // a mirror flips the winding back
            out_.mesh.indices.push_back(right.indices[i] + offset);
            out_.mesh.indices.push_back(right.indices[i + 2] + offset);
            out_.mesh.indices.push_back(right.indices[i + 1] + offset);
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
        bones.head = bone("head", bones.body, {0.0f, b_.torsoTop - 0.03f, 0.0f});
        bones.armL = bone("arm_l", bones.body, {-b_.shoulderX, b_.shoulderY, 0.0f});
        bones.armR = bone("arm_r", bones.body, {b_.shoulderX, b_.shoulderY, 0.0f});
        bones.legL = bone("leg_l", bones.root, {-b_.hipX, b_.hipY, 0.0f});
        bones.legR = bone("leg_r", bones.root, {b_.hipX, b_.hipY, 0.0f});

        const Feature* f = nullptr;
        if (hasFeature(FeatureKind::Ears, &f) && static_cast<EarShape>(f->shape) != EarShape::Round) {
            const Vec3 pivot = earPivot(static_cast<EarShape>(f->shape));
            bones.earL = bone("ear_l", bones.head, mirrorX(pivot));
            bones.earR = bone("ear_r", bones.head, pivot);
        }
        const bool hood = wornKind(Slot::Head) == PieceKind::Hood;
        if (!hood && (hasHairPiece(HairPieceKind::Ponytail) || hasHairPiece(HairPieceKind::Braids))) {
            bones.hair = bone("hair", bones.head, b_.headC + Vec3{0.0f, 0.02f, 0.3f} * b_.hs);
        }
        const PieceKind back = wornKind(Slot::Back);
        if (back == PieceKind::Cape || back == PieceKind::Cloak) {
            bones.cape = bone("cape", bones.body, {0.0f, b_.torsoTop - 0.06f, b_.torsoR.z * 0.75f});
        }
        if (hasFeature(FeatureKind::Wings, &f)) {
            const Vec3 pivot{0.06f * b_.tw, b_.shoulderY - 0.03f, b_.torsoR.z * 0.75f};
            bones.wingL = bone("wing_l", bones.body, mirrorX(pivot));
            bones.wingR = bone("wing_r", bones.body, pivot);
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

        // Sockets.
        out_.rig.addSocket(std::string(kSocketRightHand), bones.armR, {0.0f, -b_.armLen, 0.0f});
        out_.rig.addSocket(std::string(kSocketLeftHand), bones.armL, {0.0f, -b_.armLen, 0.0f});
        const Vec3 bodyPivot = out_.rig.restPivot(bones.body);
        out_.rig.addSocket(std::string(kSocketBack), bones.body,
                           Vec3{0.0f, b_.shoulderY - 0.05f, b_.torsoR.z + 0.04f} - bodyPivot);
        out_.rig.addSocket(std::string(kSocketHeadTop), bones.head, b_.headC + Vec3{0.0f, b_.headR, 0.0f} -
                                                                         out_.rig.restPivot(bones.head));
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
    Surface chestSurface() const {
        const WornPiece& c = worn(Slot::Chest);
        return c.kind == PieceKind::None ? flat(Pal::Cream) : paint(c.main);
    }

    void torso() {
        const int body = out_.shape.bones.body;
        const int root = out_.shape.bones.root;
        const WornPiece& c = worn(Slot::Chest);
        ellipsoid(body, b_.torsoC, b_.torsoR, chestSurface());
        if (c.kind == PieceKind::None) return;

        const Vec3 collarC{0.0f, b_.torsoTop - 0.07f * b_.th, 0.0f};
        const Vec3 collarR = Vec3{0.17f, 0.045f, 0.15f} * b_.tw;
        const float beltY = b_.hipY + 0.06f * b_.th;
        const float beltW = b_.torsoHalfWidth(beltY);
        const Vec3 beltR{beltW + 0.035f, 0.05f, beltW * 0.86f + 0.035f};
        const Vec3 hemR{b_.torsoR.x * 0.92f, 0.075f, b_.torsoR.z * 0.95f};
        const auto bell = [&](float bottomY, float flare, const Surface& s, const Surface& hem) {
            const float topY = b_.hipY + 0.1f * b_.th;
            const float r0 = b_.torsoHalfWidth(topY);
            const float r1 = std::max(r0 + 0.04f, flare);
            const float h = topY - bottomY;
            const std::vector<Vec2> profile = {
                {0.0f, topY + 0.03f}, {r0 * 0.8f, topY + 0.02f}, {r0, topY},
                {engine::lerp(r0, r1, 0.45f), topY - h * 0.3f}, {engine::lerp(r0, r1, 0.8f), topY - h * 0.65f},
                {r1, bottomY + 0.025f}, {r1 * 0.94f, bottomY}, {0.0f, bottomY - 0.005f}};
            MeshData m;
            m.addLathe(profile, s, 20);
            add(root, m, engine::scaling({1.0f, 1.0f, 0.86f}));
            ellipsoid(root, {0.0f, bottomY + 0.035f, 0.0f}, {r1 + 0.012f, 0.032f, r1 * 0.86f + 0.012f}, hem);
        };

        switch (c.kind) {
            case PieceKind::Shirt:
                ellipsoid(body, collarC, collarR, paint(c.trim));
                break;
            case PieceKind::Tunic:
                ellipsoid(body, collarC, collarR, paint(c.trim));
                ellipsoid(body, {0.0f, b_.hipY - 0.01f, 0.0f}, hemR, paint(c.main));
                ellipsoid(body, {0.0f, beltY, 0.0f}, beltR, paint(c.accent));
                break;
            case PieceKind::Padded:
                ellipsoid(body, collarC, collarR * 1.08f, paint(c.trim));
                ellipsoid(body, {0.0f, b_.hipY - 0.01f, 0.0f}, hemR * 1.04f, paint(c.main));
                ellipsoid(body, {0.0f, beltY, 0.0f}, beltR, paint(c.trim));
                ellipsoid(body, {0.0f, beltY, -beltR.z + 0.01f}, {0.035f, 0.035f, 0.02f}, paint(c.accent), kDetail);
                break;
            case PieceKind::Vest: {
                // The shirt shows down the front, between the vest's sides.
                const Vec3 panelC{0.0f, b_.torsoC.y + 0.04f * b_.th, -b_.torsoR.z * 0.78f};
                ellipsoid(body, panelC, Vec3{0.075f * b_.tw, 0.19f * b_.th, 0.06f}, paint(c.trim));
                ellipsoid(body, collarC + Vec3{0.0f, 0.0f, -0.02f}, collarR * 0.95f, paint(c.trim));
                ellipsoid(body, {0.0f, b_.hipY - 0.01f, 0.0f}, hemR, paint(c.main));
                for (const float y : {0.08f, -0.02f}) {
                    const Vec3 at = panelC + Vec3{0.0f, y * b_.th, -0.055f};
                    ellipsoid(body, at, {0.018f, 0.018f, 0.012f}, paint(c.accent), kDetail);
                }
                break;
            }
            case PieceKind::Robe:
                ellipsoid(body, collarC, collarR, paint(c.trim));
                bell(engine::lerp(b_.hipY, 0.05f, std::min(c.length, 1.0f)), 0.29f * b_.tw * std::max(1.0f, c.length),
                     paint(c.main), paint(c.trim));
                ellipsoid(body, {0.0f, beltY + 0.02f, 0.0f}, beltR, paint(c.accent));
                break;
            case PieceKind::Dress:
                ellipsoid(body, collarC, collarR, paint(c.trim));
                bell(engine::lerp(b_.hipY, 0.05f, std::min(0.62f * c.length, 1.0f)), 0.28f * b_.tw, paint(c.main),
                     paint(c.trim));
                ellipsoid(body, {0.0f, beltY + 0.03f, 0.0f}, beltR * 0.98f, paint(c.accent));
                break;
            case PieceKind::Apron: {
                ellipsoid(body, collarC, collarR, paint(c.trim));
                ellipsoid(body, {0.0f, b_.hipY - 0.01f, 0.0f}, hemR, paint(c.main));
                // The apron: a panel down the front from the chest to the knees, tied at the waist.
                const float topY = b_.torsoC.y + 0.06f * b_.th;
                const float bottomY = b_.hipY * 0.45f;
                const float z = -b_.torsoR.z * 0.86f;
                ellipsoid(root, {0.0f, (topY + bottomY) * 0.5f, z - 0.02f},
                          {0.15f * b_.tw, (topY - bottomY) * 0.5f, 0.045f}, paint(c.accent));
                ellipsoid(body, {0.0f, beltY, 0.0f}, beltR * 0.97f, paint(c.accent));
                break;
            }
            default:
                break;
        }
    }

    void arms() {
        const WornPiece& c = worn(Slot::Chest);
        const WornPiece& g = worn(Slot::Hands);
        // Sleeves: the vest's shirt, a dress's short puffs, plain undershirt with nothing on.
        Surface sleeve = chestSurface();
        bool shortSleeves = false;
        if (c.kind == PieceKind::Vest) sleeve = paint(c.trim);
        if (c.kind == PieceKind::Dress) shortSleeves = true;
        const bool wide = c.kind == PieceKind::Robe;
        const Surface hand = g.kind == PieceKind::Gloves ? paint(g.main) : skin();
        const float lt = b_.lt, ar = b_.ar;
        const float shoulderR = 0.075f * lt;

        bothSides(out_.shape.bones.armR, out_.shape.bones.armL, [&](int armBone) {
            const Vec3 pivot{b_.shoulderX, b_.shoulderY, 0.0f};
            // A ball centered on the pivot: it doesn't move when the arm swings, so the
            // joint always looks attached.
            ellipsoid(armBone, pivot, Vec3{1.0f, 1.0f, 1.0f} * (shortSleeves ? shoulderR * 1.25f : shoulderR), sleeve);
            if (shortSleeves) {
                ellipsoid(armBone, pivot + Vec3{0.0f, -0.12f * ar, 0.0f}, {0.06f * lt, 0.14f * ar, 0.06f * lt}, skin());
            } else if (wide) {
                ellipsoid(armBone, pivot + Vec3{0.0f, -0.12f * ar, 0.0f}, {0.08f * lt, 0.15f * ar, 0.08f * lt}, sleeve);
                ellipsoid(armBone, pivot + Vec3{0.0f, -0.215f * ar, 0.0f}, {0.083f * lt, 0.03f, 0.083f * lt},
                          paint(c.trim));
            } else {
                ellipsoid(armBone, pivot + Vec3{0.0f, -0.12f * ar, 0.0f}, {0.065f * lt, 0.14f * ar, 0.065f * lt}, sleeve);
            }
            const Vec3 handC = pivot + Vec3{0.0f, -b_.armLen, 0.0f};
            ellipsoid(armBone, handC, Vec3{1.0f, 1.0f, 1.0f} * (0.058f * lt), hand);
            if (g.kind == PieceKind::Gloves) {
                ellipsoid(armBone, pivot + Vec3{0.0f, -0.21f * ar, 0.0f}, {0.07f * lt, 0.028f, 0.07f * lt}, paint(g.trim));
            }
            if (c.kind == PieceKind::Padded) {  // shoulder pads
                ellipsoid(armBone, pivot + Vec3{0.012f, 0.025f, 0.0f}, Vec3{0.105f, 0.075f, 0.1f} * lt, paint(c.accent));
            }
        });
    }

    void legs() {
        const WornPiece& l = worn(Slot::Legs);
        const WornPiece& f = worn(Slot::Feet);
        const float lt = b_.lt, lg = b_.lg;
        const float footY = 0.07f;  // model height of the foot's center
        const Surface legSurface = l.kind == PieceKind::Pants ? paint(l.main) : skin();

        bothSides(out_.shape.bones.legR, out_.shape.bones.legL, [&](int legBone) {
            const Vec3 hip{b_.hipX, b_.hipY, 0.0f};
            ellipsoid(legBone, hip + Vec3{0.0f, -0.14f * lg, 0.0f}, {0.075f * lt, 0.15f * lg, 0.075f * lt}, legSurface);
            if (l.kind == PieceKind::Shorts) {
                ellipsoid(legBone, hip + Vec3{0.0f, -0.08f * lg, 0.0f}, {0.083f * lt, 0.1f * lg, 0.083f * lt}, paint(l.main));
            }
            const Vec3 foot{b_.hipX, footY, -0.03f};
            if (f.kind == PieceKind::None) {
                ellipsoid(legBone, foot + Vec3{0.0f, -0.01f, 0.0f}, Vec3{0.08f, 0.06f, 0.105f} * lt, skin());
            } else {
                ellipsoid(legBone, foot, Vec3{0.09f * lt, 0.07f, 0.12f * lt}, paint(f.main));
            }
            if (f.kind == PieceKind::Boots) {
                const float shaftTop = std::min(b_.hipY - 0.06f, 0.24f);
                ellipsoid(legBone, {b_.hipX, (shaftTop + footY) * 0.5f + 0.01f, 0.0f},
                          {0.086f * lt, (shaftTop - footY) * 0.5f + 0.02f, 0.086f * lt}, paint(f.main));
                ellipsoid(legBone, {b_.hipX, shaftTop, 0.0f}, {0.093f * lt, 0.026f, 0.093f * lt}, paint(f.trim));
            }
        });
        if (l.kind == PieceKind::Skirt) {
            const int root = out_.shape.bones.root;
            const float topY = b_.hipY + 0.1f * b_.th;
            const float r0 = b_.torsoHalfWidth(topY);
            const float bottomY = b_.hipY * engine::lerp(1.0f, 0.42f, std::min(l.length, 1.5f));
            const float r1 = 0.25f * b_.tw;
            const std::vector<Vec2> profile = {{0.0f, topY + 0.03f}, {r0 * 0.8f, topY + 0.02f}, {r0, topY},
                                               {engine::lerp(r0, r1, 0.6f), engine::lerp(topY, bottomY, 0.5f)},
                                               {r1, bottomY + 0.02f}, {r1 * 0.94f, bottomY}, {0.0f, bottomY - 0.005f}};
            MeshData m;
            m.addLathe(profile, paint(l.main), 20);
            add(root, m, engine::scaling({1.0f, 1.0f, 0.86f}));
        }
    }

    // --- head ---
    void head() {
        const int head = out_.shape.bones.head;
        const Body& b = b_;
        const float s = b.hs;
        // The face: a flatter oval poking out of the hair's front-lower half.
        ellipsoid(head, b.faceC, b.faceR, skin(), 0, 20);
        if (!hasHairPiece(HairPieceKind::Cap)) {  // bald: a skull of skin behind the face
            ellipsoid(head, b.headC, Vec3{0.33f, 0.33f, 0.33f} * s, skin(), 0, 20);
        }

        // Eyes: black ovals; colored eyes get an iris in the lower half; a cream glint.
        const Pal blush = [&] {
            if (!race_ || race_->blush.empty()) return Pal::Pink;
            for (std::size_t i = 0; i < race_->skins.size(); ++i) {
                if (race_->skins[i] == a_.skin && i < race_->blush.size()) return race_->blush[i];
            }
            return race_->blush.front();
        }();
        bothSides(head, head, [&](int bone) {
            const Vec3 eye = b.onFace(0.11f * s, b.headC.y - 0.05f * s, 0.006f * s);
            ellipsoid(bone, eye, Vec3{0.032f, 0.05f, 0.02f} * s, flat(Pal::Black), kDetail, 8);
            if (a_.eyes != Pal::Black) {
                ellipsoid(bone, eye + Vec3{0.0f, -0.014f, -0.006f} * s, Vec3{0.024f, 0.03f, 0.018f} * s, flat(a_.eyes),
                          kDetail, 8);
            }
            ellipsoid(bone, eye + Vec3{0.009f, 0.02f, -0.012f} * s, Vec3{0.012f, 0.013f, 0.012f} * s, flat(Pal::Cream),
                      kDetail, 6);
            const Vec3 cheek = b.onFace(0.19f * s, b.headC.y - 0.13f * s, 0.004f * s);
            ellipsoid(bone, cheek, Vec3{0.045f, 0.025f, 0.02f} * s, flat(blush), kDetail, 8);
        });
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
        const Vec3 c = b_.headC;
        const float s = b_.hs;
        const Surface tie = flat(Pal::Rose);
        for (const HairPiece& piece : style_->pieces) {
            if (hairHidden(piece.kind)) continue;
            const float z = piece.size, len = piece.length;
            switch (piece.kind) {
                case HairPieceKind::Cap:
                    ellipsoid(head, c, Vec3{b_.headR, b_.headR, b_.headR} * z, h, 0, 20);
                    break;
                case HairPieceKind::Tuft:
                    ellipsoid(head, c + Vec3{0.04f, 0.33f, -0.06f} * s, Vec3{0.11f, 0.07f, 0.09f} * s * z,
                              engine::rotationZ(0.45f), h);
                    break;
                case HairPieceKind::Fringe:
                    ellipsoid(head, c + Vec3{0.0f, 0.11f, -0.2f} * s, Vec3{0.27f, 0.1f * len, 0.175f} * s * z,
                              engine::rotationX(0.25f), h);
                    break;
                case HairPieceKind::Bob:
                    bothSides(head, head, [&](int bone) {
                        ellipsoid(bone, c + Vec3{0.25f, -0.1f * len, 0.05f} * s, Vec3{0.14f, 0.26f * len, 0.23f} * s * z,
                                  h);
                    });
                    ellipsoid(head, c + Vec3{0.0f, -0.12f * len, 0.12f} * s, Vec3{0.32f, 0.27f * len, 0.25f} * s * z, h);
                    break;
                case HairPieceKind::Long:
                    ellipsoid(head, c + Vec3{0.0f, -0.24f * len, 0.13f} * s, Vec3{0.33f, 0.38f * len, 0.24f} * s * z,
                              engine::rotationX(-0.08f), h);
                    break;
                case HairPieceKind::Ponytail: {
                    const Vec3 knot = c + Vec3{0.0f, 0.02f, 0.34f} * s;
                    ellipsoid(hairBone, knot, Vec3{0.055f, 0.055f, 0.05f} * s, tie);
                    const float l = 0.42f * len * s;
                    const std::vector<Vec2> profile = {{0.0f, 0.02f}, {0.05f * z, 0.0f},  {0.085f * z, -l * 0.25f},
                                                       {0.095f * z, -l * 0.5f}, {0.07f * z, -l * 0.78f}, {0.0f, -l}};
                    MeshData m;
                    m.addLathe(profile, h, 12);
                    add(hairBone, m, engine::translation(knot + Vec3{0.0f, -0.01f, 0.04f} * s) * engine::rotationX(-0.38f));
                    break;
                }
                case HairPieceKind::Bun:
                    ellipsoid(head, c + Vec3{0.0f, 0.31f, 0.1f} * s, Vec3{0.13f, 0.12f, 0.13f} * s * z, h);
                    ellipsoid(head, c + Vec3{0.0f, 0.23f, 0.1f} * s, Vec3{0.11f, 0.03f, 0.11f} * s, tie);
                    break;
                case HairPieceKind::Spikes: {
                    static constexpr Vec3 kDirs[] = {{0.0f, 1.0f, 0.15f},   {0.55f, 0.75f, 0.1f},  {-0.55f, 0.75f, 0.1f},
                                                     {0.35f, 0.55f, 0.75f}, {-0.35f, 0.55f, 0.75f}, {0.0f, 0.3f, 0.95f},
                                                     {0.3f, 0.85f, -0.45f}, {-0.3f, 0.85f, -0.45f}, {0.75f, 0.2f, 0.5f},
                                                     {-0.75f, 0.2f, 0.5f}};
                    const int count = std::clamp(piece.count > 0 ? piece.count : 8, 1, static_cast<int>(std::size(kDirs)));
                    for (int i = 0; i < count; ++i) {
                        const Vec3 d = engine::normalize(kDirs[i]);
                        taper(head, c + d * (0.27f * s), d, 0.2f * s * len, 0.1f * s * z, 0.0f, h, {0.0f, 1.0f, 0.0f}, 0.75f);
                    }
                    break;
                }
                case HairPieceKind::Braids:
                    bothSides(hairBone, hairBone, [&](int bone) {
                        const Vec3 start = c + Vec3{0.22f, -0.12f, 0.2f} * s;
                        const float l = len * s;
                        const Vec3 steps[] = {{0.0f, 0.0f, 0.0f}, {0.01f, -0.1f, 0.01f}, {0.015f, -0.2f, 0.01f},
                                              {0.015f, -0.29f, 0.0f}};
                        for (int i = 0; i < 4; ++i) {
                            const float r = (0.07f - 0.008f * static_cast<float>(i)) * s * z;
                            ellipsoid(bone, start + steps[i] * l, {r, r * 1.05f, r}, h);
                        }
                        ellipsoid(bone, start + Vec3{0.015f, -0.36f, 0.0f} * l, Vec3{0.04f, 0.03f, 0.04f} * s, tie);
                    });
                    break;
                case HairPieceKind::Pigtails:
                    bothSides(head, head, [&](int bone) {
                        const Vec3 base = c + Vec3{0.3f, 0.12f, 0.08f} * s;
                        taper(bone, base, {0.75f, -0.6f, 0.15f}, 0.32f * s * len, 0.11f * s * z, 0.03f * s, h);
                        ellipsoid(bone, base + Vec3{0.02f, -0.01f, 0.0f}, Vec3{0.05f, 0.05f, 0.05f} * s, tie);
                    });
                    break;
                case HairPieceKind::Mohawk:
                    for (int i = 0; i < 6; ++i) {
                        const float a = -0.5f + 0.42f * static_cast<float>(i);  // front (-z) to back
                        const Vec3 d{0.0f, std::cos(a), std::sin(a)};
                        ellipsoid(head, c + d * (0.34f * s), Vec3{0.045f, 0.11f * len, 0.07f} * s * z,
                                  engine::rotationX(a), h);
                    }
                    break;
                case HairPieceKind::Count:
                    break;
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
        const int boneL = out_.shape.bones.earL >= 0 ? out_.shape.bones.earL : head;
        bothSides(boneR, boneL, [&](int bone) {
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
        bothSides(head, head, [&](int bone) {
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
        bothSides(out_.shape.bones.wingR, out_.shape.bones.wingL, [&](int bone) {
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
        bothSides(head, head, [&](int bone) {
            const Vec3 base = b_.onFace(0.085f * s, b_.headC.y - 0.2f * s, 0.01f * s);
            taper(bone, base, {0.15f, 1.0f, -0.35f}, length, 0.026f * s * f.size, 0.0f, paint(f.paint), {0.0f, 0.0f, -1.0f},
                  1.0f, kDetail);
        });
    }

    void beard(const Feature& f) {
        const int head = out_.shape.bones.head;
        const Surface h = paint(f.paint, 0.9f);
        const Vec3 c = b_.headC;
        const float s = b_.hs * f.size;
        const auto shape = static_cast<BeardShape>(f.shape);
        const bool small = shape == BeardShape::Short;
        ellipsoid(head, c + Vec3{0.0f, small ? -0.24f : -0.27f, -0.17f} * b_.hs,
                  Vec3{small ? 0.21f : 0.24f, small ? 0.12f : 0.17f, small ? 0.13f : 0.16f} * s, h);
        bothSides(head, head, [&](int bone) {  // mustache
            ellipsoid(bone, b_.onFace(0.06f * b_.hs, c.y - 0.14f * b_.hs, -0.012f * b_.hs), Vec3{0.075f, 0.033f, 0.035f} * s,
                      engine::rotationZ(-0.3f), h);
        });
        if (shape == BeardShape::Braided) {
            for (int i = 0; i < 2; ++i) {
                const float r = (0.06f - 0.01f * static_cast<float>(i)) * s;
                ellipsoid(head, c + Vec3{0.0f, -0.45f - 0.09f * static_cast<float>(i), -0.22f} * b_.hs, {r, r * 1.1f, r}, h);
            }
            ellipsoid(head, c + Vec3{0.0f, -0.6f, -0.22f} * b_.hs, Vec3{0.035f, 0.025f, 0.035f} * s, flat(Pal::Rose));
        }
    }

    // --- clothes on the head and back ---
    void headPiece() {
        const WornPiece& p = worn(Slot::Head);
        if (p.kind == PieceKind::None) return;
        const int head = out_.shape.bones.head;
        const int body = out_.shape.bones.body;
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
            case PieceKind::Hood:
                ellipsoid(head, c + Vec3{0.0f, 0.03f, 0.04f} * s, Vec3{1.0f, 1.0f, 1.0f} * (r + 0.03f * s), main, 0, 20);
                taper(head, c + Vec3{0.0f, 0.08f, 0.28f} * s, {0.0f, 0.35f, 1.0f}, 0.17f * s * p.length, 0.13f * s, 0.0f,
                      main);
                ellipsoid(body, {0.0f, b_.torsoTop - 0.04f, 0.02f}, {b_.torsoR.x + 0.06f, 0.09f, b_.torsoR.z + 0.06f}, main);
                ellipsoid(body, {0.0f, b_.torsoTop - 0.09f, 0.02f}, {b_.torsoR.x + 0.065f, 0.025f, b_.torsoR.z + 0.065f},
                          trim);
                break;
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
            case PieceKind::Bandana:
                ellipsoid(head, c + Vec3{0.0f, 0.13f, 0.0f} * s, Vec3{r + 0.016f * s, 0.075f * s, r + 0.016f * s}, main, 0, 20);
                for (const float side : {-1.0f, 1.0f}) {
                    taper(head, c + Vec3{0.03f * side, 0.12f, 0.34f} * s, {0.4f * side, -0.8f, 0.6f}, 0.14f * s, 0.04f * s, 0.0f,
                          main, {0.0f, 0.0f, -1.0f}, 0.5f);
                }
                break;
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
        const int body = out_.shape.bones.body;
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
                const float topZ = b_.torsoR.z * std::sqrt(std::max(0.0f, 1.0f - std::pow((topY - b_.torsoC.y) / b_.torsoR.y, 2.0f))) + 0.04f;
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
        shape.radius = engine::clamp(0.3f * b_.tw * scale, 0.22f, 0.4f);
        out_.mesh.bounds(shape.boundsMin, shape.boundsMax);
    }

    const Appearance& a_;
    const MaterialLookup& layerOf_;
    const RaceDef* race_ = nullptr;
    const HairStyleDef* style_ = nullptr;
    Outfit outfit_;
    Body b_;
    CharacterBuild out_;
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

}  // namespace rpg
