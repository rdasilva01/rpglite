#pragma once

#include <array>
#include <string_view>
#include <vector>

#include "engine/anim/rig.h"
#include "engine/math/mat4.h"
#include "engine/math/vec.h"
#include "game/character/appearance.h"
#include "game/character/character_anim.h"
#include "game/character/character_db.h"
#include "game/character/character_renderer.h"
#include "game/combat/weapons.h"
#include "game/materials.h"
#include "game/player/player.h"
#include "game/player/vitals.h"

namespace rpg {

// One tick of what the player wants to do with their feet, read from the keyboard.
struct PlayerIntent {
    float forward = 0.0f;  // -1..1
    float right = 0.0f;    // -1..1
    bool sprint = false;   // scripts and tests (--move sprint): the keys don't sprint
    bool walk = false;     // the walk (PlayerTuning::walkPace) instead of the run; a sprint wins
    bool jump = false;     // pressed this tick
};

// The pace the keys ask for: W walks and Shift runs; with "always run" on (Caps Lock
// toggles it) W runs and Shift walks.
enum class Pace : std::uint8_t { Walk, Run };
constexpr Pace paceFor(bool shiftHeld, bool alwaysRun) {
    return shiftHeld != alwaysRun ? Pace::Run : Pace::Walk;
}

// What actions (combat) do to the player's movement for one tick.
struct PlayerDrive {
    float speedScale = 1.0f;  // times the walk and sprint speeds
    bool noSprint = false;
    bool noJump = false;
    bool dash = false;        // the horizontal velocity is dashVelocity (lunges, rolls)
    engine::Vec2 dashVelocity;
    bool face = false;        // turn toward `facing` instead of the direction of travel
    float facing = 0.0f;
    float turnRate = 20.0f;   // rad/s toward `facing`
    bool frozen = false;      // hit-stop: nothing moves this tick
    bool iframes = false;     // can't be hurt this tick (dodges)
};

// Values of the pose bones an animation layer sets (PoseBone order), each with a weight;
// `set` says which bones it sets.
struct PoseValues {
    static constexpr std::size_t kCount = static_cast<std::size_t>(PoseBone::Count);
    std::array<engine::Vec3, kCount> value{};
    std::array<float, kCount> weight{};
    std::array<bool, kCount> set{};

    // Every track's value at normalized time t (weight 1).
    static PoseValues of(const PoseTracks& tracks, float t);
    // A cross-fade from `a` to `b` by f (0: all a, 1: all b). A bone both set moves from
    // a's value to b's; one only `a` sets fades out, one only `b` sets fades in.
    static PoseValues mix(const PoseValues& a, const PoseValues& b, float f);
    bool any() const;
};

// The layers combat puts over the base animation, for one frame.
struct PlayerPoseLayers {
    PoseValues stance;        // the held weapon's stance (weight 1)
    PoseValues attack;        // the attack in progress (or the aim), already cross-faded
    float attackWeight = 0.0f;
    engine::Vec3 grip;        // the weapon's rest angle in the hand
    engine::Vec3 carry;       // running, its angle in the character's frame (Moveset::carry)
    bool hasCarry = false;
    bool leftHand = false;    // the weapon is held in the left hand (bows)
    float ready = 0.0f;       // 0..1 the combat stance (after attacks, with enemies near)
};

// The player character: body physics (stepPlayer), the model and its animation layers,
// health/stamina/mana, getting hurt (flash, knockback, stagger, i-frames) and defeat. Pure
// except for the model upload in build(); the rest is testable.
class PlayerController {
public:
    // The player's paces (m/s): the walk (W) and the run (Shift), a little over PlayerTuning's
    // defaults; the sprint (the dodge key held on after a roll, paying stamina) is sprintSpeed.
    static constexpr float kWalkPace = 3.3f, kRunPace = 5.5f;

    static constexpr float kFlashFade = 4.0f;       // the hit flash fades in 1/4 s
    static constexpr float kHurtIframes = 0.6f;     // seconds the player can't be hurt after a hit
    static constexpr float kStaggerSeconds = 0.35f; // control lost after a hit
    static constexpr float kSprintStamina = 14.0f;  // per second

    // --- the model ---------------------------------------------------------------------
    void build(const CharacterDb& db, const Appearance& appearance, const MaterialLookup& layerOf);
    // The rig and shape of a built character without uploading it (tests pose the player
    // without GL; nothing draws).
    void assignModel(const CharacterBuild& build) { model_.assign(build); }
    const CharacterModel& model() const { return model_; }
    float height() const { return model_.rigged() ? model_.shape().height : 1.45f; }

    // --- the body ----------------------------------------------------------------------
    PlayerState& body() { return body_; }
    const PlayerState& body() const { return body_; }
    const PlayerState& previous() const { return prevBody_; }
    // Moves the player there at once (no blending from the old place).
    void place(engine::Vec3 position, float facing);
    // Start of a tick: the current state becomes the previous one.
    void beginTick();
    void setDrive(const PlayerDrive& drive) { drive_ = drive; }
    const PlayerDrive& drive() const { return drive_; }
    // One tick of movement from the intent (ignored while staggered or defeated) and the
    // drive, then the animation inputs. Sprinting costs stamina.
    void move(const PlayerIntent& intent, float cameraYaw, float dt, const GroundFn& ground,
              const ColliderQuery& colliders);
    float speed() const;
    bool sprinting() const { return sprinting_; }

