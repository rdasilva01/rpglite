#include "game/character/face.h"

#include <algorithm>
#include <cmath>

#include "engine/math/hash.h"
#include "engine/math/scalar.h"
#include "game/character/character_anim.h"
#include "game/character/character_builder.h"

namespace rpg {
namespace {

using engine::Vec3;

constexpr float kBlinkSlot = 4.0f;  // seconds: one blink somewhere in each slot
constexpr float kClose = 0.05f, kShut = 0.05f, kOpen = 0.07f;
constexpr float kDoubleChance = 0.2f;
constexpr float kDoubleGap = 0.26f;  // seconds from one blink of a double to the next
constexpr float kSyllables = 7.2f;   // a second
constexpr float kPauseChance = 0.14f;

float smooth01(float x) {
    x = engine::clamp(x, 0.0f, 1.0f);
    return x * x * (3.0f - 2.0f * x);
}

// One blink `t` seconds after it starts: closing fast, shut a moment, opening.
float blinkShape(float t) {
    if (t < 0.0f) return 0.0f;
    if (t < kClose) return t / kClose;
    if (t < kClose + kShut) return 1.0f;
    if (t < kClose + kShut + kOpen) return 1.0f - (t - kClose - kShut) / kOpen;
    return 0.0f;
}

void setScale(engine::Pose& pose, int bone, Vec3 scale) {
    if (bone >= 0 && bone < static_cast<int>(pose.scale.size())) pose.scale[static_cast<std::size_t>(bone)] = scale;
}
void setRotation(engine::Pose& pose, int bone, Vec3 rotation) {
    if (bone >= 0 && bone < static_cast<int>(pose.rotation.size())) pose.rotation[static_cast<std::size_t>(bone)] = rotation;
}

constexpr Vec3 kHidden{0.0f, 0.0f, 0.0f};
constexpr Vec3 kShown{1.0f, 1.0f, 1.0f};

}  // namespace

float blinkAt(float time, std::uint32_t seed) {
    const float slot = std::floor(time / kBlinkSlot);
    float shut = 0.0f;
    for (const float k : {slot - 1.0f, slot}) {  // a blink late in the last slot may still be going
        const std::uint32_t h = engine::hashCombine(seed, static_cast<std::uint32_t>(static_cast<std::int32_t>(k)));
        const float start = (k + 0.1f + 0.8f * engine::unitFloat(h)) * kBlinkSlot;
        shut = std::max(shut, blinkShape(time - start));
        if (engine::unitFloat(engine::hash32(h)) < kDoubleChance) shut = std::max(shut, blinkShape(time - start - kDoubleGap));
    }
    return shut;
}

float chatterAt(float time, std::uint32_t seed) {
    const float beat = time * kSyllables;
    const float k = std::floor(beat);
    const std::uint32_t h = engine::hashCombine(seed ^ 0x6d6f7574U, static_cast<std::uint32_t>(static_cast<std::int32_t>(k)));
    if (engine::unitFloat(engine::hash32(h)) < kPauseChance) return 0.0f;
    const float amount = 0.4f + 0.6f * engine::unitFloat(h);
    return amount * std::pow(std::sin(engine::kPi * (beat - k)), 0.7f);
}

FaceState faceOf(const CharacterMotion& m) {
    FaceState f;
    f.blink = blinkAt(m.time, m.faceSeed);
    f.mouth = m.speak > 0.001f ? engine::clamp(m.speak, 0.0f, 1.0f) * chatterAt(m.time, m.faceSeed) : 0.0f;
    f.frown = engine::clamp(m.frown, 0.0f, 1.0f);
    f.squeeze = engine::clamp(m.wince, 0.0f, 1.0f);
    f.knockedOut = m.knockout > 0.5f;
    return f;
}

void poseFace(const HumanoidBones& b, const FaceState& f, engine::Pose& pose) {
    // Which eyes show: X eyes over a squeeze over a blink.
    const bool knocked = f.knockedOut;
    const bool squeezed = !knocked && f.squeeze > 0.2f;
    const bool shut = !knocked && !squeezed && f.blink > 0.55f;
    const bool open = !knocked && !squeezed && !shut;
    // The open eyes squash toward the lid line as a blink starts and ends.
    const float squash = 1.0f - 0.85f * smooth01(f.blink / 0.55f);
    setScale(pose, b.eyes, open ? Vec3{1.0f, squash, 1.0f} : kHidden);
    setScale(pose, b.eyesShut, shut ? kShown : kHidden);
    // A squeeze pops in a little bigger and settles.
    const float pop = 1.0f + 0.25f * smooth01((f.squeeze - 0.75f) / 0.25f);
    setScale(pose, b.eyesSqueezed, squeezed ? Vec3{pop, pop, 1.0f} : kHidden);
    setScale(pose, b.eyesX, knocked ? kShown : kHidden);

    // Brows: determined turns their inner ends down; hurt or dazed, up.
    const float worry = std::max(knocked ? 1.0f : 0.0f, smooth01(f.squeeze / 0.4f));
    const float frown = f.frown * (1.0f - worry);
    const float tilt = 0.42f * frown - 0.3f * worry;
    setRotation(pose, b.browR, {0.0f, 0.0f, tilt});
    setRotation(pose, b.browL, engine::mirrorRotation({0.0f, 0.0f, tilt}));
    const Vec3 browScale{1.0f, 1.0f + 0.3f * frown, 1.0f};
    setScale(pose, b.browR, browScale);
    setScale(pose, b.browL, browScale);

    // The mouth opens under the smile: talking, an "ouch", a daze.
    const float mouth = std::max({f.mouth, squeezed ? 0.6f : 0.0f, knocked ? 0.45f : 0.0f});
    setScale(pose, b.mouth, mouth > 0.04f ? Vec3{0.85f + 0.15f * mouth, mouth, 1.0f} : kHidden);
}

}  // namespace rpg
