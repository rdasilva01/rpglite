#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "engine/math/vec.h"
#include "game/character/character_anim.h"
#include "game/character/character_db.h"
#include "game/npc/dialogue.h"
#include "game/npc/residents.h"
#include "game/play/interaction.h"
#include "game/player/player.h"
#include "game/world/collision.h"
#include "game/world/settlements.h"

namespace rpg {

// --- where villagers walk ------------------------------------------------------------------

// A settlement's spots (all but the vendors'), linked where the straight walk between two
// is clear of its buildings, walls and solid props (stalls, wells, benches...). Villagers
// walk from node to node along the links, so they never try to walk through a house. Pure.
struct WalkGraph {
    struct Node {
        engine::Vec2 position;
        float yaw = 0.0f;  // the spot's facing
        SpotKind kind = SpotKind::Plaza;
        int spot = -1;     // index into Settlement::spots
    };
    std::vector<Node> nodes;
    std::vector<std::vector<int>> links;

    int nodeOfSpot(int spot) const;  // -1 if the spot isn't a node
    int nearest(engine::Vec2 p) const;
};
WalkGraph buildWalkGraph(const Settlement& settlement, float clearance = 0.4f);
// Whether a straight walk from a to b keeps `clearance` from the settlement's obstacles.
bool walkClear(const Settlement& settlement, engine::Vec2 a, engine::Vec2 b, float clearance);

// --- moving -------------------------------------------------------------------------------

// An unhurried walk that doesn't wade: stepPlayer's tuning for villagers, with strides
// for legs `leg` long (hip to sole; 0: a human's).
PlayerTuning villagerTuning(float height, float radius, float leg = 0.0f);

// One tick of walking `body` toward `target`: stepPlayer with a synthesized input (so
// slopes, water and colliders work as they do for the player), slowing down at the end
// and steered by `avoid` (a push away from neighbors). Returns the distance left.
float walkToward(PlayerState& body, engine::Vec2 target, engine::Vec2 avoid, float dt, const GroundFn& ground,
                 const ColliderQuery& colliders, const PlayerTuning& tuning);

// --- the people ---------------------------------------------------------------------------

struct Villager {
    // Shelter: danger nearby (a hostile creature, a fight): hurry home and wait at the door.
    // Home: bedtime: walk home and go in (indoors) until the morning.
    enum class Mode : std::uint8_t { Idle, Walk, Talk, Stall, Shelter, Home };

    Resident resident;
    SettlementPtr settlement;
    std::shared_ptr<const WalkGraph> graph;
    float height = 1.45f;
    float radius = 0.28f;
    float leg = 0.36f;  // hip to sole: their strides
    engine::Vec2 home;  // where they belong: their door, stall or the heart

    PlayerState body;      // feet, velocity, facing, walk cycle
    PlayerState prevBody;  // the previous tick, for render blending
    CharacterMotion motion;
    CharacterMotion prevMotion;

    Mode mode = Mode::Idle;
    Mode afterTalk = Mode::Idle;
    float timer = 0.0f;       // seconds left idling or talking
    int node = -1;            // the node it stands at or walks from
    int target = -1;          // the node it walks to
    float faceYaw = 0.0f;     // standing: turns to face this
    float lookYaw = 0.0f;     // standing: glances around
    float lookTimer = 0.0f;
    float stuck = 0.0f;       // seconds without getting closer
    float bestDistance = 0.0f;
    std::uint32_t rolls = 0;  // runtime dice counter (hash of id + rolls)
    bool frozen = false;      // too far from the player to simulate
    // Gone in for the night: not drawn, not solid, can't be talked to.
    bool indoors = false;
    engine::Vec2 door;        // where they go in at night: their door, or a vendor's nearest one
    float doorYaw = 0.0f;     // facing out of it
    float bedtime = 21.0f, wakeTime = 6.5f;  // hours of the day, from the id
    bool nightOwl = false;    // guards and innkeepers stay out all night

