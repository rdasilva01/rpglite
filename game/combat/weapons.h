#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "engine/math/vec.h"
#include "game/items/items.h"

namespace rpg {

// --- movesets as data: data/weapons.txt --------------------------------------------------

// What an attack's pose keys may move. Arm and leg angles are the humanoid rig's bone
// rotations (radians in memory, degrees in the file): arm_l/arm_r the upper arms, leg_l/
// leg_r the thighs, elbow_l/elbow_r the forearms (x > 0 bends the elbow), knee_l/knee_r
// the shins (x < 0 bends the knee). An attack that keys an arm or a leg but not its elbow
// or knee holds that joint nearly straight. Grip turns the held weapon in the hand (the
// wrist); Offset moves the whole body (meters at human scale: crouches, rolls); Squash
// scales the upper body (factors: x wide, y tall, z deep; 1 1 1 is none), for squash and
// stretch.
enum class PoseBone : std::uint8_t {
    Root, Body, Head, ArmL, ArmR, LegL, LegR, ElbowL, ElbowR, KneeL, KneeR, Grip, Offset, Squash, Count
};
std::string_view poseBoneName(PoseBone bone);  // "root", "body", "head", "arm_l", ...

// One bone's keyframes over an attack's normalized time (0..1 over windup + active +
// recovery), eased between keys (smoothstep), or linear into keys marked so (spins and
// rolls keep their speed through them). Before the first key it holds the first, after
// the last the last.
struct PoseKey {
    float t = 0.0f;
    engine::Vec3 value;   // angles in radians, or the offset in meters
    bool linear = false;  // the way into this key is linear, not eased
};
struct PoseTrack {
    PoseBone bone = PoseBone::Body;
    std::vector<PoseKey> keys;  // sorted by t

    engine::Vec3 at(float t) const;
};
using PoseTracks = std::vector<PoseTrack>;
// The track for a bone, or null.
const PoseTrack* findTrack(const PoseTracks& tracks, PoseBone bone);

// The button an attack is on: LMB (light), RMB (heavy, or the bow's aim) or F (guard).
enum class AttackInput : std::uint8_t { Primary, Secondary, Guard };

// Melee chains: every attack of a chain has its place, the inputs that lead to it, 'L'
// (light, LMB) and 'H' (heavy, RMB), one to kMaxChain of them. A third input finishes a
// combo only where the moveset defines that sequence; otherwise it starts a new chain.
inline constexpr std::size_t kMaxChain = 3;
inline constexpr char kLight = 'L';
inline constexpr char kHeavy = 'H';

// Where an attack's active frames land, from the attacker's chest and facing.
struct HitShape {
    enum class Kind : std::uint8_t { None, Arc, Thrust, Slam };
    Kind kind = Kind::None;
    float angle = 0.0f;   // Arc: half-angle, radians
    float reach = 0.0f;   // Arc: reach; Thrust: length; Slam: radius (meters, times the weapon's reach)
    float width = 0.0f;   // Thrust: thickness; Slam: how far in front of the feet its center is
    int pierce = 0;       // most targets one swing hits (0: no limit)
};

struct AttackDef {
    std::string name;
    AttackInput input = AttackInput::Primary;
    std::string chain;         // its place in a chain ("L", "LH", "LLH"...); empty: not a chain step
    std::string finisher;      // a combo finisher's name, shown when it lands ("Cyclone Slash")
    // Seconds at attack speed 1 (a weapon's speed divides them).
    float windup = 0.1f, active = 0.1f, recovery = 0.2f;
    float link = 0.0f;         // seconds into recovery a buffered input starts the chain's next step
    float comboWindow = 0.0f;  // seconds after the end in which an input still continues the chain
    float damage = 1.0f;       // times the weapon's damage
    HitShape shape;
    int projectile = -1;       // shoots this (index into WeaponDb::projectiles) when the active phase starts
    float knockback = 4.0f;    // m/s
    float lunge = 0.0f;        // meters moved forward (negative: back) by the end of the active phase
    float move = 0.3f;         // movement speed while attacking, times the normal (0: rooted)
    float stamina = 0.0f, mana = 0.0f;
    float chargeTime = 0.0f;   // > 0: holding the button at the end of the windup charges for this long
    float chargeDamage = 1.0f, chargeKnockback = 1.0f;  // multipliers at full charge
    bool hold = false;         // the active phase lasts while the button is held (guards)
    float guard = 0.0f;        // 0..1: share of the damage from the front a guard stops
    float parry = 0.0f;        // seconds after raising the guard in which a hit is parried
    float iframeStart = 0.0f, iframeEnd = 0.0f;  // seconds into the attack the player can't be hit
    bool armored = false;      // being hit doesn't interrupt it
    float hitstop = -1.0f;     // seconds of freeze on impact; negative: from the damage
    float slow = 0.0f;         // seconds the targets hit move at half speed
    float launch = 0.0f;       // m/s the targets hit are thrown upward (launchers)
    float stagger = 0.0f;      // seconds the targets hit reel (can't attack)
    int shots = 1;             // projectiles per shot, fanned out over `spread`
    float spread = 0.0f;       // radians, the whole fan
    float shake = 0.0f;        // camera shake when the active phase starts (slams), 0..1
    PoseTracks pose;

