#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "engine/math/vec.h"
#include "game/creatures/creature_anim.h"
#include "game/creatures/creature_builder.h"
#include "game/creatures/creature_db.h"
#include "game/creatures/creature_genes.h"
#include "game/creatures/creature_spawn.h"
#include "game/player/player.h"
#include "game/world/collision.h"

namespace rpg {

class LootTables;

// --- what the simulation sees and says ---------------------------------------------------

// The player, each tick.
struct CreaturePlayer {
    engine::Vec3 position;
    bool moving = true;      // a player standing still is noticed only half as far away
    bool sprinting = false;  // creatures notice a sprinting player sooner and farther away
    bool targetable = true;  // false while knocked out: hostile creatures lose interest
    float radius = 0.3f;
    float height = 1.45f;
};

// The world, as creatures see it.
struct CreatureWorld {
    GroundFn ground;          // the rendered ground (World::surfaceHeight)
    ColliderQuery colliders;  // the world's and the chests' (creatures add each other and the player)
    // Meters outside the nearest settlement's settled area (negative inside). Null: no
    // settlements anywhere (tests).
    std::function<float(engine::Vec2)> settlementGap;
};

// A creature's attack that landed on the player.
struct CreatureAttack {
    std::uint64_t creature = 0;
    int species = -1;
    float damage = 0.0f;
    engine::Vec3 from;       // the attacker's feet
    engine::Vec3 direction;  // horizontal unit vector, attacker -> player: push the player along it
    float knockback = 0.0f;  // m/s
};
struct CreatureDeath {
    std::uint64_t creature = 0;
    int species = -1;
    engine::Vec3 position;
};
struct CreatureEvents {
    std::vector<CreatureAttack> attacks;
    std::vector<CreatureDeath> deaths;
    void clear() {
        attacks.clear();
        deaths.clear();
    }
};

// A blow landing on a creature (the player's weapons).
struct CreatureHit {
    float damage = 1.0f;
    float knockback = 4.0f;  // m/s, away from `source` (lighter creatures fly farther)
    engine::Vec3 source;     // where the blow came from: the attacker's position
    float lift = 0.0f;       // m/s more thrown upward (launchers; lighter creatures fly higher)
};
struct HitResult {
    bool hit = false;     // false: no such creature, or it's already dead
    bool killed = false;  // this hit killed it (loot dropped, kill recorded)
    float health = 0.0f;  // what's left
};

// A creature as combat sees it: a vertical cylinder from the feet up.
struct CreatureTarget {
    std::uint64_t id = 0;
    int species = -1;
    engine::Vec3 position;   // feet
    float radius = 0.3f;
    float height = 1.0f;
    float health = 0.0f, maxHealth = 0.0f;
    float distance = 0.0f;   // from the query's origin (segments: along it)
};

// Where loot goes (RpgApp::spawnGroundItem in the game).
using LootSink = std::function<void(std::string_view item, int count, engine::Vec3 position, engine::Vec3 velocity)>;

// --- creatures -------------------------------------------------------------------------------

struct Creature {
    enum class State : std::uint8_t {
        Idle, Graze, Wander, Follow, Watch, Flee, Chase, Circle, Windup, Strike, Recover, Hurt, Return, Dead
    };

    std::uint64_t id = 0;
    std::uint64_t group = 0;
    int species = 0;      // its family: an index into the CreatureDb
    Genome genome;        // what it is
    Genome mesh;          // meshGenome(genome): the model it's drawn with, and the shape it has
    float scale = 1.0f;   // its Size gene: the model's scale
    CreatureStats stats;  // its family's numbers by its genes and its element
    Locomotion move;      // how its body gets along (locomotion.h), at size 1
    float stride = 1.0f;  // meters its cycle covers now, at its size and speed (eased)
    int legPairs = 2;     // pairs of legs it walks on
    float radius = 0.3f;  // scaled by the individual's size
    float height = 1.0f;
    float length = 1.0f;  // nose to tail (keeping apart)
    bool solid = false;   // blocks the player (bigger creatures)

