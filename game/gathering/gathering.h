#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "engine/math/mat4.h"
#include "engine/math/vec.h"
#include "game/combat/weapons.h"
#include "game/gathering/resources.h"
#include "game/items/inventory.h"
#include "game/items/loot.h"
#include "game/player/player.h"
#include "game/skills/skills.h"
#include "game/world/prop_models.h"
#include "game/world/world.h"

namespace engine {
class ParticleSystem;
}

namespace rpg {

// --- gathering: tools against trees, rocks and ore ------------------------------------------
//
// A tool swing (an attack of the moveset in hand, in its active phase) that covers a
// resource prop hits it at most once per swing: chips fly, the swing stops for a moment
// and the prop's progress bar fills. Gates (tool kind, tool tier, skill level) turn the
// hit into a clank and a "Needs ..." message instead. At the resource's health it's
// gathered: the world takes it away for a while (World::harvestProp, a stump in a tree's
// place), the skill gets XP, and the loot comes out: trees topple first and drop it where
// they land, rocks shatter and throw it out. Things picked by hand (E) go through pick().
// Pure: no GL; the drawing is GatheringView's.

// The player's side of one tick.
struct GatherInput {
    engine::Vec3 position;     // the player's feet
    float facing = 0.0f;       // yaw (0 faces -Z)
    float height = 1.45f;
    const AttackDef* attack = nullptr;  // the attack in progress (null: none, or a dodge)
    bool active = false;       // it's in its active phase
    std::uint32_t swing = 0;   // the attack's id (one hit per swing)
    float charge = 0.0f;       // how charged it was, 0..1
    float reach = 1.0f;        // the weapon's reach multiplier
    ToolStats tool;            // the item in hand as a tool
    bool hitCreature = false;  // this swing already hit a creature (no "Needs ..." then)
};

// What gathering reads and writes besides its own state.
struct GatherWorld {
    World* world = nullptr;
    engine::ParticleSystem* particles = nullptr;
    const PropModels* models = nullptr;   // model sizes for falling trees (null: rough defaults)
    const LootTables* loot = nullptr;
    const SkillDb* skills = nullptr;
    const PlayerSkills* playerSkills = nullptr;
    std::uint32_t seed = 0;
    double hours = 0.0;        // the clock (TimeOfDay::totalHours): regrowth is timed by it
};

struct GatherDrop {
    std::string item;
    int count = 0;
    engine::Vec3 position, velocity;
};
struct GatherXp {
    std::string skill;
    float xp = 0.0f;
};
struct GatherDone {
    std::string resource;  // its id in data/resources.txt
    std::string skill;     // the skill it trains
};
struct GatherMessage {
    engine::Vec3 position;
    std::string text;
    Pal color = Pal::Rose;
};

// What the rest of the game hears about this tick.
struct GatherEvents {
    std::vector<GatherDrop> drops;        // ground items (RpgApp::spawnGroundItem)
    std::vector<ItemStack> picked;        // straight into the inventory (picked by hand)
    std::vector<GatherXp> xp;
    std::vector<GatherMessage> messages;  // floating text: "Needs Mining 12"
    std::vector<GatherDone> gathered;     // resources gathered this tick (the Guide hears of them)
    float hitstop = 0.0f;                 // freeze the swing this long (PlayerCombat::impact)
    float shake = 0.0f;                   // camera shake to add, 0..1
    void clear() { *this = {}; }
};

// A resource being worked: its progress bar.
struct ResourceBar {
    std::uint64_t id = 0;
    std::string name;
    engine::Vec3 anchor;      // where the bar floats
    float health = 1.0f;      // 0..1 left
    float trail = 1.0f;       // 0..1 the pale segment catching up after a hit
    float trailHold = 0.0f;
    float sinceHit = 0.0f;
    float visible = 0.0f;     // 0..1 fading in and out
};

// A felled tree going down: it tips over around its base, bounces once where its crown
// meets the ground, lies a moment, then sinks away. Its loot drops where it lands.
struct FallingProp {
    PropInstance prop;          // as it stood
    engine::Vec3 direction;     // horizontal unit vector it falls toward
    float endAngle = 1.4f;      // radians from upright when it lands
    float age = 0.0f, prevAge = 0.0f;
    float length = 5.0f;        // base to the crown's center, meters
    float crown = 1.8f;         // the crown's radius, meters
    bool landed = false;
    std::vector<ItemStack> loot;
    std::vector<Pal> chips;     // its colors: wood first, then the crown's

