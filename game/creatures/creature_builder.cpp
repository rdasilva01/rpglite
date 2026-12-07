#include "game/creatures/creature_builder.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "engine/math/hash.h"
#include "engine/math/mat4.h"
#include "engine/math/scalar.h"

namespace rpg {
namespace {

using engine::Mat4;
using engine::MeshData;
using engine::Surface;
using engine::Vec2;
using engine::Vec3;

constexpr std::uint8_t kDetail = engine::kVertexNoOutline;
constexpr float kArmDepth = 1.0f / kWingFan;  // a bat wing's arm is built as flat as its fan is shut: round when the wing is open
constexpr float kInkedFang = 0.016f;  // a fang at least this thick at its root (meters, at size 1) wears the ink outline
const Vec3 kRight{1.0f, 0.0f, 0.0f};
float sq(float v) {
    return v * v;
}

// --- geometry helpers ------------------------------------------------------------------------

// A frame whose +Y points along `dir` and whose +Z leans toward `facing`, at `base`.
Mat4 orient(Vec3 base, Vec3 dir, Vec3 facing = {0.0f, 0.0f, -1.0f}) {
    const Vec3 y = engine::normalize(dir);
    Vec3 z = facing - y * engine::dot(facing, y);
    if (engine::length(z) < 1e-4f) z = engine::cross({1.0f, 0.0f, 0.0f}, y);
    if (engine::length(z) < 1e-4f) z = engine::cross({0.0f, 0.0f, 1.0f}, y);
    z = engine::normalize(z);
    const Vec3 x = engine::cross(y, z);
    Mat4 m;
    m.at(0, 0) = x.x, m.at(1, 0) = x.y, m.at(2, 0) = x.z;
    m.at(0, 1) = y.x, m.at(1, 1) = y.y, m.at(2, 1) = y.z;
    m.at(0, 2) = z.x, m.at(1, 2) = z.y, m.at(2, 2) = z.z;
    m.at(0, 3) = base.x, m.at(1, 3) = base.y, m.at(2, 3) = base.z;
    return m;
}

Mat4 frame(Vec3 at, Vec3 x, Vec3 y, Vec3 z) {
    Mat4 m;
    m.at(0, 0) = x.x, m.at(1, 0) = x.y, m.at(2, 0) = x.z;
    m.at(0, 1) = y.x, m.at(1, 1) = y.y, m.at(2, 1) = y.z;
    m.at(0, 2) = z.x, m.at(1, 2) = z.y, m.at(2, 2) = z.z;
    m.at(0, 3) = at.x, m.at(1, 3) = at.y, m.at(2, 3) = at.z;
    return m;
}

// Where a skinning matrix (or a blend of two) takes a point from: its inverse applied to `p`.
Vec3 unskinned(const Mat4& m, Vec3 p) {
    const Vec3 x{m.at(0, 0), m.at(1, 0), m.at(2, 0)}, y{m.at(0, 1), m.at(1, 1), m.at(2, 1)}, z{m.at(0, 2), m.at(1, 2), m.at(2, 2)};
    const Vec3 d = p - Vec3{m.at(0, 3), m.at(1, 3), m.at(2, 3)};
    const float det = engine::dot(x, engine::cross(y, z));
    if (std::fabs(det) < 1e-9f) return p;
    return Vec3{engine::dot(d, engine::cross(y, z)), engine::dot(x, engine::cross(d, z)), engine::dot(x, engine::cross(y, d))} * (1.0f / det);
}
// The rest-pose normal such a matrix turns into `n` (engine::skinNormal moves normals by the
// cofactor, so it is the transpose applied), unnormalized.
Vec3 unskinnedNormal(const Mat4& m, Vec3 n) {
    return {m.at(0, 0) * n.x + m.at(1, 0) * n.y + m.at(2, 0) * n.z, m.at(0, 1) * n.x + m.at(1, 1) * n.y + m.at(2, 1) * n.z,
            m.at(0, 2) * n.x + m.at(1, 2) * n.y + m.at(2, 2) * n.z};
}

int segmentsFor(float radius) {
    return radius > 0.25f ? 18 : (radius > 0.12f ? 14 : (radius > 0.05f ? 10 : 8));
}

// A cone or tapered tube along +Y from y = 0 (radius r0) to y = length (radius r1; 0 = a
// point), closed and rounded at both ends, for addLathe.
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

// --- the shape: what the skeleton alone says -----------------------------------------------------

// How much of a mouth a creature has, 0 (none) .. 1: a muzzle to part, no beak or bill, and
// a face or teeth that ask for one.
float mouthOf(const Skeleton& sk, const CreatureForm& form) {
    const bool muzzle = static_cast<float>(sk.chains[0].joints.size()) > sk.skullAt + 1.5f;
    const auto nose = static_cast<NoseStyle>(form.part(CreaturePartKind::Nose).style);
    if (!muzzle || nose == NoseStyle::Beak || nose == NoseStyle::Bill) return 0.0f;
    return std::max(form.fierce, form.teeth);
}

CreatureShape shapeOf(const Skeleton& sk, const CreatureForm& form) {
    CreatureShape s;
    s.move = locomotionOf(sk);
    s.rootBone = sk.root, s.headBone = sk.head;
    s.spineBones = sk.spineBones, s.spine = sk.spine;
    s.tailBones = sk.tailBones, s.tail = sk.tail;
    s.limbCount = static_cast<int>(std::min<std::size_t>(sk.limbs.size(), kMaxLimbPairs));
    for (int i = 0; i < s.limbCount; ++i) s.limbs[static_cast<std::size_t>(i)] = sk.limbs[static_cast<std::size_t>(i)];
    s.legPairs = sk.legPairs;
    for (std::size_t i = 0; i < sk.joints.size() && i < s.joints.size(); ++i) s.joints[i] = sk.joints[i];
    s.head = sk.skull, s.forward = sk.forward;
    for (const SkeletonLimb& l : sk.limbs) {
        if (l.membrane) s.wingFan = kWingFan;
    }
    if (form.part(CreaturePartKind::Ears)) {
        s.earR = static_cast<int>(sk.rig.size());
        s.earL = s.earR + 1;
    }
    if (const float mouth = mouthOf(sk, form); mouth > 0.0f) {
        s.jawBone = static_cast<int>(sk.rig.size()) + (form.part(CreaturePartKind::Ears) ? 2 : 0);
        s.jawOpen = mouth;
    }

    // The body's extents: the spine with the head, each joint's section where it points.
    const SkinChain& body = sk.chains[0];
    const int n = static_cast<int>(body.joints.size());
    float top = 0.0f, front = 1e9f, back = -1e9f, wide = 0.0f, torso = 0.0f, clear = 1e9f;
    for (int i = 0; i < n; ++i) {
        const SkinJoint& j = body.joints[static_cast<std::size_t>(i)];
        Vec3 axis = body.joints[static_cast<std::size_t>(std::min(i + 1, n - 1))].at - body.joints[static_cast<std::size_t>(std::max(i - 1, 0))].at;
        axis = length(axis) > 1e-5f ? normalize(axis) : sk.forward;
        const Vec3 up = cross(kRight, axis);
        const float r = std::min(j.w, j.h);
        top = std::max(top, j.at.y + std::sqrt(sq(j.h * up.y) + sq(r * axis.y)));
        const float reach = std::sqrt(sq(j.h * up.z) + sq(r * axis.z));
        front = std::min(front, j.at.z - reach), back = std::max(back, j.at.z + reach);
        wide = std::max(wide, j.w);
        if (i < sk.spineBones) torso = std::max(torso, j.w), clear = std::min(clear, j.at.y - j.h);
        if (i <= sk.spineBones && i <= kMaxSpineBones) s.girth[static_cast<std::size_t>(i)] = j.w;
    }
    float behind = back;
    for (const Vec3& t : sk.tailJoints) behind = std::max(behind, t.z);
    s.neckFrom = std::max(sk.spineBones - 1, 0);
    bool anyLimb = false;
    for (const SkeletonLimb& l : sk.limbs) {
        if (l.kind == LimbKind::Wing) continue;
        for (int i = 0; i <= l.segments; ++i) wide = std::max(wide, l.joint[static_cast<std::size_t>(i)].x + l.thick[static_cast<std::size_t>(i)]);
        s.neckFrom = anyLimb ? std::max(s.neckFrom, l.at) : l.at;
        anyLimb = true;
    }
    s.neckFrom = std::clamp(s.neckFrom, 0, std::max(sk.spineBones - 1, 0));
    s.height = top;
    s.length = back - front;
    s.radius = std::max(1.05f * wide, 0.26f * s.length);
    s.bodyY = sk.joints[0].y;
    s.legLength = sk.legLength;
    s.clearance = std::max(clear, 0.0f);
    s.lieDrop = std::max(0.0f, s.bodyY - 0.9f * torso);
    s.boundsMin = {-wide, 0.0f, front};
    s.boundsMax = {wide, top, behind};

    s.stride = strideAt(s.move, speedAt(s.move, 0.0f));

    // Grazing: how far the neck turns down for the nose to reach the ground.
    const Vec3 pivot = sk.joints[static_cast<std::size_t>(s.neckFrom)];
    const Vec3 v = sk.nose - pivot;
    const float len = std::max(length(v), 1e-4f);
    const float now = std::atan2(v.y, -v.z);
    const float want = -std::asin(std::clamp((pivot.y - 0.03f) / len, -1.0f, 1.0f));
    s.graze = std::clamp(now - want, 0.0f, 1.25f);
    return s;
}

// --- the builder -------------------------------------------------------------------------------

class Builder {
public:
    Builder(const CreatureForm& form, const CreatureDb& db, const MaterialLookup& layerOf, float detail)
        : f_(form), db_(db), aspect_(db.aspect(form.aspect)), layerOf_(layerOf), detail_(detail) {
        seed_ = engine::hashCombine(0x5EEDu, form.pattern);
    }

    CreatureBuild build() {
        sk_ = buildSkeleton(f_.skeleton);
        out_.shape = shapeOf(sk_, f_);
        out_.rig = sk_.rig;
        mirror_ = sk_.mirror;
        chains_ = sk_.chains;
        r_ = sk_.skullLength;
        muzzle_ = static_cast<float>(chains_[0].joints.size()) > sk_.skullAt + 1.5f;

        paintBody();
        ears();
        wool();
        mane();
        crest();
        // The eyes' place is kept clear of everything but the head itself.
        placeEyes();
        placeMouth();
        for (std::size_t c = 1; c < chains_.size(); ++c) chains_[c].yields = true;
        // (Along the line the eye is put on, from inside the skull to well in front of it:
        // wherever on it the head's skin turns out to be, nothing else covers the eye.)
        const Vec3 eyeOut = normalize(headDir(eyeDir_));
        const float skullNear = length(skullPoint(eyeDir_, 1.0f) - sk_.skull);
        const float skullFar = std::max({sk_.skullWidth, sk_.skullHeight, r_});
        const SkinClear clear{sk_.skull + eyeOut * (0.5f * skullNear), 0.34f * eye_, sk_.skull + eyeOut * (1.15f * skullFar + 0.6f * eye_ + 0.02f)};
        skin_.shape(chains_, mirror_, detail_, {&clear, 1}, flap_);
        spots();
        coatElement();
        if (f_.aspect > 0) aspectMarks(aspect_, 0x200u, false);
        skin_.finish(paints_, marks_);
        out_.mesh = std::move(skin_.mesh);
        out_.skin = skin_.stats;
        // Fallen over, it lies on the widest of it: its skin (a cap wider than its stem), or
        // the wings folded on its flanks.
        Vec3 lo, hi;
        out_.mesh.bounds(lo, hi);
        lieWidth_ = hi.x;

        face();
        mouth();
        nose();
        horns();
        crown();
        tusks();
        beard();
        chinSpikes();
        claws();
        spines();
        spineRun();
        plates();
        tailTip();
        wings();
        for (const Spot& d : small_) decal(d.at, d.a, d.b, d.color, d.turn, d.lift, 0.0f, true);
        if (f_.aspect > 0) aspectMarks(aspect_, 0x200u, true);
        out_.mesh.bounds(out_.shape.boundsMin, out_.shape.boundsMax);
        out_.shape.lieDrop = std::max(0.0f, out_.shape.bodyY - 0.9f * lieWidth_);
        return std::move(out_);
    }

private:
    // --- paints ---
    int elementOf(ElementSlot slot) const { return f_.elements[static_cast<std::size_t>(slot)]; }
    const ElementDef& slotElement(ElementSlot slot) const { return db_.element(elementOf(slot)); }
    // A part's color: its own gene's, unless its slot carries an element: then the part
    // wears that element's colors (the coat keeps its own). A gene that says `element`
    // follows the slot's element even when that's the plain one.
    Pal pal(CreatureColor part) const {
        const std::uint8_t v = f_.colors[static_cast<std::size_t>(part)];
        if (v >= kAspectColor) return aspect_.colors[std::min<std::size_t>(v - kAspectColor, 2)];
        const ElementSlot slot = colorSlot(part);
        const std::array<Pal, 3>& own = slotElement(slot).colors;
        if (v >= kElementColor) return own[std::min<std::size_t>(v - kElementColor, 2)];
        if (slot != ElementSlot::Coat && elementOf(slot) > 0) {
            switch (part) {
                case CreatureColor::Inner:
                case CreatureColor::Tip: return own[1];
                case CreatureColor::Feet: return own[2];
                default: return own[0];
            }
        }
        return static_cast<Pal>(std::min<std::uint8_t>(v, static_cast<std::uint8_t>(Pal::Count) - 1));
    }
    int layer(const std::string& name) const { return !name.empty() && layerOf_ ? layerOf_(name) : -1; }
    Surface flat(Pal c) const { return engine::flatSurface(engine::toRgba8(color(c))); }
    Surface skinOf(CreatureColor part) const { return flat(pal(part)); }
    // A part the coat covers: fur, feathers or scales in its color.
    Surface coatOf(CreatureColor part, float tile = 0.5f) const {
        const Pal c = pal(part);
        const int l = f_.coat == Coat::Plain ? -1 : layer(coatMaterial(coatName(f_.coat), c));
        return l >= 0 ? engine::texturedSurface(l, tile) : flat(c);
    }
    // The skin's paints, shared where they are the same.
    int paint(Pal c, int l, float tile = 0.5f) {
        SkinPaint p;
        p.color = engine::toRgba8(color(c));
        p.layer = l, p.tile = tile;
        for (std::size_t i = 0; i < paints_.size(); ++i) {
            const SkinPaint& q = paints_[i];
            if (q.layer == p.layer && q.color.r == p.color.r && q.color.g == p.color.g && q.color.b == p.color.b) return static_cast<int>(i);
        }
        paints_.push_back(p);
        return static_cast<int>(paints_.size()) - 1;
    }
    int coatPaint(CreatureColor part) {
        const Pal c = pal(part);
        return paint(c, f_.coat == Coat::Plain ? -1 : layer(coatMaterial(coatName(f_.coat), c)));
    }
    int flatPaint(CreatureColor part) { return paint(pal(part), -1); }
    // A mark on the coat: the coat's own fur, feathers or scales in another color.
    int markPaint(Pal c) { return paint(c, f_.coat == Coat::Plain ? -1 : layer(coatMaterial(coatName(f_.coat), c))); }
    static void zone(SkinChain& chain, float from, int paint, int belly = -1) {
        if (belly == paint) belly = -1;
        if (!chain.zones.empty() && chain.zones.back().paint == paint && chain.zones.back().belly == belly) return;
        chain.zones.push_back({chain.zones.empty() ? 0.0f : from, paint, belly});
    }
    const PartForm& part(CreaturePartKind kind) const { return f_.part(kind); }
    float dice(std::uint32_t salt) const { return engine::unitFloat(engine::hashCombine(seed_, salt)); }

    // --- the head's frame: x to its right, y up, z back, in skull radii ---
    Vec3 headDir(Vec3 d) const { return kRight * d.x + sk_.up * d.y - sk_.forward * d.z; }
    // A point of the skull's own ball (before the skin exists), `k` of the way out.
    Vec3 skullPoint(Vec3 d, float k) const {
        d = normalize(d);
        return sk_.skull + (kRight * (d.x * sk_.skullWidth) + sk_.up * (d.y * std::max(r_, 0.85f * sk_.skullHeight)) - sk_.forward * (d.z * r_)) * k;
    }
    // Where the skin is, from the middle of the skull out along a direction of its frame.
    Vec3 onHead(Vec3 d) const { return skin_.surface(sk_.skull, headDir(d)); }

    // The spine with the head, anywhere along it (in joints, as chain 0 counts them).
    struct Along {
        Vec3 at, axis, up;
        float w = 0.1f, h = 0.1f;
        int bone = 0;
    };
    Along along(float u) const { return alongChain(sk_.chains[0], u); }
    // The same along any chain (`up` is the side away from the ground for the spine, which
    // runs forward; a chain that runs back, the tail, gets its `up` turned over by the caller).
    Along alongChain(const SkinChain& c, float u) const {
        const int n = static_cast<int>(c.joints.size());
        u = std::clamp(u, 0.0f, static_cast<float>(n - 1));
        const int i = std::min(static_cast<int>(u), n - 2);
        const float t = u - static_cast<float>(i);
        const SkinJoint& a = c.joints[static_cast<std::size_t>(i)];
        const SkinJoint& b = c.joints[static_cast<std::size_t>(i + 1)];
        Along out;
        out.at = lerp(a.at, b.at, t);
        out.w = engine::lerp(a.w, b.w, t), out.h = engine::lerp(a.h, b.h, t);
        out.axis = length(b.at - a.at) > 1e-5f ? normalize(b.at - a.at) : sk_.forward;
        out.up = normalize(cross(kRight, out.axis));
        out.bone = c.bones[static_cast<std::size_t>(std::min(i, static_cast<int>(c.bones.size()) - 1))];
        return out;
    }
    // Where the torso ends and the neck begins, along chain 0.
    float torsoEnd() const {
        return std::max(0.5f, std::min(sk_.napeAt - 0.35f, static_cast<float>(out_.shape.neckFrom) + 0.45f));
    }

