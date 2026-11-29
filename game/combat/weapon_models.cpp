#include "game/combat/weapon_models.h"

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
    out.trailBase *= kWeaponScale;
    out.trailTip *= kWeaponScale;
    out.stringTop *= kWeaponScale;
    out.stringBottom *= kWeaponScale;
    return out;
}

WeaponModelData sword(const Paints& paint) {
    MeshData m;
    const Surface blade = paint.metal("wood_light", Pal::Sand);
    const Surface trim = paint.trim("handle", Pal::Ochre);
    const Surface grip = paint.grip();
    // Grip, pommel, a chunky guard, then the blade: a flattened diamond tapering to a point.
    loft(m, {0, -0.08f, 0}, 0.024f, 0.024f, {0, 0.075f, 0}, 0.022f, 0.022f, 6, 0.0f, grip);
    m.addIcosphere({0, -0.1f, 0}, {0.036f, 0.032f, 0.036f}, trim);
    block(m, {0, 0.075f, 0}, {0.095f, 0.032f}, {0, 0.115f, 0}, {0.085f, 0.028f}, trim);
    loft(m, {0, 0.115f, 0}, 0.045f, 0.016f, {0, 0.56f, 0}, 0.04f, 0.014f, 4, 0.0f, blade, false, false);
    loft(m, {0, 0.56f, 0}, 0.04f, 0.014f, {0, 0.66f, 0}, 0.0f, 0.0f, 4, 0.0f, blade, false);
    WeaponModelData out;
    out.trailBase = {0, 0.2f, 0};
    out.trailTip = {0, 0.64f, 0};
    return finish(m, out);
}

WeaponModelData axe(const Paints& paint) {
    MeshData m;
    const Surface wood = paint.wood();
    const Surface stone = paint.metal("flint_head", Pal::Stone);
    const Surface lash = paint.grip();
    loft(m, {0, -0.12f, 0}, 0.026f, 0.026f, {0, 0.6f, 0}, 0.024f, 0.024f, 6, 0.0f, wood);
    // The head: a wedge sticking out forward (-Z), its edge widening into a crescent.
    const float y = 0.5f;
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

WeaponModelData spear(const Paints& paint) {
    MeshData m;
    const Surface wood = paint.wood();
    const Surface stone = paint.metal("flint_head", Pal::Stone);
    const Surface lash = paint.grip();
    loft(m, {0, -0.55f, 0}, 0.02f, 0.02f, {0, 0.92f, 0}, 0.019f, 0.019f, 6, 0.0f, wood);
    loft(m, {0, 0.86f, 0}, 0.027f, 0.027f, {0, 0.94f, 0}, 0.025f, 0.025f, 6, 0.0f, lash);
    // A leaf-shaped point: widening, then tapering to the tip.
    loft(m, {0, 0.92f, 0}, 0.022f, 0.012f, {0, 1.0f, 0}, 0.05f, 0.014f, 4, 0.0f, stone, true, false);
    loft(m, {0, 1.0f, 0}, 0.05f, 0.014f, {0, 1.18f, 0}, 0.0f, 0.0f, 4, 0.0f, stone, false);
    loft(m, {0, -0.6f, 0}, 0.016f, 0.016f, {0, -0.55f, 0}, 0.021f, 0.021f, 6, 0.0f, lash);  // butt cap
    WeaponModelData out;
    out.trailBase = {0, 0.85f, 0};
    out.trailTip = {0, 1.16f, 0};
    return finish(m, out);
}

WeaponModelData dagger(const Paints& paint) {
    MeshData m;
    const Surface steel = paint.metal("blade", Pal::StoneLight);
    const Surface trim = paint.trim("handle", Pal::Ochre);
    const Surface grip = paint.grip();
    loft(m, {0, -0.06f, 0}, 0.022f, 0.022f, {0, 0.05f, 0}, 0.02f, 0.02f, 6, 0.0f, grip);
    m.addIcosphere({0, -0.075f, 0}, {0.03f, 0.026f, 0.03f}, trim);
    block(m, {0, 0.05f, 0}, {0.06f, 0.024f}, {0, 0.078f, 0}, {0.052f, 0.02f}, trim);
    loft(m, {0, 0.078f, 0}, 0.036f, 0.012f, {0, 0.24f, 0}, 0.03f, 0.011f, 4, 0.0f, steel, false, false);
    loft(m, {0, 0.24f, 0}, 0.03f, 0.011f, {0, 0.31f, 0}, 0.0f, 0.0f, 4, 0.0f, steel, false);
    WeaponModelData out;
    out.trailBase = {0, 0.12f, 0};
    out.trailTip = {0, 0.3f, 0};
    return finish(m, out);
}

WeaponModelData hammer(const Paints& paint) {
    MeshData m;
    const Surface wood = paint.wood();
    const Surface stone = paint.metal("flint_head", Pal::Stone);
    const Surface band = paint.grip();
    loft(m, {0, -0.14f, 0}, 0.027f, 0.027f, {0, 0.5f, 0}, 0.026f, 0.026f, 6, 0.0f, wood);
    loft(m, {0, -0.16f, 0}, 0.03f, 0.03f, {0, -0.1f, 0}, 0.032f, 0.032f, 6, 0.0f, band);
    // A big block of a head with beveled striking faces front (-Z) and back (+Z).
    const float y = 0.53f;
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

WeaponModelData pickaxe(const Paints& paint) {
    MeshData m;
    const Surface wood = paint.wood();
    const Surface stone = paint.metal("flint_head", Pal::Stone);
    const Surface lash = paint.grip();
    loft(m, {0, -0.12f, 0}, 0.026f, 0.026f, {0, 0.6f, 0}, 0.024f, 0.024f, 6, 0.0f, wood);
    // The head across the top of the handle: a short blunt back (+Z) and a long point
    // curving down a little toward the front (-Z), where it strikes.
    const float y = 0.54f;
    block(m, {0, y - 0.045f, 0.0f}, {0.038f, 0.05f}, {0, y + 0.045f, 0.0f}, {0.038f, 0.05f}, stone);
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
    loft(m, {0, y - 0.08f, 0}, 0.033f, 0.033f, {0, y - 0.045f, 0}, 0.033f, 0.033f, 6, 0.0f, lash);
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

WeaponModelData buildWeaponModel(const ItemDef& item, const MaterialLookup& layerOf) {
    const Paints paint{layerOf, item.look};
    switch (item.weapon) {
        case WeaponClass::Sword: return sword(paint);
        case WeaponClass::Axe: return axe(paint);
        case WeaponClass::Spear: return spear(paint);
        case WeaponClass::Dagger: return dagger(paint);
        case WeaponClass::Hammer: return hammer(paint);
        case WeaponClass::Bow: return bow(paint);
        case WeaponClass::Staff: return staff(paint);
        case WeaponClass::Pickaxe: return pickaxe(paint);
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