    PlayerState body, prevBody;  // feet, velocity, facing, gait cycle; prev*: the previous tick
    CreatureMotion motion, prevMotion;
    float health = 1.0f, maxHealth = 1.0f;
    State state = State::Idle;
    float timer = 0.0f;        // seconds left in the state
    engine::Vec2 goal;         // where it's walking
    bool hostile = false;      // after the player (aggressive, or provoked)
    float provoked = 0.0f;     // seconds since it was last provoked or saw its target up close
    float cooldown = 0.0f;     // seconds until it may attack again
    float flash = 0.0f;        // white hit flash, 0..1
    float deadTime = 0.0f;     // seconds since it died
    float notice = 0.0f;       // 0..1 noticing the player
    float calm = 0.0f;         // seconds it ignores the player (after giving up a chase)
    float stuck = 0.0f, bestDistance = 0.0f;
    engine::Vec2 slot;         // its place in the herd, around the leader
    float slotTimer = 0.0f;
    float lookTimer = 0.0f, lookYaw = 0.0f;
    float circleAngle = 0.0f, circleDir = 1.0f;
    engine::Vec2 fleeDir;
    float fleeTimer = 0.0f;
    float freeze = 0.0f;       // seconds of hit-stop left: no movement, no animation
    float slowed = 0.0f;       // seconds left moving at half speed (frost)
    bool struck = false;       // this strike already landed
    bool frozen = false;       // too far from the player to simulate
    std::uint32_t rolls = 0;   // runtime dice counter (hash of id + rolls)

    bool alive() const { return state != State::Dead; }
    // How far through the death it is: 0 just died .. 1 gone.
    float fade() const;
};

struct CreatureGroup {
    std::uint64_t id = 0;
    int species = 0;  // the family
    int animal = -1;  // which of the world's own animals it is (worldAnimals' index); -1: the family itself
    engine::Vec2 home;
    float roam = 18.0f;
    std::vector<Creature*> members;  // spawned ones, alive or dead (rebuilt when creatures leave)
    Creature* leader = nullptr;      // the first living member
    float alarm = 0.0f;              // seconds left fleeing
    engine::Vec2 threat;             // what it flees from
    float watch = 0.0f;              // seconds left watching the player warily
    bool hunting = false;            // after the player
    std::uint64_t attacker = 0;      // packs: whose turn it is to attack
};

// A creature's kill record as a save keeps it: how long until it may come back, in seconds
// of simulation (ticks don't survive a restart), and how many times it was killed (that
// seeds its loot rolls).
struct KillRecord {
    std::uint64_t id = 0;
    double respawnSeconds = 0.0;  // 0: it may come back
    std::uint32_t kills = 0;
};

// Every creature near the player. Groups (spawnGroupsInCell) spawn when their home comes
// within kSpawnDistance and leave past kDespawnDistance; killed creatures stay dead for
// kRespawnTicks. Behaviour runs in tick(). Pure: no GL (CreatureView draws them).
class Creatures {
public:
    static constexpr float kSpawnDistance = 140.0f;
    static constexpr float kDespawnDistance = 180.0f;
    static constexpr float kFreezeDistance = 95.0f;  // farther creatures stand still (unless fleeing or hunting)
    static constexpr std::size_t kMaxActive = 120;
    static constexpr std::uint64_t kTicksPerSecond = 60;  // the fixed tick
    static constexpr std::uint64_t kRespawnTicks = kTicksPerSecond * 60 * 5;  // five minutes of simulation
    static constexpr float kCorpseSeconds = 6.0f;              // a body lies, then sinks away

    // Loot tables and where drops go. Without them, deaths drop nothing.
    void setLoot(const LootTables* tables, LootSink sink);
    // Drops every creature and group (kill records stay: they're per creature id).
    void reset();
    void forgetKills() { respawnAt_.clear(); }

    // Spawns and despawns around the player (cheap: it looks every half second).
    void update(std::uint32_t seed, engine::Vec3 player, const CreatureDb& db, const GroundFn& ground);
    // One group, right away (tests and update). Members still waiting to respawn stay away.
    void spawnGroup(const SpawnGroup& group, const CreatureDb& db, const GroundFn& ground);
    void despawnGroup(std::uint64_t groupId);

    void tick(float dt, const CreaturePlayer& player, const CreatureWorld& world, CreatureEvents& events);

    // --- combat API --------------------------------------------------------------------
    // Damages a creature: white flash, recoil, knockback (it slides, with collisions), and
    // its temper's answer (skittish ones flee with their group, neutral ones fight back,
    // aggressive ones hunt). At 0 health it dies: death animation, loot thrown into the
    // LootSink, a kill record (it won't respawn for kRespawnTicks) and an event.
    HitResult hit(std::uint64_t id, const CreatureHit& hit, CreatureEvents* events = nullptr);
    // Hit-stop: the creature stops dead (no movement, no animation) for `seconds`; its
    // knockback carries on afterwards.
    void freeze(std::uint64_t id, float seconds);
    // A parried attacker reels: knocked back a little from `source`, no attacks for a while.
    void stagger(std::uint64_t id, float seconds, engine::Vec3 source);
    // Moves at half speed for `seconds` (frost).
    void slow(std::uint64_t id, float seconds);