    // --- appending ---
    void add(int bone, const MeshData& m, const Mat4& transform = {}, std::uint8_t flags = 0) {
        out_.mesh.append(m, transform, bone, flags);
    }
    void ellipsoid(int bone, const Mat4& at, Vec3 r, const Surface& s, std::uint8_t flags = 0) {
        MeshData m;
        const int seg = segmentsFor(std::max({r.x, r.y, r.z}));
        m.addEllipsoid({}, r, s, seg, std::max(6, seg * 2 / 3));
        add(bone, m, at, flags);
    }
    void ball(int bone, Vec3 c, Vec3 r, const Surface& s, std::uint8_t flags = 0) {
        ellipsoid(bone, engine::translation(c), r, s, flags);
    }
    // An ellipsoid in the head's frame.
    void headBall(Vec3 c, Vec3 r, const Surface& s, std::uint8_t flags = 0) {
        ellipsoid(sk_.head, frame(c, kRight, sk_.up, sk_.forward * -1.0f), r, s, flags);
    }
    // A capsule-like ellipsoid from a to b.
    void limb(int bone, Vec3 a, Vec3 b, float radius, const Surface& s, std::uint8_t flags = 0) {
        const Vec3 d = b - a;
        const float len = engine::length(d);
        if (len < 1e-4f) return ball(bone, a, {radius, radius, radius}, s, flags);
        ellipsoid(bone, orient((a + b) * 0.5f, d), {radius, len * 0.5f + radius * 0.6f, radius}, s, flags);
    }
    // A tapered cone from `base` along `dir`, flattened across `facing` by `flatten`.
    void taper(int bone, Vec3 base, Vec3 dir, float length, float r0, float r1, const Surface& s,
               Vec3 facing = {0.0f, 0.0f, -1.0f}, float flatten = 1.0f, std::uint8_t flags = 0) {
        MeshData m;
        const std::vector<Vec2> profile = taperProfile(length, r0, r1);
        m.addLathe(profile, s, std::max(8, segmentsFor(r0) - 2));
        add(bone, m, orient(base, dir, facing) * engine::scaling({1.0f, 1.0f, flatten}), flags);
    }
    // Mirrors everything added since `firstVertex` / `firstIndex` onto the other side, each
    // bone to its twin.
    struct Mark {
        std::size_t vertex, index;
    };
    Mark mark() const { return {out_.mesh.vertices.size(), out_.mesh.indices.size()}; }
    void mirrorFrom(Mark from) {
        const std::size_t last = out_.mesh.vertices.size(), lastIndex = out_.mesh.indices.size();
        const auto offset = static_cast<std::uint32_t>(last - from.vertex);
        const auto twin = [&](std::uint8_t b) {
            return b < mirror_.size() ? static_cast<std::uint8_t>(mirror_[b]) : b;
        };
        for (std::size_t i = from.vertex; i < last; ++i) {
            engine::SkinnedVertex v = out_.mesh.vertices[i];
            v.position.x = -v.position.x;
            v.normal.x = -v.normal.x;
            v.bone = twin(v.bone), v.bone2 = twin(v.bone2);
            out_.mesh.vertices.push_back(v);
        }
        for (std::size_t i = from.index; i + 2 < lastIndex; i += 3) {  // a mirror flips the winding back
            out_.mesh.indices.push_back(out_.mesh.indices[i] + offset);
            out_.mesh.indices.push_back(out_.mesh.indices[i + 2] + offset);
            out_.mesh.indices.push_back(out_.mesh.indices[i + 1] + offset);
        }
    }

    // A mark painted on the skin: an oval of half extents a (across) and b (up, turned by
    // `turn`) around a point of the skin, every vertex laid on the skin and following the
    // bones the skin follows there. `dome` raises its middle (eyes).
    void decal(Vec3 at, float a, float b, Pal c, float turn = 0.0f, float lift = 0.002f, float dome = 0.0f, bool shaded = false) {
        const Vec3 n = skin_.normal(at);
        Vec3 ref{0.0f, 1.0f, 0.0f};
        if (std::fabs(dot(ref, n)) > 0.9f) ref = {0.0f, 0.0f, -1.0f};
        const Vec3 x0 = normalize(cross(ref, n)), y0 = cross(n, x0);
        const Vec3 x = x0 * std::cos(turn) + y0 * std::sin(turn), y = y0 * std::cos(turn) - x0 * std::sin(turn);
        // Finer than the skin under it, so it can't sink into it between its own vertices.
        const int kRings = std::clamp(static_cast<int>(std::ceil(std::max(a, b) / (0.7f * skin_.cell()))), 2, 5);
        const int kSegments = kRings > 2 ? 16 : 12;
        const auto first = static_cast<std::uint32_t>(out_.mesh.vertices.size());
        const engine::Rgba8 rgb = engine::toRgba8(color(c));
        const auto push = [&](Vec3 on, float rise) {
            const engine::SkinWeights w = skin_.weights(on);
            engine::SkinnedVertex v;
            const Vec3 here = shaded ? skin_.normal(on) : n;
            v.position = on + here * rise;
            v.normal = here;
            v.uv = {0.0f, 0.0f};
            v.layer = -1.0f;
            v.color = {rgb.r, rgb.g, rgb.b, 255};
            v.bone = static_cast<std::uint8_t>(std::max(w.bone, 0));
            v.bone2 = w.bone2 < 0 ? v.bone : static_cast<std::uint8_t>(w.bone2);
            v.weight = w.bone2 < 0 ? 0 : static_cast<std::uint8_t>(std::lround(engine::clamp(w.weight, 0.0f, 1.0f) * 255.0f));
            v.flags = kDetail;
            out_.mesh.vertices.push_back(v);
        };
        push(at, lift + dome);
        for (int r = 1; r <= kRings; ++r) {
            const float rr = static_cast<float>(r) / static_cast<float>(kRings);
            for (int s = 0; s < kSegments; ++s) {
                const float phi = engine::kTwoPi * static_cast<float>(s) / static_cast<float>(kSegments);
                push(skin_.project(at + x * (a * rr * std::cos(phi)) + y * (b * rr * std::sin(phi))), lift + dome * (1.0f - rr * rr));
            }
        }
        const auto ring = [&](int r, int s) { return first + 1 + static_cast<std::uint32_t>((r - 1) * kSegments + s % kSegments); };
        // Where the skin under it folds away (the edge of an ear, a crease) the mark stops:
        // a face turned over there would show its dark back.
        const auto face = [&](std::uint32_t i, std::uint32_t j, std::uint32_t k) {
            const engine::SkinnedVertex& p = out_.mesh.vertices[i];
            const engine::SkinnedVertex& q = out_.mesh.vertices[j];
            const engine::SkinnedVertex& w = out_.mesh.vertices[k];
            if (dot(cross(q.position - p.position, w.position - p.position), p.normal + q.normal + w.normal) < 0.0f) return;
            out_.mesh.indices.insert(out_.mesh.indices.end(), {i, j, k});
        };
        for (int s = 0; s < kSegments; ++s) {
            face(first, ring(1, s), ring(1, s + 1));
            for (int r = 1; r < kRings; ++r) {
                face(ring(r, s), ring(r + 1, s), ring(r + 1, s + 1));
                face(ring(r, s), ring(r + 1, s + 1), ring(r, s + 1));
            }
        }
    }

    // --- the skin's paint ---
    void paintBody() {
        const int body = coatPaint(CreatureColor::Body);
        SkinChain& spine = chains_[0];
        spine.belly = 2.1f;
        // A coat of fire glows toward the belly, one of water is countershaded: a light underside.
        const ElementDef& coat = slotElement(ElementSlot::Coat);
        const bool lit = elementOf(ElementSlot::Coat) > 0 && (coat.shape == ElementShape::Flames || coat.shape == ElementShape::Fins);
        // Scales: the underside is smooth skin in the belly's color, from the chin to the tail's tip.
        const bool scaled = f_.coat == Coat::Scales;
        const int under = lit ? markPaint(coat.colors[1]) : scaled ? flatPaint(CreatureColor::Belly) : coatPaint(CreatureColor::Belly);
        const int along = scaled ? under : -1;
        zone(spine, 0.0f, body, under);
        zone(spine, sk_.napeAt - 0.2f, coatPaint(CreatureColor::Head), along);
        if (muzzle_) zone(spine, sk_.skullAt + 0.75f, coatPaint(CreatureColor::Snout), along);
        if (sk_.tailChain >= 0) {
            SkinChain& tail = chains_[static_cast<std::size_t>(sk_.tailChain)];
            tail.belly = 2.1f;
            zone(tail, 0.0f, coatPaint(CreatureColor::Tail), along);
            zone(tail, 0.66f * static_cast<float>(sk_.tailBones), coatPaint(CreatureColor::Tip), along);
        }
        for (const SkeletonLimb& l : sk_.limbs) {
            if (l.chain < 0) continue;
            SkinChain& c = chains_[static_cast<std::size_t>(l.chain)];
            const float n = static_cast<float>(l.segments);
            zone(c, 0.0f, body);
            zone(c, l.segments >= 2 ? 0.92f : 0.3f, coatPaint(CreatureColor::Legs));
            zone(c, n - (l.segments >= 2 ? 0.3f : 0.22f), flatPaint(CreatureColor::Feet));
        }
    }

    // --- soft parts: more chains in the one skin ---
    void ears() {
        const PartForm& e = part(CreaturePartKind::Ears);
        if (!e) return;
        const float u = r_ * e.size;
        SkinChain c;
        c.paired = true;
        Vec3 pivot;
        const auto joint = [&](Vec3 at, float w, float h) { c.joints.push_back({at, w * u, h * u}); };
        // An ear is a broad flat leaf, its cupped face (the inner paint) turned forward and a
        // little out, so it has area from the front and from the side alike.
        const auto turned = [&](float angle) { return normalize(kRight * std::cos(angle) - sk_.forward * std::sin(angle)); };
        switch (static_cast<EarStyle>(e.style)) {
            case EarStyle::Round: {
                const Vec3 dir{0.66f, 0.72f, 0.1f}, d = normalize(headDir({0.55f, 0.84f, 0.05f}));
                const Vec3 root = skullPoint(dir, 0.8f);
                pivot = skullPoint(dir, 1.0f);
                c.side = turned(0.5f);
                joint(root, 0.3f, 0.17f), joint(root + d * (0.34f * u), 0.44f, 0.16f), joint(root + d * (0.62f * u), 0.3f, 0.13f);
                break;
            }
            case EarStyle::Long: {
                // A rabbit's paddles: narrow at the root, broad for most of their length.
                const Vec3 dir{0.34f, 0.9f, 0.22f}, d = normalize(headDir({0.2f, 1.0f, 0.24f}));
                const Vec3 root = skullPoint(dir, 0.78f);
                pivot = skullPoint(dir, 1.0f);
                c.side = turned(0.95f);
                joint(root, 0.2f, 0.15f), joint(root + d * (0.55f * u), 0.31f, 0.15f), joint(root + d * (1.25f * u), 0.36f, 0.14f);
                joint(root + d * (1.85f * u), 0.26f, 0.12f), joint(root + d * (2.15f * u), 0.09f, 0.07f);
                break;
            }
            case EarStyle::Floppy: {
                // Out from the side of the head and drooping toward its tip: a flap as broad
                // as it is long. (It stands clear of the cheek: lying against it, the two
                // would run together in patches, and its ink would come and go.)
                const Vec3 dir{0.92f, 0.42f, 0.1f};
                const Vec3 out = normalize(headDir({1.0f, 0.1f, 0.12f})), down = normalize(headDir({0.5f, -1.0f, 0.15f}));
                const Vec3 root = skullPoint(dir, 0.8f);
                pivot = skullPoint(dir, 1.0f);
                c.side = sk_.forward * -1.0f;
                joint(root, 0.22f, 0.12f), joint(root + out * (0.6f * u), 0.33f, 0.11f);
                joint(root + out * (1.1f * u) + down * (0.2f * u), 0.34f, 0.1f);
                joint(root + out * (1.45f * u) + down * (0.5f * u), 0.14f, 0.07f);
                break;
            }
            default: {  // pointed: a wide triangle
                const Vec3 dir{0.52f, 0.8f, 0.14f}, d = normalize(headDir({0.36f, 1.0f, 0.06f}));
                const Vec3 root = skullPoint(dir, 0.76f);
                pivot = skullPoint(dir, 1.0f);
                c.side = turned(0.8f);
                joint(root, 0.58f, 0.22f), joint(root + d * (0.5f * u), 0.5f, 0.17f), joint(root + d * (0.95f * u), 0.23f, 0.11f);
                joint(root + d * (1.25f * u), 0.04f, 0.04f);
                break;
            }
        }
        const int earR = out_.rig.addBone("ear_r", sk_.head, pivot - out_.rig.restPivot(sk_.head));
        const int earL = out_.rig.addBone("ear_l", sk_.head, Vec3{-pivot.x, pivot.y, pivot.z} - out_.rig.restPivot(sk_.head));
        mirror_.resize(out_.rig.size());
        mirror_[static_cast<std::size_t>(earR)] = earL, mirror_[static_cast<std::size_t>(earL)] = earR;
        c.bones.assign(c.joints.size() - 1, earR);
        c.blend = 0.5f * c.joints[0].h;
        c.belly = 1.85f;
        const int outer = coatPaint(CreatureColor::Ears);
        zone(c, 0.0f, outer);
        zone(c, 0.3f, outer, flatPaint(CreatureColor::Inner));
        chains_.push_back(std::move(c));
    }

    // A fleece: a coat of wool over the torso (the legs, the neck and the tail left out) with
    // rows of puffs on it, each a ball melted into the coat only a little, so the outline is
    // scalloped like a cloud's.
    void wool() {
        const PartForm& f = part(CreaturePartKind::Wool);
        if (!f) return;
        const Pal c = pal(CreatureColor::Wool);
        const int wool = paint(c, layer(coatMaterial("wool", c)));
        const float end = torsoEnd();
        // The coat itself: the torso a little thicker.
        {
            SkinChain coat;
            const int count = std::clamp(static_cast<int>(end / 0.4f) + 2, 3, 7);
            for (int i = 0; i < count; ++i) {
                const float t = static_cast<float>(i) / static_cast<float>(count - 1);
                const Along a = along(t * end);
                Vec3 at = a.at;
                if (i == 0) at = at - a.axis * (0.3f * std::min(a.w, a.h));
                coat.joints.push_back({at, 1.07f * a.w + 0.006f, 1.07f * a.h + 0.006f});
                if (i > 0) coat.bones.push_back(along((t - 0.5f / static_cast<float>(count - 1)) * end).bone);
            }
            coat.blend = 0.02f;
            zone(coat, 0.0f, wool);
            chains_.push_back(std::move(coat));
        }
        const int coatChain = static_cast<int>(chains_.size()) - 1;
        // The puffs: rings round the torso, every other ring turned half a step.
        float girth = 0.0f, reach = 0.0f;
        for (int i = 0; i <= 8; ++i) {
            const Along a = along(end * static_cast<float>(i) / 8.0f), b = along(end * static_cast<float>(std::min(i + 1, 8)) / 8.0f);
            girth = std::max(girth, std::max(a.w, a.h));
            reach += length(b.at - a.at);
        }
        const float puff = 0.44f * girth * (0.75f + 0.25f * f.size);
        const int rings = std::clamp(static_cast<int>(std::lround(reach / (1.15f * puff))) + 1, 3, 6);
        const auto ball = [&](Vec3 at, float r, int bone, bool paired) {
            SkinChain p;
            p.joints.push_back({at, r, r});
            p.bones.push_back(bone);
            p.paired = paired;
            p.blend = 0.08f * r;
            p.partOf = coatChain;
            zone(p, 0.0f, wool);
            chains_.push_back(std::move(p));
        };
        std::uint32_t salt = 0x300u;
        for (int ring = 0; ring < rings; ++ring) {
            const float t = (static_cast<float>(ring) + 0.25f) / (static_cast<float>(rings) - 0.5f);
            const Along a = along(std::min(t, 1.0f) * end);
            const bool odd = ring % 2 == 1;
            // Angles round the section from its top: the back's puff sits in the middle on even rings.
            for (const float angle : odd ? std::array{0.42f, 1.22f, 1.98f, -1.0f} : std::array{0.0f, 0.82f, 1.6f, 2.3f}) {
                if (angle < -0.5f) continue;
                const float r = puff * (0.88f + 0.24f * dice(salt++)) * (angle > 2.1f ? 0.8f : 1.0f);
                const Vec3 out = kRight * (a.w * std::sin(angle)) + a.up * (a.h * std::cos(angle));
                const float far = std::max(length(out), 1e-4f);
                const Vec3 at = a.at + out * std::max(1.0f - 0.3f * r / far, 0.0f) + a.axis * ((dice(salt++) - 0.5f) * 0.3f * r);
                ball(angle == 0.0f ? Vec3{0.0f, at.y, at.z} : at, r, a.bone, angle != 0.0f);
            }
        }
        // One over the rump, so it ends round.
        {
            const Along a = along(0.0f);
            const float r = puff * 1.05f;
            ball(a.at - a.axis * (0.75f * std::min(a.w, a.h)) + a.up * (0.2f * a.h), r, a.bone, false);
        }
    }

    // A ruff round the neck, or a ridge down the back of it.
    void mane() {
        const PartForm& f = part(CreaturePartKind::Mane);
        if (!f) return;
        const int paintOf = coatPaint(CreatureColor::Mane);
        SkinChain c;
        if (static_cast<ManeStyle>(f.style) == ManeStyle::Ruff) {
            // It stays behind the face: where a ruff would reach the eyes' side of the skull
            // (a short thick neck, a body that is all head) it sits further back, and grows
            // only as far as leaves that side free.
            const float grow[] = {1.16f, 1.4f, 1.24f};
            const float at[] = {-1.0f, -0.52f, -0.04f};
            const Vec3 face = skullPoint(faceDir(0.63f, 0.15f), 1.0f);
            const float margin = 0.4f * std::min(sk_.skullWidth, r_);
            bool shows = false;
            for (int i = 0; i < 3; ++i) {
                const float u = std::max(sk_.napeAt + at[i], 0.05f * static_cast<float>(i));
                const Along a = along(u);
                const float wide = std::max(a.w, a.h);
                float k = 1.0f + (grow[i] - 1.0f) * f.size;
                Vec3 middle = a.at;
                for (int tries = 0; tries < 2; ++tries) {
                    const float over = wide * k + margin - length(face - middle);
                    if (over > 0.0f) middle = a.at - a.axis * std::min(length(middle - a.at) + over, 0.8f * wide * k);
                }
                k = std::min(k, (length(face - middle) - margin) / wide);
                if (k < 1.05f) k = 0.9f, middle = a.at;  // no room: this end of it stays under the coat
                shows = shows || k > 1.0f;
                c.joints.push_back({middle, a.w * k, a.h * k});
                if (i > 0) c.bones.push_back(along(u - 0.2f).bone);
            }
            if (!shows) return;
            c.blend = 0.015f;
        } else {
            // From the shoulders up over the nape to between the ears: a thin crest of lumps.
            const float from = std::max(torsoEnd() - 0.5f, 0.0f), to = sk_.skullAt - 0.1f;
            const int count = std::clamp(static_cast<int>((to - from) / 0.35f) + 2, 3, 7);
            for (int i = 0; i < count; ++i) {
                const float u = engine::lerp(from, to, static_cast<float>(i) / static_cast<float>(count - 1));
                const Along a = along(u);
                const float tall = (i % 2 == 1 ? 0.5f : 0.32f) * f.size * a.h;
                c.joints.push_back({a.at + a.up * (0.82f * a.h), 0.24f * a.w * f.size, tall});
                if (i > 0) c.bones.push_back(along(u - 0.1f).bone);
            }
            c.blend = 0.02f;
        }
        zone(c, 0.0f, paintOf);
        chains_.push_back(std::move(c));
    }

