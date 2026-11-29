#pragma once

#include <array>
#include <functional>
#include <span>
#include <string_view>
#include <vector>

#include "engine/gfx/mesh_data.h"
#include "game/materials.h"
#include "game/world/buildings.h"
#include "game/world/props.h"

namespace rpg {

// MaterialLookup (game/materials.h): a material's texture layer by name.

// One low-poly model per prop kind and variant, built once in local space: base at the
// origin, +Y up, flat-shaded, in world-style materials from data/materials.txt. Foliage
// carries wind sway (Surface::sway, faded to 0 at the base). Also holds the surfaces
// settlement buildings are built from (buildingLook), since they share the materials.
class PropModels {
public:
    // Call again after the materials reload: texture layers may have moved.
    void build(const MaterialLookup& layerOf);

    const engine::MeshData& model(PropKind kind, int variant) const;
    int variants(PropKind kind) const;
    bool built() const { return built_; }
    const BuildingLook& buildingLook() const { return buildingLook_; }

    // Where a model's blob shadow goes, in model space: the center of its horizontal
    // extent and a radius a little inside it.
    struct Footprint {
        float x = 0.0f, z = 0.0f, radius = 0.0f;
    };
    Footprint footprint(PropKind kind, int variant) const;

private:
    std::array<std::vector<engine::MeshData>, kPropKindCount> models_;
    std::array<std::vector<Footprint>, kPropKindCount> footprints_;
    BuildingLook buildingLook_;
    bool built_ = false;
};

// Stamps the models of `props` into `out`, in world space (propTransform). With
// `detail` true only the detail kinds are added, otherwise only the others. Returns the
// number of props added.
int appendProps(std::span<const PropInstance> props, const PropModels& models, bool detail, engine::MeshData& out);

// Blob shadows: a flat black disc under every prop whose PropInfo::shadow is set, laid
// on the rendered ground (sampled from `ground`, or terrainSurfaceHeight outside its
// chunk) and lifted a few centimeters. Drawn blended, like the player's shadow.
void appendPropShadows(std::span<const PropInstance> props, const PropModels& models, const ChunkGround& ground,
                       engine::MeshData& out);

}  // namespace rpg
