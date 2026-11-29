#pragma once

#include <algorithm>

#include "engine/math/mat4.h"
#include "engine/math/vec.h"

namespace engine {
class Input;
}

namespace rpg {

// Free-flying debug camera (F3). The mouse looks while the game has it captured; WASD
// moves, Space/Ctrl go up/down, Shift is fast.
struct FlyCamera {
    engine::Vec3 position{0.0f, 40.0f, 0.0f};
    float yaw = 0.0f;     // radians; 0 looks toward -Z, positive turns left
    float pitch = -0.35f;  // radians; positive looks up

    engine::Vec3 forward() const;
    engine::Vec3 right() const;  // horizontal
    engine::Mat4 view() const;

    // One simulation tick of movement. `groundHeight(x, z)` keeps it above the terrain.
    // look: apply mouse motion.
    template <typename GroundFn>
    void tick(const engine::Input& input, float dt, bool look, GroundFn groundHeight) {
        applyInput(input, dt, look);
        position.y = std::max(position.y, groundHeight(position.x, position.z) + 1.5f);
    }

    static FlyCamera blend(const FlyCamera& from, const FlyCamera& to, float t);

private:
    void applyInput(const engine::Input& input, float dt, bool look);
};

}  // namespace rpg