    void crest() {
        const PartForm& f = part(CreaturePartKind::Crest);
        if (!f) return;
        const float u = r_ * f.size;
        const int own = flatPaint(CreatureColor::Crest);
        SkinChain c;
        switch (static_cast<CrestStyle>(f.style)) {
            case CrestStyle::Comb: {
                // Three lobes in a row over the crown, back to front.
                const float tall[] = {0.2f, 0.12f, 0.3f, 0.14f, 0.26f, 0.1f};
                for (int i = 0; i < 6; ++i) {
                    const float a = 0.75f - 0.36f * static_cast<float>(i);  // from behind the crown to the brow
                    const Vec3 d{0.0f, std::cos(a), std::sin(a)};
                    c.joints.push_back({skullPoint(d, 0.94f) + headDir(d) * (0.5f * tall[i] * u), 0.1f * u, tall[i] * u});
                }
                c.blend = 0.012f;
                break;
            }
            case CrestStyle::Tuft: {
                const Vec3 root = skullPoint({0.0f, 1.0f, 0.1f}, 0.8f);
                c.joints.push_back({root, 0.24f * u, 0.22f * u});
                c.joints.push_back({root + headDir({0.0f, 0.5f, 0.05f}) * u, 0.2f * u, 0.18f * u});
                c.joints.push_back({root + headDir({0.0f, 0.86f, -0.3f}) * u, 0.07f * u, 0.07f * u});
                c.blend = 0.02f;
                break;
            }
            case CrestStyle::Cap: {
                // A mushroom's cap: a lens over the skull, level, its underside paler.
                const float wide = 1.75f * std::max(sk_.skullWidth, r_) * f.size, tall = 0.52f * wide;
                const Vec3 middle = sk_.skull + Vec3{0.0f, 0.95f * r_ + 0.25f * tall, 0.0f};
                for (const float t : {0.9f, 0.6f, 0.25f, -0.25f, -0.6f, -0.9f}) {
                    const float k = std::sqrt(1.0f - t * t);
                    c.joints.push_back({middle + Vec3{0.0f, 0.12f * tall * k, t * wide}, wide * k, tall * (0.3f + 0.7f * k)});
                }
                c.blend = 0.0f;
                c.belly = 2.0f;
                c.bones.assign(c.joints.size() - 1, sk_.head);
                zone(c, 0.0f, own, flatPaint(CreatureColor::Belly));
                capTop_ = middle + Vec3{0.0f, tall, 0.0f}, capWide_ = wide;
                chains_.push_back(std::move(c));
                return;
            }
            default: return;  // spines are hard parts
        }
        c.bones.assign(c.joints.size() - 1, sk_.head);
        zone(c, 0.0f, own);
        chains_.push_back(std::move(c));
    }

    // --- the face ---
    // Big eyes with two shines, and blush: painted on the skin, wherever the head's shape
    // puts it. Built on the right and mirrored.
    static Vec3 faceDir(float yaw, float pitch) {
        return Vec3{std::sin(yaw) * std::cos(pitch), std::sin(pitch), -std::cos(yaw) * std::cos(pitch)};
    }
    // Where the eyes go and how big they are, before there is a skin. Their size follows the
    // skull, but never under kEyeFloor of the creature's bulk (as far as the skull has room).
    void placeEyes() {
        faceR_ = std::min(sk_.skullWidth, std::max(r_, 0.8f * sk_.skullHeight));
        const float bulk = std::sqrt(std::max(out_.shape.height, 0.0f) * std::max(out_.shape.length, 0.0f));
        const float room = 1.7f * std::min(sk_.skullWidth, std::max(r_, sk_.skullHeight));
        // (A fierce eye is narrowed and partly under its brow: what shows of it keeps the floor.)
        const float shown = engine::lerp(1.0f, kFierceLow, f_.fierce) * (1.0f - 0.5f * (kBrowIn + kBrowOut) * f_.fierce);
        eye_ = std::max(faceR_ * f_.eyeSize, std::min(kEyeFloor * bulk / (0.27f * shown), room));
        // (A blob's eyes sit wide apart, so one still shows when it is seen from the side.)
        eyeYaw_ = muzzle_ ? 0.66f : capWide_ > 0.0f ? 0.44f : 0.6f;
        eyePitch_ = muzzle_ ? 0.2f : (capWide_ > 0.0f ? -0.12f : 0.1f);
        // (A fierce face's sit higher, and out past the muzzle's sides where that is wide: seen
        // from the front they glare over it, one on each side.)
        if (muzzle_ && f_.fierce > 0.0f) {
            const float beside = chains_[0].joints[chains_[0].joints.size() - 2].w + kFierceBeside * eye_;
            const float wide = std::asin(engine::clamp(beside / std::max(sk_.skullWidth, 1e-4f), 0.0f, std::sin(kFierceOut)));
            eyeYaw_ = engine::lerp(eyeYaw_, std::max(eyeYaw_, wide), f_.fierce);
            eyePitch_ += kFierceHigh * f_.fierce;
        }
        eyeDir_ = faceDir(eyeYaw_, eyePitch_);
    }
    void face() {
        const float eye = eye_;
        const Pal head = pal(CreatureColor::Head), color = eyeColorOn(pal(CreatureColor::Eyes), head);
        const Pal shine = lightness(color) > 0.6f ? Pal::Black : Pal::Cream;  // a light eye's shines are its pupils
        const Mark from = mark();
        const Vec3 at = onHead(eyeDir_);
        if (f_.fierce > 0.0f) {
            fierceEyes(at, color, shine, head);
            mirrorFrom(from);
            return;
        }
        decal(at, 0.2f * eye, 0.27f * eye, color, 0.0f, 0.0025f, 0.004f);
        const Vec3 side = normalize(cross(sk_.up, skin_.normal(at)));  // across the eye, toward the nose
        const Vec3 big = skin_.project(at + side * (0.065f * eye) + sk_.up * (0.11f * eye));
        decal(big, 0.075f * eye, 0.082f * eye, shine, 0.0f, 0.0075f);
        const Vec3 small = skin_.project(at - side * (0.07f * eye) - sk_.up * (0.1f * eye));
        decal(small, 0.038f * eye, 0.038f * eye, shine, 0.0f, 0.007f);
        if (f_.blush) {
            decal(onHead(faceDir(eyeYaw_ + 0.3f, eyePitch_ - 0.42f)), 0.13f * faceR_, 0.07f * faceR_, Pal::Pink, 0.0f, 0.002f, 0.0f, true);
        }
        mirrorFrom(from);
        out_.face = {at, skin_.normal(at), 0.2f * eye, 0.27f * eye, color, head};
    }

    // A bat wing's skin: the wings' color, or its own (the WingSkin gene).
    Pal membranePal() const { return f_.wingSkin > 0 ? static_cast<Pal>(std::min(f_.wingSkin - 1, static_cast<int>(Pal::Count) - 1)) : pal(CreatureColor::Wings); }
    // What a fierce creature's dark eyes light up in: its coat's element's light color, else yellow.
    Pal eyeGlow() const {
        const Pal c = elementOf(ElementSlot::Coat) != 0 ? slotElement(ElementSlot::Coat).colors[1] : Pal::Yellow;
        return lightness(c) > 0.6f ? c : Pal::Yellow;
    }
    // A vertex of something drawn on the skin (a lid's line), following the bones the skin
    // follows there.
    std::uint32_t inkVertex(Vec3 on, float rise, Pal c) {
        const engine::SkinWeights w = skin_.weights(on);
        const engine::Rgba8 rgb = engine::toRgba8(color(c));
        engine::SkinnedVertex v;
        v.normal = skin_.normal(on);
        v.position = on + v.normal * rise;
        v.uv = {0.0f, 0.0f};
        v.layer = -1.0f;
        v.color = {rgb.r, rgb.g, rgb.b, 255};
        v.bone = static_cast<std::uint8_t>(std::max(w.bone, 0));
        v.bone2 = w.bone2 < 0 ? v.bone : static_cast<std::uint8_t>(w.bone2);
        v.weight = w.bone2 < 0 ? 0 : static_cast<std::uint8_t>(std::lround(engine::clamp(w.weight, 0.0f, 1.0f) * 255.0f));
        v.flags = kDetail;
        out_.mesh.vertices.push_back(v);
        return static_cast<std::uint32_t>(out_.mesh.vertices.size() - 1);
    }

    // ...and one painted in a surface (a coat: textured where the coat is), lit like the skin under it.
    std::uint32_t paintVertex(Vec3 on, float rise, const Surface& s, Vec2 uv) {
        const std::uint32_t i = inkVertex(on, rise, Pal::Black);
        engine::SkinnedVertex& v = out_.mesh.vertices[i];
        v.color = {s.color.r, s.color.g, s.color.b, 255};
        v.layer = static_cast<float>(s.layer);
        v.uv = uv;
        return i;
    }

    // A fierce face's eyes (the Fierce gene, from nothing: at 0 they are face()'s): narrowed
    // and slanted down toward the muzzle under a heavy brow. The brow is a ridge of the head's
    // own skin lying along a straight line that comes down over the eye as the gene grows
    // (kBrowIn of its height at the corner toward the muzzle, kBrowOut at the other), inked
    // along its lower edge: what shows of the eye is what is under that line. On a head
    // without a muzzle (a blob's, a bird's: eyes wide apart, so one is always near the
    // outline) the brow is painted instead: a lid of the head's own coat drawn over the eye
    // above the line, so nothing stands out of the outline. A light eye is rimmed dark, its
    // pupil drawn out into a slit; a dark one keeps one small shine. The blush fades.
    void fierceEyes(Vec3 at, Pal color, Pal shine, Pal head) {
        const float f = f_.fierce, eye = eye_;
        const float a = 0.2f * eye * engine::lerp(1.0f, kFierceWide, f), b = 0.27f * eye * engine::lerp(1.0f, kFierceLow, f);
        const Vec3 n = skin_.normal(at);
        // The eye's own frame on the skin: across it toward the nose, and up, as the head has them.
        const Vec3 nose = normalize(cross(sk_.up, n)), up = cross(n, nose);
        // decal() counts its turn from level in the world: the eye turns to the head's level as
        // it narrows, and slants from there.
        Vec3 ref{0.0f, 1.0f, 0.0f};
        if (std::fabs(dot(ref, n)) > 0.9f) ref = {0.0f, 0.0f, -1.0f};
        const Vec3 x0 = normalize(cross(ref, n)), y0 = cross(n, x0);
        const float level = std::atan2(dot(nose, y0), dot(nose, x0)) * std::min(1.0f, 3.0f * f);
        const float slant = kFierceSlant * f;
        const float turn = level - slant;
        const Vec3 across = nose * std::cos(slant) - up * std::sin(slant), over = up * std::cos(slant) + nose * std::sin(slant);
        // The brow's line, in the eye's frame: how high it crosses the eye at x (toward the nose).
        const float yIn = b * (1.0f - 2.0f * kBrowIn * f), yOut = b * (1.0f - 2.0f * kBrowOut * f);
        const auto lid = [&](float x) { return engine::lerp(yOut, yIn, 0.5f + 0.5f * x / a); };
        // What shows: from the eye's lower edge up to the line.
        const float shownMid = 0.5f * (lid(0.0f) - b), shownHalf = 0.5f * (lid(0.0f) + b);
        const Vec3 middle = skin_.project(at + over * shownMid);
        // A dark socket round it, under the brow: it reads from far off.
        const float rim = kFierceRim * eye * std::min(1.0f, 2.0f * f);
        // (Each layer lies a millimeter or so over the one under it all the way to its edge:
        // closer, and the marks' flat faces cut through each other in ragged lines.)
        if (shine == Pal::Black) {
            // A light eye: the socket, and the pupil a slit.
            decal(at, a + rim, b + rim, Pal::Black, turn, 0.0018f, 0.004f);
            decal(at, a, b, color, turn, 0.0042f, 0.0028f);
            const Vec3 pupil = skin_.project(lerp(at + nose * (0.065f * eye) + sk_.up * (0.11f * eye), at, std::min(1.0f, 1.6f * f)));
            decal(pupil, engine::lerp(0.075f, 0.05f, f) * eye, engine::lerp(0.082f * eye, 0.92f * b, f), shine, level, 0.008f);
            if (f < 0.7f) {
                const float k = 1.0f - f / 0.7f;
                decal(skin_.project(at - nose * (0.07f * eye) - sk_.up * (0.1f * eye)), 0.038f * eye * k, 0.038f * eye * k, shine, 0.0f, 0.0075f);
            }
        } else {
            // A dark eye: an iris lights up in it as a ring just inside its edge, and widens
            // inward as the dark middle draws in to a slit; its shines go out meanwhile.
            decal(at, a + rim, b + rim, color, turn, 0.0025f, 0.004f);
            const float lit = engine::clamp(f / 0.75f, 0.0f, 1.0f);
            const float in = kFierceIris;  // the iris, of the eye
            decal(at, a * in, b * in, eyeGlow(), turn, 0.0058f, 0.002f);
            // (Brighter toward the slit.)
            if (lit > 0.3f) decal(at, a * in * 0.55f * (lit - 0.3f) / 0.7f, b * in * 0.8f * (lit - 0.3f) / 0.7f, Pal::Butter, turn, 0.0084f, 0.0008f);
            const float narrow = lit * lit * (3.0f - 2.0f * lit);
            const float wide = engine::lerp(1.04f * in, 0.16f, narrow), tall = engine::lerp(1.04f * in, 0.9f * in, lit);
            decal(at, a * wide, b * tall, color, turn, 0.0106f);
            if (f < 0.5f) {
                const float k = 1.0f - f / 0.5f;
                decal(skin_.project(at + nose * (0.065f * eye) + sk_.up * (0.11f * eye)), 0.075f * eye * k, 0.082f * eye * k, shine, 0.0f, 0.0116f);
                decal(skin_.project(at - nose * (0.07f * eye) - sk_.up * (0.1f * eye)), 0.038f * eye * k, 0.038f * eye * k, shine, 0.0f, 0.0116f);
            }
        }
        if (f_.blush && f < 0.85f) {
            const float k = 1.0f - f / 0.85f;
            decal(onHead(faceDir(eyeYaw_ + 0.3f, eyePitch_ - 0.42f)), 0.13f * faceR_ * k, 0.07f * faceR_ * k, Pal::Pink, 0.0f, 0.002f, 0.0f, true);
        }
        // The brow: a ridge along the line from ahead of the eye (low) to behind it (high),
        // its lower edge on the line, thick over the corner toward the muzzle and thinning back.
        const float grown = std::pow(f, 0.6f);
        const float r0 = 0.3f * eye * grown, r1 = 0.15f * eye * grown;
        if (r0 > 0.002f && !muzzle_) {
            // Painted: the lid, from the line up past the eye's top, a little wider than the eye.
            const Surface coat = coatOf(CreatureColor::Head);
            const float reach = a + rim + 0.03f * eye, top = b + rim + 0.03f * eye;
            constexpr int kAcross = 12, kUp = 4;
            std::vector<std::uint32_t> grid;
            for (int i = 0; i <= kAcross; ++i) {
                const float x = engine::lerp(reach, -reach, static_cast<float>(i) / static_cast<float>(kAcross));
                const float from = std::min(lid(x), top);
                for (int j = 0; j <= kUp; ++j) {
                    const float y = engine::lerp(from, top, static_cast<float>(j) / static_cast<float>(kUp));
                    grid.push_back(paintVertex(skin_.project(at + across * x + over * y), 0.0126f, coat, Vec2{x, y} * (1.0f / std::max(coat.tileSize, 1e-3f))));
                }
            }
            for (int i = 0; i < kAcross; ++i) {
                for (int j = 0; j < kUp; ++j) {
                    const auto v = [&](int ii, int jj) { return grid[static_cast<std::size_t>(ii * (kUp + 1) + jj)]; };
                    paintFace(v(i, j), v(i + 1, j), v(i + 1, j + 1), n), paintFace(v(i, j), v(i + 1, j + 1), v(i, j + 1), n);
                }
            }
        }
        if (r0 > 0.002f) {
            const float xIn = 1.5f * a, xOut = -1.75f * a;
            if (muzzle_) {
                constexpr int kKeys = 5;
                std::vector<engine::SweepRing> keys;
                const auto ringAt = [&](float x, float r) {
                    const Vec3 on = skin_.project(at + across * x + over * (lid(x) + r));
                    const Vec3 out = skin_.normal(on);
                    engine::SweepRing ring;
                    ring.center = on - out * (0.3f * r);
                    ring.right = normalize(over - out * dot(over, out));
                    ring.up = out;
                    ring.halfWidth = r, ring.top = 0.95f * r, ring.bottom = 0.5f * r;
                    ring.round = 2.4f;
                    return ring;
                };
                engine::SweepRing pole = ringAt(xIn + 0.9f * r0, 0.2f * r0);
                pole.center = pole.center - pole.up * (0.3f * r0);
                pole.halfWidth = pole.top = pole.bottom = 0.0f;
                keys.push_back(pole);
                for (int i = 0; i < kKeys; ++i) {
                    const float t = static_cast<float>(i) / static_cast<float>(kKeys - 1);
                    keys.push_back(ringAt(engine::lerp(xIn, xOut, t), engine::lerp(r0, r1, t)));
                }
                pole = ringAt(xOut - 0.9f * r1, 0.2f * r1);
                pole.center = pole.center - pole.up * (0.3f * r1);
                pole.halfWidth = pole.top = pole.bottom = 0.0f;
                keys.push_back(pole);
                const std::vector<engine::SweepRing> rings = engine::smoothSweep(keys, 2);
                const Surface skin = coatOf(CreatureColor::Head);
                MeshData ridge;
                ridge.addSweep(rings, {&skin, 1}, 10);
                add(sk_.head, ridge);
            }
            // Its ink: a dark line along the lower edge, over the eye.
            constexpr int kSteps = 10;
            const float wide = 0.065f * eye * std::min(1.0f, 2.5f * f);
            std::vector<std::uint32_t> low, high;
            for (int i = 0; i <= kSteps; ++i) {
                const float t = static_cast<float>(i) / static_cast<float>(kSteps);
                const float x = engine::lerp(xIn, xOut, t);
                const float w = wide * std::min(1.0f, 4.0f * std::min(t, 1.0f - t) + 0.15f);
                low.push_back(inkVertex(skin_.project(at + across * x + over * (lid(x) - w)), 0.0132f, Pal::Black));
                high.push_back(inkVertex(skin_.project(at + across * x + over * (lid(x) + 0.6f * w)), 0.0132f, Pal::Black));
            }
            for (int i = 0; i < kSteps; ++i) {
                const auto s = static_cast<std::size_t>(i);
                paintFace(low[s], low[s + 1], high[s + 1], n), paintFace(low[s], high[s + 1], high[s], n);
            }
        }
        out_.face = {middle, skin_.normal(middle), a, shownHalf, color, head};
    }

