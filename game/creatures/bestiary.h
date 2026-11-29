#pragma once

#include <string>
#include <vector>

#include "engine/gfx/mesh.h"
#include "engine/math/mat4.h"
#include "engine/ui/ui_batch.h"
#include "game/creatures/creature_view.h"
#include "game/ui/ui_style.h"

namespace rpg {

// The Creatures view: every species (animals, then monsters), then their other color
// variants, idling in rows on a lawn, lit like the world and outlined, each with its name
// below. They graze and look around now and then; Space turns them all around.
class Bestiary {
public:
    void build(const CreatureDb& db, const MaterialLookup& layerOf);
    void tick(float dt, bool toggleTurn);

    // The camera that frames every row: orthographic, looking down a little.
    engine::Mat4 viewProj(float aspect) const;
    engine::Vec3 eye() const;
    const engine::Mesh& ground() const { return ground_; }
    void collect(float alpha, std::vector<CharacterInstance>& out);
    void drawLabels(engine::UiBatch& batch, const ui::Canvas& canvas, const engine::Mat4& viewProj) const;

private:
    struct Entry {
        const CreatureModel* model = nullptr;
        std::string label;
        std::string sublabel;  // the color variant's name, under the label
        engine::Vec3 position;
        float timeOffset = 0.0f;
    };
    struct Row {
        std::string title;
        float z = 0.0f;
        float left = 0.0f, right = 0.0f;
    };

    CreatureModels models_;
    std::vector<Entry> entries_;
    std::vector<Row> rows_;
    engine::Mesh ground_;
    engine::Pose pose_;
    BoneMatrices transforms_;
    float width_ = 10.0f;
    float time_ = 0.0f, prevTime_ = 0.0f;
    float turn_ = 0.0f, prevTurn_ = 0.0f;
    bool turning_ = false;
};

}  // namespace rpg
