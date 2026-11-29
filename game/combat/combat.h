#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "engine/math/vec.h"
#include "game/combat/attack.h"
#include "game/combat/damage.h"
#include "game/combat/projectiles.h"
#include "game/combat/weapons.h"
#include "game/creatures/creatures.h"
#include "game/player/player_controller.h"

namespace engine {
class ParticleSystem;
}

namespace rpg {

// --- queries (pure, on the creatures as they are) ------------------------------------------

// The creature an attack turns toward when it starts (aim assist): within `range` of
// `from` (to its edge) and `halfAngle` of `yaw`, scored by distance and by how far off to
// the side it is; creatures hunting the player count as closer. Nullopt if none.
std::optional<CreatureTarget> softTarget(const Creatures& creatures, engine::Vec3 from, float yaw, float range,
                                         float halfAngle);

// The living creatures an attack's shape covers, nearest first: an arc around the chest,
// a thrust along the facing, a slam around a point in front of the feet. `reachScale` is
// the weapon's reach.
void attackTargets(const Creatures& creatures, const HitShape& shape, float reachScale, engine::Vec3 feet,
                   float chestHeight, float yaw, std::vector<CreatureTarget>& out);

// --- feedback -------------------------------------------------------------------------------

// A number (or word) floating up from something that was hit.
struct DamageNumber {
    enum class Kind : std::uint8_t { Hit, Crit, Player, Parry, Block, Broken };
    engine::Vec3 position;
    float amount = 0.0f;
    Kind kind = Kind::Hit;
    float age = 0.0f;
    float drift = 0.0f;  // -1..1: sideways drift, so numbers in a row don't overlap
    static constexpr float kLife = 0.9f;
};

// A ring racing out over the ground from a slam or a spell.
struct Shockwave {
    engine::Vec3 center;
    float radius = 2.0f;  // how far it gets
    float age = 0.0f;
    float life = 0.4f;
    bool frost = false;
};

// A creature showing a health bar: recently hit, or hunting the player nearby.
struct HealthBar {
    std::uint64_t id = 0;
    float sinceHit = 1e9f;  // seconds since the player last hit it
    float health = 1.0f;    // 0..1 now
    float trail = 1.0f;     // 0..1 the pale segment that catches up after a drop
    float trailHold = 0.0f;
    float visible = 0.0f;   // 0..1 fading in and out
    bool hunting = false;
};

// The combo indicator's state: the chain so far and how long its window has left, and the
// last finisher that landed.
struct ComboView {
    std::string chain;         // "", "L", "LH", "LLH"
    float open = 0.0f;         // 0..1: 1 while a step runs, then the combo window running out
    std::string finisher;      // the last finisher's name ("" for none yet)
    float finisherAge = 1e9f;  // seconds since it struck
    static constexpr float kFinisherSeconds = 1.4f;
};

// --- the player's fighting -----------------------------------------------------------------

// One tick of the player's fighting input.
struct CombatInput {
    ActionButtons buttons;
    bool aim = false;        // the secondary button held (bows aim with it)
    engine::Vec2 move;       // where the player wants to go, world (x, z), unit or zero
    float cameraYaw = 0.0f;  // the follow camera's yaw
    engine::Vec3 eye;        // the camera, for aiming: its position...
    engine::Vec3 look{0.0f, 0.0f, -1.0f};  // ...and unit forward
};

struct CombatWorld {
    Creatures* creatures = nullptr;
    GroundFn ground;
    ColliderQuery colliders;                   // what arrows stick in
    engine::ParticleSystem* particles = nullptr;
    std::function<int(std::string_view item)> countItem;   // ammo in the inventory
    std::function<bool(std::string_view item)> takeItem;   // uses one up (false: none)
    // Damage dealt with the weapon in hand is multiplied by this (skill levels).
    float damageScale = 1.0f;
    // Aim assist's fallback when no creature is near: something else worth turning toward
    // (a tree for an axe, a rock for a pickaxe), within `range` and `halfAngle` of `yaw`.
    std::function<std::optional<engine::Vec3>(engine::Vec3 from, float yaw, float range, float halfAngle)> fallbackTarget;
};

// Damage the player dealt, by the weapon class that dealt it (skills train by it).
struct DamageDealt {
    WeaponClass weapon = WeaponClass::None;
    float amount = 0.0f;
};

// What the rest of the game hears about.
struct CombatEvents {
    std::vector<std::string> toasts;   // "No arrows", "Not enough mana"
    std::vector<engine::Vec3> alarms;  // fights breaking out: villagers nearby take shelter
};

// The player's side of combat: the moveset of the item in hand run by an ActionRunner, aim
// assist, hit detection against creatures (each target at most once per swing), damage
// with crits, hit-stop, projectiles, guards and parries, dodges, and the feedback state
// views draw (numbers, health bars, camera shake). No GL.
class PlayerCombat {
public:
    static constexpr float kAssistMargin = 2.0f;    // aim assist reaches this far past an attack's reach
    static constexpr float kAssistAngle = 1.2f;     // and this far to either side (radians)
    static constexpr float kShotAssistRange = 26.0f;
    static constexpr float kShotAssistAngle = 0.45f;
    static constexpr float kBarSeconds = 4.0f;      // health bars stay up this long after a hit
    static constexpr float kBarRange = 26.0f;       // hunting creatures show theirs this close
    static constexpr float kCrossFade = 0.09f;      // seconds one attack's pose blends into the next
    static constexpr float kReadySeconds = 3.0f;    // the combat stance holds this long after an attack