    // --- the mouth: lips that part, a jaw that opens ---
    // Where it goes, before there is a skin: the plane the lips part in runs along the muzzle,
    // kMouthLow of the way down its section at its root and at its tip, and its corner (the
    // jaw's hinge) lies just behind where the muzzle leaves the skull, further back the
    // fiercer the face: by 1, under the eye. The skin is cut there and what is under the cut
    // follows the jaw's bone (SkinFlap).
    void placeMouth() {
        mouth_ = mouthOf(sk_, f_);
        if (mouth_ <= 0.0f) return;
        const SkinChain& c = chains_[0];
        const SkinJoint& root = c.joints[c.joints.size() - 2];
        const SkinJoint& tip = c.joints.back();
        const Vec3 a = root.at - sk_.up * (kMouthLow * root.h), b = tip.at - sk_.up * (kMouthLow * tip.h);
        mouthAhead_ = length(b - a) > 1e-5f ? normalize(b - a) : sk_.forward;
        mouthUp_ = normalize(cross(kRight, mouthAhead_));
        mouthIn_ = a;
        const float back = engine::lerp(0.95f, 0.3f, f_.fierce) * r_;
        hinge_ = a + mouthAhead_ * ((back - dot(a - sk_.skull, sk_.forward)) / std::max(dot(mouthAhead_, sk_.forward), 0.3f));
        jaw_ = out_.rig.addBone("jaw", sk_.head, hinge_ - out_.rig.restPivot(sk_.head));
        mirror_.resize(out_.rig.size());
        mirror_[static_cast<std::size_t>(jaw_)] = jaw_;
        flap_.chain = 0, flap_.bone = jaw_, flap_.base = sk_.head;
        flap_.hinge = hinge_, flap_.up = mouthUp_, flap_.forward = mouthAhead_;
        flap_.ease = 0.3f * std::max(dot(b - hinge_, mouthAhead_) + std::min(tip.w, tip.h), 0.02f);
        flap_.from = sk_.napeAt + 0.3f, flap_.fade = 0.6f;
    }
    // A vertex of the mouth's own pieces: on the head, or on the jaw with the skin's own share there.
    std::uint32_t mouthVertex(Vec3 p, Vec3 normal, Pal c, bool lower) {
        const engine::Rgb8 rgb = color(c);
        engine::SkinnedVertex v;
        v.position = p;
        v.normal = normalize(normal);
        v.uv = {0.0f, 0.0f};
        v.layer = -1.0f;
        v.color = {rgb.r, rgb.g, rgb.b, 255};
        v.bone = v.bone2 = static_cast<std::uint8_t>(sk_.head);
        if (lower) {
            v.bone2 = static_cast<std::uint8_t>(jaw_);
            v.weight = static_cast<std::uint8_t>(std::lround(flap_.weight(p, 1e9f) * 255.0f));
        }
        v.flags = kDetail;
        out_.mesh.vertices.push_back(v);
        return static_cast<std::uint32_t>(out_.mesh.vertices.size() - 1);
    }
    void mouthFace(std::uint32_t i, std::uint32_t j, std::uint32_t k, Vec3 facing) {
        const Vec3 p = out_.mesh.vertices[i].position, q = out_.mesh.vertices[j].position, r = out_.mesh.vertices[k].position;
        if (dot(cross(q - p, r - p), facing) < 0.0f) std::swap(j, k);
        out_.mesh.indices.insert(out_.mesh.indices.end(), {i, j, k});
    }
    // A face of something painted on the skin (inkVertex, paintVertex), wound to face
    // `facing`. Where the skin under it folds away (up under a cap's rim, round a crease) its
    // corners' normals face the other way and the mark stops, as a decal's does.
    void paintFace(std::uint32_t i, std::uint32_t j, std::uint32_t k, Vec3 facing) {
        const engine::SkinnedVertex& p = out_.mesh.vertices[i];
        const engine::SkinnedVertex& q = out_.mesh.vertices[j];
        const engine::SkinnedVertex& r = out_.mesh.vertices[k];
        Vec3 face = cross(q.position - p.position, r.position - p.position);
        if (dot(face, facing) < 0.0f) std::swap(j, k), face = face * -1.0f;
        if (dot(face, p.normal + q.normal + r.normal) < 0.0f) return;
        out_.mesh.indices.insert(out_.mesh.indices.end(), {i, j, k});
    }
    // The bone something on the muzzle's underside follows: the jaw where the skin there is the jaw's.
    int jawOr(Vec3 p) const { return jaw_ >= 0 && lips_.size() > 1 && flap_.under(p) && flap_.weight(p, 1e9f) > 0.5f ? jaw_ : sk_.head; }
    // The lip line's point `t` of the way from the mouth's corner (0) to its front (1), on the right.
    struct Lip {
        Vec3 at, normal;
        float t = 0.0f;
    };
    Lip lipAt(float t) const {
        if (lips_.size() < 2) return {};
        const float s = std::clamp(t, 0.0f, 1.0f) * static_cast<float>(lips_.size() - 1);
        const auto i = std::min(static_cast<std::size_t>(s), lips_.size() - 2);
        const float k = s - static_cast<float>(i);
        return {lerp(lips_[i].at, lips_[i + 1].at, k), normalize(lerp(lips_[i].normal, lips_[i + 1].normal, k)), t};
    }
    // The mouth itself, once there is a skin: the lip line where the cut meets it (a dark
    // line along both lips, the jaw line, wider the more mouth there is and thinning to
    // nothing at the corner), the dark inside (a roof on the head and a floor on the jaw,
    // which lie on each other until the jaw opens), a tongue, and the teeth: a row along
    // each lip, each growing from nothing as the Teeth gene passes it: the ones a third of the
    // way back first, where a few show along the side of the muzzle (at its very front they
    // would hide beside a fang), then on toward the front and the corner.
    void mouth() {
        if (jaw_ < 0 || skin_.value(mouthIn_) >= 0.0f) return;
        const Vec3 front = skin_.surface(mouthIn_, mouthAhead_);
        const float reach = dot(front - hinge_, mouthAhead_);
        if (reach < 3.0f * skin_.cell()) return;
        const int count = std::clamp(static_cast<int>(std::ceil(reach / (0.6f * skin_.cell()))), 10, 44);
        lips_.clear();
        for (int i = 0; i <= count; ++i) {
            // (Closer together toward the front, where the line turns in to the middle.)
            const float t = 1.0f - std::pow(1.0f - static_cast<float>(i) / static_cast<float>(count), 1.5f);
            const Vec3 middle = hinge_ + mouthAhead_ * (reach * t);
            Lip lip;
            lip.t = t;
            lip.at = i == count ? front : skin_.surface(middle, kRight);
            lip.normal = skin_.normal(lip.at);
            if (i == count) lip.at.x = 0.0f, lip.normal = mouthAhead_;
            lips_.push_back(lip);
        }
        const float lift = 0.0028f;
        const float wide = r_ * (0.012f + 0.04f * mouth_) * std::min(1.0f, 8.0f * mouth_);
        const Mark from = mark();
        std::vector<std::uint32_t> upperLip, lowerLip, roofEdge, floorEdge, roofMid, floorMid;
        for (const Lip& lip : lips_) {
            const float w = wide * std::min(1.0f, lip.t / 0.14f);
            const Vec3 on = lip.at + lip.normal * lift;
            const Vec3 above = skin_.project(lip.at + mouthUp_ * w), below = skin_.project(lip.at - mouthUp_ * w);
            upperLip.push_back(mouthVertex(on, lip.normal, Pal::Black, false));
            mouthVertex(above + skin_.normal(above) * lift, lip.normal, Pal::Black, false);
            lowerLip.push_back(mouthVertex(on, lip.normal, Pal::Black, true));
            mouthVertex(below + skin_.normal(below) * lift, lip.normal, Pal::Black, true);
            const Vec3 middle = hinge_ + mouthAhead_ * (reach * lip.t);
            roofEdge.push_back(mouthVertex(on, mouthUp_ * -1.0f, Pal::Black, false));
            roofMid.push_back(mouthVertex(middle, mouthUp_ * -1.0f, Pal::Black, false));
            floorEdge.push_back(mouthVertex(on, mouthUp_, Pal::Black, true));
            floorMid.push_back(mouthVertex(middle, mouthUp_, Pal::Black, true));
        }
        for (std::size_t i = 0; i + 1 < lips_.size(); ++i) {
            const Vec3 out = lips_[i].normal + lips_[i + 1].normal;
            mouthFace(upperLip[i], upperLip[i] + 1, upperLip[i + 1] + 1, out), mouthFace(upperLip[i], upperLip[i + 1] + 1, upperLip[i + 1], out);
            mouthFace(lowerLip[i], lowerLip[i] + 1, lowerLip[i + 1] + 1, out), mouthFace(lowerLip[i], lowerLip[i + 1] + 1, lowerLip[i + 1], out);
            mouthFace(roofMid[i], roofEdge[i], roofEdge[i + 1], mouthUp_ * -1.0f), mouthFace(roofMid[i], roofEdge[i + 1], roofMid[i + 1], mouthUp_ * -1.0f);
            mouthFace(floorMid[i], floorEdge[i], floorEdge[i + 1], mouthUp_), mouthFace(floorMid[i], floorEdge[i + 1], floorMid[i + 1], mouthUp_);
        }
        // The teeth: the upper row hangs outside the lower lip, the lower row stands just
        // inside the upper one, between its teeth. They go by the skull's size; along a long
        // muzzle (a drake's: twice its skull) the upper row is a little longer, so it shows.
        if (f_.teeth > 0.0f) {
            constexpr int kTeeth = 8;
            constexpr float kSize[kTeeth] = {0.62f, 1.0f, 0.66f, 0.84f, 0.6f, 0.74f, 0.52f, 0.6f};  // jagged, not a comb
            constexpr int kTurn[kTeeth] = {5, 3, 1, 0, 2, 4, 6, 7};  // when each comes, counted from the front
            const Surface ivory = skinOf(CreatureColor::Horns);
            const float tall = 0.3f * r_, gap = 0.74f / static_cast<float>(kTeeth);
            const float hang = engine::clamp(0.62f * reach / std::max(r_, 1e-4f), 1.0f, 1.22f);
            for (int k = 0; k < kTeeth; ++k) {
                const float grown = engine::clamp(f_.teeth * static_cast<float>(kTeeth) - static_cast<float>(kTurn[k]), 0.0f, 1.0f);
                if (grown < 0.04f) continue;
                const float len = tall * kSize[k] * grown, thick = 0.3f * len + 0.12f * tall * kSize[k] * std::sqrt(grown);
                const std::uint8_t ink = hang * thick >= kInkedFang ? std::uint8_t{0} : kDetail;
                const Lip upper = lipAt(0.95f - gap * static_cast<float>(k));
                taper(sk_.head, upper.at - upper.normal * (0.35f * thick) + mouthUp_ * (0.3f * thick), mouthUp_ * -1.0f + upper.normal * 0.12f, hang * len,
                      hang * thick, 0.0f, ivory, upper.normal, 0.8f, ink);
                const Lip lower = lipAt(0.95f - gap * (static_cast<float>(k) + 0.5f));
                if (lower.t < 0.36f) continue;  // (further back the skin there isn't all the jaw's)
                taper(jaw_, lower.at - lower.normal * (1.5f * thick) - mouthUp_ * (0.3f * thick), mouthUp_ - lower.normal * 0.1f, 0.8f * len, 0.85f * thick, 0.0f,
                      ivory, lower.normal, 0.8f, kDetail);
            }
        }
        mirrorFrom(from);
        // The tongue, on the jaw.
        const Lip half = lipAt(0.62f);
        const Vec3 on = hinge_ + mouthAhead_ * (0.62f * reach);
        const float thin = std::min(0.05f * r_, 0.25f * half.at.x);
        ellipsoid(jaw_, frame(on - mouthUp_ * (0.4f * thin), kRight, mouthUp_, mouthAhead_ * -1.0f), {0.55f * half.at.x, thin, 0.3f * reach}, flat(Pal::Rose), kDetail);
    }

    void nose() {
        const PartForm& f = part(CreaturePartKind::Nose);
        const auto style = static_cast<NoseStyle>(f.style);
        const float n = r_ * f.size;
        const SkinJoint& tip = chains_[0].joints.back();
        switch (style) {
            case NoseStyle::Beak: {
                const Vec3 base = muzzle_ ? sk_.nose - sk_.forward * (0.4f * tip.h) : sk_.skull + sk_.forward * (0.7f * r_) - sk_.up * (0.14f * r_);
                const float wide = muzzle_ ? 0.9f * tip.w : 0.3f * r_;
                taper(sk_.head, base, sk_.forward - sk_.up * 0.22f, 0.85f * n, wide, 0.0f, skinOf(CreatureColor::Snout), sk_.up, 0.8f);
                break;
            }
            case NoseStyle::Bill: {
                const Vec3 base = muzzle_ ? sk_.nose : sk_.skull + sk_.forward * (0.78f * r_) - sk_.up * (0.2f * r_);
                headBall(base + sk_.forward * (0.42f * n), {0.4f * r_, 0.13f * r_, 0.62f * n}, skinOf(CreatureColor::Snout));
                break;
            }
            case NoseStyle::Pig: {
                // A disc on the end of the muzzle, or flat on a face that has none.
                const float w = muzzle_ ? tip.w : 0.3f * r_, h = muzzle_ ? tip.h : 0.26f * r_;
                const Vec3 disc = muzzle_ ? sk_.nose + sk_.forward * (0.72f * std::min(w, h)) : onHead({0.0f, -0.2f, -1.0f}) + sk_.forward * (0.1f * h);
                headBall(disc, {0.86f * w * f.size, 0.8f * h * f.size, 0.3f * h}, skinOf(CreatureColor::Snout));
                const Mark from = mark();
                headBall(disc + kRight * (0.34f * w * f.size) + sk_.forward * (0.24f * h), Vec3{0.14f * w, 0.2f * h, 0.1f * h} * f.size, flat(Pal::Black),
                         kDetail);
                mirrorFrom(from);
                break;
            }
            case NoseStyle::Nostrils: {
                // A reptile's: two small dark slits up on the end of the muzzle (a flat face: under the eyes).
                const float k = muzzle_ ? std::min(0.07f * n, 0.3f * tip.w) : 0.05f * n;
                const Mark from = mark();
                const Vec3 at = muzzle_ ? skin_.surface(sk_.nose - sk_.forward * (0.2f * tip.w), sk_.forward * 0.55f + sk_.up + kRight * 0.6f)
                                        : onHead({0.14f, -0.2f, -1.0f});
                decal(at, 0.55f * k, k, Pal::Black, 0.5f, 0.002f);
                mirrorFrom(from);
                break;
            }
            default: {
                if (!muzzle_) break;  // a button nose wants a muzzle to sit on
                const Vec3 at = skin_.surface(sk_.nose, sk_.forward + sk_.up * 0.55f);
                const float k = std::min(0.16f * n, 0.62f * tip.w);
                headBall(at, {k, 0.68f * k, 0.6f * k}, flat(Pal::Black), kDetail);
                break;
            }
        }
    }

    // --- hard parts, seated in the skin ---
    void horns() {
        const PartForm& f = part(CreaturePartKind::Horns);
        if (!f) return;
        const float hr = r_ * f.size;
        const Surface horn = skinOf(CreatureColor::Horns);
        const auto style = static_cast<HornStyle>(f.style);
        const int head = sk_.head;
        // A point of the head's skin, sunk in a little so the horn's root is buried.
        const auto seat = [&](Vec3 d) { return onHead(d) - normalize(headDir(d)) * (0.12f * hr); };
        if (style == HornStyle::Single) {  // one horn, in the middle
            taper(head, seat({0.0f, 0.86f, -0.4f}), headDir({0.0f, 1.0f, -0.42f}), 1.05f * hr, 0.15f * hr, 0.0f, horn, sk_.forward);
            return;
        }
        const Mark from = mark();
        switch (style) {
            case HornStyle::Nubs:
                taper(head, seat({0.38f, 0.72f, 0.05f}), headDir({0.45f, 1.0f, 0.1f}), 0.5f * hr, 0.17f * hr, 0.0f, horn, sk_.forward);
                break;
            case HornStyle::Curled: {
                // A spiral of overlapping balls beside the head: up, back, down and forward.
                const int n = 14;
                const float r0 = 0.42f * hr;
                const Vec3 center = sk_.skull + headDir({0.0f, 0.3f, 0.1f}) * r_;
                for (int i = 0; i < n; ++i) {
                    const float t = static_cast<float>(i) / static_cast<float>(n - 1);
                    const float a = t * 1.7f * engine::kPi;
                    const float r = r0 * (1.0f - 0.42f * t);
                    const Vec3 p = center + kRight * ((0.7f + 0.22f * t) * sk_.skullWidth) + sk_.up * (r * std::cos(a)) - sk_.forward * (r * std::sin(a));
                    const float br = (0.19f - 0.09f * t) * hr;
                    ball(head, p, {br, br, br}, horn);
                }
                break;
            }
            case HornStyle::Antlers: {
                const Vec3 base = seat({0.3f, 0.78f, 0.08f});
                const Vec3 beam = normalize(headDir({0.85f, 1.0f, 0.3f}));
                const float len = 1.6f * hr;
                taper(head, base, beam, len, 0.13f * hr, 0.08f * hr, horn, sk_.forward);
                const Vec3 tines[] = {{0.1f, 0.7f, -0.7f}, {0.2f, 0.9f, -0.4f}, {0.6f, 0.8f, 0.2f}};
                const float at[] = {0.3f, 0.65f, 0.97f};
                for (int i = 0; i < 3; ++i) {
                    taper(head, base + beam * (len * at[i]), headDir(tines[i]), (i == 2 ? 0.5f : 0.58f) * hr, 0.09f * hr, 0.0f, horn, sk_.forward);
                }
                break;
            }
            case HornStyle::Swept: {
                const Vec3 base = seat({0.3f, 0.72f, 0.0f});
                const Vec3 d1 = normalize(headDir({0.2f, 1.0f, 0.5f}));
                const float l1 = 0.58f * hr;
                taper(head, base, d1, l1, 0.14f * hr, 0.095f * hr, horn, sk_.forward);
                taper(head, base + d1 * (l1 * 0.92f), headDir({0.3f, 0.45f, 1.0f}), 0.55f * hr, 0.1f * hr, 0.0f, horn, sk_.forward);
                break;
            }
            default: break;
        }
        mirrorFrom(from);
    }

