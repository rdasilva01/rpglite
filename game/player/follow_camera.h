#pragma once

#include "engine/math/vec.h"
#include "game/player/player.h"
#include "game/world/collision.h"

namespace engine {
class Input;
}

namespace rpg {

// Third-person camera orbiting a target (the player's head). While the game has the
// mouse (relative mode) every mouse move orbits it; the mouse wheel zooms.
struct FollowCamera {
    float yaw = 0.0f;  // radians; 0 looks toward -Z
    float pitch = -0.45f;
    float distance = 4.5f;

    // look: apply mouse motion (the mouse is captured and no window is open).
    // zoom: apply the wheel. sensitivity scales the turning (1: the default); invertY turns
    // the vertical look around.
    void applyInput(const engine::Input& input, bool look, bool zoom, float sensitivity = 1.0f, bool invertY = false);
    engine::Vec3 forward() const;

    // Where the eye goes for this target, pushed up if it would be under the ground or sea.
    // With `obstacles`, it also comes in front of walls (box colliders: buildings, town
    // walls) between it and the target, instead of ending up inside a house. Not past the
    // zoom range, which only --camera reaches, for overviews.
    engine::Vec3 eye(engine::Vec3 target, const GroundFn& ground, const ColliderQuery& obstacles = {}) const;

    static FollowCamera blend(const FollowCamera& from, const FollowCamera& to, float t);
};

}  // namespace rpg
