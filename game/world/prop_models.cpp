#include "game/world/prop_models.h"

#include <algorithm>
#include <array>
#include <cmath>

#include "engine/math/hash.h"
#include "engine/math/mat4.h"
#include "engine/math/scalar.h"
#include "game/palette.h"

namespace rpg {
namespace {

using engine::MeshData;
using engine::Surface;
using engine::Vec3;

// Sway weights at the top of each model (faded to 0 at the base). lit.vert moves weight 1
// by about 10 cm, so these stay small: foliage rustles, it doesn't flap.
constexpr float kCanopySway = 0.6f;
constexpr float kPineSway = 0.3f;
constexpr float kBushSway = 0.3f;
constexpr float kGrassSway = 0.65f;
constexpr float kFlowerSway = 0.55f;
constexpr float kReedSway = 0.8f;
constexpr float kBladeNormalUp = 0.85f;  // thin blades light like the ground they grow from

Surface paint(Pal entry) {
    return engine::flatSurface(engine::toRgba8(color(entry)));
}

struct Palette {
    Surface bark, birch, leaves, leavesLight, blossom, pine, rock, mushroom;
    std::array<Surface, kOreTiers> oreRock, oreCrystal;  // per tier: veined rock, crystals
};

// Per ore tier: the materials and the flat colors they fall back to.
struct OreLook {
    const char* rock;
    const char* crystal;
    Pal fallback;
};
constexpr std::array<OreLook, kOreTiers> kOreLooks = {{
    {"ore_rock_copper", "crystal_copper", Pal::Peach},
    {"ore_rock_iron", "crystal_iron", Pal::Blue},
    {"ore_rock_silver", "crystal_silver", Pal::SkyLight},
    {"ore_rock_gold", "crystal_gold", Pal::Yellow},
    {"ore_rock_moon", "crystal_moon", Pal::Lavender},
}};

Palette makePalette(const MaterialLookup& layerOf) {
    const auto material = [&](std::string_view name, float tileSize, Pal fallback) {
        const int layer = layerOf ? layerOf(name) : -1;
        return layer >= 0 ? engine::texturedSurface(layer, tileSize) : paint(fallback);
    };
    Palette p;
    p.bark = material("bark", 1.0f, Pal::Bark);
    p.birch = material("birch", 1.0f, Pal::Cream);
    // Foliage at the terrain's pixel size (2 m per tile, 16 px/m).
    p.leaves = material("leaves", 2.0f, Pal::Moss);
    p.leavesLight = material("leaves_light", 2.0f, Pal::Grass);
    p.blossom = material("blossom", 2.0f, Pal::Pink);
    p.pine = material("pine", 2.0f, Pal::Forest);
    p.rock = material("boulder", 1.5f, Pal::StoneLight);
    p.mushroom = material("mushroom", 0.25f, Pal::Rose);
    for (std::size_t t = 0; t < kOreLooks.size(); ++t) {
        p.oreRock[t] = material(kOreLooks[t].rock, 1.5f, Pal::Stone);
        p.oreCrystal[t] = material(kOreLooks[t].crystal, 1.0f, kOreLooks[t].fallback);
    }
    return p;
}

// A disc facing down (the underside of a mushroom cap, a pine tier).
void addDiscDown(MeshData& mesh, Vec3 center, float radius, int sides, const Surface& surface) {
    MeshData disc;
    disc.addDisc({}, radius, sides, surface);
    mesh.append(disc, engine::translation(center) * engine::rotationX(engine::kPi));
}

// A cylinder lying along +X, centered on `center`.
void addLyingCylinder(MeshData& mesh, Vec3 center, float radius, float length, int sides, const Surface& surface,
                      bool capped) {
    MeshData cylinder;
    cylinder.addCylinder({0.0f, -0.5f * length, 0.0f}, radius, radius, length, sides, surface, capped);
    // rotationZ(-90 deg) turns +Y into +X.
    mesh.append(cylinder, engine::translation(center) * engine::rotationZ(-0.5f * engine::kPi));
}

// A thin double-sided blade from a base point, `width` wide, leaning toward `tip`.
void addBlade(MeshData& mesh, Vec3 base, Vec3 tip, float width, const Surface& surface) {
    const Vec3 along = engine::normalize(Vec3{tip.x - base.x, 0.0f, tip.z - base.z});
    // Across the lean, or across an arbitrary direction for a straight-up blade.
    Vec3 side = engine::cross(along, {0.0f, 1.0f, 0.0f});
    if (engine::length(side) < 1e-4f) side = {1.0f, 0.0f, 0.0f};
    side = engine::normalize(side) * (0.5f * width);
    mesh.addTriangle(base - side, base + side, tip, engine::doubleSided(surface));
}

// Seeded random numbers for model shapes (fixed per kind/variant).
struct Shape {
    std::uint32_t state;
    float next() {
        state = engine::hash32(state + 0x9e3779b9U);
        return engine::unitFloat(state);
    }
    float range(float lo, float hi) { return lo + (hi - lo) * next(); }
};

// --- trees ------------------------------------------------------------------------

MeshData roundTree(const Palette& p, int variant) {
    MeshData m;
    const Surface leaves = engine::swaying(variant == 1 ? p.leavesLight : (variant == 3 ? p.blossom : p.leaves),
                                           kCanopySway);
    float height = 5.9f;
    switch (variant) {
        case 1: {  // tall and slim, birch bark
            m.addCylinder({}, 0.24f, 0.13f, 4.2f, 6, p.birch, false);
            m.addIcosphere({0.0f, 5.0f, 0.0f}, {1.35f, 2.1f, 1.35f}, leaves, 1, 0.12f, 21);
            m.addIcosphere({0.55f, 3.8f, 0.35f}, {0.8f, 0.75f, 0.8f}, leaves, 0, 0.12f, 22);
            height = 7.1f;
            break;
        }
        case 2: {  // wide, a cluster of three crowns on a forked trunk
            m.addCylinder({}, 0.32f, 0.22f, 3.1f, 6, p.bark, false);
            MeshData branch;
            branch.addCylinder({}, 0.16f, 0.1f, 1.5f, 5, p.bark, false);
            m.append(branch, engine::translation({0.0f, 2.1f, 0.0f}) * engine::rotationZ(-0.6f));
            m.append(branch, engine::translation({0.0f, 2.3f, 0.0f}) * engine::rotationY(2.5f) * engine::rotationZ(-0.5f));
            m.addIcosphere({0.0f, 4.5f, 0.3f}, {1.45f, 1.2f, 1.45f}, leaves, 1, 0.12f, 33);
            m.addIcosphere({1.0f, 3.7f, 0.1f}, {1.2f, 1.0f, 1.2f}, leaves, 0, 0.1f, 31);
            m.addIcosphere({-0.9f, 3.6f, -0.45f}, {1.15f, 0.95f, 1.15f}, leaves, 0, 0.1f, 32);
            height = 5.8f;
            break;
        }
        default: {  // 0 and 3 (blossom): round crown with two small side crowns
            m.addCylinder({}, 0.3f, 0.2f, 3.4f, 6, p.bark, false);
            m.addIcosphere({0.0f, 4.25f, 0.0f}, {1.9f, 1.6f, 1.9f}, leaves, 1, 0.13f, variant == 3 ? 41 : 11);
            m.addIcosphere({1.15f, 3.45f, 0.55f}, {1.0f, 0.85f, 1.0f}, leaves, 0, 0.12f, 12);
            m.addIcosphere({-0.9f, 3.55f, -0.75f}, {0.95f, 0.8f, 0.95f}, leaves, 0, 0.12f, 13);
            break;
        }
    }
    m.fadeSwayToBase(height);
    return m;
}

MeshData pineTree(const Palette& p, int variant) {
    MeshData m;
    const Surface needles = engine::swaying(p.pine, kPineSway);
    struct Tier {
        float y, radius, height;
    };
    // The lowest tier starts above the player's head (1.45 m), so walking under it doesn't clip.
    const Tier wide[] = {{1.5f, 1.9f, 2.3f}, {2.75f, 1.5f, 2.1f}, {3.9f, 1.1f, 1.9f}};
    const Tier tall[] = {{1.6f, 1.5f, 2.0f}, {2.8f, 1.25f, 1.9f}, {3.95f, 1.0f, 1.8f}, {5.0f, 0.7f, 1.6f}};
    const std::span<const Tier> tiers = variant == 0 ? std::span<const Tier>(wide) : std::span<const Tier>(tall);
    m.addCylinder({}, 0.26f, 0.12f, tiers.back().y + 0.5f, 5, p.bark, false);
    float top = 0.0f;
    for (const Tier& t : tiers) {
        m.addCone({0.0f, t.y, 0.0f}, t.radius, t.height, 7, needles, false);
        addDiscDown(m, {0.0f, t.y, 0.0f}, t.radius, 7, needles);
        top = t.y + t.height;
    }
    m.fadeSwayToBase(top);
    return m;
}

// --- shrubs, rocks, wood ---------------------------------------------------------

MeshData bush(const Palette& p, int variant) {
    MeshData m;
    const Surface leaves = engine::swaying(p.leaves, kBushSway);
    m.addIcosphere({0.0f, 0.5f, 0.0f}, {0.75f, 0.62f, 0.75f}, leaves, 1, 0.12f, 51);
    m.addIcosphere({0.5f, 0.38f, 0.3f}, {0.5f, 0.42f, 0.5f}, leaves, 0, 0.12f, 52);
    m.addIcosphere({-0.45f, 0.36f, -0.25f}, {0.48f, 0.4f, 0.48f}, leaves, 0, 0.12f, 53);
    if (variant == 1) {  // berries dotted over the main crown
        Shape shape{54};
        const Surface berry = engine::swaying(paint(Pal::Rose), kBushSway);
        for (int i = 0; i < 9; ++i) {
            const float a = shape.range(0.0f, engine::kTwoPi);
            const float y = shape.range(-0.1f, 0.9f);
            const Vec3 dir = engine::normalize(Vec3{std::cos(a), y, std::sin(a)});
            m.addIcosphere(Vec3{0.0f, 0.5f, 0.0f} + dir * Vec3{0.74f, 0.62f, 0.74f}, {0.07f, 0.07f, 0.07f}, berry, 0);
        }
    }
    m.fadeSwayToBase(1.1f);
    return m;
}

MeshData boulder(const Palette& p, int variant) {
    const Vec3 radii[] = {{1.0f, 0.8f, 0.95f}, {1.15f, 0.65f, 0.9f}, {0.9f, 0.95f, 0.85f}};
    MeshData m;
    m.addIcosphere({0.0f, 0.55f, 0.0f}, radii[variant], p.rock, 1, 0.16f, 61 + static_cast<std::uint32_t>(variant));
    return m;
}

MeshData rock(const Palette& p, int variant) {
    const Vec3 radii[] = {{0.45f, 0.35f, 0.4f}, {0.5f, 0.28f, 0.38f}, {0.38f, 0.4f, 0.36f}};
    MeshData m;
    m.addIcosphere({0.0f, 0.2f, 0.0f}, radii[variant], p.rock, 0, 0.2f, 71 + static_cast<std::uint32_t>(variant));
    return m;
}

// A lumpy rock in the tier's veined stone, studded with faceted crystals leaning out of
// it: a handful at copper, a crown of big ones at moonstone. About 1.6 m across.
MeshData oreDeposit(const Palette& p, int variant) {
    const auto tier = static_cast<std::size_t>(std::clamp(variant, 0, kOreTiers - 1));
    MeshData m;
    const Vec3 center{0.0f, 0.4f, 0.0f};
    const Vec3 radii{0.8f, 0.58f, 0.7f};
    m.addIcosphere(center, radii, p.oreRock[tier], 1, 0.15f, 121 + static_cast<std::uint32_t>(tier));
    m.addIcosphere({0.52f, 0.16f, 0.36f}, {0.36f, 0.26f, 0.32f}, p.oreRock[tier], 0, 0.2f,
                   141 + static_cast<std::uint32_t>(tier));

    Shape shape{151 + static_cast<std::uint32_t>(tier)};
    const Surface& crystal = p.oreCrystal[tier];
    const int count = 5 + static_cast<int>(tier);
    const float size = 1.0f + 0.1f * static_cast<float>(tier);
    for (int i = 0; i < count; ++i) {
        // Where it grows out of the rock: one from the top, the rest around the upper flanks.
        const float a = engine::kTwoPi * (static_cast<float>(i) + shape.range(-0.3f, 0.3f)) / static_cast<float>(count);
        const float e = i == 0 ? 0.12f : shape.range(0.45f, 1.05f);  // from straight up
        const Vec3 dir{std::sin(e) * std::cos(a), std::cos(e), std::sin(e) * std::sin(a)};
        const Vec3 root = center + dir * radii * 0.8f;
        const float length = (i == 0 ? 0.85f : shape.range(0.42f, 0.7f)) * size;
        const float radius = (i == 0 ? 0.16f : shape.range(0.09f, 0.13f)) * size;
        MeshData shard;
        shard.addCylinder({}, radius, radius * 0.85f, length * 0.62f, 5, crystal, false);
        shard.addCone({0.0f, length * 0.62f, 0.0f}, radius * 0.85f, length * 0.38f, 5, crystal, false);
        // Lean outward along dir: rotationZ tips +Y toward +X, rotationY turns +X toward (cos a, sin a).
        m.append(shard, engine::translation(root) * engine::rotationY(-a) * engine::rotationZ(-0.8f * e) *
                            engine::rotationY(shape.range(0.0f, engine::kTwoPi)));
    }
    return m;
}

MeshData stump(const Palette& p) {
    MeshData m;
    m.addCylinder({}, 0.42f, 0.34f, 0.45f, 7, p.bark, false);
    m.addDisc({0.0f, 0.45f, 0.0f}, 0.34f, 7, paint(Pal::Sand));
    return m;
}

MeshData fallenLog(const Palette& p) {
    MeshData m;
    const float y = kLogRadius - 0.04f;
    addLyingCylinder(m, {0.0f, y, 0.0f}, kLogRadius, kLogLength, 7, p.bark, false);
    MeshData end;
    end.addDisc({}, kLogRadius, 7, paint(Pal::Sand));
    // The disc faces +Y; turn it to face +X and -X at the two ends.
    m.append(end, engine::translation({0.5f * kLogLength, y, 0.0f}) * engine::rotationZ(-0.5f * engine::kPi));
    m.append(end, engine::translation({-0.5f * kLogLength, y, 0.0f}) * engine::rotationZ(0.5f * engine::kPi));
    return m;
}

// --- small things (detail) ----------------------------------------------------------

MeshData grassTuft(int variant) {
    MeshData m;
    const int blades[] = {7, 6, 9};
    const float tall[] = {0.4f, 0.52f, 0.3f};
    const float spread[] = {0.16f, 0.12f, 0.22f};
    // Mostly darker than the ground's Grass, so tufts read against it.
    const Pal colors[] = {Pal::Moss, Pal::Forest, Pal::Moss, Pal::Grass, Pal::Moss, Pal::Forest, Pal::Moss, Pal::Mint};
    Shape shape{81 + static_cast<std::uint32_t>(variant)};
    const int n = blades[variant];
    for (int i = 0; i < n; ++i) {
        const float a = engine::kTwoPi * (static_cast<float>(i) + shape.range(-0.35f, 0.35f)) / static_cast<float>(n);
        const Vec3 dir{std::cos(a), 0.0f, std::sin(a)};
        const Vec3 base = dir * shape.range(0.2f, 1.0f) * spread[variant];
        const float h = tall[variant] * shape.range(0.6f, 1.1f);
        const Vec3 tip = base + dir * shape.range(0.05f, 0.15f) + Vec3{0.0f, h, 0.0f};
        addBlade(m, base, tip, shape.range(0.07f, 0.1f), engine::swaying(paint(colors[(i + variant) % 8]), kGrassSway));
    }
    m.fadeSwayToBase(tall[variant] * 1.1f);
    m.blendNormals({0.0f, 1.0f, 0.0f}, kBladeNormalUp);
    return m;
}

MeshData flower(int variant) {
    const Pal petals[] = {Pal::Pink, Pal::Lavender, Pal::Butter, Pal::Cream, Pal::Sky, Pal::Peach};
    const Pal centers[] = {Pal::Yellow, Pal::Yellow, Pal::Ochre, Pal::Yellow, Pal::Butter, Pal::Yellow};
    const float h = 0.34f;
    MeshData m;
    const Surface stem = engine::swaying(paint(Pal::Moss), kFlowerSway);
    addBlade(m, {0.0f, 0.0f, 0.0f}, {0.0f, h, 0.0f}, 0.03f, stem);
    addBlade(m, {0.0f, 0.0f, 0.0f}, {0.1f, 0.12f, 0.03f}, 0.06f, stem);  // leaves
    addBlade(m, {0.0f, 0.0f, 0.0f}, {-0.08f, 0.1f, -0.05f}, 0.06f, stem);
    m.blendNormals({0.0f, 1.0f, 0.0f}, kBladeNormalUp);

    // The head tips a little sideways, so it shows from the side too.
    MeshData head;
    head.addDisc({}, 0.11f, 5, engine::doubleSided(engine::swaying(paint(petals[variant]), kFlowerSway)));
    head.addDisc({0.0f, 0.012f, 0.0f}, 0.04f, 5, engine::swaying(paint(centers[variant]), kFlowerSway));
    m.append(head, engine::translation({0.0f, h, 0.0f}) * engine::rotationX(0.35f));
    m.fadeSwayToBase(h);
    return m;
}

MeshData mushroom(const Palette& p, int variant) {
    MeshData m;
    const bool red = variant == 0;
    const float capRadius = red ? 0.14f : 0.17f;
    const float capY = red ? 0.12f : 0.1f;
    const Surface cap = red ? p.mushroom : paint(Pal::Bark);
    m.addCylinder({}, 0.045f, 0.038f, capY + 0.01f, 6, paint(Pal::Cream), false);
    m.addCylinder({0.0f, capY, 0.0f}, capRadius, capRadius * 0.45f, red ? 0.08f : 0.06f, 7, cap, false);
    m.addDisc({0.0f, capY + (red ? 0.08f : 0.06f), 0.0f}, capRadius * 0.45f, 7, cap);
    addDiscDown(m, {0.0f, capY, 0.0f}, capRadius, 7, paint(Pal::PeachLight));  // gills
    return m;
}

MeshData stick(int variant) {
    MeshData m;
    const Surface wood = paint(variant == 0 ? Pal::Umber : Pal::Bark);
    const float length = variant == 0 ? 0.85f : 0.6f;
    addLyingCylinder(m, {0.0f, 0.03f, 0.0f}, 0.03f, length, 4, wood, true);
    MeshData twig;
    twig.addCylinder({}, 0.02f, 0.012f, 0.28f, 4, wood, false);
    // A twig forking off sideways, lying flat.
    m.append(twig, engine::translation({0.1f, 0.03f, 0.0f}) * engine::rotationY(0.7f) * engine::rotationZ(-1.45f));
    if (variant == 1) {
        m.append(twig, engine::translation({-0.15f, 0.03f, 0.0f}) * engine::rotationY(-2.2f) *
                           engine::rotationZ(-1.45f));
    }
    return m;
}

MeshData stone(int variant) {
    MeshData m;
    m.addIcosphere({0.0f, 0.05f, 0.0f}, {0.14f, 0.09f, 0.12f}, paint(variant == 0 ? Pal::Stone : Pal::StoneLight), 0,
                   0.18f, 91 + static_cast<std::uint32_t>(variant));
    return m;
}

MeshData reeds(int variant) {
    MeshData m;
    const Pal colors[] = {Pal::Moss, Pal::Grass, Pal::Ochre, Pal::Moss, Pal::Forest};
    Shape shape{101 + static_cast<std::uint32_t>(variant)};
    const int n = variant == 0 ? 8 : 6;
    const float tall = variant == 0 ? 1.25f : 0.95f;
    for (int i = 0; i < n; ++i) {
        const float a = shape.range(0.0f, engine::kTwoPi);
        const Vec3 dir{std::cos(a), 0.0f, std::sin(a)};
        const Vec3 base = dir * shape.range(0.0f, 0.15f);
        const Vec3 tip = base + dir * shape.range(0.05f, 0.25f) + Vec3{0.0f, tall * shape.range(0.65f, 1.0f), 0.0f};
        addBlade(m, base, tip, 0.06f, engine::swaying(paint(colors[i % 5]), kReedSway));
    }
    if (variant == 0) {  // two cattails
        for (int i = 0; i < 2; ++i) {
            const Vec3 base{i == 0 ? 0.08f : -0.06f, 0.0f, i == 0 ? -0.04f : 0.07f};
            const float h = tall * (i == 0 ? 1.05f : 0.9f);
            addBlade(m, base, base + Vec3{0.0f, h, 0.0f}, 0.025f, engine::swaying(paint(Pal::Moss), kReedSway));
            m.addCylinder(base + Vec3{0.0f, h - 0.2f, 0.0f}, 0.035f, 0.03f, 0.17f, 5,
                          engine::swaying(paint(Pal::Umber), kReedSway));
        }
    }
    m.blendNormals({0.0f, 1.0f, 0.0f}, kBladeNormalUp * 0.6f);
    m.fadeSwayToBase(tall * 1.05f);
    return m;
}

}  // namespace

void PropModels::build(const MaterialLookup& layerOf) {
    const Palette p = makePalette(layerOf);
    buildingLook_ = BuildingLook::make(layerOf);
    for (std::size_t k = 0; k < kPropKindCount; ++k) {
        const auto kind = static_cast<PropKind>(k);
        std::vector<MeshData>& variants = models_[k];
        variants.clear();
        for (int v = 0; v < propInfo(kind).variants; ++v) {
            switch (kind) {
                case PropKind::RoundTree: variants.push_back(roundTree(p, v)); break;
                case PropKind::PineTree: variants.push_back(pineTree(p, v)); break;
                case PropKind::Bush: variants.push_back(bush(p, v)); break;
                case PropKind::Boulder: variants.push_back(boulder(p, v)); break;
                case PropKind::Rock: variants.push_back(rock(p, v)); break;
                case PropKind::Stump: variants.push_back(stump(p)); break;
                case PropKind::Log: variants.push_back(fallenLog(p)); break;
                case PropKind::GrassTuft: variants.push_back(grassTuft(v)); break;
                case PropKind::Flower: variants.push_back(flower(v)); break;
                case PropKind::Mushroom: variants.push_back(mushroom(p, v)); break;
                case PropKind::Stick: variants.push_back(stick(v)); break;
                case PropKind::Stone: variants.push_back(stone(v)); break;
                case PropKind::Reeds: variants.push_back(reeds(v)); break;
                case PropKind::Barrel:
                case PropKind::Crate:
                case PropKind::Well:
                case PropKind::Fountain:
                case PropKind::LampPost:
                case PropKind::Bench:
                case PropKind::Signpost:
                case PropKind::Fence:
                case PropKind::MarketStall:
                case PropKind::CropRow:
                case PropKind::Woodpile:
                case PropKind::Haystack:
                case PropKind::Planter: variants.push_back(settlementPropModel(kind, v, buildingLook_)); break;
                case PropKind::OreDeposit: variants.push_back(oreDeposit(p, v)); break;
                case PropKind::Workbench:
                case PropKind::Campfire:
                case PropKind::Furnace:
                case PropKind::Anvil: variants.push_back(stationModel(kind, buildingLook_)); break;
                case PropKind::Count: break;
            }
        }
    }
    for (std::size_t k = 0; k < kPropKindCount; ++k) {
        footprints_[k].clear();
        for (const MeshData& m : models_[k]) {
            float x0 = 0.0f, x1 = 0.0f, z0 = 0.0f, z1 = 0.0f;
            for (const engine::LitVertex& v : m.vertices) {
                x0 = std::min(x0, v.position.x), x1 = std::max(x1, v.position.x);
                z0 = std::min(z0, v.position.z), z1 = std::max(z1, v.position.z);
            }
            footprints_[k].push_back({0.5f * (x0 + x1), 0.5f * (z0 + z1), 0.42f * std::max(x1 - x0, z1 - z0)});
        }
    }
    built_ = true;
}

PropModels::Footprint PropModels::footprint(PropKind kind, int variant) const {
    const std::vector<Footprint>& variants = footprints_[static_cast<std::size_t>(kind)];
    return variants[static_cast<std::size_t>(std::clamp(variant, 0, static_cast<int>(variants.size()) - 1))];
}

const engine::MeshData& PropModels::model(PropKind kind, int variant) const {
    const std::vector<MeshData>& variants = models_[static_cast<std::size_t>(kind)];
    return variants[static_cast<std::size_t>(std::clamp(variant, 0, static_cast<int>(variants.size()) - 1))];
}

int PropModels::variants(PropKind kind) const {
    return static_cast<int>(models_[static_cast<std::size_t>(kind)].size());
}

int appendProps(std::span<const PropInstance> props, const PropModels& models, bool detail, engine::MeshData& out) {
    std::size_t vertices = out.vertices.size(), indices = out.indices.size();
    for (const PropInstance& prop : props) {
        if (propInfo(prop.kind).detail != detail) continue;
        const engine::MeshData& model = models.model(prop.kind, prop.variant);
        vertices += model.vertices.size();
        indices += model.indices.size();
    }
    out.vertices.reserve(vertices);
    out.indices.reserve(indices);

    int added = 0;
    for (const PropInstance& prop : props) {
        if (propInfo(prop.kind).detail != detail) continue;
        out.append(models.model(prop.kind, prop.variant), propTransform(prop));
        ++added;
    }
    return added;
}

void appendPropShadows(std::span<const PropInstance> props, const PropModels& models, const ChunkGround& ground,
                       engine::MeshData& out) {
    constexpr int kSides = 10;
    constexpr float kLift = 0.05f;
    const float x0 = ground.originX(), z0 = ground.originZ();
    const auto groundAt = [&](float x, float z) {
        const bool inside = x >= x0 && x <= x0 + kChunkSize && z >= z0 && z <= z0 + kChunkSize;
        return (inside ? ground.sample(x, z).height : terrainSurfaceHeight(ground.seed(), x, z)) + kLift;
    };
    const engine::Rgba8 black = engine::toRgba8(color(Pal::Black));
    const auto vertex = [&](float x, float z) {
        out.vertices.push_back({{x, groundAt(x, z), z}, {0.0f, 1.0f, 0.0f}, {}, -1.0f, {black.r, black.g, black.b, 0}});
    };

    for (const PropInstance& prop : props) {
        if (!propInfo(prop.kind).shadow) continue;
        const PropModels::Footprint f = models.footprint(prop.kind, prop.variant);
        const float c = std::cos(prop.yaw), s = std::sin(prop.yaw);
        // rotationY: local (x, z) -> (c*x + s*z, -s*x + c*z)
        const float cx = prop.position.x + prop.scale * (c * f.x + s * f.z);
        const float cz = prop.position.z + prop.scale * (-s * f.x + c * f.z);
        const float r = f.radius * prop.scale;

        // A center, an inner ring and an outer ring, so the disc follows the ground's folds.
        const auto base = static_cast<std::uint32_t>(out.vertices.size());
        vertex(cx, cz);
        for (int ring = 1; ring <= 2; ++ring) {
            for (int k = 0; k < kSides; ++k) {
                const float a = engine::kTwoPi * static_cast<float>(k) / kSides;
                const float rr = r * (ring == 1 ? 0.55f : 1.0f);
                vertex(cx + rr * std::cos(a), cz - rr * std::sin(a));  // counter-clockwise from above
            }
        }
        const auto inner = [&](int k) { return base + 1 + static_cast<std::uint32_t>(k % kSides); };
        const auto outer = [&](int k) { return base + 1 + kSides + static_cast<std::uint32_t>(k % kSides); };
        for (int k = 0; k < kSides; ++k) {
            out.indices.insert(out.indices.end(), {base, inner(k), inner(k + 1)});
            out.indices.insert(out.indices.end(), {inner(k), outer(k), outer(k + 1), inner(k), outer(k + 1), inner(k + 1)});
        }
    }
}

}  // namespace rpg