    // A crown: more pairs of horns behind the first (the Crown gene), fanned back and down
    // round the skull to the cheek, each shorter than the one before it and each growing from
    // a nub as the gene passes it.
    void crown() {
        const PartForm& f = part(CreaturePartKind::Horns);
        if (f_.crown <= 0.0f || capWide_ > 0.0f) return;
        const float hr = r_ * (f ? f.size : 0.8f);  // (one without horns of its own grows them plain-sized)
        const Surface horn = skinOf(CreatureColor::Horns);
        struct Place {
            Vec3 seat, dir;
            float length;
        };
        const Place kPlaces[] = {{{0.62f, 0.5f, 0.45f}, {0.5f, 0.42f, 1.0f}, 0.82f},
                                     {{0.84f, 0.08f, 0.52f}, {0.8f, 0.02f, 1.0f}, 0.64f},
                                     {{0.8f, -0.36f, 0.4f}, {0.85f, -0.4f, 0.85f}, 0.46f}};
        const Mark from = mark();
        for (std::size_t i = 0; i < std::size(kPlaces); ++i) {
            const float grown = engine::clamp(f_.crown * static_cast<float>(std::size(kPlaces)) - static_cast<float>(i), 0.0f, 1.0f);
            if (grown < 0.04f) continue;
            const float thick = 0.13f * hr * std::pow(grown, 0.6f);
            const Vec3 seat = onHead(kPlaces[i].seat) - normalize(headDir(kPlaces[i].seat)) * (0.6f * thick);
            taper(sk_.head, seat, headDir(kPlaces[i].dir), kPlaces[i].length * hr * grown + 0.6f * thick, thick, 0.0f, horn, sk_.forward);
        }
        mirrorFrom(from);
    }

    // Tusks curve up from the sides of the mouth; fangs hang from it. Small ones are drawn
    // without the ink line, which would swallow them; a big mouth's fangs (a drake's) are
    // thick enough to wear it, so they show in its outline from far off.
    void tusks() {
        const PartForm& f = part(CreaturePartKind::Tusks);
        if (!f) return;
        const float hr = r_ * f.size;
        const Surface ivory = skinOf(CreatureColor::Horns);
        const bool fangs = static_cast<TuskStyle>(f.style) == TuskStyle::Fangs;
        const Mark from = mark();
        if (muzzle_) {
            const SkinJoint& root = chains_[0].joints[chains_[0].joints.size() - 2];
            const Vec3 along = lerp(root.at, sk_.nose, fangs ? 0.8f : 0.55f);
            if (fangs && lips_.size() > 1) {
                // With lips that part, they hang from the upper one (where they hung under the muzzle).
                const float thick = 0.07f * hr;
                const float t = dot(along - hinge_, mouthAhead_) / std::max(dot(lips_.back().at - hinge_, mouthAhead_), 1e-4f);
                const Lip lip = lipAt(std::clamp(t, 0.3f, 0.92f));
                taper(sk_.head, lip.at - lip.normal * (0.35f * thick) + mouthUp_ * (0.5f * thick), headDir({0.05f, -1.0f, -0.1f}) + lip.normal * 0.1f,
                      0.26f * hr, thick, 0.0f, ivory, sk_.forward, 1.0f, thick >= kInkedFang ? std::uint8_t{0} : kDetail);
            } else if (fangs) {
                const Vec3 at = skin_.surface(along, headDir({0.5f, -1.0f, 0.0f}));
                const float thick = 0.07f * hr;
                taper(sk_.head, at + sk_.up * (0.06f * hr), headDir({0.05f, -1.0f, -0.1f}), 0.26f * hr, thick, 0.0f, ivory, sk_.forward, 1.0f,
                      thick >= kInkedFang ? std::uint8_t{0} : kDetail);
            } else {
                const Vec3 at = skin_.surface(along, headDir({1.0f, -0.3f, 0.0f}));
                taper(sk_.head, at - kRight * (0.06f * hr), headDir({0.45f, 1.0f, -0.35f}), 0.36f * hr, 0.075f * hr, 0.0f, ivory, sk_.forward, 1.0f, kDetail);
            }
        } else {
            const Vec3 at = onHead({0.3f, -0.42f, -1.0f});
            taper(sk_.head, at, fangs ? headDir({0.05f, -1.0f, -0.25f}) : headDir({0.4f, 1.0f, -0.6f}), 0.28f * hr, 0.07f * hr, 0.0f, ivory, sk_.forward,
                  1.0f, kDetail);
        }
        mirrorFrom(from);
    }

    void beard() {
        const PartForm& f = part(CreaturePartKind::Beard);
        if (!f) return;
        const float u = r_ * f.size;
        Vec3 chin = onHead({0.0f, -1.0f, -0.55f});
        if (muzzle_) {
            const SkinJoint& root = chains_[0].joints[chains_[0].joints.size() - 2];
            chin = skin_.surface(lerp(root.at, sk_.nose, 0.45f), sk_.up * -1.0f);
        }
        // A head that rests on the ground (a blob's) wears it higher up its front, and no
        // beard hangs lower than the ground.
        for (const float under : {-0.6f, -0.3f}) {
            if (chin.y > 0.5f * u) break;
            chin = onHead({0.0f, under, -0.9f});
        }
        const float hang = std::min(0.27f * u, 0.6f * std::max(chin.y - 0.01f, 0.0f));
        if (hang < 0.02f * u) return;
        if (const int bone = jawOr(chin); bone != sk_.head) {  // (a chin that opens takes its beard with it)
            ellipsoid(bone, frame(chin - sk_.up * (0.6f * hang), kRight, sk_.up, sk_.forward * -1.0f), {0.14f * u, hang, 0.12f * u}, coatOf(CreatureColor::Mane));
            return;
        }
        headBall(chin - sk_.up * (0.6f * hang), {0.14f * u, hang, 0.12f * u}, coatOf(CreatureColor::Mane));
    }

    // Spikes on the cheeks and the chin (the ChinSpikes gene): a pair at the jaw's corner
    // first, then one lower on the cheek, then one under the chin, each growing from nothing
    // as the gene passes it, raked back, out and down. The chin's follows the jaw. On a head
    // that sits close on its shoulders (a wolf's, a boar's: its skull less than about two of
    // its own radii from them) they sit further forward on the cheek and point out and down
    // rather than back, so they are the face's and not a collar round the neck.
    void chinSpikes() {
        if (f_.chinSpikes <= 0.0f) return;
        const Surface horn = skinOf(CreatureColor::Horns);
        constexpr int kSpikes = 3;
        const std::size_t shoulders = static_cast<std::size_t>(std::clamp(out_.shape.neckFrom, 0, out_.shape.spineBones));
        const float neck = length(sk_.skull - out_.shape.joints[shoulders]) / std::max(r_, 1e-4f);
        const float room = engine::clamp((neck - 1.6f) / 1.0f, 0.0f, 1.0f);  // 0: no neck to speak of .. 1: a neck
        const Vec3 kClose[kSpikes] = {{0.86f, -0.44f, -0.14f}, {0.66f, -0.8f, -0.3f}, {0.3f, -1.0f, -0.6f}};
        const Vec3 kCloseDirs[kSpikes] = {{1.0f, -0.5f, 0.3f}, {0.7f, -1.0f, 0.2f}, {0.3f, -1.0f, 0.3f}};
        const Vec3 kNecked[kSpikes] = {{0.82f, -0.52f, 0.12f}, {0.62f, -0.82f, -0.12f}, {0.3f, -1.0f, -0.6f}};
        const Vec3 kNeckedDirs[kSpikes] = {{0.75f, -0.42f, 1.0f}, {0.55f, -0.85f, 0.8f}, {0.3f, -1.0f, 0.55f}};
        Vec3 kSeats[kSpikes], kDirs[kSpikes];
        for (int i = 0; i < kSpikes; ++i) kSeats[i] = lerp(kClose[i], kNecked[i], room), kDirs[i] = lerp(kCloseDirs[i], kNeckedDirs[i], room);
        const float kLengths[kSpikes] = {0.5f, 0.4f, 0.3f};
        const Mark from = mark();
        for (int i = 0; i < kSpikes; ++i) {
            const float grown = engine::clamp(f_.chinSpikes * static_cast<float>(kSpikes) - static_cast<float>(i), 0.0f, 1.0f);
            if (grown < 0.04f) continue;
            Vec3 at = onHead(kSeats[i]);
            Vec3 out = normalize(headDir(kSeats[i]));
            if (i == kSpikes - 1 && muzzle_) {  // under the muzzle, two thirds of the way along it
                const SkinJoint& root = chains_[0].joints[chains_[0].joints.size() - 2];
                out = normalize(headDir({0.5f, -1.0f, 0.0f}));
                at = skin_.surface(lerp(root.at, sk_.nose, 0.62f), out);
            }
            float len = kLengths[i] * r_ * grown;
            const float thick = 0.1f * r_ * std::pow(grown, 0.6f);
            // (None digs into the ground: a head that rests on it, a blob's, wears them shorter.)
            const Vec3 along = normalize(headDir(kDirs[i]));
            if (along.y < -0.05f) len = std::min(len, std::max(at.y - 0.01f - 0.5f * thick, 0.0f) / -along.y);
            if (len < 0.5f * thick) continue;
            taper(jawOr(at), at - out * (0.6f * thick), headDir(kDirs[i]), len + 0.6f * thick, thick, 0.0f, horn, sk_.forward, 1.0f,
                  thick >= 0.6f * kInkedFang ? std::uint8_t{0} : kDetail);
        }
        mirrorFrom(from);
    }

    // Claws (the Claws gene): three on every foot and hand, growing from nothing out of the
    // paw's front, spread a little and curving down toward the ground (a hand's: on from
    // the fingers, curling forward).
    void claws() {
        if (f_.claws <= 0.0f) return;
        const Surface horn = skinOf(CreatureColor::Horns);
        const float g = f_.claws;
        const Mark from = mark();
        for (const SkeletonLimb& l : sk_.limbs) {
            if (l.kind == LimbKind::Wing || l.footLength <= 0.0f || l.segments < 1) continue;
            const bool leg = l.kind == LimbKind::Leg;
            const Vec3 last = l.joint[static_cast<std::size_t>(l.segments)];
            const float round = l.footLength / (leg ? 1.5f : 0.7f);
            const int bone = l.right[static_cast<std::size_t>(l.segments - 1)];
            const Vec3 ahead = leg ? Vec3{0.0f, 0.0f, -1.0f} : normalize(last - l.joint[static_cast<std::size_t>(l.segments - 1)]);
            const Vec3 curl = leg ? Vec3{0.0f, -1.0f, 0.0f} : Vec3{0.0f, 0.0f, -1.0f};
            const Vec3 toe = leg ? Vec3{last.x, 0.75f * round, last.z - l.footLength} : last + ahead * l.footLength;
            const float len = 1.15f * round * std::pow(g, 0.8f), thick = 0.26f * round * std::pow(g, 0.5f);
            if (len < 0.003f) continue;
            for (int i = -1; i <= 1; ++i) {
                const float x = 0.62f * static_cast<float>(i);
                const Vec3 out = normalize(ahead + kRight * (0.45f * x) - curl * 0.12f);
                const Vec3 base = skin_.surface(toe + kRight * (x * round), out);
                const Vec3 dir = normalize(ahead + kRight * (0.3f * x) + curl * 0.5f);
                // (The middle one is the longest; none reaches under the ground.)
                float reach = len * (i == 0 ? 1.0f : 0.85f);
                if (leg && dir.y < -1e-3f) reach = std::min(reach, std::max(base.y - 0.004f, 0.0f) / -dir.y);
                taper(bone, base - dir * (0.45f * thick), dir, reach + 0.45f * thick, thick, 0.0f, horn, curl * -1.0f, 0.85f,
                      thick >= 0.6f * kInkedFang ? std::uint8_t{0} : kDetail);
            }
        }
        mirrorFrom(from);
    }

    // A row of spines down the back of the head and the neck.
    void spines() {
        const PartForm& f = part(CreaturePartKind::Crest);
        if (!f || static_cast<CrestStyle>(f.style) != CrestStyle::Spines) return;
        const Surface s = skinOf(CreatureColor::Crest);
        const float from = sk_.skullAt + 0.1f, to = std::max(torsoEnd() - 0.6f, 0.0f);
        const int count = 5;
        for (int i = 0; i < count; ++i) {
            const float t = static_cast<float>(i) / static_cast<float>(count - 1);
            const Along a = along(engine::lerp(from, to, t));
            const Vec3 at = skin_.surface(a.at, a.up);
            const float k = (1.0f - 0.2f * std::fabs(static_cast<float>(i) - 1.5f)) * f.size * std::min(a.h, 1.4f * r_);
            taper(a.bone, at - a.up * (0.1f * k), a.up - a.axis * 0.5f, 0.62f * k, 0.2f * k, 0.0f, s, kRight, 0.55f);
        }
    }

    // The spines run on (the SpineRun gene): a row down the middle of the back from behind
    // the head (or where a crest of spines ends) over the shoulders, where they stand tallest,
    // to the rump and out along the tail, smaller as the tail thins. The run grows backward:
    // each spine rises from nothing as the gene reaches it.
    void spineRun() {
        if (f_.spineRun <= 0.0f || capWide_ > 0.0f) return;
        const PartForm& crest = part(CreaturePartKind::Crest);
        const bool crested = crest && static_cast<CrestStyle>(crest.style) == CrestStyle::Spines;
        const Surface s = skinOf(crest ? CreatureColor::Crest : CreatureColor::Horns);
        // The way: back along the spine from the neck, then out along the tail. Sampled.
        struct Stop {
            Vec3 at, up, back;
            float h, d;  // the section's half height there, meters along the way
            int bone;
            float shoulder;  // 1 over the shoulders
        };
        std::vector<Stop> way;
        const float from = crested ? std::max(torsoEnd() - 0.6f, 0.0f) - 0.25f : sk_.skullAt - 0.55f;
        const float shoulders = torsoEnd();
        float d = 0.0f;
        Vec3 last{};
        const auto put = [&](const Along& a, Vec3 up, Vec3 back, float shoulder) {
            const Vec3 on = skin_.surface(a.at, up);
            if (!way.empty()) d += length(on - last);
            last = on;
            way.push_back({on, up, back, a.h, d, a.bone, shoulder});
        };
        constexpr int kPer = 6;  // samples a joint
        for (int i = static_cast<int>(std::max(from, 0.0f) * kPer); i >= 0; --i) {
            const float u = static_cast<float>(i) / kPer;
            const Along a = along(u);
            put(a, a.up, a.axis * -1.0f, std::max(0.0f, 1.0f - std::fabs(u - shoulders) / 0.9f));
        }
        if (sk_.tailChain >= 0) {
            const SkinChain& tail = sk_.chains[static_cast<std::size_t>(sk_.tailChain)];
            const int n = (static_cast<int>(tail.joints.size()) - 1) * kPer;
            for (int i = 2; i <= n - 2; ++i) {
                const Along a = alongChain(tail, static_cast<float>(i) / kPer);
                put(a, a.up * -1.0f, a.axis, 0.0f);
            }
        }
        if (way.size() < 2 || d <= 1e-4f) return;
        const float step = std::max(0.62f * r_, 0.03f);
        std::size_t k = 0;
        for (float x = 0.5f * step; x < d; x += step) {
            while (k + 2 < way.size() && way[k + 1].d < x) ++k;
            const Stop& a = way[k];
            const Stop& b = way[k + 1];
            const float t = engine::clamp((x - a.d) / std::max(b.d - a.d, 1e-5f), 0.0f, 1.0f);
            const float grown = engine::clamp(f_.spineRun * 2.4f - 1.4f * x / d, 0.0f, 1.0f);
            if (grown < 0.05f) continue;
            const float tall = engine::lerp(a.shoulder, b.shoulder, t);
            const float size = (0.72f + 0.75f * tall) * std::min(engine::lerp(a.h, b.h, t) + 0.25f * r_, 1.4f * r_) * grown;
            const Vec3 up = normalize(lerp(a.up, b.up, t)), back = normalize(lerp(a.back, b.back, t));
            const Vec3 at = lerp(a.at, b.at, t);
            taper(t < 0.5f ? a.bone : b.bone, at - up * (0.14f * size), up + back * 0.55f, 0.66f * size, 0.2f * size, 0.0f, s, kRight, 0.55f,
                  0.2f * size >= 0.6f * kInkedFang ? std::uint8_t{0} : kDetail);
        }
    }