    float total() const { return windup + active + recovery; }
    bool dealsDamage() const { return shape.kind != HitShape::Kind::None || projectile >= 0; }
    bool isFinisher() const { return chain.size() == kMaxChain; }
};

enum class Hand : std::uint8_t { Right, Left };

// One weapon class's attacks (or "unarmed", or "dodge": the roll every class shares).
// Melee classes and the staff fight in chains of light and heavy steps (`chain`); the bow
// shoots with LMB and aims with RMB; a guard, where there is one, is on F.
struct Moveset {
    std::string name;
    std::vector<AttackDef> attacks;
    Hand hand = Hand::Right;   // the hand the weapon is held in
    bool aim = false;          // the secondary button aims (bows) instead of attacking
    engine::Vec3 grip;         // the weapon's rest angle in the hand (radians, Euler like rig bones)
    // Running, the weapon's angle in the character's frame (radians, Euler like grip, from
    // pointing up): the hand steadies it there as the arms sweep back. Unset: the walk's
    // (the grip at a hanging arm).
    engine::Vec3 carry;
    bool hasCarry = false;
    PoseTracks stance;         // held over the base pose while not attacking (one key each)
    engine::Vec3 trailColor{1.0f, 0.96f, 0.9f};  // sRGB 0..1 of the weapon trail

    int find(std::string_view attack) const;  // -1 if there's none
    int first(AttackInput input) const;       // the first attack on that button, -1 if none
    // The chain step at that place ("L", "LH", "HHH"), -1 if there's none.
    int step(std::string_view chain) const;
    bool hasChains() const;
    // The sequences that finish a combo, in file order ("LLL", "LLH", "HHH").
    std::vector<std::string> combos() const;
};

// Flying attacks: arrows and magic bolts.
struct ProjectileDef {
    enum class Look : std::uint8_t { Arrow, Bolt };
    std::string name;
    Look look = Look::Arrow;
    float speedMin = 20.0f, speedMax = 20.0f;  // m/s: uncharged .. fully charged
    float gravity = 0.0f;   // m/s^2
    float radius = 0.1f;    // how close it must pass to hit
    float life = 3.0f;      // seconds in flight before it fizzles
    float stick = 0.0f;     // seconds it stays stuck in the ground or a prop (0: vanishes)
    float homing = 0.0f;    // rad/s it turns toward its target
    float burst = 0.0f;     // > 0: damages everything this close to the impact too
    std::string ammo;       // item consumed per shot ("" for none)
};

// Everything in data/weapons.txt.
class WeaponDb {
public:
    // Parses the format documented at the top of data/weapons.txt. Each bad line adds one
    // message to `errors` ("line 12: ..."); returns false if there were any.
    static bool parse(std::string_view text, WeaponDb& out, std::vector<std::string>& errors);

    const Moveset* moveset(std::string_view name) const;
    // The moveset a held item fights with: its weapon class's, or "unarmed".
    const Moveset* forWeapon(WeaponClass weapon) const;
    const Moveset* dodge() const { return moveset("dodge"); }
    std::span<const Moveset> movesets() const { return movesets_; }
    std::span<const ProjectileDef> projectiles() const { return projectiles_; }
    const ProjectileDef* projectile(int index) const;
    int projectileIndex(std::string_view name) const;
    bool empty() const { return movesets_.empty(); }

private:
    std::vector<Moveset> movesets_;
    std::vector<ProjectileDef> projectiles_;
};

// A held item's fighting numbers (from its ItemDef; bare hands for none).
struct WeaponStats {
    WeaponClass weapon = WeaponClass::None;
    float damage = 3.0f;
    float speed = 1.0f;
    float reach = 1.0f;
    int tier = 0;
};
WeaponStats weaponStats(const ItemDef* item);

// The game's weapon data: loads data/weapons.txt; on errors logs them and keeps the old data.
class Weapons {
public:
    bool load(const std::string& path);
    const WeaponDb& db() const { return db_; }
    // Bumped on every successful load (cached pointers into the data are then stale).
    int version() const { return version_; }

private:
    WeaponDb db_;
    int version_ = 0;
};

}  // namespace rpg