    static constexpr float kFallSeconds = 1.15f;
    static constexpr float kLieSeconds = 1.3f;   // after landing, before it sinks
    static constexpr float kSinkSeconds = 1.4f;
    static constexpr float kLife = kFallSeconds + kLieSeconds + kSinkSeconds;
};
// The fall at `age` seconds: the angle from upright and how far it has sunk (meters). Pure.
struct FallPose {
    float angle = 0.0f;
    float sink = 0.0f;
};
FallPose fallPose(float age, float endAngle, float sinkDepth);
// The model matrix of a falling prop in that pose (its own transform, tipped over its base).
engine::Mat4 fallTransform(const FallingProp& fall, const FallPose& pose);

// The angle at which a crown `length` up a trunk, `crown` in radius, touches the ground
// when the tree falls from `base` toward `direction` (ground: the rendered height). Pure.
float fallEndAngle(engine::Vec3 base, engine::Vec3 direction, float length, float crown, const GroundFn& ground);

// A resource found near the player.
struct GatherTarget {
    PropInstance prop;
    const ResourceDef* resource = nullptr;
    float radius = 0.5f;    // its trunk or body, meters
    float distance = 0.0f;  // from the player to its edge
};

// What the player is facing with a tool in hand: shown above it (name, bar, gate).
struct GatherFocus {
    std::uint64_t id = 0;
    std::string name;
    engine::Vec3 anchor;
    float health = 1.0f;    // 0..1
    Gate gate = Gate::Ok;
    std::string message;    // why it can't be gathered yet ("" when it can)
};

class Gathering {
public:
    static constexpr float kFocusRange = 2.6f;    // a tool's hint shows for resources this close (to their edge)
    static constexpr float kFocusAngle = 1.0f;    // and this far to either side (radians)
    static constexpr float kHealDelay = 12.0f;    // seconds after the last hit before a resource heals
    static constexpr float kMessageWait = 1.2f;   // between two "Needs ..." messages

    // The resource data (after loading or reloading it: work in progress is forgotten).
    void setData(const ResourceDb* db);
    const ResourceDb* data() const { return db_; }
    // Drops everything in progress (but not the falls under way).
    void reset();

    void tick(float dt, const GatherInput& in, const GatherWorld& w, GatherEvents& out);

    // Picking a by-hand resource (E): what it gives goes to out.picked (if `fits` says the
    // inventory has room), and XP. Props that aren't resources but give an item (a stick
    // with no data) are picked the old way: gone for good.
    enum class Pick { Picked, Gated, Full, Nothing };
    Pick pick(std::uint64_t id, const GatherWorld& w, const std::function<bool(const std::vector<ItemStack>&)>& fits,
              GatherEvents& out);

    // The best resource gathered with tools in front of `from` within `range` of its edge
    // and `halfAngle` of `yaw`; `toolKind` non-empty: only those it gathers. For aim assist
    // and the hint.
    std::optional<GatherTarget> targetInFront(const World& world, engine::Vec3 from, float yaw, float range,
                                              float halfAngle, std::string_view toolKind = {}) const;

    // The nearest resource within `range` of `from` that `tool` can gather at the skill
    // levels `level` gives (every gate passes). For --autoharvest.
    std::optional<GatherTarget> nearestGatherable(const World& world, engine::Vec3 from, float range,
                                                  const ToolStats& tool,
                                                  const std::function<int(const std::string&)>& level) const;

    // --- for views ----------------------------------------------------------------------
    const std::vector<ResourceBar>& bars() const { return bars_; }
    const std::vector<FallingProp>& falling() const { return falling_; }
    const std::optional<GatherFocus>& focus() const { return focus_; }
    // How much of a resource's health has been knocked off (0 if untouched).
    float damage(std::uint64_t id) const;
    // Times a prop was gathered (loot rolls use it).
    int timesGathered(std::uint64_t id) const;

    // --- saves ----------------------------------------------------------------------------
    // Times each prop was gathered: the plain map a save needs.
    const std::unordered_map<std::uint64_t, int>& gatheredCounts() const { return gathered_; }
    // Replaces it with a loaded save's, and drops everything in progress, falls too.
    void restore(std::unordered_map<std::uint64_t, int> gathered);
    // The loot of felled trees still falling, where it will land (a save made mid-fall keeps
    // it as ground items).
    std::vector<GatherDrop> pendingDrops() const;

private:
    struct Work {
        float damage = 0.0f;
        float health = 1.0f;  // the resource's
        float sinceHit = 0.0f;
    };
    void strike(const GatherTarget& target, const GatherInput& in, const GatherWorld& w, GatherEvents& out);
    void gather(const PropInstance& prop, const ResourceDef& def, engine::Vec3 from, const GatherWorld& w,
                GatherEvents& out);
    void topple(const PropInstance& prop, const ResourceDef& def, engine::Vec3 from, std::vector<ItemStack> loot,
                const GatherWorld& w);
    void tickFalls(float dt, engine::Vec3 viewer, const GatherWorld& w, GatherEvents& out);
    void land(const FallingProp& fall, engine::Vec3 viewer, const GatherWorld& w, GatherEvents& out);
    void tickBars(float dt);
    void touchBar(const PropInstance& prop, const ResourceDef& def, float health);
    std::vector<ItemStack> rollFor(const PropInstance& prop, const ResourceDef& def, const GatherWorld& w) const;
    int skillLevel(const GatherWorld& w, const std::string& skill) const;
    void say(GatherEvents& out, engine::Vec3 at, std::string text, Pal color = Pal::Rose);

    const ResourceDb* db_ = nullptr;
    std::unordered_map<std::uint64_t, Work> work_;
    std::unordered_map<std::uint64_t, int> gathered_;  // times each prop was gathered
    std::vector<ResourceBar> bars_;
    std::vector<FallingProp> falling_;
    std::optional<GatherFocus> focus_;
    std::uint32_t lastSwing_ = 0;  // the swing that already hit something
    float messageWait_ = 0.0f;
    std::uint32_t effects_ = 0;    // seeds effect bursts
    std::vector<PropInstance> scratch_;
};

}  // namespace rpg