    // Belly plates (the Plates gene): scutes across the underside, each a smooth band lying
    // on the skin from flank to flank with its rear edge standing proud of the next one's
    // front, like shingles, from the throat down the chest and the belly and on under the
    // root of the tail. They follow the skin's own bones, so the belly still bends. They grow
    // from the chest outward: each plate widens and thickens from nothing as the gene reaches it.
    void plates() {
        if (f_.plates <= 0.0f || capWide_ > 0.0f) return;
        const Surface s = flat(pal(CreatureColor::Belly));
        const float chest = torsoEnd();
        const float throat = std::max(sk_.napeAt - 0.15f, chest);
        const Along mid = along(0.5f * chest);
        const float step = std::max(0.36f * std::min(mid.w, mid.h), 0.025f);
        struct Stop {
            Along a;
            Vec3 down, ahead;
            float d, far;  // meters along the way, and how far from the chest it is (0..1)
        };
        std::vector<Stop> way;
        float d = 0.0f;
        Vec3 last{};
        const auto put = [&](const Along& a, Vec3 down, Vec3 ahead, float off) {
            const Vec3 on = skin_.surface(a.at, down);
            if (!way.empty()) d += length(on - last);
            last = on;
            way.push_back({a, down, ahead, d, off});
        };
        constexpr int kPer = 6;
        if (sk_.tailChain >= 0) {  // under the first third of the tail, tip end first
            const SkinChain& tail = sk_.chains[static_cast<std::size_t>(sk_.tailChain)];
            const int n = static_cast<int>(0.34f * static_cast<float>(tail.joints.size() - 1) * kPer);
            for (int i = n; i >= 2; --i) {
                const Along a = alongChain(tail, static_cast<float>(i) / kPer);
                put(a, a.up, a.axis * -1.0f, 1.0f);
            }
        }
        for (int i = 1; i <= static_cast<int>(throat * kPer); ++i) {
            const float u = static_cast<float>(i) / kPer;
            const Along a = along(u);
            put(a, a.up * -1.0f, a.axis, engine::clamp(std::fabs(u - 0.85f * chest) / std::max(chest, 1.0f), 0.0f, 1.0f));
        }
        if (way.size() < 2 || d <= 1e-4f) return;
        std::size_t k = 0;
        for (float x = 0.5f * step; x < d; x += step) {
            while (k + 2 < way.size() && way[k + 1].d < x) ++k;
            const Stop& a = way[k];
            const Stop& b = way[k + 1];
            const float t = engine::clamp((x - a.d) / std::max(b.d - a.d, 1e-5f), 0.0f, 1.0f);
            const float grown = engine::clamp(f_.plates * 2.2f - 1.2f * engine::lerp(a.far, b.far, t), 0.0f, 1.0f);
            if (grown < 0.08f) continue;
            const Vec3 at = lerp(a.a.at, b.a.at, t);
            const Vec3 down = normalize(lerp(a.down, b.down, t)), ahead = normalize(lerp(a.ahead, b.ahead, t));
            const float wide = (0.3f + 0.34f * grown) * engine::lerp(a.a.w, b.a.w, t);
            const float rise = 0.2f * step * grown, half = 0.66f * step;
            const float tilt = 0.18f * grown;  // (lying flat while they are thin)
            constexpr int kKeys = 5;
            std::vector<engine::SweepRing> keys;
            const auto ringAt = [&](float across, float size) {
                const Vec3 on = skin_.surface(at + kRight * across, down);
                const Vec3 out = skin_.normal(on);
                const Vec3 flatAhead = normalize(ahead - out * dot(ahead, out));
                engine::SweepRing ring;
                ring.center = on - out * (0.4f * rise * size);
                ring.right = flatAhead * std::cos(tilt) - out * std::sin(tilt);
                ring.up = out * std::cos(tilt) + flatAhead * std::sin(tilt);
                ring.halfWidth = half * size, ring.top = rise * size, ring.bottom = 0.6f * rise * size + 0.004f;
                ring.round = 2.6f;
                return ring;
            };
            engine::SweepRing pole = ringAt(-1.04f * wide, 0.3f);
            pole.halfWidth = pole.top = pole.bottom = 0.0f;
            keys.push_back(pole);
            for (int i = 0; i < kKeys; ++i) {
                const float v = 2.0f * static_cast<float>(i) / static_cast<float>(kKeys - 1) - 1.0f;
                keys.push_back(ringAt(wide * v, 1.0f - 0.45f * v * v));
            }
            pole = ringAt(1.04f * wide, 0.3f);
            pole.halfWidth = pole.top = pole.bottom = 0.0f;
            keys.push_back(pole);
            const std::vector<engine::SweepRing> rings = engine::smoothSweep(keys, 2);
            MeshData plate;
            plate.addSweep(rings, {&s, 1}, 8);
            out_.mesh.append(plate, Mat4{}, [&](Vec3 p) {
                engine::SkinWeights w = skin_.weights(skin_.project(p));
                w.outline = 1.0f;
                return w;
            });
        }
    }

    // A part on the tail's end (the TailTip genes): a blade (a flat leaf standing on edge), a
    // club (a knob with studs) or spikes (two pairs raked out and back), growing from nothing
    // with TailTipSize.
    void tailTip() {
        if (f_.tailTip == TailTipStyle::None || f_.tailTipSize <= 0.0f || sk_.tailBones < 1 || sk_.tailJoints.size() < 2) return;
        const Surface horn = skinOf(CreatureColor::Horns);
        const float g = f_.tailTipSize;
        const std::size_t n = sk_.tailJoints.size();
        const Vec3 tip = sk_.tailJoints[n - 1];
        const Vec3 axis = normalize(tip - sk_.tailJoints[n - 2]);
        const Vec3 up = normalize(cross(axis, kRight));
        const int bone = sk_.tail[static_cast<std::size_t>(sk_.tailBones - 1)];
        // Its measure: the tail's thickness a third of the way along it, and the body's.
        const float thick = f_.skeleton.tailThick[static_cast<std::size_t>(std::min(1, sk_.tailBones))];
        const float unit = (0.55f * thick + 0.5f * r_) * std::pow(g, 0.8f);
        if (unit < 0.004f) return;
        const std::uint8_t ink = unit >= 2.0f * kInkedFang ? std::uint8_t{0} : kDetail;
        switch (f_.tailTip) {
            case TailTipStyle::Blade: {
                // A leaf: narrow where it leaves the tail, widest a third of the way, then a point.
                const float len = 2.3f * unit, wide = 0.95f * unit;
                const std::vector<Vec2> profile = {{0.0f, len},          {0.22f * wide, 0.86f * len}, {0.62f * wide, 0.6f * len}, {wide, 0.36f * len},
                                                   {0.8f * wide, 0.2f * len}, {0.34f * wide, 0.06f * len}, {0.24f * wide, -0.12f * len}, {0.0f, -0.2f * len}};
                MeshData m;
                m.addLathe(profile, horn, 12);
                add(bone, m, orient(tip - axis * (0.1f * len), axis, kRight) * engine::scaling({1.0f, 1.0f, 0.22f}), ink);
                break;
            }
            case TailTipStyle::Club: {
                const float r = 1.05f * unit;
                const Vec3 c = tip + axis * (0.45f * r);
                ellipsoid(bone, orient(c, axis, kRight), {0.9f * r, 1.15f * r, 0.9f * r}, horn, ink);
                const Mark from = mark();
                const Vec3 kStuds[] = {{0.85f, 0.35f, 0.4f}, {0.8f, -0.45f, 0.1f}, {0.45f, 0.8f, -0.1f}, {0.4f, -0.2f, 0.95f}};
                for (const Vec3& k : kStuds) {
                    const Vec3 dir = normalize(kRight * k.x + up * k.y + axis * k.z);
                    taper(bone, c + dir * (0.72f * r), dir, 0.55f * r, 0.26f * r, 0.0f, horn, axis, 1.0f, ink);
                }
                mirrorFrom(from);
                break;
            }
            case TailTipStyle::Spikes: {
                const Mark from = mark();
                for (int i = 0; i < 2; ++i) {
                    const float back = i == 0 ? 0.0f : 1.1f * unit;
                    const Vec3 base = tip - axis * (0.25f * unit + back);
                    const Vec3 dir = normalize(kRight * 1.0f + up * (i == 0 ? 0.55f : 0.75f) + axis * 0.5f);
                    taper(bone, base - dir * (0.2f * unit), dir, (i == 0 ? 2.0f : 1.6f) * unit, 0.3f * unit, 0.0f, horn, axis, 1.0f, ink);
                }
                mirrorFrom(from);
                break;
            }
            default: break;
        }
    }

    // A dragon's hand: fingers from the wrist with a membrane between them, its trailing edge
    // scalloped from tip to tip. `at` is the wrist, `toward` where the hand's bone runs (the
    // leading finger follows it; the fan hangs under that), `reach` the leading finger's
    // length and `depth` how far down the open fan hangs. It is built shut: pressed up under
    // the leading finger to 1 / kWingFan of its depth, a leaf along the flank drooping a
    // little toward its tip, and the pose opens it by scaling the wing along Y (batWingPose),
    // the hand pitching up as it does so the leading finger rises. So the same pieces are
    // the folded wing and the sail. It ends at the last finger, whose tip (as built) it
    // returns: from there in, the skin goes on to the body (wingSail).
    Vec3 batHand(int bone, Vec3 at, Vec3 toward, float reach, float depth, float thick, const Surface& membrane, const Surface& finger) {
        constexpr float kShut = 1.0f / kWingFan;
        Vec3 ahead{toward.x, 0.0f, toward.z};
        ahead = length(ahead) > 1e-4f ? normalize(ahead) : Vec3{0.0f, 0.0f, 1.0f};
        const Vec3 out = normalize(Vec3{ahead.z, 0.0f, -ahead.x});  // off the flank
        // u along the leading finger (in reaches), v down the fan (in depths), as it is open.
        const auto place = [&](Vec2 p) {
            return at + ahead * (p.x * reach) + Vec3{0.0f, -kFanDroop * p.x * reach - p.y * depth * kShut, 0.0f};
        };
        constexpr Vec2 kTips[] = {{1.0f, 0.03f}, {0.92f, 0.5f}, {0.6f, 0.84f}, {0.16f, 1.0f}};
        constexpr Vec2 kHub{0.3f, 0.3f};
        constexpr int kScallop = 5;
        // The rim, round from the wrist: out along the leading finger, tip to tip in arcs that
        // sag toward the wrist, and back up the last finger.
        std::vector<Vec2> rim;
        rim.push_back({0.0f, 0.0f});
        for (const float t : {0.34f, 0.67f}) rim.push_back({kTips[0].x * t, kTips[0].y * t - 0.012f});
        const auto arc = [&](Vec2 a, Vec2 b, float sag) {
            const Vec2 c = (a + b) * (0.5f * (1.0f - sag));  // (the wrist is the origin)
            for (int i = 0; i < kScallop; ++i) {
                const float t = static_cast<float>(i) / static_cast<float>(kScallop), s = 1.0f - t;
                rim.push_back(a * (s * s) + c * (2.0f * s * t) + b * (t * t));
            }
        };
        for (std::size_t i = 0; i + 1 < std::size(kTips); ++i) arc(kTips[i], kTips[i + 1], 0.3f);
        rim.push_back(kTips[std::size(kTips) - 1]);
        const int n = static_cast<int>(rim.size());
        const float sheet = std::max(0.3f * thick, 0.006f);
        const engine::Rgba8 rgb = membrane.color;
        const auto first = static_cast<std::uint32_t>(out_.mesh.vertices.size());
        const auto push = [&](Vec3 p, Vec3 normal, std::uint8_t ink) {
            engine::SkinnedVertex v;
            v.position = p;
            v.normal = normalize(normal);
            v.uv = {0.0f, 0.0f};
            v.layer = -1.0f;
            v.color = {rgb.r, rgb.g, rgb.b, ink};
            v.bone = v.bone2 = static_cast<std::uint8_t>(bone);
            out_.mesh.vertices.push_back(v);
        };
        // Each side: the hub, a ring just inside the rim (flat, like the hub), the rim (its
        // normals turned outward, so the edge is round and the ink follows it: only the rim
        // is inked, so a folded wing's leaves draw no lines between them).
        for (const float side : {1.0f, -1.0f}) {
            const Vec3 face = out * side, lift = out * (0.5f * sheet * side);
            push(place(kHub) + lift, face, 255);
            for (int i = 0; i < n; ++i) push(place(rim[static_cast<std::size_t>(i)] * 0.86f + kHub * 0.14f) + lift, face, 255);
            for (int i = 0; i < n; ++i) {
                const Vec3 before = place(rim[static_cast<std::size_t>((i + n - 1) % n)]), after = place(rim[static_cast<std::size_t>((i + 1) % n)]);
                Vec3 edge = cross(after - before, out);
                if (dot(edge, place(rim[static_cast<std::size_t>(i)]) - place(kHub)) < 0.0f) edge = edge * -1.0f;
                push(place(rim[static_cast<std::size_t>(i)]) + lift, face * 0.6f + normalize(edge), 0);
            }
        }
        const auto per = static_cast<std::uint32_t>(1 + 2 * n);
        const auto tri = [&](std::uint32_t i, std::uint32_t j, std::uint32_t k, Vec3 facing) {
            const Vec3 p = out_.mesh.vertices[i].position, q = out_.mesh.vertices[j].position, r = out_.mesh.vertices[k].position;
            if (dot(cross(q - p, r - p), facing) < 0.0f) std::swap(j, k);
            out_.mesh.indices.insert(out_.mesh.indices.end(), {i, j, k});
        };
        for (std::uint32_t s = 0; s < 2; ++s) {
            const std::uint32_t hub = first + s * per, inner = hub + 1, outer = inner + static_cast<std::uint32_t>(n);
            const Vec3 face = out * (s == 0 ? 1.0f : -1.0f);
            for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(n); ++i) {
                const std::uint32_t j = (i + 1) % static_cast<std::uint32_t>(n);
                tri(hub, inner + i, inner + j, face);
                tri(inner + i, outer + i, outer + j, face);
                tri(inner + i, outer + j, inner + j, face);
            }
        }
        // The edge between the two sides.
        for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(n); ++i) {
            const std::uint32_t j = (i + 1) % static_cast<std::uint32_t>(n);
            const std::uint32_t a = first + 1 + static_cast<std::uint32_t>(n) + i, b = first + 1 + static_cast<std::uint32_t>(n) + j;
            const Vec3 middle = (out_.mesh.vertices[a].position + out_.mesh.vertices[b].position) * 0.5f;
            const Vec3 outward = middle - place(kHub);
            tri(a, b, b + per, outward);
            tri(a, b + per, a + per, outward);
        }
        // The fingers: flat rods while the fan is shut, round when it is open. The leading
        // one is the wing's edge; the others lie on the skin and draw no line on it.
        const float knuckle = std::max(0.42f * thick, 0.008f);
        for (std::size_t i = 0; i < std::size(kTips); ++i) {
            const Vec3 tip = place(kTips[i]), run = tip - at;
            const float thin = i == 0 ? 1.0f : 0.72f;
            taper(bone, at, run, length(run), knuckle * thin, 0.3f * knuckle * thin, finger, {0.0f, 1.0f, 0.0f}, kShut, i == 0 ? 0 : kDetail);
        }
        // ...and a claw on the wrist, hooked forward: short and stout, so it is a claw from
        // any side and not a sliver.
        const Vec3 hook = place({-0.1f, -0.11f * reach / std::max(depth, 1e-4f)}) - at;
        taper(bone, at, hook, length(hook), 1.25f * knuckle, 0.0f, skinOf(CreatureColor::Horns), {0.0f, 1.0f, 0.0f}, 2.0f * kShut);
        return place(kTips[std::size(kTips) - 1]);
    }

    // Every bone's skinning matrix with the bat wings spread wide (batWingPose).
    std::vector<Mat4> wingsSpread() const {
        engine::Pose pose(out_.rig.size());
        for (const SkeletonLimb& l : sk_.limbs) {
            if (!l.membrane) continue;
            const BatWingPose wide = batWingPose(l, 1.0f);
            for (int i = 0; i < l.segments; ++i) {
                const Vec3 turn = wide.turn[static_cast<std::size_t>(i)];
                pose.rotation[static_cast<std::size_t>(l.right[static_cast<std::size_t>(i)])] = turn;
                pose.rotation[static_cast<std::size_t>(l.left[static_cast<std::size_t>(i)])] = engine::mirrorRotation(turn);
            }
            pose.scale[static_cast<std::size_t>(l.right[0])] = pose.scale[static_cast<std::size_t>(l.left[0])] = wide.scale;
            if (l.segments > 1) {
                const auto hand = static_cast<std::size_t>(l.segments - 1);
                pose.scale[static_cast<std::size_t>(l.right[hand])] = pose.scale[static_cast<std::size_t>(l.left[hand])] = wide.hand;
            }
        }
        std::vector<Mat4> transforms(out_.rig.size()), skin(out_.rig.size());
        engine::boneTransforms(out_.rig, pose, transforms);
        engine::skinMatrices(out_.rig, transforms, skin);
        return skin;
    }

