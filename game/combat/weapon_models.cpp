#include "game/combat/weapon_models.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <unordered_map>
#include <vector>

#include "engine/math/mat4.h"
#include "engine/math/scalar.h"
#include "game/palette.h"

namespace rpg {
namespace {

using engine::MeshData;
using engine::Surface;
using engine::Vec2;
using engine::Vec3;

constexpr float kShellInset = 0.0025f;  // the outline shell sits this far inside the faces
constexpr float kTile = 0.35f;          // weapon textures repeat every 35 cm
constexpr float kWeaponScale = 1.2f;

// Paints: a material from data/materials.txt, or the fallback palette color. A part's
// material comes from the item's `look` when it names one, else the class's default.
struct Paints {
    const MaterialLookup& layerOf;
    WeaponLook look;
    Surface operator()(const char* material, Pal fallback) const {
        const int layer = layerOf ? layerOf(material) : -1;
        return layer >= 0 ? engine::texturedSurface(layer, kTile) : engine::flatSurface(engine::toRgba8(color(fallback)));
    }
    Surface part(const std::string& chosen, const char* material, Pal fallback) const {
        return (*this)(chosen.empty() ? material : chosen.c_str(), fallback);
    }
    Surface metal(const char* material, Pal fallback) const { return part(look.metal, material, fallback); }
    Surface wood() const { return part(look.wood, "handle", Pal::Bark); }
    Surface grip() const { return part(look.grip, "grip_wrap", Pal::Umber); }
    Surface trim(const char* material, Pal fallback) const { return part(look.trim, material, fallback); }
    Surface gem() const { return part(look.gem, "gem", Pal::Lavender); }
    Surface flat(Pal c) const { return engine::flatSurface(engine::toRgba8(color(c))); }
};

// A ring of `sides` corners around `center` (radii rx, rz), in the order MeshData's
// shapes use (side faces between two rings come out counter-clockwise from outside).
std::vector<Vec3> ring(Vec3 center, float rx, float rz, int sides, float phase) {
    std::vector<Vec3> out;
    for (int k = 0; k < sides; ++k) {
        const float a = phase + engine::kTwoPi * static_cast<float>(k) / static_cast<float>(sides);
        out.push_back(center + Vec3{rx * std::cos(a), 0.0f, -rz * std::sin(a)});
    }
    return out;
}

// A flat-shaded solid between two rings along +Y (blades, handles, heads). A top radius of
// 0 makes a point.
void loft(MeshData& m, Vec3 c0, float rx0, float rz0, Vec3 c1, float rx1, float rz1, int sides, float phase,
          const Surface& s, bool capBottom = true, bool capTop = true) {
    const std::vector<Vec3> b = ring(c0, rx0, rz0, sides, phase);
    const bool point = rx1 <= 0.0f && rz1 <= 0.0f;
    const std::vector<Vec3> t = ring(c1, rx1, rz1, sides, phase);
    for (int k = 0; k < sides; ++k) {
        const auto i = static_cast<std::size_t>(k), j = static_cast<std::size_t>((k + 1) % sides);
        if (point) {
            m.addTriangle(b[i], b[j], c1, s);
        } else {
            m.addPolygon(std::array<Vec3, 4>{b[i], b[j], t[j], t[i]}, s);
        }
    }
    if (capTop && !point) m.addPolygon(t, s);
    if (capBottom) {
        std::vector<Vec3> r(b.rbegin(), b.rend());
        m.addPolygon(r, s);
    }
}

// A box between two heights whose cross-section can shrink (rectangular, axis-aligned).
void block(MeshData& m, Vec3 c0, Vec2 h0, Vec3 c1, Vec2 h1, const Surface& s) {
    // A square ring of 4 at 45 degrees has its corners at radius * (cos 45, sin 45).
    const float k = std::sqrt(2.0f);
    loft(m, c0, h0.x * k, h0.y * k, c1, h1.x * k, h1.y * k, 4, engine::kPi * 0.25f, s);
}

// Everything a weapon is made of, scaled up a little (chibi hands hold oversized
// weapons), then outlined and bound to bone 0.
WeaponModelData finish(const MeshData& flat, WeaponModelData out) {
    MeshData scaled;
    scaled.append(flat, engine::scaling({kWeaponScale, kWeaponScale, kWeaponScale}));
    out.mesh.append(scaled, 0, engine::kVertexNoOutline);
    out.mesh.append(smoothShell(scaled, kShellInset), 0, 0);
    out.flat = std::move(scaled);
    out.trailBase *= kWeaponScale;
    out.trailTip *= kWeaponScale;
    out.stringTop *= kWeaponScale;
    out.stringBottom *= kWeaponScale;
    return out;
}

// --- forged parts: built from the shape the anvil gave the piece --------------------------------
//
// The shape (ItemStack::shape) is the bar seen from the side on the anvil: its thickness in
// cells along its length in columns, the handle end first. Each forgeable class maps it onto
// the part the anvil shapes, at a scale that makes its target in data/forging.txt come out
// as the designed part: a well-forged piece looks like the design, a lumpy one is lumpy.

// A cross-section of a forged part along +Y: its middle, and its half-widths across (x) and
// through (z). No size: a point.
struct Ring {
    Vec3 c;
    float rx = 0.0f, rz = 0.0f;
};

// Rings along +Y lofted into one closed solid (capped at both ends, or a point where the
// last ring has no size), four-sided: a diamond (blades), or a rectangle whose half sides
// are rx and rz (heads).
void chain(MeshData& m, const std::vector<Ring>& rings, bool rectangle, const Surface& s) {
    const float k = rectangle ? std::sqrt(2.0f) : 1.0f;
    const float phase = rectangle ? engine::kPi * 0.25f : 0.0f;
    for (std::size_t i = 0; i + 1 < rings.size(); ++i) {
        const Ring& a = rings[i];
        const Ring& b = rings[i + 1];
        loft(m, a.c, a.rx * k, a.rz * k, b.c, b.rx * k, b.rz * k, 4, phase, s, i == 0, i + 2 == rings.size());
    }
}

// Where along the shape (u: 0 the handle end .. 1 the far end) a part's rings go: from
// `from` (what's before it is hidden in the grip or the socket), at every column's middle,
// to the end.
std::vector<float> samplesFrom(float from) {
    std::vector<float> u{std::clamp(from, 0.0f, 0.9f)};
    for (int k = 0; k < kShapeColumns; ++k) {
        const float c = (static_cast<float>(k) + 0.5f) / static_cast<float>(kShapeColumns);
        if (c > u.back() + 0.01f) u.push_back(c);
    }
    u.push_back(1.0f);
    return u;
}

// How long a forged part is: its columns at `column` meters each, kept within 0.75-1.3 of
// the design's `design` columns (its target's length).
float partLength(const ForgedShape& s, float column, float design) {
    return std::clamp(static_cast<float>(s.length), 0.75f * design, 1.3f * design) * column;
}

// A forged blade (swords, daggers, the spear's head) along +Y: the shape's thickness is
// its width (x), its middle a bend across, its bevel a keener edge (thinner through z).
struct BladeScale {
    float start;     // where the shape's handle end is (the tang's end, inside the grip)
    float column;    // meters per forge column along the blade
    float cell;      // meters per cell of thickness across it
    float from;      // where the blade shows: out of the guard (or the spear's lashing)
    float design;    // the target's length in forge columns
    float through;   // the blade's thickness (z) per width (x)
    float maxCells;  // wider than this many cells is kept to it
};
// The targets: the sword's 38 columns (8 of tang), the dagger's 22 (6), the spear head's
// 22 (8 of socket): drawn at about the models' scale, so the tang fills the grip.
constexpr BladeScale kSwordBlade{-0.08f, 0.0195f, 0.0225f, 0.115f, 38.0f, 0.36f, 8.0f};
constexpr BladeScale kDaggerBlade{-0.06f, 0.0168f, 0.018f, 0.078f, 22.0f, 0.33f, 8.0f};
constexpr BladeScale kSpearHead{0.771f, 0.0186f, 0.0167f, 0.92f, 22.0f, 0.28f, 10.0f};

// Builds it; returns the tip (the middle of its far end).
Vec3 forgedBlade(MeshData& m, const ForgedShape& s, const BladeScale& k, const Surface& surface) {
    const float length = partLength(s, k.column, k.design);
    const std::vector<float> at = samplesFrom((k.from - k.start) / length);
    const float straight = s.at(at.front()).center;  // the blade leaves the guard straight
    std::vector<Ring> rings;
    for (const float u : at) {
        const ForgedShape::Sample p = s.at(u);
        Ring r;
        r.c = {-(p.center - straight) * k.cell, k.start + u * length, 0.0f};
        r.rx = std::max(0.5f * std::min(p.thick, k.maxCells) * k.cell, 0.003f);
        r.rz = std::clamp(r.rx * k.through, 0.005f, 0.024f) * (1.2f - 0.3f * p.edge);
        rings.push_back(r);
    }
    if (s.at(1.0f).thick < 2.0f) rings.back().rx = rings.back().rz = 0.0f;  // drawn to a point; else a blunt end
    chain(m, rings, false, surface);
    return rings.back().c;
}

// A forged head across the top of a handle (axes, hammers, pickaxes), built along +Y and
// turned to lie along -Z (forward), at height `y`: its far end forward. What the handle's
// fittings and the trail need of it.
struct ForgedHead {
    float backBottom = 0.0f, backTop = 0.0f;  // the head's height where the handle goes through
    Vec3 trailBase, trailTip;
};

// +Y forward (-Z), +Z up, at height y.
engine::Mat4 headFrame(float y) {
    return engine::translation({0.0f, y, 0.0f}) * engine::rotationX(-engine::kPi * 0.5f);
}

Vec3 headPoint(const Ring& r, float y) {
    return {r.c.x, y + r.c.z, -r.c.y};
}

// Where the handle goes through a head: the ring nearest build height 0.
const Ring& atHandle(const std::vector<Ring>& rings) {
    const auto best = std::min_element(rings.begin(), rings.end(), [](const Ring& a, const Ring& b) {
        return std::fabs(a.c.y) < std::fabs(b.c.y);
    });
    return *best;
}

ForgedHead finishHead(MeshData& m, const std::vector<Ring>& rings, float y, float trailFrom, const Surface& s) {
    MeshData head;
    chain(head, rings, true, s);
    m.append(head, headFrame(y));
    const Ring& handle = atHandle(rings);
    ForgedHead out;
    out.backBottom = y + handle.c.z - handle.rz;
    out.backTop = y + handle.c.z + handle.rz;
    const Ring& tip = rings.back();
    out.trailTip = headPoint(tip, y);
    // The trail's base: the ring nearest `trailFrom` of the way out.
    const float along = rings.front().c.y + (tip.c.y - rings.front().c.y) * trailFrom;
    const auto base = std::min_element(rings.begin(), rings.end(), [&](const Ring& a, const Ring& b) {
        return std::fabs(a.c.y - along) < std::fabs(b.c.y - along);
    });
    out.trailBase = headPoint(*base, y);
    return out;
}

// The axe: from the eye around the handle (its back 3 cm behind it) out to the edge, the
// shape's thickness its height and its middle how the beard droops; it thins toward the
// edge, more where it was beveled. Target: 16 columns, 6 cells at the eye, 10 at the edge.
ForgedHead forgedAxeHead(MeshData& m, const ForgedShape& s, float y, const Surface& surface) {
    constexpr float kColumn = 0.0144f, kCell = 0.022f;
    const float length = partLength(s, kColumn, 16.0f);
    const float level = s.at(0.0f).center;
    std::vector<Ring> rings;
    for (const float u : samplesFrom(0.0f)) {
        const ForgedShape::Sample p = s.at(u);
        Ring r;
        r.c = {0.0f, -0.03f + u * length, 0.01f - (p.center - level) * kCell};
        r.rx = engine::lerp(0.035f, 0.012f, u) * (1.0f - 0.45f * p.edge);
        r.rz = std::max(0.5f * std::min(p.thick, 13.0f) * kCell, 0.006f);
        rings.push_back(r);
    }
    return finishHead(m, rings, y, 0.55f, surface);
}

// The hammer: a block through the handle, back (+Z) to front (-Z), the shape's thickness
// its height and width (square), its middle a bend. Target: 14 columns, 8 cells at the faces.
ForgedHead forgedHammerHead(MeshData& m, const ForgedShape& s, float y, const Surface& surface) {
    constexpr float kColumn = 0.0286f, kCell = 0.025f;
    const float length = partLength(s, kColumn, 14.0f);
    const float level = s.at(0.5f).center;
    std::vector<Ring> rings;
    for (const float u : samplesFrom(0.0f)) {
        const ForgedShape::Sample p = s.at(u);
        Ring r;
        r.c = {0.0f, (u - 0.5f) * length, -(p.center - level) * kCell};
        r.rx = r.rz = std::max(0.5f * std::min(p.thick, 12.0f) * kCell, 0.01f);
        rings.push_back(r);
    }
    return finishHead(m, rings, y, 0.62f, surface);
}

// The pickaxe: a bar through the eye, its first half the short back (+Z), its second the
// long point forward (-Z), the shape's thickness a square bar, its middle the curve down.
// Target: 36 columns, bent, 4 cells at the eye and 1 at the tips.
ForgedHead forgedPickHead(MeshData& m, const ForgedShape& s, float y, const Surface& surface) {
    constexpr float kCell = 0.018f;
    const float scale = std::clamp(static_cast<float>(s.length) / 36.0f, 0.75f, 1.3f);
    const float back = 0.12f * scale, front = 0.27f * scale;
    const float level = s.at(0.5f).center;
    std::vector<Ring> rings;
    for (const float u : samplesFrom(0.0f)) {
        const ForgedShape::Sample p = s.at(u);
        Ring r;
        r.c = {0.0f, u < 0.5f ? -back * (1.0f - 2.0f * u) : front * (2.0f * u - 1.0f), -(p.center - level) * kCell};
        r.rx = r.rz = std::max(0.5f * std::min(p.thick, 8.0f) * kCell, 0.003f);
        rings.push_back(r);
    }
    if (s.at(1.0f).thick < 2.0f) rings.back().rx = rings.back().rz = 0.0f;  // drawn to a point
    return finishHead(m, rings, y, 0.8f, surface);
}

WeaponModelData sword(const Paints& paint, const ForgedShape* forged) {
    MeshData m;
    const Surface blade = paint.metal("wood_light", Pal::Sand);
    const Surface trim = paint.trim("handle", Pal::Ochre);
    const Surface grip = paint.grip();
    // Grip, pommel, a chunky guard, then the blade: a flattened diamond tapering to a point.
    loft(m, {0, -0.08f, 0}, 0.024f, 0.024f, {0, 0.075f, 0}, 0.022f, 0.022f, 6, 0.0f, grip);
    m.addIcosphere({0, -0.1f, 0}, {0.036f, 0.032f, 0.036f}, trim);
    block(m, {0, 0.075f, 0}, {0.095f, 0.032f}, {0, 0.115f, 0}, {0.085f, 0.028f}, trim);
    WeaponModelData out;
    out.trailBase = {0, 0.2f, 0};
    out.trailTip = {0, 0.64f, 0};
    if (forged) {
        out.trailTip = forgedBlade(m, *forged, kSwordBlade, blade) - Vec3{0, 0.02f, 0};
    } else {
        loft(m, {0, 0.115f, 0}, 0.045f, 0.016f, {0, 0.56f, 0}, 0.04f, 0.014f, 4, 0.0f, blade, false, false);
        loft(m, {0, 0.56f, 0}, 0.04f, 0.014f, {0, 0.66f, 0}, 0.0f, 0.0f, 4, 0.0f, blade, false);
    }
    return finish(m, out);
}

WeaponModelData axe(const Paints& paint, const ForgedShape* forged) {
    MeshData m;
    const Surface wood = paint.wood();
    const Surface stone = paint.metal("flint_head", Pal::Stone);
    const Surface lash = paint.grip();
    loft(m, {0, -0.12f, 0}, 0.026f, 0.026f, {0, 0.6f, 0}, 0.024f, 0.024f, 6, 0.0f, wood);
    const float y = 0.5f;
    if (forged) {  // the forged head, lashed on under and over its back
        const ForgedHead head = forgedAxeHead(m, *forged, y, stone);
        loft(m, {0, head.backBottom - 0.04f, 0}, 0.034f, 0.034f, {0, head.backBottom, 0}, 0.034f, 0.034f, 6, 0.0f, lash);
        loft(m, {0, head.backTop, 0}, 0.034f, 0.034f, {0, head.backTop + 0.03f, 0}, 0.032f, 0.032f, 6, 0.0f, lash);
        WeaponModelData out;
        out.trailBase = head.trailBase;
        out.trailTip = head.trailTip;
        return finish(m, out);
    }
    // The head: a wedge sticking out forward (-Z), its edge widening into a crescent.
    std::array<Vec3, 8> c = {
        Vec3{-0.035f, y - 0.05f, 0.03f}, Vec3{0.035f, y - 0.05f, 0.03f}, Vec3{0.035f, y + 0.07f, 0.03f},
        Vec3{-0.035f, y + 0.07f, 0.03f},  // back (+Z), at the handle
        Vec3{-0.006f, y - 0.12f, -0.2f}, Vec3{0.006f, y - 0.12f, -0.2f}, Vec3{0.006f, y + 0.12f, -0.2f},
        Vec3{-0.006f, y + 0.12f, -0.2f},  // the edge (-Z)
    };
    const auto quad = [&](int a, int b, int d, int e) { m.addPolygon(std::array<Vec3, 4>{c[static_cast<std::size_t>(a)], c[static_cast<std::size_t>(b)], c[static_cast<std::size_t>(d)], c[static_cast<std::size_t>(e)]}, stone); };
    quad(0, 1, 2, 3);  // back
    quad(5, 4, 7, 6);  // edge
    quad(1, 5, 6, 2);  // +X side
    quad(4, 0, 3, 7);  // -X side
    quad(3, 2, 6, 7);  // top
    quad(4, 5, 1, 0);  // bottom
    // Lashing around the handle under and over the head.
    loft(m, {0, y - 0.09f, 0}, 0.034f, 0.034f, {0, y - 0.05f, 0}, 0.034f, 0.034f, 6, 0.0f, lash);
    loft(m, {0, y + 0.07f, 0}, 0.034f, 0.034f, {0, y + 0.1f, 0}, 0.032f, 0.032f, 6, 0.0f, lash);
    WeaponModelData out;
    out.trailBase = {0, y, -0.1f};
    out.trailTip = {0, y, -0.21f};
    return finish(m, out);
}

WeaponModelData spear(const Paints& paint, const ForgedShape* forged) {
    MeshData m;
    const Surface wood = paint.wood();
    const Surface stone = paint.metal("flint_head", Pal::Stone);
    const Surface lash = paint.grip();
    loft(m, {0, -0.55f, 0}, 0.02f, 0.02f, {0, 0.92f, 0}, 0.019f, 0.019f, 6, 0.0f, wood);
    loft(m, {0, 0.86f, 0}, 0.027f, 0.027f, {0, 0.94f, 0}, 0.025f, 0.025f, 6, 0.0f, lash);
    WeaponModelData out;
    out.trailBase = {0, 0.85f, 0};
    out.trailTip = {0, 1.16f, 0};
    if (forged) {  // the forged head, its socket inside the lashing
        out.trailTip = forgedBlade(m, *forged, kSpearHead, stone) - Vec3{0, 0.02f, 0};
    } else {  // a leaf-shaped point: widening, then tapering to the tip
        loft(m, {0, 0.92f, 0}, 0.022f, 0.012f, {0, 1.0f, 0}, 0.05f, 0.014f, 4, 0.0f, stone, true, false);
        loft(m, {0, 1.0f, 0}, 0.05f, 0.014f, {0, 1.18f, 0}, 0.0f, 0.0f, 4, 0.0f, stone, false);
    }
    loft(m, {0, -0.6f, 0}, 0.016f, 0.016f, {0, -0.55f, 0}, 0.021f, 0.021f, 6, 0.0f, lash);  // butt cap
    return finish(m, out);
}

WeaponModelData dagger(const Paints& paint, const ForgedShape* forged) {
    MeshData m;
    const Surface steel = paint.metal("blade", Pal::StoneLight);
    const Surface trim = paint.trim("handle", Pal::Ochre);
    const Surface grip = paint.grip();
    loft(m, {0, -0.06f, 0}, 0.022f, 0.022f, {0, 0.05f, 0}, 0.02f, 0.02f, 6, 0.0f, grip);
    m.addIcosphere({0, -0.075f, 0}, {0.03f, 0.026f, 0.03f}, trim);
    block(m, {0, 0.05f, 0}, {0.06f, 0.024f}, {0, 0.078f, 0}, {0.052f, 0.02f}, trim);
    WeaponModelData out;
    out.trailBase = {0, 0.12f, 0};
    out.trailTip = {0, 0.3f, 0};
    if (forged) {
        out.trailTip = forgedBlade(m, *forged, kDaggerBlade, steel) - Vec3{0, 0.01f, 0};
    } else {
        loft(m, {0, 0.078f, 0}, 0.036f, 0.012f, {0, 0.24f, 0}, 0.03f, 0.011f, 4, 0.0f, steel, false, false);
        loft(m, {0, 0.24f, 0}, 0.03f, 0.011f, {0, 0.31f, 0}, 0.0f, 0.0f, 4, 0.0f, steel, false);
    }
    return finish(m, out);
}

WeaponModelData hammer(const Paints& paint, const ForgedShape* forged) {
    MeshData m;
    const Surface wood = paint.wood();
    const Surface stone = paint.metal("flint_head", Pal::Stone);
    const Surface band = paint.grip();
    loft(m, {0, -0.14f, 0}, 0.027f, 0.027f, {0, 0.5f, 0}, 0.026f, 0.026f, 6, 0.0f, wood);
    loft(m, {0, -0.16f, 0}, 0.03f, 0.03f, {0, -0.1f, 0}, 0.032f, 0.032f, 6, 0.0f, band);
    const float y = 0.53f;
    if (forged) {  // the forged head, a collar around the handle under it
        const ForgedHead head = forgedHammerHead(m, *forged, y, stone);
        loft(m, {0, head.backBottom - 0.035f, 0}, 0.034f, 0.034f, {0, head.backBottom, 0}, 0.034f, 0.034f, 6, 0.0f, band);
        WeaponModelData out;
        out.trailBase = head.trailBase;
        out.trailTip = head.trailTip;
        return finish(m, out);
    }
    // A big block of a head with beveled striking faces front (-Z) and back (+Z).
    block(m, {0, y - 0.1f, -0.12f}, {0.1f, 0.06f}, {0, y + 0.1f, -0.12f}, {0.1f, 0.06f}, stone);
    block(m, {0, y - 0.1f, 0.07f}, {0.1f, 0.13f}, {0, y + 0.1f, 0.07f}, {0.1f, 0.13f}, stone);
    block(m, {0, y - 0.08f, -0.19f}, {0.08f, 0.012f}, {0, y + 0.08f, -0.19f}, {0.08f, 0.012f}, stone);
    loft(m, {0, y - 0.115f, -0.03f}, 0.115f, 0.24f, {0, y - 0.1f, -0.03f}, 0.115f, 0.24f, 4, engine::kPi * 0.25f,
         band);
    WeaponModelData out;
    out.trailBase = {0, y, -0.05f};
    out.trailTip = {0, y, -0.2f};
    return finish(m, out);
}

WeaponModelData bow(const Paints& paint) {
    MeshData m;
    const Surface wood = paint.wood();
    const Surface grip = paint.grip();
    // The stave curves back toward the archer (+Z) at the tips, in segments.
    constexpr int kSegments = 8;
    constexpr float kHalf = 0.46f, kBend = 0.13f;
    const auto at = [&](float y) {
        const float u = y / kHalf;
        return Vec3{0.0f, y, kBend * u * u};
    };
    for (int i = 0; i < kSegments; ++i) {
        const float y0 = -kHalf + 2.0f * kHalf * static_cast<float>(i) / kSegments;
        const float y1 = -kHalf + 2.0f * kHalf * static_cast<float>(i + 1) / kSegments;
        const float w0 = 0.024f - 0.012f * std::fabs(y0) / kHalf, w1 = 0.024f - 0.012f * std::fabs(y1) / kHalf;
        loft(m, at(y0), w0, w0 * 0.8f, at(y1), w1, w1 * 0.8f, 5, 0.0f, wood, i == 0, i == kSegments - 1);
    }
    loft(m, {0, -0.07f, 0}, 0.03f, 0.028f, {0, 0.07f, 0}, 0.03f, 0.028f, 6, 0.0f, grip);
    if (!paint.look.trim.empty()) {  // metal-fitted bows: capped tips and bands around the grip
        const Surface trim = paint.trim("trim_gold", Pal::Ochre);
        for (const float sy : {-1.0f, 1.0f}) {
            const Vec3 a = at(sy * (kHalf - 0.07f)), b = at(sy * kHalf);
            loft(m, sy > 0.0f ? a : b, 0.017f, 0.015f, sy > 0.0f ? b : a, 0.017f, 0.015f, 5, 0.0f, trim);
            loft(m, {0, sy * 0.07f - 0.012f, 0}, 0.034f, 0.032f, {0, sy * 0.07f + 0.012f, 0}, 0.034f, 0.032f, 6, 0.0f, trim);
        }
    }
    WeaponModelData out;
    out.trailBase = out.trailTip = {};
    out.stringTop = at(kHalf - 0.01f);
    out.stringBottom = at(-kHalf + 0.01f);
    return finish(m, out);
}

WeaponModelData staff(const Paints& paint) {
    MeshData m;
    const Surface wood = paint.wood();
    const Surface gem = paint.gem();
    const Surface band = paint.grip();
    const Surface gold = paint.trim("trim_gold", Pal::Ochre);
    loft(m, {0, -0.5f, 0}, 0.02f, 0.02f, {0, 0.7f, 0}, 0.024f, 0.024f, 6, 0.0f, wood);
    loft(m, {0, -0.04f, 0}, 0.027f, 0.027f, {0, 0.1f, 0}, 0.027f, 0.027f, 6, 0.0f, band);
    // A cup of three prongs holding a big faceted gem.
    loft(m, {0, 0.68f, 0}, 0.028f, 0.028f, {0, 0.74f, 0}, 0.05f, 0.05f, 6, 0.0f, gold);
    for (int k = 0; k < 3; ++k) {
        const float a = engine::kTwoPi * static_cast<float>(k) / 3.0f + 0.5f;
        const Vec3 base{0.04f * std::cos(a), 0.74f, 0.04f * std::sin(a)};
        const Vec3 tip{0.055f * std::cos(a), 0.86f, 0.055f * std::sin(a)};
        loft(m, base, 0.012f, 0.012f, tip, 0.0f, 0.0f, 4, a, gold);
    }
    m.addIcosphere({0, 0.81f, 0}, {0.062f, 0.075f, 0.062f}, gem, 1);
    WeaponModelData out;
    out.trailBase = {0, 0.62f, 0};
    out.trailTip = {0, 0.84f, 0};
    return finish(m, out);
}

WeaponModelData pickaxe(const Paints& paint, const ForgedShape* forged) {
    MeshData m;
    const Surface wood = paint.wood();
    const Surface stone = paint.metal("flint_head", Pal::Stone);
    const Surface lash = paint.grip();
    loft(m, {0, -0.12f, 0}, 0.026f, 0.026f, {0, 0.6f, 0}, 0.024f, 0.024f, 6, 0.0f, wood);
    // The head across the top of the handle: a short blunt back (+Z) and a long point
    // curving down a little toward the front (-Z), where it strikes.
    const float y = 0.54f;
    block(m, {0, y - 0.045f, 0.0f}, {0.038f, 0.05f}, {0, y + 0.045f, 0.0f}, {0.038f, 0.05f}, stone);
    loft(m, {0, y - 0.08f, 0}, 0.033f, 0.033f, {0, y - 0.045f, 0}, 0.033f, 0.033f, 6, 0.0f, lash);
    if (forged) {  // the forged bar through the eye
        const ForgedHead head = forgedPickHead(m, *forged, y, stone);
        WeaponModelData out;
        out.trailBase = head.trailBase;
        out.trailTip = head.trailTip;
        return finish(m, out);
    }
    const auto bar = [&](Vec3 a, Vec3 b, float ha, float hb) {  // a tapering square bar from a to b (in the YZ plane)
        const Vec3 d = b - a;
        const float len = engine::length(d);
        MeshData piece;
        block(piece, {0, 0, 0}, {ha, ha}, {0, len, 0}, {hb, hb}, stone);
        m.append(piece, engine::translation(a) * engine::rotationX(std::atan2(d.z, d.y)));  // +Y onto d
    };
    bar({0, y, -0.04f}, {0, y - 0.02f, -0.17f}, 0.036f, 0.026f);
    bar({0, y - 0.02f, -0.17f}, {0, y - 0.07f, -0.27f}, 0.026f, 0.004f);
    bar({0, y, 0.04f}, {0, y - 0.01f, 0.12f}, 0.034f, 0.02f);
    WeaponModelData out;
    out.trailBase = {0, y - 0.02f, -0.14f};
    out.trailTip = {0, y - 0.07f, -0.27f};
    return finish(m, out);
}

}  // namespace

MeshData smoothShell(const MeshData& flat, float inset) {
    MeshData out;
    // Weld by position (to a tenth of a millimeter).
    struct Key {
        long long x, y, z;
        bool operator==(const Key&) const = default;
    };
    struct KeyHash {
        std::size_t operator()(const Key& k) const {
            return static_cast<std::size_t>(k.x * 73856093LL ^ k.y * 19349663LL ^ k.z * 83492791LL);
        }
    };
    const auto keyOf = [](Vec3 p) {
        return Key{std::llround(p.x * 1e4f), std::llround(p.y * 1e4f), std::llround(p.z * 1e4f)};
    };
    std::unordered_map<Key, std::uint32_t, KeyHash> index;
    std::vector<std::vector<Vec3>> normals;  // distinct face normals meeting at each welded vertex
    std::vector<std::uint32_t> remap(flat.vertices.size());
    for (std::size_t i = 0; i < flat.vertices.size(); ++i) {
        const engine::LitVertex& v = flat.vertices[i];
        const auto [it, added] = index.emplace(keyOf(v.position), static_cast<std::uint32_t>(out.vertices.size()));
        if (added) {
            out.vertices.push_back(v);
            normals.emplace_back();
        }
        remap[i] = it->second;
        std::vector<Vec3>& list = normals[it->second];
        bool known = false;
        for (const Vec3& n : list) known = known || engine::dot(n, v.normal) > 0.995f;
        if (!known) list.push_back(v.normal);
    }
    for (std::size_t i = 0; i < out.vertices.size(); ++i) {
        Vec3 sum;
        for (const Vec3& n : normals[i]) sum += n;
        const Vec3 n = engine::length(sum) > 1e-5f ? engine::normalize(sum) : Vec3{0.0f, 1.0f, 0.0f};
        out.vertices[i].normal = n;
        out.vertices[i].position -= n * inset;
    }
    out.indices.reserve(flat.indices.size());
    for (const std::uint32_t i : flat.indices) out.indices.push_back(remap[i]);
    return out;
}

bool forgedModel(WeaponClass weapon) {
    switch (weapon) {
        case WeaponClass::Sword:
        case WeaponClass::Axe:
        case WeaponClass::Spear:
        case WeaponClass::Dagger:
        case WeaponClass::Hammer:
        case WeaponClass::Pickaxe: return true;
        case WeaponClass::Bow:
        case WeaponClass::Staff:
        case WeaponClass::None: break;
    }
    return false;
}

engine::Mat4 weaponLyingDown(WeaponClass weapon, const MeshData& flat) {
    const bool blade = weapon == WeaponClass::Sword || weapon == WeaponClass::Dagger || weapon == WeaponClass::Spear;
    const engine::Mat4 turn = blade ? engine::rotationX(-0.5f * engine::kPi) : engine::rotationZ(0.5f * engine::kPi);
    Vec3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
    for (const engine::LitVertex& v : flat.vertices) {
        const Vec3 p = engine::transformPoint(turn, v.position);
        lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
        hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
    }
    if (flat.vertices.empty()) return turn;
    return engine::translation({-0.5f * (lo.x + hi.x), -lo.y, -0.5f * (lo.z + hi.z)}) * turn;
}

WeaponModelData buildWeaponModel(const ItemDef& item, const MaterialLookup& layerOf, const ForgedShape& shape) {
    const Paints paint{layerOf, item.look};
    const ForgedShape* forged = !shape.empty() && forgedModel(item.weapon) ? &shape : nullptr;
    switch (item.weapon) {
        case WeaponClass::Sword: return sword(paint, forged);
        case WeaponClass::Axe: return axe(paint, forged);
        case WeaponClass::Spear: return spear(paint, forged);
        case WeaponClass::Dagger: return dagger(paint, forged);
        case WeaponClass::Hammer: return hammer(paint, forged);
        case WeaponClass::Bow: return bow(paint);
        case WeaponClass::Staff: return staff(paint);
        case WeaponClass::Pickaxe: return pickaxe(paint, forged);
        case WeaponClass::None: break;
    }
    return {};
}

MeshData buildArrowModel(const MaterialLookup& layerOf) {
    const Paints paint{layerOf, {}};
    MeshData m;
    const Surface wood = paint("handle", Pal::Bark);
    const Surface stone = paint.flat(Pal::Slate);
    const Surface feather = engine::doubleSided(paint.flat(Pal::Rose));
    const Surface feather2 = engine::doubleSided(paint.flat(Pal::Cream));
    // Built along +Y, then laid along -Z. Chunky, so it reads in flight.
    loft(m, {0, 0.0f, 0}, 0.016f, 0.016f, {0, 0.5f, 0}, 0.016f, 0.016f, 4, 0.0f, wood);
    loft(m, {0, 0.46f, 0}, 0.04f, 0.014f, {0, 0.6f, 0}, 0.0f, 0.0f, 4, 0.0f, stone);
    for (int k = 0; k < 3; ++k) {
        const float a = engine::kTwoPi * static_cast<float>(k) / 3.0f;
        const Vec3 out{std::cos(a), 0.0f, std::sin(a)};
        m.addQuad(Vec3{0, 0.01f, 0}, out * 0.055f + Vec3{0, 0.03f, 0}, out * 0.045f + Vec3{0, 0.15f, 0}, Vec3{0, 0.17f, 0},
                  k == 0 ? feather : feather2);
    }
    MeshData laid;
    laid.append(m, engine::translation({0.0f, 0.0f, 0.3f}) * engine::rotationX(-engine::kPi * 0.5f));
    return laid;
}

}  // namespace rpg
