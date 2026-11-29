#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "engine/gfx/mesh.h"
#include "engine/math/mat4.h"
#include "engine/ui/ui_batch.h"
#include "game/character/appearance.h"
#include "game/character/character_renderer.h"
#include "game/materials.h"
#include "game/ui/ui_style.h"

namespace rpg {

// The Characters view: every race (in the adventurer's clothes), every class (on a human)
// and every villager role, idling in three rows on a lawn, lit like the world and
// outlined, each with its name below. Space turns them all around.
class CharacterLineup {
public:
    // `dress` (optional) changes every look before it's built (equipment worn by all).
    void build(const CharacterDb& db, const MaterialLookup& layerOf, const std::function<void(Appearance&)>& dress = {});
    void tick(float dt, bool toggleTurn);

    // The camera that frames every row: orthographic, looking down a little.
    engine::Mat4 viewProj(float aspect) const;
    engine::Vec3 eye() const;
    const engine::Mesh& ground() const { return ground_; }
    void collect(float alpha, std::vector<CharacterInstance>& out);
    void drawLabels(engine::UiBatch& batch, const ui::Canvas& canvas, const engine::Mat4& viewProj) const;

private:
    struct Entry {
        std::unique_ptr<CharacterModel> model;
        std::string label;
        engine::Vec3 position;
        float timeOffset = 0.0f;
        std::uint32_t faceSeed = 0;  // blinks out of step with the others
    };
    struct Row {
        std::string title;
        float z = 0.0f;
        float left = 0.0f;  // x of its first character
    };

    std::vector<Entry> entries_;
    std::vector<Row> rows_;
    engine::Mesh ground_;
    engine::Pose pose_;
    BoneMatrices transforms_;
    float width_ = 10.0f;  // the widest row, meters
    float time_ = 0.0f, prevTime_ = 0.0f;
    float turn_ = 0.0f, prevTurn_ = 0.0f;
    bool turning_ = false;
};

}  // namespace rpg