    // A sheet of skin stretched between bones: a thin closed sail through `rim`, a ring of
    // points given where they are with the wings spread (`spread`: wingsSpread), each
    // following a bone. It is laid out spread, where it is seen, with its faces flat, its
    // rim rounded so the ink follows it, and its normals right; every vertex is then taken
    // back to where its bone has it at rest. So folding the wing folds the sail up with it:
    // nothing is keyed. `faces` are its flat's triangles, by their points' places in the rim
    // (either way round). Only the rim is inked: folded, the flats of its leaves lie on each
    // other, and a line on them would show between them.
    struct SailPoint {
        Vec3 at;
        int bone = 0;
        std::uint8_t ink = 0;  // how much thinner the outline is here (255: none)
        float inset = 0.14f;   // how far in from it the flat of the sail begins, toward the middle
    };
    void sail(const std::vector<Mat4>& spread, const std::vector<SailPoint>& rim, const std::vector<std::array<std::uint32_t, 3>>& faces,
              float sheet, engine::Rgba8 rgb) {
        const auto count = static_cast<std::uint32_t>(rim.size());
        if (count < 3) return;
        const auto at = [&](std::uint32_t i) { return rim[i % count].at; };
        Vec3 middle{}, whole{};
        for (const SailPoint& p : rim) middle += p.at;
        middle = middle * (1.0f / static_cast<float>(count));
        for (std::uint32_t i = 0; i < count; ++i) whole += cross(at(i) - middle, at(i + 1) - middle);  // which way round the rim goes
        std::vector<Vec3> normal(count);
        for (const std::array<std::uint32_t, 3>& f : faces) {
            Vec3 face = cross(at(f[1]) - at(f[0]), at(f[2]) - at(f[0]));  // (by area)
            if (dot(face, whole) < 0.0f) face = face * -1.0f;
            for (const std::uint32_t i : f) normal[i] += face;
        }
        for (Vec3& v : normal) v = length(v) > 1e-12f ? normalize(v) : (length(whole) > 1e-12f ? normalize(whole) : Vec3{0.0f, 1.0f, 0.0f});

        const auto first = static_cast<std::uint32_t>(out_.mesh.vertices.size());
        std::vector<Vec3> placed;  // where each vertex is spread: what the faces' winding goes by
        const auto push = [&](const SailPoint& p, Vec3 where, Vec3 facing, std::uint8_t ink) {
            const Mat4& m = spread[static_cast<std::size_t>(p.bone)];
            engine::SkinnedVertex v;
            v.position = unskinned(m, where);
            v.normal = normalize(unskinnedNormal(m, facing));
            v.uv = {0.0f, 0.0f};
            v.layer = -1.0f;
            v.color = {rgb.r, rgb.g, rgb.b, ink};
            v.bone = v.bone2 = static_cast<std::uint8_t>(p.bone);
            out_.mesh.vertices.push_back(v);
            placed.push_back(where);
        };
        for (const float side : {1.0f, -1.0f}) {
            for (std::uint32_t i = 0; i < count; ++i) {  // the flat of it, just inside the rim
                const Vec3 face = normal[i] * side;
                push(rim[i], lerp(rim[i].at, middle, rim[i].inset) + face * (0.5f * sheet), face, 255);
            }
            for (std::uint32_t i = 0; i < count; ++i) {  // the rim
                const Vec3 face = normal[i] * side;
                Vec3 edge = cross(at(i + 1) - at(i + count - 1), normal[i]);
                edge = length(edge) > 1e-12f ? normalize(edge) : Vec3{};
                if (dot(edge, rim[i].at - middle) < 0.0f) edge = edge * -1.0f;
                push(rim[i], rim[i].at + face * (0.5f * sheet), face * 0.6f + edge, rim[i].ink);
            }
        }
        const std::uint32_t per = 2 * count;
        const auto tri = [&](std::uint32_t i, std::uint32_t j, std::uint32_t k, Vec3 facing) {
            if (dot(cross(placed[j] - placed[i], placed[k] - placed[i]), facing) < 0.0f) std::swap(j, k);
            out_.mesh.indices.insert(out_.mesh.indices.end(), {first + i, first + j, first + k});
        };
        for (std::uint32_t s = 0; s < 2; ++s) {
            const std::uint32_t inner = s * per, outer = inner + count;
            const float side = s == 0 ? 1.0f : -1.0f;
            for (const std::array<std::uint32_t, 3>& f : faces) tri(inner + f[0], inner + f[1], inner + f[2], (normal[f[0]] + normal[f[1]] + normal[f[2]]) * side);
            for (std::uint32_t i = 0; i < count; ++i) {
                const std::uint32_t j = (i + 1) % count;
                const Vec3 facing = (normal[i] + normal[j]) * side;
                tri(inner + i, outer + i, outer + j, facing);
                tri(inner + i, outer + j, inner + j, facing);
            }
        }
        for (std::uint32_t i = 0; i < count; ++i) {  // the edge between the two sides
            const std::uint32_t j = (i + 1) % count, a = count + i, b = count + j;
            const Vec3 outward = (placed[a] + placed[b]) * 0.5f - middle;
            tri(a, b, b + per, outward);
            tri(a, b + per, a + per, outward);
        }
    }

    // A bat wing's skin from its hand back to the body, so the wing is one sail from the
    // flank out: from the last finger (the wrist `roots[hand]` and that finger's tip, as
    // built) to the flank behind the shoulder, and between the arm and the body. Its back
    // edge sags from the fingertip to the flank like the hand's scallops. Its two points on
    // the body follow the body; every other one follows the bone of the wing it hangs under
    // when the wing is spread, so folding the wing folds the sail up between its arm and
    // its hand like the leaves of a screen, pressed shut with them, and spreading draws it
    // out. It is cut where its back edge passes under each joint, and its faces keep to one
    // leaf each (a joint's two leaves share the line under it, their hinge), so folded it is
    // flat leaves lying on each other with nothing stretched across from one to the next.
    void wingSail(const SkeletonLimb& l, const std::array<Vec3, kMaxLimbSegments>& roots, Vec3 leadTip, Vec3 lastTip, float sheet) {
        const std::vector<Mat4> spread = wingsSpread();
        const int hand = l.segments - 1;
        const auto bone = [&](int i) { return l.right[static_cast<std::size_t>(i)]; };
        const auto opened = [&](int i, Vec3 p) { return transformPoint(spread[static_cast<std::size_t>(bone(i))], p); };
        const Vec3 wrist = opened(hand, roots[static_cast<std::size_t>(hand)]), tip = opened(hand, lastTip);
        // Where the sail's back edge comes in: the flank behind the shoulder, under the
        // folded hand `kRoot` of the way to its tip (a little lower, `kLow` of the way round
        // to the belly), where the gathered fan is still deep: the folded wing lies over it
        // and over the edge that runs up from there to the arm.
        constexpr float kRoot = 0.6f, kLow = 0.05f;
        const Vec3 under = lerp(roots[static_cast<std::size_t>(hand)], leadTip, kRoot);
        Along there = along(0.0f);
        for (float u = 0.0f; u <= static_cast<float>(l.at) + 1e-3f; u += 0.05f) {
            const Along a = along(u);
            if (std::fabs(a.at.z - under.z) < std::fabs(there.at.z - under.z)) there = a;
        }
        Vec3 out = under - there.at;
        out = out - there.axis * dot(out, there.axis);
        out = length(out) > 1e-4f ? normalize(out) : kRight;
        const Vec3 flank = skin_.surface(there.at, normalize(lerp(out, there.up * -1.0f, kLow)));
        // ...and its front edge: the skin where the spread arm leaves the body.
        const Vec3 armpit = opened(0, roots[0]);
        const Vec3 shoulder = skin_.surface({0.0f, armpit.y, armpit.z}, kRight);
        // The bone a point of the spread sail hangs under: the furthest one out whose joint
        // it is beyond, as that bone lies folded.
        const auto under_ = [&](Vec3 p) {
            for (int i = hand; i >= 1; --i) {
                const Vec3 run = l.joint[static_cast<std::size_t>(i + 1)] - l.joint[static_cast<std::size_t>(i)];
                const Vec3 folded = unskinned(spread[static_cast<std::size_t>(bone(i))], p);
                if (dot(folded - roots[static_cast<std::size_t>(i)], run) >= 0.0f) return bone(i);
            }
            return bone(0);
        };

        // Its back edge, flank (0) to fingertip (1).
        const Vec3 pull = lerp((flank + tip) * 0.5f, wrist, 0.28f);
        const auto edge = [&](float t) { return flank * ((1.0f - t) * (1.0f - t)) + pull * (2.0f * (1.0f - t) * t) + tip * (t * t); };
        const auto leafOf = [&](Vec3 p) {
            const int on = under_(p);
            for (int i = hand; i >= 1; --i)
                if (bone(i) == on) return i;
            return 0;
        };
        // A point past the elbow, laid flat in its leaf of the screen (the upright plane its
        // bone lies in, folded): off it, it would stand out from the folded wing. As it lies
        // folded.
        const auto inLeaf = [&](int i, Vec3 p) {
            const Vec3 run = l.joint[static_cast<std::size_t>(i + 1)] - l.joint[static_cast<std::size_t>(i)];
            const Vec3 face = normalize(Vec3{run.z, 0.0f, -run.x});
            const Vec3 folded = unskinned(spread[static_cast<std::size_t>(bone(i))], p);
            return folded - face * dot(folded - roots[static_cast<std::size_t>(i)], face);
        };
        struct Hung {
            float t;
            int leaf;       // the bone it follows
            int towards;    // ...and the leaf its faces belong with (a cut: the one further out)
            Vec3 at;        // spread
        };
        std::vector<Hung> hung;
        constexpr int kSag = 6;
        std::array<float, kMaxLimbSegments> cut{};
        for (int j = 1; j <= hand; ++j) {  // where it passes under joint j: from there out it hangs under bone j
            cut[static_cast<std::size_t>(j)] = -1.0f;
            if (leafOf(edge(0.0f)) >= j) continue;  // (the flank is past it already)
            float lo = 0.0f, hi = 1.0f;
            for (int step = 0; step < 24; ++step) {
                const float mid = 0.5f * (lo + hi);
                (leafOf(edge(mid)) >= j ? hi : lo) = mid;
            }
            if (hi > 1.0f - 0.02f || hi < 0.02f) continue;
            cut[static_cast<std::size_t>(j)] = hi;
            // On the hinge itself: the upright line through the joint, which both its leaves
            // turn about, so it is as still for the bone before as for the one after.
            Vec3 on = inLeaf(j, edge(hi));
            on.x = l.joint[static_cast<std::size_t>(j)].x, on.z = l.joint[static_cast<std::size_t>(j)].z;
            hung.push_back({hi, j - 1, j, transformPoint(spread[static_cast<std::size_t>(bone(j - 1))], on)});
        }
        for (int k = 1; k < kSag; ++k) {
            const float t = static_cast<float>(k) / static_cast<float>(kSag);
            bool close = false;
            for (int j = 1; j <= hand; ++j) close = close || std::fabs(t - cut[static_cast<std::size_t>(j)]) < 0.07f;
            if (close) continue;  // (a cut does for it)
            Vec3 at = edge(t);
            const int i = leafOf(at);
            if (i >= 1) at = transformPoint(spread[static_cast<std::size_t>(bone(i))], inLeaf(i, at));
            hung.push_back({t, i, i, at});
        }
        std::sort(hung.begin(), hung.end(), [](const Hung& a, const Hung& b) { return a.t < b.t; });

        // Round the rim: the arm from the wrist in (its joints, then where it leaves the
        // body), the flank, and the back edge out to the fingertip.
        std::vector<SailPoint> rim;
        rim.push_back({wrist, bone(hand), 255});
        for (int i = hand - 1; i >= 1; --i) rim.push_back({opened(i, roots[static_cast<std::size_t>(i)]), bone(i), 255});
        rim.push_back({shoulder, l.parent, 255, 0.0f});
        const auto top = static_cast<std::uint32_t>(rim.size() - 1);  // the arm's points are 0 .. top
        rim.push_back({flank, there.bone, 255, 0.0f});
        for (const Hung& h : hung) {
            const auto ink = static_cast<std::uint8_t>(std::lround(255.0f * engine::clamp(1.0f - 3.0f * h.t, 0.0f, 1.0f)));  // (the line comes in from the body)
            rim.push_back({h.at, bone(h.leaf), ink, h.leaf != h.towards ? 0.0f : h.leaf == 0 || h.leaf == hand ? 0.14f : 0.05f});
        }
        rim.push_back({tip, bone(hand), 0});
        // Its faces, from the fingertip in: each point of the back edge with the next and the
        // joint of its leaf it is nearer (under the hand: the wrist), the arm's stretch between
        // two joints with the point where the faces change from one to the other.
        const auto last = static_cast<std::uint32_t>(rim.size() - 1);
        const auto joint = [&](std::uint32_t q) -> std::uint32_t {  // the arm's point a point of the back edge goes with
            if (q == top + 1) return top;                           // (the flank: the shoulder)
            if (q == last || hand == 0) return 0;
            const Hung& h = hung[q - top - 2];
            if (h.towards == hand) return 0;
            const auto outer = static_cast<std::uint32_t>(hand - 1 - h.towards), inner = outer + 1;
            if (h.leaf != h.towards) return inner;                  // (a cut: its joint)
            const Vec3 a = rim[outer].at, b = rim[inner].at;
            return dot(h.at - a, b - a) > 0.5f * dot(b - a, b - a) ? inner : outer;
        };
        std::vector<std::array<std::uint32_t, 3>> faces;
        std::uint32_t a = 0;
        for (std::uint32_t p = last; p > top + 1; --p) {
            const std::uint32_t q = p - 1;
            for (const std::uint32_t want = std::max(a, joint(q)); a < want; ++a) faces.push_back({a, a + 1, p});
            faces.push_back({a, p, q});
        }
        for (; a < top; ++a) faces.push_back({a, a + 1, top + 1});
        sail(spread, rim, faces, sheet, engine::toRgba8(color(membranePal())));
    }

    // Wings: their own pieces on the wing limbs' bones, lying folded along the body.
    void wings() {
        PartForm f = part(CreaturePartKind::Wings);
        if (!f) f.style = static_cast<int>(WingStyle::Feather);
        const Surface wing = coatOf(CreatureColor::Wings), inner = skinOf(CreatureColor::Inner);
        for (const SkeletonLimb& l : sk_.limbs) {
            if (l.kind != LimbKind::Wing) continue;
            // How far the flank is beyond the shoulder the wing hangs from: it lies on it.
            const Vec3 hip = l.joint[0];
            const bool bat = l.membrane;
            // (A wing of skin's joints are out on the flank already: its hinges are where it lies.)
            const float flank = bat ? 0.0f : std::max(skin_.surface(hip, kRight).x - hip.x, 0.0f);
            const Mark from = mark();
            if (bat) {
                // Its shoulder: a mound on the body, from the skin out to the joint.
                const Vec3 skin = skin_.surface({0.0f, hip.y, hip.z}, kRight);
                const float r = 0.75f * l.thick[0];
                ellipsoid(l.parent, engine::translation((skin + hip) * 0.5f), {0.5f * std::max(hip.x - skin.x, 0.0f) + r, 0.8f * r, 1.3f * r}, coatOf(CreatureColor::Body));
            }
            std::array<Vec3, kMaxLimbSegments> roots{};  // (a bat wing's joints, out on the flank)
            Vec3 leadTip{}, lastTip{};
            float arm = 0.0f;  // (a bat wing's, shoulder to wrist)
            for (int i = 0; i < l.segments; ++i) {
                const Vec3 a = l.joint[static_cast<std::size_t>(i)], b = l.joint[static_cast<std::size_t>(i + 1)];
                const Vec3 d = b - a;
                const float len = std::max(length(d), 1e-4f);
                const int bone = l.right[static_cast<std::size_t>(i)];
                const bool last = i + 1 == l.segments;
                const float thick = l.thick[static_cast<std::size_t>(i)];
                // As deep as its size says, but a folded wing never trails on the ground.
                const float room = (std::min(a.y, b.y) - 0.02f) / 1.2f;
                const float tall = std::max(std::min(1.9f * thick * f.size, room), 0.5f * thick), thin = 0.42f * thick + 0.008f;
                const Mat4 on = orient(a + kRight * (bat ? 0.0f : flank + 0.4f * thin), d, kRight);  // x up the wing, y along it, z out
                lieWidth_ = std::max(lieWidth_, std::max(a.x, b.x) + flank + 1.4f * thin);
                const auto at = [&](float up, float along, float out) { return on * engine::translation({up, along, out}); };
                switch (bat ? WingStyle::Bat : static_cast<WingStyle>(f.style)) {
                    case WingStyle::Bat: {
                        // The arm, and at its end the hand: the last segment is the fan. (The
                        // hand a sheet's thickness further out, so it lies over the sail folded
                        // under it.)
                        const float sheet = std::max(0.3f * l.thick[static_cast<std::size_t>(l.segments - 1)], 0.006f);
                        const Vec3 root = transformPoint(on, {0.0f, 0.0f, 0.0f}) + kRight * (last && i > 0 ? sheet : 0.0f);
                        roots[static_cast<std::size_t>(i)] = root;
                        if (!last) {
                            // (A strap on the flank while the wing is shut, as flat as the fan:
                            // spread, it is the wing's thick leading edge.)
                            const float r = 0.45f * thick;
                            const std::size_t before = out_.mesh.vertices.size();
                            ellipsoid(bone, orient(root + d * 0.5f, d, {0.0f, 1.0f, 0.0f}), {kWingArmFlat * thick, 0.5f * len + 0.9f * r, kArmDepth * r},
                                      coatOf(CreatureColor::Body));
                            // (Its ink is its upper side's: under it hangs the sail, where a line
                            // would cut along the wing.)
                            for (std::size_t v = before; v < out_.mesh.vertices.size(); ++v) {
                                const float under = (root.y - out_.mesh.vertices[v].position.y) / (kArmDepth * r);
                                out_.mesh.vertices[v].color.a = static_cast<std::uint8_t>(std::lround(255.0f * engine::clamp(0.3f + 2.0f * under, 0.0f, 1.0f)));
                            }
                            arm += len;
                            break;
                        }
                        // As long as the wing's size says, and open no deeper than keeps its lowest
                        // fingertip off the ground at the bottom of a beat.
                        const float reach = len * (0.6f + 0.4f * f.size);
                        const float dip = (arm + 0.3f * reach) * std::sin(std::max(kWingBeat - kWingRaise, 0.0f));
                        const float depth = std::min(kFanDepth * reach, std::max(a.y - dip - 0.06f, 0.3f * reach));
                        lastTip = batHand(bone, root, d, reach, depth, thick, flat(membranePal()), skinOf(CreatureColor::Body));
                        leadTip = root + normalize(Vec3{d.x, 0.0f, d.z}) * reach;
                        const float whole = arm + reach;
                        // (How far out, and how high at the top of a beat: the body's own rise at a
                        // run counted in. A carried wing spreads higher.)
                        const float top = l.carry > 0.0f ? std::sin(std::min(kWingRaise + kCarryWide * l.carry + kWingBeat, 0.5f * engine::kPi))
                                                         : std::sin(kWingRaise + kWingBeat);
                        out_.shape.wingSpan = std::max({out_.shape.wingSpan, hip.x + flank + whole,
                                                        hip.y + whole * (top + 0.1f) + kFanRise * reach});
                        break;
                    }
                    case WingStyle::Fairy:
                        ellipsoid(bone, at(0.45f * tall, 0.55f * len, 0.0f) * engine::rotationZ(0.3f), {0.8f * tall, 0.62f * len, 0.4f * thin}, wing);
                        ellipsoid(bone, at(0.5f * tall, 0.62f * len, 0.3f * thin) * engine::rotationZ(0.3f), {0.36f * tall, 0.26f * len, 0.3f * thin}, inner, kDetail);
                        if (i == 0) ellipsoid(bone, at(-0.5f * tall, 0.38f * len, 0.0f) * engine::rotationZ(-0.25f), {0.5f * tall, 0.4f * len, 0.4f * thin}, wing);
                        break;
                    default:  // feathers: a lobe a segment, and flight feathers past the tip
                        ellipsoid(bone, at(-0.15f * tall, (last ? 0.6f : 0.5f) * len, 0.0f), {tall, (last ? 0.68f : 0.6f) * len, thin}, wing);
                        if (last) {
                            ellipsoid(bone, at(-0.75f * tall, 0.95f * len, 0.2f * thin), {0.42f * tall, 0.4f * len, 0.8f * thin}, wing);
                            ellipsoid(bone, at(0.05f * tall, 1.05f * len, 0.2f * thin), {0.4f * tall, 0.42f * len, 0.8f * thin}, wing);
                        }
                        break;
                }
            }
            if (bat) wingSail(l, roots, leadTip, lastTip, std::max(0.3f * l.thick[static_cast<std::size_t>(l.segments - 1)], 0.006f));
            mirrorFrom(from);
        }
    }

