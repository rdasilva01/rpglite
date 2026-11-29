#include "game/creatures/creature_builder.h"

#include <algorithm>
#include <cmath>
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

// --- geometry helpers ------------------------------------------------------------------------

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

// A frame whose +Z points out along `out` (a surface normal), +Y as close to up as it gets.
Mat4 facingFrame(Vec3 center, Vec3 out) {
    const Vec3 z = engine::normalize(out);
    Vec3 up{0.0f, 1.0f, 0.0f};
    if (std::fabs(engine::dot(up, z)) > 0.95f) up = {0.0f, 0.0f, -1.0f};
    const Vec3 x = engine::normalize(engine::cross(up, z));
    const Vec3 y = engine::cross(z, x);
    Mat4 m;
    m.at(0, 0) = x.x, m.at(1, 0) = x.y, m.at(2, 0) = x.z;
    m.at(0, 1) = y.x, m.at(1, 1) = y.y, m.at(2, 1) = y.z;
    m.at(0, 2) = z.x, m.at(1, 2) = z.y, m.at(2, 2) = z.z;
    m.at(0, 3) = center.x, m.at(1, 3) = center.y, m.at(2, 3) = center.z;
    return m;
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

// --- layout: where everything goes, without any geometry -------------------------------------

struct Layout {
    float s = 1.0f;
    Vec3 bodyC, bodyR;
    float tilt = 0.0f;
    Mat4 tiltM;
    Vec3 legPivot[4];  // FL, FR, BL, BR (two-legged plans: left, right)
    float legRadius = 0.05f;
    Vec3 neckBase, neckTop, neckDir;
    float neckR = 0.1f;
    Vec3 headC;
    float headR = 0.2f;
    Vec3 snoutC, snoutR;
    Vec3 tailPivot;
    Vec3 wingPivot;  // right wing (birds)
    Vec3 capPivot;   // mushrooms
    float stemR = 0.15f, stemH = 0.3f, capR = 0.3f, feetH = 0.05f;
    float blobR = 0.3f, blobH = 0.5f;
    CreatureShape shape;

    Vec3 toBody(Vec3 local) const { return bodyC + engine::transformDir(tiltM, local); }
};

Layout layoutOf(const CreatureDef& def) {
    Layout l;
    const BodyParams& p = def.body;
    const float s = def.size;
    l.s = s;
    CreatureShape& sh = l.shape;
    sh.plan = def.plan;
    sh.gait = def.gait;
    const float L = p.length * s * 0.5f, H = p.height * s * 0.5f, W = p.width * s * 0.5f;
    const float legs = p.legs * s;
    l.legRadius = p.thickness * s;
    l.headR = p.head * s;
    l.tilt = engine::radians(p.tilt);
    l.tiltM = engine::rotationX(l.tilt);
    const float slope = engine::radians(p.slope);
    l.neckDir = {0.0f, std::sin(slope), -std::cos(slope)};
    const float hr = l.headR;
    const float low = std::sqrt(H * H * std::cos(l.tilt) * std::cos(l.tilt) + L * L * std::sin(l.tilt) * std::sin(l.tilt));

    switch (def.plan) {
        case BodyPlan::Quadruped: {
            l.bodyR = {W, H, L};
            l.bodyC = {0.0f, legs + low, 0.0f};
            l.legPivot[0] = l.toBody({-0.55f * W, -0.5f * H, -0.55f * L});
            l.legPivot[1] = l.toBody({0.55f * W, -0.5f * H, -0.55f * L});
            l.legPivot[2] = l.toBody({-0.55f * W, -0.5f * H, 0.58f * L});
            l.legPivot[3] = l.toBody({0.55f * W, -0.5f * H, 0.58f * L});
            l.neckBase = l.toBody({0.0f, 0.3f * H, -0.78f * L});
            l.neckTop = l.neckBase + l.neckDir * (p.neck * s);
            l.neckR = std::min(0.5f * hr, 0.8f * std::min(H, W));
            l.headC = l.neckTop + Vec3{0.0f, 0.25f * hr, -0.3f * hr};
            l.snoutR = Vec3{0.5f, 0.42f, 0.28f + 0.3f * p.snout} * hr;
            l.snoutC = l.headC + Vec3{0.0f, -0.3f * hr, -(0.55f + 0.32f * p.snout) * hr};
            l.tailPivot = l.toBody({0.0f, 0.3f * H, 0.95f * L});
            const float front = std::min(l.snoutC.z - l.snoutR.z, l.bodyC.z - L);
            sh.length = (l.bodyC.z + L) - front;
            sh.height = std::max(l.headC.y + 0.95f * hr, l.bodyC.y + low);
            sh.radius = std::max(W * 1.05f, L * 0.72f);
            sh.bodyY = l.bodyC.y;
            sh.lieDrop = std::max(0.0f, l.bodyC.y - W * 0.92f);
            sh.legLength = 0.5f * (l.legPivot[0].y + l.legPivot[2].y);
            sh.stride = std::max(0.5f, sh.legLength * 3.4f);
            sh.hopHeight = 0.45f * sh.height;
            // How far the neck bends to bring the muzzle down to the grass.
            {
                const Vec3 tip = l.snoutC - Vec3{0.0f, 0.8f * l.snoutR.y, 0.0f} - l.neckBase;
                sh.neckSlope = 1.6f;
                for (float a = 0.0f; a < 1.6f; a += 0.02f) {
                    if (l.neckBase.y + tip.y * std::cos(a) + tip.z * std::sin(a) <= 0.03f * s) {
                        sh.neckSlope = a;
                        break;
                    }
                }
            }
            sh.head = l.headC;
            break;
        }
        case BodyPlan::Bird: {
            l.bodyR = {W, H, L};
            l.bodyC = {0.0f, legs + low * 0.92f, 0.0f};
            l.legPivot[0] = {-0.42f * W, l.bodyC.y - 0.45f * H, 0.05f * L};
            l.legPivot[1] = {0.42f * W, l.bodyC.y - 0.45f * H, 0.05f * L};
            l.neckBase = l.toBody({0.0f, 0.5f * H, -0.6f * L});
            l.neckTop = l.neckBase + l.neckDir * (p.neck * s);
            l.neckR = 0.55f * hr;
            l.headC = l.neckTop + Vec3{0.0f, 0.62f * hr, -0.18f * hr};
            l.snoutR = Vec3{0.36f, 0.12f, 0.42f * p.snout} * hr;
            l.snoutC = l.headC + Vec3{0.0f, -0.22f * hr, -(0.85f + 0.3f * p.snout) * hr};
            l.wingPivot = l.toBody({0.8f * W, 0.3f * H, -0.35f * L});
            l.tailPivot = l.toBody({0.0f, 0.3f * H, 0.85f * L});
            sh.length = 2.0f * L + 0.9f * hr;
            sh.height = l.headC.y + hr;
            sh.radius = std::max(W, L * 0.8f);
            sh.bodyY = l.bodyC.y;
            sh.lieDrop = std::max(0.0f, l.bodyC.y - W * 0.9f);
            sh.legLength = l.legPivot[0].y;
            sh.stride = std::max(0.25f, legs * 4.5f);
            sh.hopHeight = 0.0f;
            sh.neckSlope = 1.1f;
            sh.head = l.headC;
            break;
        }
        case BodyPlan::Blob: {
            l.blobR = p.width * s * 0.5f;
            l.blobH = p.height * s;
            l.bodyC = {0.0f, 0.5f * l.blobH, 0.0f};
            l.headC = {0.0f, 0.5f * l.blobH, -l.blobR};
            sh.length = 2.0f * l.blobR;
            sh.height = l.blobH;
            sh.radius = l.blobR * 0.9f;
            sh.bodyY = 0.0f;
            sh.lieDrop = 0.0f;
            sh.legLength = 0.0f;
            sh.stride = std::max(0.6f, l.blobR * 3.2f);
            sh.hopHeight = 0.5f * l.blobH;
            sh.neckSlope = 0.0f;
            sh.head = l.headC;
            break;
        }
        case BodyPlan::Mushroom: {
            l.stemR = p.width * s * 0.5f;
            l.stemH = p.height * s;
            l.capR = p.head * s;
            l.feetH = p.legs * s;
            l.bodyC = {0.0f, l.feetH + 0.5f * l.stemH, 0.0f};
            l.legPivot[0] = {-0.5f * l.stemR, l.feetH, 0.0f};
            l.legPivot[1] = {0.5f * l.stemR, l.feetH, 0.0f};
            l.capPivot = {0.0f, l.feetH + 0.9f * l.stemH, 0.0f};
            l.headC = {0.0f, l.feetH + 0.5f * l.stemH, -l.stemR};
            sh.length = 2.0f * l.capR;
            sh.height = l.capPivot.y + 0.62f * l.capR;
            sh.radius = std::max(l.stemR * 1.3f, l.capR * 0.75f);
            sh.bodyY = l.bodyC.y;
            sh.lieDrop = std::max(0.0f, l.bodyC.y - l.capR * 0.7f);
            sh.legLength = l.feetH;
            sh.stride = std::max(0.5f, l.stemR * 4.0f);
            sh.hopHeight = 0.35f * l.stemH;
            sh.neckSlope = 0.0f;
            sh.head = l.headC;
            break;
        }
    }
    return l;
}

// --- the builder -------------------------------------------------------------------------------

class Builder {
public:
    Builder(const CreatureDef& def, int look, std::uint32_t features, const MaterialLookup& layerOf)
        : def_(def), look_(look), features_(features), layerOf_(layerOf), l_(layoutOf(def)) {
        seed_ = engine::hashCombine(engine::hashString(def.id), static_cast<std::uint32_t>(look));
    }

    CreatureBuild build() {
        out_.shape = l_.shape;
        switch (def_.plan) {
            case BodyPlan::Quadruped: quadruped(); break;
            case BodyPlan::Bird: bird(); break;
            case BodyPlan::Blob: blob(); break;
            case BodyPlan::Mushroom: mushroom(); break;
        }
        out_.mesh.bounds(out_.shape.boundsMin, out_.shape.boundsMax);
        return std::move(out_);
    }

private:
    // --- paints ---
    Surface flat(Pal c) const { return engine::flatSurface(engine::toRgba8(color(c))); }
    Surface paint(const Dye& d, float tile = 0.5f) const {
        if (d.kind == Dye::Kind::Material) {
            const int layer = layerOf_ ? layerOf_(d.material) : -1;
            return layer >= 0 ? engine::texturedSurface(layer, tile) : flat(Pal::Stone);
        }
        return flat(d.color);
    }
    Surface part(CreaturePart p, float tile = 0.5f) const { return paint(def_.paint(p, look_), tile); }
    // A feature, if this individual has it.
    const CreatureFeature* has(CreatureFeatureKind kind) const {
        for (std::size_t i = 0; i < def_.features.size() && i < 32; ++i) {
            if (def_.features[i].kind == kind && (features_ & (1u << i))) return &def_.features[i];
        }
        return nullptr;
    }
    Surface featurePaint(const CreatureFeature& f, CreaturePart fallback) const {
        return f.paint ? paint(*f.paint) : part(fallback);
    }
    float dice(std::uint32_t salt) const { return engine::unitFloat(engine::hashCombine(seed_, salt)); }

    // --- appending ---
    void add(int bone, const MeshData& m, const Mat4& transform = {}, std::uint8_t flags = 0) {
        out_.mesh.append(m, transform, bone, flags);
    }
    void ellipsoid(int bone, Vec3 c, Vec3 r, const Surface& s, std::uint8_t flags = 0) {
        MeshData m;
        const int seg = segmentsFor(std::max({r.x, r.y, r.z}));
        m.addEllipsoid(c, r, s, seg, std::max(6, seg * 2 / 3));
        add(bone, m, {}, flags);
    }
    // An ellipsoid in a frame (radii along the frame's axes).
    void ellipsoid(int bone, const Mat4& frame, Vec3 r, const Surface& s, std::uint8_t flags = 0) {
        MeshData m;
        const int seg = segmentsFor(std::max({r.x, r.y, r.z}));
        m.addEllipsoid({}, r, s, seg, std::max(6, seg * 2 / 3));
        add(bone, m, frame, flags);
    }
    // A capsule-like ellipsoid from a to b.
    void limb(int bone, Vec3 a, Vec3 b, float radius, const Surface& s, std::uint8_t flags = 0) {
        const Vec3 d = b - a;
        const float len = engine::length(d);
        if (len < 1e-4f) return ellipsoid(bone, a, {radius, radius, radius}, s, flags);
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
    // Builds the right side (+x) with `build`, then mirrors what it added onto the left,
    // moving vertices bound to boneR to boneL.
    template <typename Fn>
    void bothSides(int boneR, int boneL, Fn build) {
        const std::size_t first = out_.mesh.vertices.size();
        const std::size_t firstIndex = out_.mesh.indices.size();
        build();
        const std::size_t last = out_.mesh.vertices.size(), lastIndex = out_.mesh.indices.size();
        const auto offset = static_cast<std::uint32_t>(last - first);
        for (std::size_t i = first; i < last; ++i) {
            engine::SkinnedVertex v = out_.mesh.vertices[i];
            v.position.x = -v.position.x;
            v.normal.x = -v.normal.x;
            if (boneR >= 0 && v.bone == static_cast<std::uint8_t>(boneR)) v.bone = static_cast<std::uint8_t>(boneL);
            if (boneR >= 0 && v.bone2 == static_cast<std::uint8_t>(boneR)) v.bone2 = static_cast<std::uint8_t>(boneL);
            out_.mesh.vertices.push_back(v);
        }
        for (std::size_t i = firstIndex; i + 2 < lastIndex; i += 3) {  // a mirror flips the winding back
            out_.mesh.indices.push_back(out_.mesh.indices[i] + offset);
            out_.mesh.indices.push_back(out_.mesh.indices[i + 2] + offset);
            out_.mesh.indices.push_back(out_.mesh.indices[i + 1] + offset);
        }
    }
    int bone(const char* name, int parent, Vec3 modelPivot) {
        const Vec3 parentPivot = parent >= 0 ? out_.rig.restPivot(parent) : Vec3{};
        return out_.rig.addBone(name, parent, modelPivot - parentPivot);
    }

    // --- faces ---
    // Big round eyes with a glint, and blushing cheeks, on a head of radius r around `c`:
    // `yaw` from straight ahead, `pitch` up. Built on the right and mirrored.
    void face(int bone, Vec3 c, Vec3 radii, float yaw, float pitch, float size, bool blush) {
        const float r = std::min({radii.x, radii.y, radii.z});
        bothSides(-1, -1, [&] {
            const Vec3 dir{std::sin(yaw) * std::cos(pitch), std::sin(pitch), -std::cos(yaw) * std::cos(pitch)};
            const Vec3 at = c + dir * radii * 0.96f;
            const Mat4 f = facingFrame(at, dir);
            const Dye eyes = def_.paint(CreaturePart::Eyes, look_);
            ellipsoid(bone, f, Vec3{0.15f, 0.2f, 0.07f} * r * size, paint(eyes), kDetail);
            ellipsoid(bone, f * engine::translation(Vec3{-0.04f, 0.075f, 0.05f} * r * size),
                      Vec3{0.055f, 0.06f, 0.04f} * r * size, flat(Pal::Cream), kDetail);
            if (blush) {
                const float by = yaw + 0.22f, bp = pitch - 0.3f;
                const Vec3 bd{std::sin(by) * std::cos(bp), std::sin(bp), -std::cos(by) * std::cos(bp)};
                ellipsoid(bone, facingFrame(c + bd * radii * 0.97f, bd), Vec3{0.12f, 0.065f, 0.04f} * r * size,
                          flat(Pal::Pink), kDetail);
            }
        });
    }
    bool blushes() const { return !(def_.temper == Temper::Aggressive && def_.plan == BodyPlan::Quadruped); }

    // --- quadrupeds ---
    void quadruped() {
        CreatureBones& b = out_.shape.bones;
        const Layout& l = l_;
        const float hr = l.headR;
        b.root = bone("root", -1, l.bodyC);
        b.body = bone("body", b.root, l.bodyC);
        b.neck = bone("neck", b.body, l.neckBase);
        b.head = bone("head", b.neck, l.neckTop);
        const CreatureFeature* ears = has(CreatureFeatureKind::Ears);
        if (ears) {
            const Vec3 pivot = earPivot(static_cast<CreatureEars>(ears->shape));
            b.earL = bone("ear_l", b.head, {-pivot.x, pivot.y, pivot.z});
            b.earR = bone("ear_r", b.head, pivot);
        }
        b.legFL = bone("leg_fl", b.root, l.legPivot[0]);
        b.legFR = bone("leg_fr", b.root, l.legPivot[1]);
        b.legBL = bone("leg_bl", b.root, l.legPivot[2]);
        b.legBR = bone("leg_br", b.root, l.legPivot[3]);
        const CreatureFeature* tail = has(CreatureFeatureKind::Tail);
        if (tail) {
            b.tail1 = bone("tail_1", b.body, l.tailPivot);
            const auto shape = static_cast<CreatureTail>(tail->shape);
            if (shape == CreatureTail::Bushy || shape == CreatureTail::Thin) {
                b.tail2 = bone("tail_2", b.tail1, l.tailPivot + tailDir(shape) * tailLength(*tail) * 0.55f);
            }
        }

        // Body, with wool or a belly patch.
        const CreatureFeature* wool = has(CreatureFeatureKind::Wool);
        const Surface bodyPaint = wool ? featurePaint(*wool, CreaturePart::Wool) : part(CreaturePart::Body);
        ellipsoid(b.body, engine::translation(l.bodyC) * l.tiltM, l.bodyR, bodyPaint);
        if (wool) woolPuffs(*wool);
        if (!wool && !(def_.paint(CreaturePart::Belly, look_) == def_.paint(CreaturePart::Body, look_))) {
            ellipsoid(b.body, engine::translation(l.toBody(Vec3{0.0f, -0.22f, -0.42f} * l.bodyR)) * l.tiltM,
                      l.bodyR * Vec3{0.74f, 0.74f, 0.62f}, part(CreaturePart::Belly), kDetail);
        }
        if (const CreatureFeature* spots = has(CreatureFeatureKind::Spots)) bodySpots(*spots);

        // Neck and mane.
        const float neckLength = engine::length(l.neckTop - l.neckBase);
        if (neckLength > 0.03f) {
            limb(b.neck, l.neckBase - l.neckDir * (0.25f * l.neckR), l.neckTop, l.neckR,
                 wool ? bodyPaint : part(CreaturePart::Body));
        }
        if (const CreatureFeature* mane = has(CreatureFeatureKind::Mane)) {
            const float m = mane->size;
            ellipsoid(b.body, l.neckBase + l.neckDir * (0.15f * neckLength) + Vec3{0.0f, -0.05f, 0.02f} * l.s,
                      Vec3{l.bodyR.x * 0.98f, l.bodyR.y * 0.72f, l.bodyR.y * 0.6f} * m,
                      featurePaint(*mane, CreaturePart::Mane));
        }

        // Head, snout and face.
        ellipsoid(b.head, l.headC, Vec3{hr, hr * 0.95f, hr * 1.02f}, part(CreaturePart::Head));
        if (wool) {
            const Surface w = featurePaint(*wool, CreaturePart::Wool);
            ellipsoid(b.head, l.headC + Vec3{0.0f, 0.72f, 0.12f} * hr, Vec3{0.42f, 0.3f, 0.4f} * hr, w);
            ellipsoid(b.head, l.headC + Vec3{0.28f, 0.6f, 0.2f} * hr, Vec3{0.3f, 0.26f, 0.3f} * hr, w);
            ellipsoid(b.head, l.headC + Vec3{-0.28f, 0.6f, 0.2f} * hr, Vec3{0.3f, 0.26f, 0.3f} * hr, w);
        }
        const CreatureFeature* nose = has(CreatureFeatureKind::Nose);
        const CreatureNose noseShape = nose ? static_cast<CreatureNose>(nose->shape) : CreatureNose::Button;
        if (def_.body.snout > 0.05f) {
            ellipsoid(b.head, l.snoutC, l.snoutR, part(CreaturePart::Snout));
            const Vec3 tip = l.snoutC + Vec3{0.0f, 0.15f * l.snoutR.y, -0.9f * l.snoutR.z};
            if (noseShape == CreatureNose::Pig) {
                const Vec3 disc = l.snoutC + Vec3{0.0f, 0.0f, -0.92f * l.snoutR.z};
                ellipsoid(b.head, disc, Vec3{0.78f * l.snoutR.x, 0.72f * l.snoutR.y, 0.14f * hr}, part(CreaturePart::Snout));
                bothSides(-1, -1, [&] {
                    ellipsoid(b.head, disc + Vec3{0.3f * l.snoutR.x, 0.0f, -0.12f * hr}, Vec3{0.07f, 0.1f, 0.04f} * hr,
                              flat(Pal::Black), kDetail);
                });
            } else {
                ellipsoid(b.head, tip, Vec3{0.2f, 0.14f, 0.12f} * hr, flat(Pal::Black), kDetail);
            }
        }
        face(b.head, l.headC, Vec3{hr, hr * 0.95f, hr * 1.02f}, 0.6f, 0.12f, 1.0f, blushes());
        if (ears) quadrupedEars(*ears);
        if (const CreatureFeature* horns = has(CreatureFeatureKind::Horns)) quadrupedHorns(*horns);
        if (const CreatureFeature* beard = has(CreatureFeatureKind::Beard)) {
            ellipsoid(b.head, l.snoutC + Vec3{0.0f, -0.55f * l.snoutR.y - 0.1f * hr, 0.25f * l.snoutR.z},
                      Vec3{0.14f, 0.26f, 0.12f} * hr * beard->size, featurePaint(*beard, CreaturePart::Wool));
        }

        // Legs, hooves or paws.
        const Surface legs = part(CreaturePart::Legs), feet = part(CreaturePart::Feet);
        const float th = l.legRadius;
        for (int i = 0; i < 2; ++i) {  // front, back
            const int boneR = i == 0 ? b.legFR : b.legBR;
            const int boneL = i == 0 ? b.legFL : b.legBL;
            const Vec3 pivot = l.legPivot[i == 0 ? 1 : 3];
            const float feetLength = i == 0 ? 1.0f : def_.body.feet;
            bothSides(boneR, boneL, [&] {
                const Vec3 foot{pivot.x, th * 0.9f, pivot.z};
                limb(boneR, pivot, foot, th, legs);
                ellipsoid(boneR, Vec3{pivot.x, th * 0.62f, pivot.z - th * 0.2f * feetLength},
                          Vec3{th * 1.15f, th * 0.66f, th * 1.3f * feetLength}, feet);
            });
        }

        if (tail) quadrupedTail(*tail);
    }

    Vec3 earPivot(CreatureEars shape) const {
        const float hr = l_.headR;
        switch (shape) {
            case CreatureEars::Round: return l_.headC + Vec3{0.6f, 0.62f, 0.08f} * hr;
            case CreatureEars::Pointed: return l_.headC + Vec3{0.5f, 0.7f, 0.1f} * hr;
            case CreatureEars::Long: return l_.headC + Vec3{0.32f, 0.82f, 0.12f} * hr;
            case CreatureEars::Floppy: return l_.headC + Vec3{0.78f, 0.35f, 0.05f} * hr;
        }
        return l_.headC;
    }

    void quadrupedEars(const CreatureFeature& f) {
        const CreatureBones& b = out_.shape.bones;
        const float hr = l_.headR * f.size;
        const auto shape = static_cast<CreatureEars>(f.shape);
        const Vec3 pivot = earPivot(shape);
        const Surface ear = featurePaint(f, CreaturePart::Ears), inner = part(CreaturePart::Inner);
        bothSides(b.earR, b.earL, [&] {
            switch (shape) {
                case CreatureEars::Round: {
                    const Mat4 frame = facingFrame(pivot + Vec3{0.05f, 0.1f, 0.0f} * hr, {0.25f, 0.2f, -1.0f});
                    ellipsoid(b.earR, frame, Vec3{0.26f, 0.26f, 0.12f} * hr, ear);
                    ellipsoid(b.earR, frame * engine::translation(Vec3{0.0f, 0.0f, 0.06f} * hr), Vec3{0.15f, 0.15f, 0.06f} * hr,
                              inner, kDetail);
                    break;
                }
                case CreatureEars::Pointed: {
                    const Vec3 dir{0.4f, 1.0f, 0.08f};
                    taper(b.earR, pivot - engine::normalize(dir) * 0.1f * hr, dir, 0.72f * hr, 0.26f * hr, 0.0f, ear,
                          {0.0f, 0.0f, -1.0f}, 0.5f);
                    taper(b.earR, pivot + Vec3{0.0f, 0.02f, -0.07f} * hr, dir, 0.5f * hr, 0.15f * hr, 0.0f, inner,
                          {0.0f, 0.0f, -1.0f}, 0.4f, kDetail);
                    break;
                }
                case CreatureEars::Long: {
                    const Vec3 dir = engine::normalize(Vec3{0.18f, 1.0f, 0.14f});
                    const float len = 1.35f * hr;
                    ellipsoid(b.earR, orient(pivot + dir * (0.45f * len), dir), {0.21f * hr, 0.55f * len, 0.11f * hr}, ear);
                    ellipsoid(b.earR, orient(pivot + dir * (0.48f * len) + Vec3{0.0f, 0.0f, -0.06f} * hr, dir),
                              {0.12f * hr, 0.42f * len, 0.06f * hr}, inner, kDetail);
                    break;
                }
                case CreatureEars::Floppy: {
                    const Vec3 dir = engine::normalize(Vec3{1.0f, -0.45f, 0.12f});
                    const float len = 0.8f * hr;
                    const Mat4 frame = orient(pivot + dir * (0.42f * len), dir, {0.0f, 0.15f, -1.0f});
                    ellipsoid(b.earR, frame, {0.22f * hr, 0.55f * len, 0.1f * hr}, ear);
                    ellipsoid(b.earR, frame * engine::translation(Vec3{0.0f, 0.02f, -0.06f} * hr),
                              {0.12f * hr, 0.38f * len, 0.05f * hr}, inner, kDetail);
                    break;
                }
            }
        });
    }

    void quadrupedHorns(const CreatureFeature& f) {
        const CreatureBones& b = out_.shape.bones;
        const Layout& l = l_;
        const float hr = l.headR * f.size;
        const Vec3 h = l.headC;
        const Surface horn = featurePaint(f, CreaturePart::Horns);
        bothSides(-1, -1, [&] {
            switch (static_cast<CreatureHorns>(f.shape)) {
                case CreatureHorns::Nubs:
                    taper(b.head, h + Vec3{0.38f, 0.72f, 0.05f} * l.headR, {0.35f, 1.0f, 0.15f}, 0.32f * hr, 0.11f * hr,
                          0.0f, horn);
                    break;
                case CreatureHorns::Curled: {
                    // A spiral of overlapping balls around the ear: up, back, down and forward.
                    const int n = 14;
                    const float r0 = 0.42f * hr;
                    const Vec3 center = h + Vec3{0.0f, 0.26f * l.headR, 0.08f * l.headR};
                    for (int i = 0; i < n; ++i) {
                        const float t = static_cast<float>(i) / static_cast<float>(n - 1);
                        const float a = t * 1.7f * engine::kPi;
                        const float r = r0 * (1.0f - 0.42f * t);
                        const Vec3 p = center + Vec3{(0.62f + 0.22f * t) * l.headR, r * std::cos(a), r * std::sin(a)};
                        const float br = (0.19f - 0.09f * t) * hr;
                        ellipsoid(b.head, p, {br, br, br}, horn);
                    }
                    break;
                }
                case CreatureHorns::Antlers: {
                    const Vec3 base = h + Vec3{0.3f, 0.78f, 0.08f} * l.headR;
                    const Vec3 beam = engine::normalize(Vec3{0.85f, 1.0f, 0.3f});
                    const float len = 1.6f * hr;
                    taper(b.head, base, beam, len, 0.13f * hr, 0.08f * hr, horn);
                    const Vec3 tines[] = {{0.1f, 0.7f, -0.7f}, {0.2f, 0.9f, -0.4f}, {0.6f, 0.8f, 0.2f}};
                    const float at[] = {0.3f, 0.65f, 0.97f};
                    for (int i = 0; i < 3; ++i) {
                        taper(b.head, base + beam * (len * at[i]), tines[i], (i == 2 ? 0.5f : 0.58f) * hr, 0.09f * hr,
                              0.0f, horn);
                    }
                    break;
                }
                case CreatureHorns::Swept: {
                    const Vec3 base = h + Vec3{0.3f, 0.72f, 0.0f} * l.headR;
                    const Vec3 d1 = engine::normalize(Vec3{0.2f, 1.0f, 0.5f});
                    const float l1 = 0.45f * hr;
                    taper(b.head, base, d1, l1, 0.11f * hr, 0.075f * hr, horn);
                    taper(b.head, base + d1 * (l1 * 0.92f), {0.25f, 0.35f, 1.0f}, 0.42f * hr, 0.08f * hr, 0.0f, horn);
                    break;
                }
                case CreatureHorns::Tusks: {
                    const Vec3 base = l.snoutC + Vec3{0.62f * l.snoutR.x, -0.25f * l.snoutR.y, -0.2f * l.snoutR.z};
                    taper(b.head, base, {0.4f, 1.0f, -0.35f}, 0.32f * hr, 0.07f * hr, 0.0f, horn, {0.0f, 0.0f, -1.0f}, 1.0f,
                          kDetail);
                    break;
                }
            }
        });
    }

    Vec3 tailDir(CreatureTail shape) const {
        switch (shape) {
            case CreatureTail::Bushy: return engine::normalize(Vec3{0.0f, -0.45f, 1.0f});
            case CreatureTail::Thin: return engine::normalize(Vec3{0.0f, -1.0f, 0.3f});
            default: return engine::normalize(Vec3{0.0f, 0.6f, 1.0f});
        }
    }
    float tailLength(const CreatureFeature& f) const {
        const auto shape = static_cast<CreatureTail>(f.shape);
        const float body = 2.0f * l_.bodyR.z;
        switch (shape) {
            case CreatureTail::Bushy: return 0.62f * body * f.size;
            case CreatureTail::Thin: return 1.1f * l_.bodyR.y * f.size;
            default: return 0.2f * body * f.size;
        }
    }

    void quadrupedTail(const CreatureFeature& f) {
        const CreatureBones& b = out_.shape.bones;
        const Layout& l = l_;
        const auto shape = static_cast<CreatureTail>(f.shape);
        const Surface tail = featurePaint(f, CreaturePart::Tail);
        const Vec3 p = l.tailPivot;
        const Vec3 d = tailDir(shape);
        const float len = tailLength(f);
        const float base = std::min(l.bodyR.x, l.bodyR.y);
        switch (shape) {
            case CreatureTail::Puff: {
                const float r = 0.32f * base * f.size;
                const CreatureFeature* wool = has(CreatureFeatureKind::Wool);
                ellipsoid(b.tail1, p + Vec3{0.0f, 0.2f * r, 0.45f * r}, {r, r, r},
                          f.paint ? tail : (wool ? featurePaint(*wool, CreaturePart::Wool) : tail));
                break;
            }
            case CreatureTail::Short: {
                const Mat4 frame = orient(p + d * (0.35f * len), d, {0.0f, -1.0f, 0.0f});
                ellipsoid(b.tail1, frame, {0.26f * base * f.size, 0.6f * len, 0.16f * base * f.size}, tail);
                ellipsoid(b.tail1, frame * engine::translation(Vec3{0.0f, 0.05f * len, 0.06f * base}),
                          {0.18f * base * f.size, 0.45f * len, 0.1f * base * f.size}, part(CreaturePart::Belly), kDetail);
                break;
            }
            case CreatureTail::Bushy: {
                const float r = 0.36f * base * f.size;
                const Vec3 mid = p + d * (0.55f * len);
                ellipsoid(b.tail1, orient(p + d * (0.3f * len), d), {r * 0.85f, 0.38f * len, r * 0.85f}, tail);
                ellipsoid(b.tail2, orient(mid + d * (0.18f * len), d), {r, 0.3f * len, r}, tail);
                ellipsoid(b.tail2, orient(mid + d * (0.42f * len), d), {r * 0.72f, 0.16f * len, r * 0.72f},
                          part(CreaturePart::Belly));
                break;
            }
            case CreatureTail::Thin: {
                const Vec3 mid = p + d * (0.55f * len);
                limb(b.tail1, p, mid, 0.05f * base * f.size + 0.008f, tail);
                limb(b.tail2, mid, p + d * len, 0.045f * base * f.size + 0.008f, tail);
                const float r = 0.13f * base * f.size + 0.02f;
                ellipsoid(b.tail2, p + d * (len + 0.4f * r), {r, r * 1.4f, r}, part(CreaturePart::Spots));
                break;
            }
            case CreatureTail::Curly: {
                const float r = 0.09f * base * f.size + 0.01f;
                for (int i = 0; i < 6; ++i) {
                    const float a = static_cast<float>(i) * 0.95f;
                    const float rad = 0.6f * len * (1.0f - 0.08f * static_cast<float>(i));
                    const Vec3 q = p + Vec3{0.25f * rad * std::sin(a), rad * (0.3f + 0.5f * std::sin(a)), rad * (0.5f + 0.5f * std::cos(a))};
                    ellipsoid(b.tail1, q, {r, r, r}, tail);
                }
                break;
            }
            case CreatureTail::Fan: {
                for (int i = -1; i <= 1; ++i) {
                    const Vec3 dir = engine::normalize(Vec3{0.4f * static_cast<float>(i), 1.0f, 0.7f});
                    ellipsoid(b.tail1, orient(p + dir * (0.4f * len), dir, {0.0f, 0.0f, 1.0f}),
                              {0.22f * base, 0.55f * len, 0.07f * base}, tail);
                }
                break;
            }
        }
    }

    // Puffy wool: balls spread over the body (a golden spiral, upper part).
    void woolPuffs(const CreatureFeature& f) {
        const Layout& l = l_;
        const Surface wool = featurePaint(f, CreaturePart::Wool);
        const int count = 16;
        const float golden = engine::kPi * (3.0f - std::sqrt(5.0f));
        const float base = std::min(l.bodyR.x, l.bodyR.y);
        for (int i = 0; i < count; ++i) {
            const float y = 0.95f - 1.25f * (static_cast<float>(i) + 0.5f) / static_cast<float>(count);  // 0.95 .. -0.3
            const float ring = std::sqrt(std::max(0.0f, 1.0f - y * y));
            const float a = golden * static_cast<float>(i);
            const Vec3 unit{ring * std::cos(a), y, ring * std::sin(a)};
            const Vec3 at = l.toBody(unit * l.bodyR * 0.82f);
            const float r = base * (0.36f + 0.1f * dice(100u + static_cast<std::uint32_t>(i))) * f.size;
            ellipsoid(out_.shape.bones.body, at, {r, r * 0.92f, r}, wool);
        }
    }

    // Patches (a cow's) or dots (a fawn's) on the body, laid on its surface.
    void bodySpots(const CreatureFeature& f) {
        const Layout& l = l_;
        const Surface spot = featurePaint(f, CreaturePart::Spots);
        const bool dots = static_cast<CreatureSpots>(f.shape) == CreatureSpots::Dots;
        const int count = dots ? 10 : 6;
        for (int i = 0; i < count; ++i) {
            const auto salt = static_cast<std::uint32_t>(200 + i * 4);
            // Upper half and sides, spread along the body.
            const float along = dots ? (static_cast<float>(i) / static_cast<float>(count - 1)) * 1.4f - 0.7f
                                     : (dice(salt) * 1.6f - 0.8f);
            const float around = dots ? (i % 2 == 0 ? 0.35f : -0.35f) + (dice(salt + 1) - 0.5f) * 0.3f
                                      : (dice(salt + 1) - 0.5f) * 2.6f;
            const float up = dots ? 0.75f : 0.1f + 0.7f * dice(salt + 2);
            Vec3 unit{std::sin(around) * std::sqrt(std::max(0.0f, 1.0f - up * up)), up, along};
            unit = engine::normalize(unit);
            const Vec3 local = unit * l.bodyR;
            const Vec3 normal = engine::normalize(Vec3{unit.x / l.bodyR.x, unit.y / l.bodyR.y, unit.z / l.bodyR.z});
            const Vec3 at = l.toBody(local);
            const Vec3 n = engine::transformDir(l.tiltM, normal);
            const float size = dots ? 0.07f * std::min(l.bodyR.x, l.bodyR.y) : (0.22f + 0.14f * dice(salt + 3)) *
                                                                                    std::min(l.bodyR.x, l.bodyR.y);
            ellipsoid(out_.shape.bones.body, facingFrame(at - n * (0.25f * size), n), {size * 1.3f, size, size * 0.4f},
                      spot, kDetail);
        }
    }

    // --- birds ---
    void bird() {
        CreatureBones& b = out_.shape.bones;
        const Layout& l = l_;
        const float hr = l.headR;
        b.root = bone("root", -1, l.bodyC);
        b.body = bone("body", b.root, l.bodyC);
        b.neck = bone("neck", b.body, l.neckBase);
        b.head = bone("head", b.neck, l.neckTop);
        b.wingL = bone("wing_l", b.body, {-l.wingPivot.x, l.wingPivot.y, l.wingPivot.z});
        b.wingR = bone("wing_r", b.body, l.wingPivot);
        b.tail1 = bone("tail_1", b.body, l.tailPivot);
        b.legFL = bone("leg_l", b.root, l.legPivot[0]);
        b.legFR = bone("leg_r", b.root, l.legPivot[1]);

        const Surface body = part(CreaturePart::Body);
        ellipsoid(b.body, engine::translation(l.bodyC) * l.tiltM, l.bodyR, body);
        if (!(def_.paint(CreaturePart::Belly, look_) == def_.paint(CreaturePart::Body, look_))) {
            ellipsoid(b.body, engine::translation(l.toBody(Vec3{0.0f, -0.25f, -0.35f} * l.bodyR)) * l.tiltM,
                      l.bodyR * Vec3{0.78f, 0.72f, 0.7f}, part(CreaturePart::Belly), kDetail);
        }
        const float neckLength = engine::length(l.neckTop - l.neckBase);
        if (neckLength > 0.02f) limb(b.neck, l.neckBase, l.neckTop + l.neckDir * (0.3f * hr), l.neckR, part(CreaturePart::Head));
        ellipsoid(b.head, l.headC, {hr, hr, hr}, part(CreaturePart::Head));

        // Beak or bill.
        const CreatureFeature* nose = has(CreatureFeatureKind::Nose);
        const Surface beak = part(CreaturePart::Beak);
        if (nose && static_cast<CreatureNose>(nose->shape) == CreatureNose::Bill) {
            ellipsoid(b.head, l.snoutC, l.snoutR * Vec3{1.0f, 1.0f, nose->size}, beak);
        } else {
            taper(b.head, l.headC + Vec3{0.0f, -0.12f, -0.78f} * hr, {0.0f, -0.2f, -1.0f}, 0.52f * hr * def_.body.snout,
                  0.27f * hr, 0.0f, beak, {0.0f, 1.0f, 0.0f}, 0.8f);
        }
        if (const CreatureFeature* comb = has(CreatureFeatureKind::Comb)) {
            const Surface c = featurePaint(*comb, CreaturePart::Comb);
            const float k = comb->size;
            for (int i = 0; i < 3; ++i) {
                const float z = (-0.38f + 0.3f * static_cast<float>(i)) * hr;
                const float r = (0.2f - 0.03f * static_cast<float>(i)) * hr * k;
                ellipsoid(b.head, l.headC + Vec3{0.0f, 0.88f * hr + 0.4f * r, z}, {0.55f * r, r, r}, c);
            }
            ellipsoid(b.head, l.headC + Vec3{0.0f, -0.6f, -0.62f} * hr, Vec3{0.1f, 0.18f, 0.1f} * hr * k, c, kDetail);
        }
        face(b.head, l.headC, {hr, hr, hr}, 0.72f, 0.12f, 0.9f, true);

        // Wings, tail.
        const Surface wing = part(CreaturePart::Tail);
        bothSides(b.wingR, b.wingL, [&] {
            const Vec3 c = l.wingPivot + engine::transformDir(l.tiltM, Vec3{0.06f * l.bodyR.x, -0.42f * l.bodyR.y, 0.38f * l.bodyR.z});
            ellipsoid(b.wingR, engine::translation(c) * l.tiltM * engine::rotationZ(-0.12f),
                      {0.24f * l.bodyR.x, 0.58f * l.bodyR.y, 0.76f * l.bodyR.z}, wing);
        });
        if (const CreatureFeature* tail = has(CreatureFeatureKind::Tail)) {
            const float len = 0.9f * l.bodyR.y * tail->size;
            const Surface t = featurePaint(*tail, CreaturePart::Tail);
            for (int i = -1; i <= 1; ++i) {
                const Vec3 dir = engine::normalize(Vec3{0.38f * static_cast<float>(i), 1.0f, 0.75f});
                ellipsoid(b.tail1, orient(l.tailPivot + dir * (0.4f * len), dir, {0.0f, 0.0f, 1.0f}),
                          {0.2f * l.bodyR.x, 0.55f * len, 0.08f * l.bodyR.x}, t);
            }
        }

        // Legs with three toes.
        const Surface feet = part(CreaturePart::Feet);
        const float th = l.legRadius;
        bothSides(b.legFR, b.legFL, [&] {
            const Vec3 pivot = l.legPivot[1];
            const Vec3 foot{pivot.x, th * 0.8f, pivot.z - 0.01f};
            limb(b.legFR, pivot, foot, th, part(CreaturePart::Legs));
            for (int t = -1; t <= 1; ++t) {
                const Vec3 dir = engine::normalize(Vec3{0.5f * static_cast<float>(t), 0.0f, -1.0f});
                ellipsoid(b.legFR, orient(foot + dir * (1.6f * th) + Vec3{0.0f, -0.25f * th, 0.0f}, dir),
                          {0.75f * th, 1.9f * th, 0.55f * th}, feet);
            }
        });
    }

    // --- blobs ---
    // The gumdrop's radius at height y (0..blobH).
    static std::vector<Vec2> blobProfile(float r, float h) {
        return {{0.0f, h},          {0.42f * r, 0.97f * h}, {0.72f * r, 0.85f * h}, {0.92f * r, 0.62f * h},
                {r, 0.38f * h},     {0.97f * r, 0.18f * h}, {0.86f * r, 0.05f * h}, {0.62f * r, 0.0f},
                {0.0f, -0.01f * h}};
    }
    static float blobRadiusAt(const std::vector<Vec2>& profile, float y) {
        for (std::size_t i = 0; i + 1 < profile.size(); ++i) {
            const Vec2 a = profile[i], b = profile[i + 1];
            if (y <= a.y && y >= b.y) {
                const float t = a.y - b.y > 1e-5f ? (a.y - y) / (a.y - b.y) : 0.0f;
                return engine::lerp(a.x, b.x, t);
            }
        }
        return 0.0f;
    }

    void blob() {
        CreatureBones& b = out_.shape.bones;
        const Layout& l = l_;
        b.root = bone("root", -1, {0.0f, 0.0f, 0.0f});
        b.body = bone("body", b.root, {0.0f, 0.0f, 0.0f});
        const float r = l.blobR, h = l.blobH;
        const std::vector<Vec2> profile = blobProfile(r, h);
        MeshData m;
        m.addLathe(profile, part(CreaturePart::Body), 22);
        add(b.body, m);

        // Face on the front: eyes, a little mouth, cheeks; a glossy highlight up top.
        const float eyeY = 0.5f * h;
        bothSides(-1, -1, [&] {
            const float yaw = 0.34f;
            const float er = blobRadiusAt(profile, eyeY);
            const Vec3 dir{std::sin(yaw), 0.18f, -std::cos(yaw)};
            const Vec3 at{std::sin(yaw) * er, eyeY, -std::cos(yaw) * er};
            const Mat4 f = facingFrame(at, dir);
            ellipsoid(b.body, f, Vec3{0.11f, 0.15f, 0.05f} * r, part(CreaturePart::Eyes), kDetail);
            ellipsoid(b.body, f * engine::translation(Vec3{-0.03f, 0.055f, 0.035f} * r), Vec3{0.04f, 0.045f, 0.03f} * r,
                      flat(Pal::Cream), kDetail);
            const float cy = 0.36f * h, cyaw = 0.58f;
            const float cr = blobRadiusAt(profile, cy);
            const Vec3 cdir{std::sin(cyaw), 0.1f, -std::cos(cyaw)};
            ellipsoid(b.body, facingFrame({std::sin(cyaw) * cr, cy, -std::cos(cyaw) * cr}, cdir),
                      Vec3{0.1f, 0.055f, 0.03f} * r, flat(Pal::Pink), kDetail);
        });
        const float my = 0.37f * h;
        const float mr = blobRadiusAt(profile, my);
        ellipsoid(b.body, facingFrame({0.0f, my, -mr}, {0.0f, 0.1f, -1.0f}), Vec3{0.06f, 0.035f, 0.03f} * r,
                  flat(Pal::Black), kDetail);
        const float hy = 0.8f * h, hyaw = -0.55f;
        const float hrr = blobRadiusAt(profile, hy);
        ellipsoid(b.body, facingFrame({std::sin(hyaw) * hrr, hy, -std::cos(hyaw) * hrr}, {std::sin(hyaw), 0.9f, -std::cos(hyaw)}),
                  Vec3{0.14f, 0.08f, 0.04f} * r, flat(Pal::Cream), kDetail);
        if (const CreatureFeature* ears = has(CreatureFeatureKind::Ears)) {  // a slime cat
            const Surface ear = featurePaint(*ears, CreaturePart::Body);
            bothSides(-1, -1, [&] {
                taper(b.body, {0.42f * r, 0.78f * h, 0.0f}, {0.5f, 1.0f, 0.0f}, 0.32f * r * ears->size, 0.2f * r, 0.0f, ear,
                      {0.0f, 0.0f, -1.0f}, 0.6f);
            });
        }
    }

    // --- mushrooms ---
    void mushroom() {
        CreatureBones& b = out_.shape.bones;
        const Layout& l = l_;
        b.root = bone("root", -1, l.bodyC);
        b.body = bone("body", b.root, {0.0f, l.feetH, 0.0f});
        b.cap = bone("cap", b.body, l.capPivot);
        b.legFL = bone("foot_l", b.root, l.legPivot[0]);
        b.legFR = bone("foot_r", b.root, l.legPivot[1]);

        const float sr = l.stemR, sh = l.stemH, y0 = l.feetH;
        const std::vector<Vec2> stem = {{0.0f, y0 + sh},          {0.8f * sr, y0 + 0.98f * sh}, {0.9f * sr, y0 + 0.8f * sh},
                                        {1.05f * sr, y0 + 0.45f * sh}, {sr, y0 + 0.15f * sh},  {0.85f * sr, y0},
                                        {0.0f, y0 - 0.01f}};
        MeshData m;
        m.addLathe(stem, part(CreaturePart::Body), 16);
        add(b.body, m);

        const float cr = l.capR, ch = 0.62f * l.capR;
        const Vec3 cp = l.capPivot;
        const std::vector<Vec2> cap = {{0.0f, ch},        {0.45f * cr, 0.94f * ch}, {0.78f * cr, 0.7f * ch},
                                       {0.97f * cr, 0.32f * ch}, {cr, 0.1f * ch},   {0.9f * cr, -0.04f * ch},
                                       {0.55f * cr, -0.08f * ch}, {0.0f, -0.02f * ch}};
        MeshData capMesh;
        capMesh.addLathe(cap, part(CreaturePart::Cap), 22);
        add(b.cap, capMesh, engine::translation(cp));
        // Spots on the cap.
        const Surface spot = part(CreaturePart::Spots);
        for (int i = 0; i < 6; ++i) {
            const float a = static_cast<float>(i) * 1.15f + 0.3f;
            const float up = i == 0 ? 1.0f : 0.55f;
            const float rr = i == 0 ? 0.0f : 0.68f;
            const Vec3 local{std::cos(a) * rr * cr, ch * up, std::sin(a) * rr * cr};
            const Vec3 n = engine::normalize(Vec3{local.x / (cr * cr), local.y / (ch * ch), local.z / (cr * cr)});
            ellipsoid(b.cap, facingFrame(cp + local, n), Vec3{0.17f, 0.15f, 0.05f} * cr, spot, kDetail);
        }
        face(b.body, {0.0f, y0 + 0.55f * sh, 0.0f}, {sr * 1.03f, sr * 1.03f, sr * 1.03f}, 0.42f, 0.0f, 1.25f, true);
        // Feet.
        bothSides(b.legFR, b.legFL, [&] {
            ellipsoid(b.legFR, l.legPivot[1] + Vec3{0.08f * sr, -0.45f * l.feetH, -0.15f * sr},
                      {0.42f * sr, 0.55f * l.feetH + 0.01f, 0.55f * sr}, part(CreaturePart::Feet));
        });
    }

    const CreatureDef& def_;
    int look_ = 0;
    std::uint32_t features_ = 0;
    const MaterialLookup& layerOf_;
    Layout l_;
    std::uint32_t seed_ = 0;
    CreatureBuild out_;
};

}  // namespace

CreatureShape creatureShape(const CreatureDef& def) {
    CreatureShape shape = layoutOf(def).shape;
    // Bones by role, as buildCreature numbers them (no geometry needed).
    CreatureBones& b = shape.bones;
    switch (def.plan) {
        case BodyPlan::Quadruped: {
            int next = 0;
            b.root = next++, b.body = next++, b.neck = next++, b.head = next++;
            if (def.feature(CreatureFeatureKind::Ears)) b.earL = next++, b.earR = next++;
            b.legFL = next++, b.legFR = next++, b.legBL = next++, b.legBR = next++;
            if (const CreatureFeature* tail = def.feature(CreatureFeatureKind::Tail)) {
                b.tail1 = next++;
                const auto t = static_cast<CreatureTail>(tail->shape);
                if (t == CreatureTail::Bushy || t == CreatureTail::Thin) b.tail2 = next++;
            }
            break;
        }
        case BodyPlan::Bird:
            b.root = 0, b.body = 1, b.neck = 2, b.head = 3, b.wingL = 4, b.wingR = 5, b.tail1 = 6, b.legFL = 7, b.legFR = 8;
            break;
        case BodyPlan::Blob: b.root = 0, b.body = 1; break;
        case BodyPlan::Mushroom: b.root = 0, b.body = 1, b.cap = 2, b.legFL = 3, b.legFR = 4; break;
    }
    const float r = shape.radius;
    shape.boundsMin = {-r, 0.0f, -0.5f * shape.length};
    shape.boundsMax = {r, shape.height, 0.5f * shape.length};
    return shape;
}

std::uint32_t rollFeatures(const CreatureDef& def, std::uint32_t hash) {
    std::uint32_t bits = 0;
    for (std::size_t i = 0; i < def.features.size() && i < 32; ++i) {
        const float chance = def.features[i].chance;
        if (chance >= 1.0f || engine::unitFloat(engine::hashCombine(hash, static_cast<std::uint32_t>(i) + 77u)) < chance) {
            bits |= 1u << i;
        }
    }
    return bits;
}

std::uint32_t allFeatures(const CreatureDef& def) {
    const std::size_t n = std::min<std::size_t>(def.features.size(), 32);
    return n >= 32 ? 0xffffffffu : (1u << n) - 1u;
}

CreatureBuild buildCreature(const CreatureDef& def, int look, std::uint32_t features, const MaterialLookup& layerOf) {
    return Builder(def, look, features, layerOf).build();
}

}  // namespace rpg