    // Living creatures whose cylinder comes within `radius` of `center`, nearest first.
    void near(engine::Vec3 center, float radius, std::vector<CreatureTarget>& out) const;
    // Living creatures in a horizontal arc: within `reach` of `origin` (to their edge) and
    // within `halfAngle` of `yaw` (0 faces -Z; their width counts), and at a height the
    // origin can reach. Nearest first. For swings.
    void inArc(engine::Vec3 origin, float yaw, float halfAngle, float reach, std::vector<CreatureTarget>& out) const;
    // Living creatures a segment passes within `thickness` of, ordered along it. For
    // thrusts and arrows.
    void alongSegment(engine::Vec3 a, engine::Vec3 b, float thickness, std::vector<CreatureTarget>& out) const;
    // Solid living creatures as circles, for the player's collider query.
    void collidersNear(float x, float z, float radius, std::vector<Collider>& out, std::uint64_t except = 0) const;

    const Creature* find(std::uint64_t id) const;
    Creature* find(std::uint64_t id);
    const CreatureGroup* group(std::uint64_t id) const;
    const std::vector<std::unique_ptr<Creature>>& all() const { return creatures_; }
    std::size_t size() const { return creatures_.size(); }
    int alive() const;
    int groups() const { return static_cast<int>(groups_.size()); }
    // Kill records: whether a creature is waiting to respawn, and the tick it may.
    bool waitingToRespawn(std::uint64_t id) const;
    std::uint64_t respawnTick(std::uint64_t id) const;
    std::uint64_t ticks() const { return tick_; }
    // Every kill record (sorted by id), for a save; restoreKills replaces them with a loaded
    // save's, counting the waits from now.
    std::vector<KillRecord> killRecords() const;
    void restoreKills(std::span<const KillRecord> records);
    // Bumped whenever creatures come or go (views drop what they kept for those who left).
    int changes() const { return changes_; }
    const CreatureDb* db() const { return db_; }

private:
    void think(Creature& c, CreatureGroup& g, const CreatureDef& def, float dt, const CreaturePlayer& player,
               const CreatureWorld& world, const ColliderQuery& colliders, CreatureEvents& events);
    void calmly(Creature& c, CreatureGroup& g, const CreatureDef& def, float dt, const CreatureWorld& world,
                const ColliderQuery& colliders, engine::Vec2 avoid);
    void fight(Creature& c, CreatureGroup& g, const CreatureDef& def, float dt, const CreaturePlayer& player,
               const CreatureWorld& world, const ColliderQuery& colliders, engine::Vec2 avoid, CreatureEvents& events);
    void flee(Creature& c, CreatureGroup& g, const CreatureDef& def, float dt, const CreatureWorld& world,
              const ColliderQuery& colliders, engine::Vec2 avoid);
    void die(Creature& c, engine::Vec3 source, CreatureEvents* events);
    void provoke(Creature& c, CreatureGroup& g, const CreatureDef& def, engine::Vec3 source);
    float move(Creature& c, engine::Vec2 target, engine::Vec2 avoid, bool run, float dt, const CreatureWorld& world,
               const ColliderQuery& colliders, float speedScale = 1.0f);
    // stepPlayer, then swimmers float on the water.
    void step(Creature& c, const PlayerInput& input, float yaw, float dt, const CreatureWorld& world,
              const ColliderQuery& colliders, const PlayerTuning& tuning);
    void stand(Creature& c, engine::Vec2 avoid, float dt, const CreatureWorld& world, const ColliderQuery& colliders);
    bool pickGoal(Creature& c, CreatureGroup& g, const CreatureDef& def, const CreatureWorld& world);
    PlayerTuning tuning(const Creature& c, const CreatureDef& def) const;
    CreatureGroup* groupOf(const Creature& c);
    void rebuildGroups();
    float roll(Creature& c) const;
    float typicalPace(int species);  // the pace of a family's typical body (Locomotion::pace)

    std::vector<std::unique_ptr<Creature>> creatures_;
    std::vector<std::unique_ptr<CreatureGroup>> groups_;
    std::unordered_map<std::uint64_t, std::vector<SpawnGroup>> cells_;  // spawn cells seen lately
    std::unordered_map<std::uint64_t, std::uint64_t> respawnAt_;        // kill records: id -> tick
    std::unordered_map<std::uint64_t, std::uint32_t> kills_;            // times each id was killed (loot seeds)
    const CreatureDb* db_ = nullptr;
    std::vector<float> typicalPace_;  // per family, 0 until asked
    const LootTables* loot_ = nullptr;
    LootSink lootSink_;
    std::uint32_t seed_ = 0;
    std::uint64_t tick_ = 0;
    int ticksToUpdate_ = 0;
    int changes_ = 0;
};

}  // namespace rpg