    // --- what's painted on the body ---
    // A point of the torso's skin: `u` along the spine, `phi` round it from the top (+: its right).
    Vec3 onTorso(float u, float phi) const {
        const Along a = along(u);
        return skin_.surface(a.at, a.up * std::cos(phi) + kRight * std::sin(phi));
    }
    // A mark on the coat: an oval of half extents a and b (turned by `turn`) round a point of
    // the skin. Big ones are painted into the skin itself; ones too small for its mesh to
    // draw are laid on it afterwards.
    void spot(Vec3 at, float a, float b, Pal c, float turn = 0.0f, float lift = 0.002f) {
        if (std::min(a, b) < 1.7f * skin_.cell()) {
            small_.push_back({at, a, b, c, turn, lift});
            return;
        }
        const Vec3 n = skin_.normal(at);
        Vec3 ref{0.0f, 1.0f, 0.0f};
        if (std::fabs(dot(ref, n)) > 0.9f) ref = {0.0f, 0.0f, -1.0f};
        const Vec3 x0 = normalize(cross(ref, n)), y0 = cross(n, x0);
        SkinMark m;
        m.at = at;
        m.x = (x0 * std::cos(turn) + y0 * std::sin(turn)) * a;
        m.y = (y0 * std::cos(turn) - x0 * std::sin(turn)) * b;
        m.depth = 0.75f * std::max(a, b);
        m.paint = markPaint(c);
        marks_.push_back(m);
    }
    void spots() {
        const PartForm& f = part(CreaturePartKind::Spots);
        if (!f) return;
        const Pal c = pal(CreatureColor::Spots);
        const float end = torsoEnd();
        const Along mid = along(0.5f * end);
        const float u = std::min(mid.w, mid.h) * f.size;
        if (capWide_ > 0.0f) {  // a mushroom wears its spots on its cap
            for (int i = 0; i < 7; ++i) {
                const auto s = static_cast<std::uint32_t>(0x90 + i * 3);
                const float a = engine::kTwoPi * (static_cast<float>(i) + 0.6f * dice(s)) / 7.0f, out = i == 0 ? 0.0f : 0.4f + 0.3f * dice(s + 1);
                const Vec3 at = skin_.surface(capTop_ - Vec3{0.0f, 0.5f * capWide_, 0.0f}, Vec3{out * std::cos(a), 1.0f, out * std::sin(a)});
                const float k = (0.13f + 0.08f * dice(s + 2)) * capWide_ * f.size;
                spot(at, k, k, c);
            }
            return;
        }
        switch (static_cast<SpotStyle>(f.style)) {
            case SpotStyle::Patches:
                for (int i = 0; i < 6; ++i) {
                    const auto s = static_cast<std::uint32_t>(0x40 + i * 4);
                    const float along = (0.1f + 0.85f * (static_cast<float>(i) + dice(s)) / 6.0f) * end;
                    const float round = (i % 2 == 0 ? 1.0f : -1.0f) * (0.25f + 1.0f * dice(s + 1));
                    spot(onTorso(along, round), (0.5f + 0.35f * dice(s + 2)) * u, (0.42f + 0.3f * dice(s + 3)) * u, c, 3.0f * dice(s + 1));
                }
                break;
            case SpotStyle::Dots:
                for (int i = 0; i < 10; ++i) {
                    const auto s = static_cast<std::uint32_t>(0x60 + i * 3);
                    const float k = (0.13f + 0.07f * dice(s + 2)) * u;
                    spot(onTorso((0.05f + 0.9f * dice(s)) * end, (i % 2 == 0 ? 1.0f : -1.0f) * (0.15f + 1.15f * dice(s + 1))), k, k, c);
                }
                break;
            case SpotStyle::Stripes:
                for (int i = 0; i < 5; ++i) {
                    const float along = (0.12f + 0.19f * static_cast<float>(i)) * end;
                    const Along a = this->along(along);
                    const Vec3 top = skin_.surface(a.at, a.up);
                    // Across the back: the mark's long side runs from flank to flank.
                    const Vec3 n = skin_.normal(top);
                    const Vec3 across = normalize(cross(Vec3{0.0f, 1.0f, 0.0f}, n));
                    const float turn = std::fabs(across.x) > 0.7f ? 0.0f : engine::kPi * 0.5f;
                    spot(top, 0.8f * a.w, 0.11f * u, c, turn);
                }
                break;
            default: break;
        }
    }

    // --- the coat's element: a pattern over the body, in its colors ---
    // Fire: tongues of flame licking up the flanks from a glowing belly. Water: a light belly
    // and a line of shine down each side of the back. Earth: plates of stone over the back.
    // Wind: slanted streaks along the flanks. Lightning: jagged stripes down the flanks.
    void coatElement() {
        if (elementOf(ElementSlot::Coat) <= 0) return;
        const ElementDef& e = slotElement(ElementSlot::Coat);
        const std::array<Pal, 3>& c = e.colors;
        const float end = torsoEnd();
        const Along mid = along(0.5f * end);
        const float u = std::min(mid.w, mid.h);
        // Meters along the back to joints along the spine, about.
        const float joints = end / std::max(length(along(end).at - along(0.0f).at), 0.5f * u);
        const auto roll = [&](int i, int k) { return dice(0x300u + static_cast<std::uint32_t>(i * 5 + k)); };
        const bool fleece = part(CreaturePartKind::Wool).style != 0;
        for (int i = 0; i < 10; ++i) {
            const float side = i % 2 == 0 ? 1.0f : -1.0f;
            const int n = i / 2;  // five a side
            const float at = (0.1f + 0.8f * (static_cast<float>(n) + 0.25f + 0.5f * roll(i, 0)) / 5.0f) * end;
            switch (e.shape) {
                case ElementShape::Flames: {
                    const float tall = (0.75f + 0.4f * roll(i, 1)) * u;
                    spot(onTorso(at, side * 1.5f), 0.3f * u, tall, c[0], side * 0.3f);
                    spot(onTorso(at, side * 1.8f), 0.16f * u, 0.5f * tall, c[1], side * 0.3f);
                    break;
                }
                case ElementShape::Fins:
                    if (n < 4) spot(onTorso((0.14f + 0.24f * static_cast<float>(n)) * end, side * 0.7f), 0.1f * end / joints, 0.12f * u, c[1]);
                    break;
                case ElementShape::Stone:
                    spot(onTorso(at, side * (0.3f + 0.75f * roll(i, 1))), (0.3f + 0.16f * roll(i, 2)) * u, (0.24f + 0.12f * roll(i, 3)) * u,
                         n % 2 == 0 ? c[0] : c[2], 3.0f * roll(i, 4));
                    break;
                case ElementShape::Feathers:
                    // (Thin strokes break up over a fleece and read as scribbles: there, fewer and
                    // rounder ones, tufts of the element's color in the wool.)
                    if (fleece) {
                        if (n % 2 == 0) spot(onTorso(at, side * (0.7f + 0.8f * roll(i, 1))), 0.34f * u, 0.24f * u, n % 4 == 0 ? c[1] : c[0], side * -0.4f);
                        break;
                    }
                    spot(onTorso(at, side * (0.7f + 0.8f * roll(i, 1))), (0.6f + 0.3f * roll(i, 2)) * u, 0.11f * u, n % 2 == 0 ? c[1] : c[0],
                         side * -0.4f);
                    break;
                case ElementShape::Bolts:
                    // A zigzag of three strokes, from the back down the flank.
                    if (n < 3) {
                        const float mid3 = (0.2f + 0.3f * static_cast<float>(n)) * end, step = 0.3f * u * joints;
                        for (int k = 0; k < 3; ++k) {
                            spot(onTorso(mid3 + (k == 1 ? -0.5f : 0.5f) * step * 0.5f, side * (0.5f + 0.45f * static_cast<float>(k))), 0.12f * u, 0.4f * u,
                                 k == 1 ? c[1] : c[0], side * (k == 1 ? -0.75f : 0.75f));
                        }
                    }
                    break;
                default: break;
            }
        }
    }

    // --- aspects ---------------------------------------------------------------------------------

    // The marks an aspect draws on a creature, in its colors.
    // `solid`: the parts that stand on the body (after the skin is meshed); else the ones
    // painted on it (before).
    void aspectMarks(const ElementDef& e, std::uint32_t salt, bool solid) {
        for (std::size_t i = 0; i < kElementParts; ++i) {
            const auto which = static_cast<ElementPart>(i);
            if (!e.has(which)) continue;
            if (solid != (which == ElementPart::Rays || which == ElementPart::Arc)) continue;
            const std::array<Pal, 3> c = e.partColors(which);
            const float k = e.partSize[i];
            switch (which) {
                case ElementPart::Speckles: speckles(c, k, salt); break;
                case ElementPart::Crescent: forehead(c, k, true); break;
                case ElementPart::Disc: forehead(c, k, false); break;
                case ElementPart::Rays: rays(c, k); break;
                case ElementPart::Arc: arc(c, k); break;
                case ElementPart::Count: break;
            }
        }
    }

    // Flecks scattered over the back and sides.
    void speckles(const std::array<Pal, 3>& c, float k, std::uint32_t salt) {
        const float end = torsoEnd();
        const Along mid = along(0.5f * end);
        const float u = std::min(mid.w, mid.h) * k;
        for (int i = 0; i < 12; ++i) {
            const auto s = salt + static_cast<std::uint32_t>(i * 3);
            const float size = (0.09f + 0.06f * dice(s + 2)) * u;
            small_.push_back({onTorso((0.05f + 0.9f * dice(s + 1)) * end, dice(s) * 2.6f - 1.3f), size, size, i % 4 == 3 ? c[1] : c[0], 0.0f, 0.002f});
        }
    }

    // A mark on the forehead: a disc, or a crescent (a disc with a bite of the head's own
    // color out of it).
    void forehead(const std::array<Pal, 3>& c, float k, bool crescent) {
        const float u = 0.34f * r_ * k;
        const Vec3 at = onHead({0.0f, 0.62f, -0.78f});
        small_.push_back({at, u, u, c[0], 0.0f, 0.003f});
        if (crescent) {
            small_.push_back({skin_.project(at + kRight * (0.42f * u) + sk_.up * (0.3f * u)), 0.82f * u, 0.82f * u, pal(CreatureColor::Head), 0.0f, 0.0045f});
        } else {
            small_.push_back({at, 0.55f * u, 0.55f * u, c[1], 0.0f, 0.0045f});
        }
    }

    // A crown of rays fanned round the back of the head, long and short in turn.
    void rays(const std::array<Pal, 3>& c, float k) {
        const float u = r_ * k;
        for (int i = -3; i <= 3; ++i) {
            const float a = 0.5f * static_cast<float>(i);  // from straight up, to either side
            const Vec3 out{std::sin(a), std::cos(a), 0.0f};
            const Vec3 base = onHead(out + Vec3{0.0f, 0.0f, 0.5f}) - normalize(headDir(out)) * (0.1f * u);
            const bool big = i % 2 == 0;
            taper(sk_.head, base, headDir(out + Vec3{0.0f, 0.0f, 0.3f}), (big ? 0.8f : 0.52f) * u, 0.18f * u, 0.0f, flat(big ? c[0] : c[1]),
                  sk_.forward * -1.0f, 0.5f);
        }
    }

    // A crescent moon standing on the crown, its horns up: thick in the middle, thin at the tips.
    void arc(const std::array<Pal, 3>& c, float k) {
        const float u = 0.62f * r_ * k;  // the crescent's radius
        const Vec3 center = onHead({0.0f, 0.97f, 0.15f}) + sk_.up * (1.12f * u);
        const int n = 11;
        for (int i = 0; i < n; ++i) {
            const float t = 2.0f * static_cast<float>(i) / static_cast<float>(n - 1) - 1.0f;
            const float a = 2.25f * t;  // from the bottom, round to either side
            const float r = u * (0.3f - 0.22f * t * t);
            const Vec3 p = center + (kRight * std::sin(a) - sk_.up * std::cos(a)) * u;
            ellipsoid(sk_.head, orient(p, kRight * std::cos(a) + sk_.up * std::sin(a), sk_.forward * -1.0f), {r, 0.3f * u, 0.62f * r},
                      flat(std::fabs(t) > 0.7f ? c[1] : c[0]));
        }
    }

    const CreatureForm& f_;
    const CreatureDb& db_;
    const ElementDef& aspect_;
    const MaterialLookup& layerOf_;
    float detail_;
    float lieWidth_ = 0.0f;  // half the width of what it lies on when it falls over
    std::uint32_t seed_ = 0;
    Skeleton sk_;
    std::vector<SkinChain> chains_;
    std::vector<SkinPaint> paints_;
    std::vector<int> mirror_;
    CreatureSkin skin_;
    struct Spot {  // a mark laid on the skin once it's meshed
        Vec3 at;
        float a, b;
        Pal color;
        float turn, lift;
    };
    std::vector<SkinMark> marks_;
    std::vector<Spot> small_;
    float r_ = 0.1f;       // the skull's radius: the head's unit
    float faceR_ = 0.1f;   // the face's unit: the skull's radius as seen from the front
    float eye_ = 0.1f;     // the eyes' unit (an eye is 0.4 of it wide, 0.54 tall)
    float eyeYaw_ = 0.6f, eyePitch_ = 0.1f;  // where they sit, in the head's frame
    Vec3 eyeDir_{0.0f, 0.0f, -1.0f};
    bool muzzle_ = false;
    Vec3 capTop_;          // a mushroom cap's top and its radius (0: none)
    float capWide_ = 0.0f;
    float mouth_ = 0.0f;   // how much of a mouth it has (mouthOf)
    int jaw_ = -1;         // the jaw's bone
    SkinFlap flap_;        // the skin under the lips: the jaw's
    Vec3 hinge_, mouthAhead_{0.0f, 0.0f, -1.0f}, mouthUp_{0.0f, 1.0f, 0.0f};  // the mouth's corner (on the middle line) and its plane
    Vec3 mouthIn_;         // a point of that plane inside the muzzle
    std::vector<Lip> lips_;  // the right lip line, corner to front, once the skin is there
    CreatureBuild out_;
};

}  // namespace

BatWingPose batWingPose(const SkeletonLimb& l, float spread, float carry) {
    BatWingPose p;
    const int hand = std::max(l.segments, 1) - 1;
    // A wing folded in a Z doesn't open all its joints in step: the forearm leads, the upper
    // arm follows and the hand comes round last, so the wrist swings out from the flank
    // behind the shoulder and stays behind it all the way, the hand trailing back along the
    // body. Half open, the wing is held back beside the flank, not out beside the neck.
    const auto share = [&](int i) {
        if (hand < 2) return spread;
        return i == 1 ? 1.0f - (1.0f - spread) * (1.0f - spread) : spread * spread;
    };
    // A carried wing never lies folded: at rest it is held about half open (its arm that far
    // unfolded, so the wrist stands out from the body), and it keeps what is left to open of
    // the carried pose: most of it at rest, none spread wide.
    // (The first levels raise it most: half way there, the sail already stands open.)
    carry = engine::clamp(carry, 0.0f, 1.0f);
    carry = 1.0f - (1.0f - carry) * (1.0f - carry);
    spread = engine::lerp(spread, 1.0f, kCarryOpen * carry);
    const float held = carry * (1.0f - spread);
    float before = 0.0f;  // how far the bone before has turned from where it lies folded
    for (int i = 0; i <= hand; ++i) {
        const Vec3 run = l.joint[static_cast<std::size_t>(i + 1)] - l.joint[static_cast<std::size_t>(i)];
        const float folded = std::atan2(run.x, run.z);  // from straight back, round to its side
        const float open = kWingSwing + (hand > 0 ? kWingUnfold * static_cast<float>(i) / static_cast<float>(hand) : 0.0f);
        float turned = (open - folded) * share(i);
        if (hand == 2) turned += held * kCarryTurn[i];
        p.turn[static_cast<std::size_t>(i)] = {0.0f, turned - before, 0.0f};
        before = turned;
    }
    // (Spread wide, a carried wing is held higher than one that lies folded: a tall V, its
    // big fan clear of the ground.)
    p.turn[0].z = (kWingRaise + kCarryWide * carry) * spread + held * (hand == 2 ? kCarryRoll : kCarryRaise);
    // How deep the hand's fan hangs, of how it is built (the fingers spread late: the arm
    // unfolds first, with the hand still gathered), and what hangs from the arm before it.
    // (A carried wing's fan is held further open than its arm.)
    const float deep = std::max(spread, kCarryFan * carry);
    const float fan = engine::lerp(kWingGather, kWingFan, deep * deep);
    p.scale.y = hand > 0 ? engine::lerp(kWingTuck, kWingFan, deep) : fan;
    p.hand.y = fan / p.scale.y;
    // The hand pitches up as the wing opens: its leading finger droops while it's shut and
    // rises kFanRise when open. (Under the first bone's scale, which deepens the pitch too;
    // a wing of one bone is pitched after its own scale.)
    const float pitch = hand > 0 ? kFanRise / kWingFan + kFanDroop : kFanRise + kWingFan * kFanDroop;
    p.turn[static_cast<std::size_t>(hand)].x = -std::atan(pitch) * spread;
    if (hand == 2) {
        // Carried: the forearm (which runs forward from the elbow) pitches up to the wrist,
        // and the hand, folded back on it, comes down from there by as much.
        p.turn[1].x += held * kCarryLift;
        p.turn[2].x += held * kCarryDip;
    }
    return p;
}

float lightness(Pal c) {
    const engine::Rgb8 rgb = color(c);
    return (0.299f * static_cast<float>(rgb.r) + 0.587f * static_cast<float>(rgb.g) + 0.114f * static_cast<float>(rgb.b)) / 255.0f;
}

Pal eyeColorOn(Pal eyes, Pal head) {
    constexpr float kContrast = 0.3f;
    const float skin = lightness(head);
    if (std::fabs(lightness(eyes) - skin) >= kContrast) return eyes;
    return skin - lightness(Pal::Black) >= kContrast ? Pal::Black : Pal::Cream;
}

CreatureShape creatureShape(const CreatureDef& def) {
    return creatureShape(baseGenome(def));
}

CreatureShape creatureShape(const Genome& genome) {
    const CreatureForm form = formOf(genome);
    return shapeOf(buildSkeleton(form.skeleton), form);
}

CreatureBuild buildCreature(const Genome& genome, const CreatureDb& db, const MaterialLookup& layerOf, float detail) {
    const CreatureForm form = formOf(genome);
    return Builder(form, db, layerOf, detail).build();
}

}  // namespace rpg
