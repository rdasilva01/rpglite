#pragma once

#include <unordered_map>

#include "engine/gfx/gl.h"
#include "engine/gfx/mesh.h"
#include "engine/math/mat4.h"
#include "engine/ui/ui_batch.h"
#include "game/gathering/gathering.h"
#include "game/ui/ui_style.h"

namespace rpg {

// Draws gathering: felled trees going down (lit meshes, one draw each), the progress bars
// of the resources being worked, and the hint over what the tool in hand would gather
// (its name and bar, or what it needs).
class GatheringView {
public:
    // Forgets the meshes (materials changed); they're rebuilt as needed.
    void clear() { meshes_.clear(); }

    // With the lit shader bound (modelUniform: its uModel).
    void drawFalling(GLint modelUniform, const Gathering& gathering, const PropModels& models, float alpha);
    // Bars and the hint; nothing farther than `maxDistance` from `viewer`. With `quiet` (an
    // interaction prompt is up) the hint shrinks to a plain bar.
    void drawUi(engine::UiBatch& batch, const ui::Canvas& canvas, const engine::Mat4& viewProj,
                const Gathering& gathering, engine::Vec3 viewer, float maxDistance, bool quiet) const;

private:
    std::unordered_map<int, engine::Mesh> meshes_;  // kind * 16 + variant
};

}  // namespace rpg
