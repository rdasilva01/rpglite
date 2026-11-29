#pragma once

#include <string>
#include <vector>

#include "engine/math/mat4.h"
#include "engine/ui/ui_batch.h"
#include "game/palette.h"
#include "game/ui/ui_style.h"

namespace rpg {

// Words floating up from a point in the world and fading: "Needs Mining 12" over a rock,
// "Mining 5!" over the player's head. They rise and fade in tick(); draw() only reads.
class FloatingTexts {
public:
    // `big` texts draw a size larger (level-ups).
    void add(engine::Vec3 position, std::string text, Pal color, bool big = false, float life = 1.6f);
    void tick(float dt);
    void clear() { texts_.clear(); }
    void draw(engine::UiBatch& batch, const ui::Canvas& canvas, const engine::Mat4& viewProj) const;
    std::size_t size() const { return texts_.size(); }

private:
    struct Text {
        engine::Vec3 position;
        std::string text;
        Pal color = Pal::Cream;
        bool big = false;
        float life = 1.6f;
        float age = 0.0f;
    };
    std::vector<Text> texts_;
};

}  // namespace rpg
