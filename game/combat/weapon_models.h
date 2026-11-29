#pragma once

#include <string_view>

#include "engine/gfx/mesh_data.h"
#include "engine/gfx/skinned_mesh.h"
#include "engine/math/vec.h"
#include "game/items/forged_shape.h"
#include "game/items/items.h"
#include "game/materials.h"

namespace rpg {

// --- held weapons ----------------------------------------------------------------------------
//
// Low-poly weapons built in code, held at the hand socket: the grip at the origin, the
// business end along +Y (the moveset's grip angle turns it in the hand). Flat-shaded like
// the world, but outlined like the characters: every model also gets a smooth "shell"
// (welded vertices, averaged normals, a hair smaller) that only the outline pass shows.
// All vertices follow bone 0, so a weapon draws through the CharacterRenderer as a
// one-bone character. Pure: no GL.

struct WeaponModelData {
    engine::SkinnedMeshData mesh;
    engine::MeshData flat;  // the faces alone (no outline shell), for the lit shader: forged pieces on the ground
    engine::Vec3 trailBase;  // where the weapon trail starts and ends (local), along the striking part
    engine::Vec3 trailTip;
    engine::Vec3 stringTop, stringBottom;  // bows: where the string is tied (local)
};

// The model for an item: its weapon class's shape, its parts in the materials its `look`
// names (data/items.txt), else the class's defaults. Empty for items without a weapon class.
// A forged piece (a shape: ItemStack::shape) gets the part the anvil shaped built from it:
// the blade of a sword or dagger, the spear's head, the head of an axe, a pickaxe or a
// hammer (the classes data/forging.txt shapes; others keep the designed model). The
// profile's thickness becomes the part's width (a blade's, a spear's) or height (heads)
// along its length, its middle a bend, its bevel a thinner edge, and its length the part's
// within 0.75-1.3 of the design's; the grip stays where it is, at the origin.
WeaponModelData buildWeaponModel(const ItemDef& item, const MaterialLookup& layerOf, const ForgedShape& shape = {});
// Whether a class's models take a forged shape.
bool forgedModel(WeaponClass weapon);
// Lays a weapon model (its faces, `flat`) on the ground: blades on their flat (+Y along -Z,
// their width across), heads on their side (the handle along -X, the head flat), centered
// on the origin and resting on y = 0, so the forged part shows from above.
engine::Mat4 weaponLyingDown(WeaponClass weapon, const engine::MeshData& flat);

// An arrow pointing along -Z, its nock at +Z and its point at -Z (0.6 m), for arrows in
// flight, stuck in things, and nocked on the bow.
engine::MeshData buildArrowModel(const MaterialLookup& layerOf);
inline constexpr float kArrowLength = 0.6f;

// The smooth outline shell of a flat-shaded model: vertices at the same place welded,
// their normals the average of the faces meeting there, pulled in by `inset` along it.
engine::MeshData smoothShell(const engine::MeshData& flat, float inset);

}  // namespace rpg
