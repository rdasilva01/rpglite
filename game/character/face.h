#pragma once

#include <cstdint>

#include "engine/anim/rig.h"

namespace rpg {

struct HumanoidBones;
struct CharacterMotion;

// --- the face ----------------------------------------------------------------------------------
//
// A character's face changes by showing, hiding and squashing small parts on bones of
// their own, children of the head (character_builder.h): the open eyes ("eyes"), the
// closed ones ("eyes_shut", arcs), the squeezed ones ("eyes_squeezed", > <), X eyes
// ("eyes_x"), each brow ("brow_l", "brow_r") and the open mouth ("mouth", hanging under
// the smile, which never moves). A hidden part's bone is scaled to 0, so its triangles
// collapse to a point and draw nothing: faces cost no extra draw calls and no shader
// state, only seven bones of the rig.

// How the face looks in one frame.
struct FaceState {
    float blink = 0.0f;       // 0 open .. 1 shut: the eyes squash, then the closed arcs show
    float mouth = 0.0f;       // 0 the closed smile .. 1 wide open
    float frown = 0.0f;       // 0 relaxed .. 1 the brows drawn down and in: determined
    float squeeze = 0.0f;     // 0 .. 1 eyes squeezed shut (> <), brows up: just hurt
    bool knockedOut = false;  // X eyes
};

// How shut the eyes are at `time` (seconds, any clock that runs with the character):
// a blink every 1.5 to 6.5 s, now and then a double one, each about 0.17 s long. A pure
// function of the time and the seed, so characters with different seeds blink at
// different moments and a moment always looks the same.
float blinkAt(float time, std::uint32_t seed);

// How open a talking mouth is at `time`: syllables about 7 a second, each opening the
// mouth by its own amount, with short pauses between words. Pure.
float chatterAt(float time, std::uint32_t seed);

// The face a character's motion calls for (CharacterMotion's face fields).
FaceState faceOf(const CharacterMotion& motion);

// Sets the face bones' scales and rotations for a face (bones the rig doesn't have are
// skipped). Call after the base pose; layers that don't key the face leave it as it is.
void poseFace(const HumanoidBones& bones, const FaceState& face, engine::Pose& pose);

}  // namespace rpg