    // The weapon data (after loading or reloading it: everything in progress stops).
    void setWeapons(const WeaponDb* db);
    // The item in hand (null: bare hands). A different weapon class stops the attack in progress.
    void equip(const ItemDef* item);
    // Drops everything in progress (defeat, respawn).
    void reset();

    void tick(float dt, const CombatInput& in, PlayerController& player, const CombatWorld& world, CombatEvents& out);
    // A creature's blow reaching the player: dodged (i-frames), parried, blocked or taken.
    void defend(const CreatureAttack& attack, PlayerController& player, const CombatWorld& world);

    // Something other than a creature took the blow (a tree, a rock): the swing stops for
    // `hitstop` seconds and the camera shakes by `shake`.
    void impact(float hitstop, float shake);

    // Screenshots: start an attack of the held moveset (or the dodge) now, and freeze it at
    // normalized time t (t < 0: replay it over and over instead).
    void showAttack(int attack, bool dodge, float t);
    // Screenshots: replay a chain ("LLH") over and over, each input buffered like a
    // player's, with a short pause after the last step.
    void showChain(std::string chain);
    void forceAim(bool aim) { forceAim_ = aim; }

    // --- for views ----------------------------------------------------------------------
    const Moveset* moveset() const { return set_; }
    const WeaponStats& stats() const { return stats_; }
    const ActionRunner& runner() const { return runner_; }
    const AttackDef* attack() const;
    // The pose layers for this frame (stance, the attack or the aim, cross-faded).
    PlayerPoseLayers poseLayers(float alpha) const;
    // The attack layer alone at normalized time t of the current attack (weapon trails).
    PoseValues attackLayerAt(float t) const;
    // The span of the current swing a weapon trail covers (normalized times), false if none.
    bool trailSpan(float alpha, float& from, float& to) const;
    float aim(float alpha) const { return prevAim_ + (aim_ - prevAim_) * alpha; }
    float shake() const { return shake_; }
    float hitStop() const { return hitStop_; }
    // 0..1 how far the player is in the combat stance (after attacks, with hunters near).
    float ready(float alpha) const { return prevReady_ + (ready_ - prevReady_) * alpha; }
    bool guarding() const;
    const Projectiles& projectiles() const { return projectiles_; }
    const std::vector<DamageNumber>& numbers() const { return numbers_; }
    const std::vector<HealthBar>& bars() const { return bars_; }
    const std::vector<Shockwave>& shockwaves() const { return shockwaves_; }
    ComboView combo() const;
    std::uint64_t target() const { return target_; }
    // Whether the current swing has hit a creature yet.
    bool swingHitCreature() const { return !hitIds_.empty(); }
    // The damage dealt this tick (melee, arrows and bolts), for skills.
    const std::vector<DamageDealt>& dealt() const { return dealt_; }

private:
    bool gate(const AttackDef& attack, bool dodge, PlayerController& player, const CombatWorld& world,
              CombatEvents& out);
    void started(const AttackDef& attack, bool dodge, const CombatInput& in, PlayerController& player,
                 const CombatWorld& world, CombatEvents& out);
    void released(const AttackDef& attack, float charge, const CombatInput& in, PlayerController& player,
                  const CombatWorld& world, CombatEvents& out);
    void shoot(const AttackDef& attack, float charge, const CombatInput& in, PlayerController& player,
               const CombatWorld& world, CombatEvents& out);
    void strikeActive(const AttackDef& attack, PlayerController& player, const CombatWorld& world);
    // What a blow does to what it lands on.
    struct Blow {
        float damage = 0.0f, knockback = 0.0f, slow = 0.0f, launch = 0.0f, stagger = 0.0f;
        float hitstop = -1.0f;  // negative: from the damage
        bool melee = true;
        bool finisher = false;
        WeaponClass weapon = WeaponClass::None;
    };
    // A blow landing on a creature: damage roll, hit, hit-stop, effects, numbers.
    void strike(const CreatureTarget& target, const Blow& blow, engine::Vec3 from, engine::Vec3 direction,
                std::uint32_t swing, const CombatWorld& world);
    // The replayed chain's next input (showChain), as buttons for this tick.
    ActionButtons replayButtons(float dt);
    bool replaying() const { return loopAttack_ >= 0 || !loopChain_.empty(); }
    void tickProjectiles(float dt, const CombatWorld& world);
    void tickFeedback(float dt, const PlayerController& player, const CombatWorld& world);
    PlayerDrive drive(const CombatInput& in, const PlayerController& player, bool aiming) const;
    PoseValues currentLayer(float t) const;
    float layerWeight(float time) const;
    void toast(CombatEvents& out, std::string text);
    void touchBar(std::uint64_t id, float health);