    // --- health ------------------------------------------------------------------------
    PlayerVitals& vitals() { return vitals_; }
    const PlayerVitals& vitals() const { return vitals_; }
    const PlayerLife& life() const { return life_; }
    bool alive() const { return life_.alive(); }
    // In control: alive and not reeling from a hit.
    bool controllable() const { return alive() && stagger_ <= 0.0f; }
    bool staggered() const { return stagger_ > 0.0f; }
    // Can be hurt now: alive, no i-frames (after a hit, or a dodge's drive).
    bool vulnerable() const { return alive() && iframes_ <= 0.0f && !drive_.iframes; }
    // A blow (after guards): health, flash, knockback along `direction` at `knockback`
    // m/s with a hop, and unless `stagger` is false a short stagger. Health at 0 starts the
    // defeat. Returns the health lost (0 when it can't be hurt).
    float hurt(float damage, engine::Vec3 direction, float knockback, bool stagger = true);
    // A pushback without damage (blocked blows).
    void push(engine::Vec3 direction, float speed);
    // Timers, regeneration and defeat. Returns PlayerLife::Event::Respawn on the tick to
    // move the player to the respawn point (then call respawn()).
    PlayerLife::Event tickStatus(float dt);
    // Back on their feet at `position` with everything restored.
    void respawn(engine::Vec3 position, float facing);
    // As a loaded save left them: there, alive, with these vitals, nothing under way.
    void restore(engine::Vec3 position, float facing, const PlayerVitals& vitals);
    float flash() const { return flash_; }

    // --- drawing -----------------------------------------------------------------------
    // Poses the character for this frame (base animation, the combat layers, the hit
    // recoil, the defeat fall) and adds it to `out`.
    void collect(float alpha, const PlayerPoseLayers& layers, const GroundFn& ground,
                 std::vector<CharacterInstance>& out);
    // The pose, bone transforms (model space) and the world matrix, as last collected.
    const engine::Pose& pose() const { return pose_; }
    const BoneMatrices& boneTransforms() const { return transforms_; }
    const engine::Mat4& world() const { return world_; }
    // The held weapon's frame in the world as last collected: the hand socket, turned by
    // the grip. With `attack`, the frame it would have with that attack layer instead
    // (weapon trails evaluate earlier moments of a swing).
    engine::Mat4 weaponWorld() const { return weaponWorld_; }
    // A socket's frame in the world as last collected (identity if there's none).
    engine::Mat4 socketWorld(std::string_view socket) const;
    engine::Mat4 weaponWorldWith(const PoseValues& attack, float weight) const;

private:
    // The combat layers over a base pose; `feet` keeps the unkeyed legs planted (not needed
    // for the hand alone: weapon trails).
    void layered(const PoseValues& attack, float weight, engine::Pose& pose, engine::Vec3& grip, bool feet = true) const;
    engine::Mat4 handWorld(const engine::Pose& pose, engine::Vec3 grip) const;
    // The grip with the hand steadying the held item against the walk's arm swing (toward
    // its carry: Moveset::carry when running), off while actions and the stance pose the
    // hand.
    engine::Vec3 steadied(const CharacterMotion& motion, const PlayerPoseLayers& layers, engine::Vec3 grip) const;
    // How much the hand carries what it holds (0..1): moving, and no action or stance posing it.
    float carryStrength(const CharacterMotion& motion, const PlayerPoseLayers& layers) const;
    // Walking with something in hand, that arm keeps only kHeldArmSwing of its swing.
    void calmHeldArm(const CharacterMotion& motion, const PlayerPoseLayers& layers);

    CharacterModel model_;
    PlayerState body_, prevBody_;
    CharacterMotion motion_, prevMotion_;
    PlayerDrive drive_;
    PlayerVitals vitals_;
    PlayerLife life_;
    float flash_ = 0.0f;
    float iframes_ = 0.0f;
    float stagger_ = 0.0f;
    float recoil_ = 0.0f, prevRecoil_ = 0.0f;  // 0..1 the hit recoil, fading
    bool sprinting_ = false;
    bool walking_ = false;  // the last move was at the walk (PlayerIntent::walk)
    float lastSpeed_ = 0.0f;  // for the animation's acceleration
    float accelEased_ = 0.0f, turnEased_ = 0.0f;  // the first stage of easing motion_.accel and .turn

    // The last collected frame.
    engine::Pose pose_;
    engine::Pose basePose_;  // before the combat layers, for weaponWorldWith
    FeetPlacement baseFeet_;  // where the base pose put the feet (layers keep them there)
    PlayerPoseLayers layers_;
    BoneMatrices transforms_{};
    engine::Mat4 world_;
    engine::Mat4 weaponWorld_;
    float deathFall_ = 0.0f;
};

}  // namespace rpg
