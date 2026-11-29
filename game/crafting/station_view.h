#pragma once

#include <array>

#include "engine/gfx/gl.h"
#include "engine/gfx/mesh.h"
#include "game/crafting/placement.h"
#include "game/world/prop_models.h"

namespace rpg {

// The placement preview's meshes: every station's prop model on the GPU, drawn where it
// would go (WorldRenderer::drawGhost makes it see-through and tints it).
class StationGhosts {
public:
    // Call again after the prop models are rebuilt (materials reload).
    void build(const PropModels& models);
    // With the ghost shader state bound (WorldRenderer::drawGhost).
    void draw(GLint modelLocation, const Placement& placement) const;

private:
    std::array<engine::Mesh, kStationCount> meshes_;
};

}  // namespace rpg
