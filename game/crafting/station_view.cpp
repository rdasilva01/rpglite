#include "game/crafting/station_view.h"

#include "engine/gfx/shader.h"

namespace rpg {

void StationGhosts::build(const PropModels& models) {
    for (int s = 1; s < kStationCount; ++s) {
        const PropKind kind = stationProp(static_cast<Station>(s));
        engine::Mesh& mesh = meshes_[static_cast<std::size_t>(s)];
        if (models.variants(kind) > 0 && !models.model(kind, 0).vertices.empty()) {
            mesh.upload(models.model(kind, 0));
        } else {
            mesh.destroy();
        }
    }
}

void StationGhosts::draw(GLint modelLocation, const Placement& placement) const {
    const engine::Mesh& mesh = meshes_[static_cast<std::size_t>(placement.station)];
    if (mesh.empty()) return;
    engine::setUniform(modelLocation, propTransform(placement.prop()));
    mesh.draw();
}

}  // namespace rpg