    int talks = 0;            // conversations so far
    std::string line;         // the speech bubble's text
    float lineAge = 0.0f;
    float lineTime = 0.0f;    // how long the bubble shows

    bool talking() const { return mode == Mode::Talk; }
    // Whether it's this villager's sleeping time at `hour` (0..24).
    bool asleepAt(float hour) const { return !nightOwl && (hour >= bedtime || hour < wakeTime); }
};

// Every villager near the player: settlements' residents (residentsOf) spawn when their
// settlement comes within kSpawnDistance and leave past kDespawnDistance. Behaviour runs in
// tick(): idle and look around, walk to a linked spot, idle there; vendors stay behind
// their stalls, guards patrol the streets, innkeepers keep near the tavern. At night (the
// hour from setHour) everyone but guards and innkeepers walks home at their own bedtime
// and goes in until the morning. Pure: no GL (VillagerView draws them).
class Villagers {
public:
    // The time of day (0..24) for bedtimes; set it before update() and tick().
    void setHour(float hour) { hour_ = hour; }
    float hour() const { return hour_; }

    static constexpr float kSpawnDistance = 150.0f;   // from the settlement's edge
    static constexpr float kDespawnDistance = 190.0f;
    static constexpr float kFreezeDistance = 72.0f;   // farther villagers stand still
    static constexpr std::size_t kMaxActive = 200;

    void reset();
    // Spawns and despawns around the player (cheap: it looks every half second).
    void update(std::uint32_t seed, engine::Vec3 player, const CharacterDb& db, const GroundFn& ground);
    // One settlement's people, right away (tests and update).
    void spawn(std::uint32_t seed, const SettlementPtr& settlement, const CharacterDb& db, const GroundFn& ground);
    void despawn(std::uint64_t settlementId);

    void tick(float dt, engine::Vec3 player, const GroundFn& ground, const ColliderQuery& world);
    // Danger at `at`: everyone within `radius` (but guards) hurries to their home door and
    // waits there until kShelterSeconds pass without another alarm.
    void alarm(engine::Vec2 at, float radius);
    static constexpr float kShelterSeconds = 8.0f;

    // Villagers as circles, for the player's collider query (`except` leaves one out).
    void collidersNear(float x, float z, float radius, std::vector<Collider>& out, std::uint64_t except = 0) const;
    // "Talk to <name>" targets for the interaction system.
    void gather(engine::Vec3 center, float radius, std::vector<Interactable>& out) const;
    // The villager stops, turns to the player (in tick) and says its next line. Returns it
    // (null if there is no such villager). `goods` fills {goods} (empty: a stall's goods, or
    // "fine wares"): what a trader sells.
    const std::string* talk(std::uint64_t id, const DialogueDb& dialogue, const CharacterDb& db,
                            std::string_view goods = {});
    // Keeps a talking villager talking (facing the player) for at least `seconds` more:
    // while the player trades with them.
    void attend(std::uint64_t id, float seconds);

    const Villager* find(std::uint64_t id) const;
    const std::vector<std::unique_ptr<Villager>>& all() const { return villagers_; }
    std::size_t size() const { return villagers_.size(); }
    int spawnedSettlements() const { return static_cast<int>(present_.size()); }
    // Bumped whenever villagers come or go (views drop what they kept for those who left).
    int changes() const { return changes_; }

private:
    void behave(Villager& v, float dt, engine::Vec3 player, const GroundFn& ground, const ColliderQuery& colliders);
    void chooseTarget(Villager& v);
    float roll(Villager& v) const;

    std::vector<std::unique_ptr<Villager>> villagers_;
    struct Present {
        SettlementPtr settlement;
        std::shared_ptr<const WalkGraph> graph;
    };
    std::unordered_map<std::uint64_t, Present> present_;  // spawned settlements, by id
    int changes_ = 0;
    std::uint32_t seed_ = 0;
    int ticksToUpdate_ = 0;
    float hour_ = 12.0f;
};

}  // namespace rpg