    const WeaponDb* db_ = nullptr;
    const Moveset* set_ = nullptr;
    WeaponStats stats_;
    ActionRunner runner_;
    std::vector<ActionEvent> events_;
    std::vector<std::uint64_t> hitIds_;  // hit by the current swing
    std::vector<CreatureTarget> scratch_;
    std::uint64_t target_ = 0;           // the soft target of the current attack
    float faceYaw_ = 0.0f;
    engine::Vec2 dashDir_{0.0f, -1.0f};
    float hitStop_ = 0.0f;
    float shake_ = 0.0f;
    float aim_ = 0.0f, prevAim_ = 0.0f;
    bool forceAim_ = false;
    float toastWait_ = 0.0f;
    int loopAttack_ = -1;  // showAttack's replay
    bool loopDodge_ = false;
    std::string loopChain_;  // showChain's replay: its inputs, the next one to give
    std::size_t loopNext_ = 0;
    float loopPause_ = 0.0f;
    std::string finisher_;   // the last finisher that struck, for the combo indicator
    float finisherAge_ = 1e9f;
    float ready_ = 0.0f, prevReady_ = 0.0f;  // 0..1 the combat stance, eased
    float sinceAttack_ = 1e9f;               // seconds since the last attack started
    // Pose blending between ticks and attacks.
    float poseT_ = 0.0f, prevPoseT_ = 0.0f;
    std::uint32_t poseSwing_ = 0, prevPoseSwing_ = 0;
    PoseValues lastLayer_;   // the attack layer last tick, weights applied
    PoseValues fadeFrom_;    // what the current attack's pose blends in from
    float fade_ = 0.0f;      // seconds left of that blend
    Projectiles projectiles_;
    ProjectileEvents projectileEvents_;
    std::vector<DamageNumber> numbers_;
    std::vector<HealthBar> bars_;
    std::vector<Shockwave> shockwaves_;
    std::vector<DamageDealt> dealt_;
    std::uint32_t effects_ = 0;  // seeds effect bursts
};

}  // namespace rpg
