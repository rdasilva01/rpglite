#include <array>
#include <cmath>

#include "engine/math/hash.h"
#include "engine/math/mat4.h"
#include "engine/math/scalar.h"
#include "game/world/buildings.h"

// The crafting stations' models (workbench, campfire, furnace, anvil), in prop space: base
// at the origin, +Y up, the side the crafter stands at facing -Z. Built from the same
// building surfaces as the settlement props; the campfire's embers and the furnace's mouth
// use the glowing `embers` material, so they light up at night.

namespace rpg {
namespace {

using engine::MeshData;
using engine::Surface;
using engine::Vec3;

Surface paint(Pal entry) {
    return engine::flatSurface(engine::toRgba8(color(entry)));
}

Surface tiled(Surface s, float tileSize) {
    s.tileSize = tileSize;
    return s;
}

void box(MeshData& m, Vec3 lo, Vec3 hi, const Surface& s) {
    m.addBox((lo + hi) * 0.5f, (hi - lo) * 0.5f, s);
}

// A round piece of wood from `a` to `b` (a log, a handle).
void rod(MeshData& m, Vec3 a, Vec3 b, float radius, int sides, const Surface& s) {
    const Vec3 d = b - a;
    const float len = engine::length(d);
    if (len < 1e-4f) return;
    MeshData piece;
    piece.addCylinder({}, radius, radius * 0.92f, len, sides, s, true);
    const Vec3 up{0.0f, 1.0f, 0.0f};
    const Vec3 dir = d / len;
    Vec3 axis = engine::cross(up, dir);
    const float sinA = engine::length(axis);
    const float angle = std::atan2(sinA, engine::dot(up, dir));
    axis = sinA > 1e-5f ? axis / sinA : Vec3{1.0f, 0.0f, 0.0f};
    m.append(piece, engine::translation(a) * engine::rotationAxis(axis, angle));
}

MeshData workbench(const BuildingLook& look) {
    MeshData m;
    const Surface planks = tiled(look.planks, 0.8f);
    const Surface legs = look.beam;
    // The top, legs and a low shelf.
    box(m, {-0.7f, 0.76f, -0.33f}, {0.7f, 0.86f, 0.33f}, planks);
    for (const float x : {-0.6f, 0.6f}) {
        for (const float z : {-0.24f, 0.24f}) box(m, {x - 0.05f, 0.0f, z - 0.05f}, {x + 0.05f, 0.76f, z + 0.05f}, legs);
    }
    box(m, {-0.6f, 0.2f, -0.24f}, {0.6f, 0.25f, 0.24f}, planks);
    // A tool rack along the back, with a saw and a hammer hanging on it.
    for (const float x : {-0.62f, 0.62f}) box(m, {x - 0.04f, 0.86f, 0.26f}, {x + 0.04f, 1.42f, 0.32f}, legs);
    box(m, {-0.66f, 1.18f, 0.27f}, {0.66f, 1.36f, 0.31f}, planks);
    box(m, {-0.42f, 0.98f, 0.24f}, {-0.12f, 1.14f, 0.255f}, look.metal);  // saw blade
    box(m, {-0.12f, 1.02f, 0.235f}, {-0.02f, 1.12f, 0.26f}, paint(Pal::Bark));
    box(m, {0.2f, 0.92f, 0.24f}, {0.24f, 1.16f, 0.26f}, paint(Pal::Bark));  // hammer
    box(m, {0.15f, 1.12f, 0.235f}, {0.29f, 1.18f, 0.265f}, look.metal);
    // On the bench: a vise at the right end, offcuts at the left.
    box(m, {0.42f, 0.86f, -0.2f}, {0.62f, 0.98f, -0.06f}, look.metal);
    box(m, {0.47f, 0.98f, -0.18f}, {0.57f, 1.02f, -0.08f}, paint(Pal::Slate));
    box(m, {-0.62f, 0.86f, -0.1f}, {-0.2f, 0.9f, 0.08f}, tiled(look.planks, 0.5f));
    box(m, {-0.58f, 0.9f, -0.06f}, {-0.3f, 0.94f, 0.1f}, paint(Pal::Sand));
    return m;
}

MeshData campfire(const BuildingLook& look) {
    MeshData m;
    // A ring of stones around a bed of embers.
    const Surface stone = tiled(look.fieldstone, 0.8f);
    for (int k = 0; k < 9; ++k) {
        const float a = engine::kTwoPi * static_cast<float>(k) / 9.0f;
        const float r = k % 2 == 0 ? 0.13f : 0.11f;
        m.addIcosphere({0.47f * std::cos(a), 0.06f, 0.47f * std::sin(a)}, {r, 0.09f, r * 0.9f}, stone, 0, 0.25f,
                       static_cast<std::uint32_t>(k) + 17u);
    }
    m.addDisc({0.0f, 0.02f, 0.0f}, 0.38f, 9, paint(Pal::Umber));
    m.addDisc({0.0f, 0.035f, 0.0f}, 0.27f, 8, look.embers);
    // Logs leaning together over it, charred where they meet, and a glowing core.
    const Surface bark = look.bark;
    for (int k = 0; k < 5; ++k) {
        const float a = 0.4f + engine::kTwoPi * static_cast<float>(k) / 5.0f;
        const Vec3 foot{0.34f * std::cos(a), 0.02f, 0.34f * std::sin(a)};
        const Vec3 top{0.05f * std::cos(a), 0.46f, 0.05f * std::sin(a)};
        rod(m, foot, top, 0.048f, 6, bark);
        rod(m, top, top + (top - foot) * 0.12f, 0.04f, 6, paint(Pal::Black));
    }
    m.addCone({0.0f, 0.03f, 0.0f}, 0.17f, 0.26f, 6, look.embers, false);
    return m;
}

MeshData furnace(const BuildingLook& look) {
    MeshData m;
    const Surface brick = tiled(look.brick, 0.8f);
    box(m, {-0.64f, 0.0f, -0.58f}, {0.64f, 0.16f, 0.58f}, tiled(look.fieldstone, 1.0f));
    box(m, {-0.56f, 0.16f, -0.5f}, {0.56f, 1.06f, 0.5f}, brick);
    box(m, {-0.6f, 1.06f, -0.54f}, {0.6f, 1.14f, 0.54f}, look.stoneTrim);
    // The chimney at the back, with a cap.
    box(m, {-0.22f, 1.14f, 0.02f}, {0.22f, 1.78f, 0.42f}, brick);
    box(m, {-0.27f, 1.78f, -0.03f}, {0.27f, 1.85f, 0.47f}, look.stoneTrim);
    // The mouth: a dark opening framed in stone, embers glowing at its bottom.
    box(m, {-0.3f, 0.3f, -0.515f}, {0.3f, 0.74f, -0.49f}, paint(Pal::Black));
    box(m, {-0.25f, 0.31f, -0.53f}, {0.25f, 0.46f, -0.505f}, look.embers);
    box(m, {-0.38f, 0.74f, -0.56f}, {0.38f, 0.84f, -0.48f}, look.stoneTrim);
    for (const float x : {-0.36f, 0.36f}) box(m, {x - 0.06f, 0.26f, -0.55f}, {x + 0.06f, 0.74f, -0.48f}, look.stoneTrim);
    box(m, {-0.36f, 0.24f, -0.58f}, {0.36f, 0.3f, -0.48f}, look.stoneTrim);
    // A little heap of ore by the door.
    const std::array<Pal, 4> lumps = {Pal::Slate, Pal::Clay, Pal::Stone, Pal::Peach};
    for (int k = 0; k < 4; ++k) {
        const float x = 0.42f + 0.08f * static_cast<float>(k % 2), z = -0.66f - 0.07f * static_cast<float>(k / 2);
        m.addIcosphere({x, 0.06f, z}, {0.07f, 0.06f, 0.07f}, paint(lumps[static_cast<std::size_t>(k)]), 0, 0.3f,
                       static_cast<std::uint32_t>(k) + 41u);
    }
    return m;
}

MeshData anvil(const BuildingLook& look) {
    MeshData m;
    // The stump it stands on.
    m.addCylinder({}, 0.29f, 0.25f, 0.5f, 8, look.bark, false);
    m.addDisc({0.0f, 0.5f, 0.0f}, 0.25f, 8, paint(Pal::Sand));
    // The anvil: foot, waist, face, the horn along -x and the heel along +x.
    const Surface iron = look.metal;
    box(m, {-0.24f, 0.5f, -0.17f}, {0.24f, 0.6f, 0.17f}, iron);
    box(m, {-0.13f, 0.6f, -0.1f}, {0.13f, 0.74f, 0.1f}, iron);
    box(m, {-0.3f, 0.74f, -0.15f}, {0.27f, 0.9f, 0.15f}, iron);
    MeshData horn;
    horn.addCone({}, 0.12f, 0.3f, 6, iron, false);
    m.append(horn, engine::translation({-0.3f, 0.83f, 0.0f}) * engine::rotationZ(0.5f * engine::kPi));
    box(m, {0.27f, 0.8f, -0.09f}, {0.37f, 0.9f, 0.09f}, iron);
    box(m, {-0.26f, 0.9f, -0.12f}, {0.22f, 0.905f, 0.12f}, paint(Pal::StoneLight));  // the polished face
    // A hammer leaning on the stump.
    rod(m, {0.22f, 0.0f, -0.26f}, {0.32f, 0.44f, -0.22f}, 0.024f, 5, paint(Pal::Bark));
    box(m, {0.25f, 0.42f, -0.29f}, {0.39f, 0.51f, -0.17f}, iron);
    return m;
}

}  // namespace

MeshData stationModel(PropKind kind, const BuildingLook& look) {
    switch (kind) {
        case PropKind::Workbench: return workbench(look);
        case PropKind::Campfire: return campfire(look);
        case PropKind::Furnace: return furnace(look);
        case PropKind::Anvil: return anvil(look);
        default: return {};
    }
}

}  // namespace rpg
