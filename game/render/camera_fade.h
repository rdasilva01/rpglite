#pragma once

#include <optional>

#include "engine/math/vec.h"

namespace rpg {

// The camera fade (shaders/common/camera_fade.glsl, mirrored here for tests): world
// geometry close to the eye, or between the eye and the player, is thinned out by an
// ordered dither instead of clipping through the screen. Fragments whose fade reaches
// the Bayer threshold of their dither cell are discarded.
struct CameraFadeSettings {
    float nearGone = 0.55f;    // closer than this to the eye: gone
    float nearClear = 1.7f;    // farther than this: untouched
    float occluderRadius = 0.9f;  // around the eye-to-player segment
    float occluderFade = 0.8f;    // at most this much of an occluder dithers away
};

// Threshold of a dither cell, (rank + 0.5) / 16 for the classic 4x4 Bayer ranks.
float bayer4(int x, int y);

// 0: keep .. 1: gone, for a fragment at `p` seen from `eye`, with the camera looking at
// `focus` (the player's head; none: only the near fade).
float cameraFade(engine::Vec3 p, engine::Vec3 eye, std::optional<engine::Vec3> focus,
                 const CameraFadeSettings& settings = {});

}  // namespace rpg
