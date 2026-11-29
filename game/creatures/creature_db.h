#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "game/character/character_db.h"
#include "game/world/terrain.h"

namespace rpg {

// --- what data/creatures.txt describes --------------------------------------------------------
//
// Animals and monsters are data: a body plan from a small C++ vocabulary (quadruped, bird,
// blob, mushroom) shaped by proportions, painted part by part, with features (ears, horns,
// tails, wool...), plus how they move, fight, behave, group up and where they live.
// creature_builder.cpp builds the shapes; creatures.cpp runs them.

enum class CreatureKind : std::uint8_t { Animal, Monster };
enum class BodyPlan : std::uint8_t { Quadruped, Bird, Blob, Mushroom };
// How it moves: a trot that turns into a gallop, hops, a waddle, or bounces.
enum class Gait : std::uint8_t { Walk, Hop, Waddle, Bounce };
// How it treats the player:
//   passive     ignores the player; runs off when hit
//   skittish    notices the player (sooner when they sprint), watches, then flees with its group
//   neutral     ignores the player until hit, then fights back with its group (flees when hurt)
//   aggressive  notices, chases, circles and attacks, up to its leash
enum class Temper : std::uint8_t { Passive, Skittish, Neutral, Aggressive };
// Alone: each wanders on its own (a pair of rabbits). Herds, flocks and packs follow a leader.
enum class GroupKind : std::uint8_t { Alone, Herd, Flock, Pack };
enum class SettlementRule : std::uint8_t { Any, Near, Away };

std::string_view bodyPlanName(BodyPlan plan);
std::string_view temperName(Temper temper);

// Parts that take paints (a palette color or a material, see Dye).
enum class CreaturePart : std::uint8_t {
    Body, Belly, Head, Snout, Legs, Feet, Ears, Inner, Horns, Tail, Spots, Wool, Mane, Eyes, Beak, Comb, Cap, Count
};
inline constexpr std::size_t kCreaturePartCount = static_cast<std::size_t>(CreaturePart::Count);
std::string_view creaturePartName(CreaturePart part);
using CreaturePaints = std::array<std::optional<Dye>, kCreaturePartCount>;

// Features and their shapes (the shape names, per kind, in creatureFeatureShapes).
enum class CreatureFeatureKind : std::uint8_t { Ears, Horns, Tail, Wool, Spots, Comb, Beard, Mane, Nose, Count };
enum class CreatureEars : std::uint8_t { Round, Pointed, Long, Floppy };
enum class CreatureHorns : std::uint8_t { Nubs, Curled, Antlers, Swept, Tusks };
enum class CreatureTail : std::uint8_t { Puff, Bushy, Thin, Curly, Short, Fan };
enum class CreatureSpots : std::uint8_t { Patches, Dots };
enum class CreatureNose : std::uint8_t { Button, Pig, Beak, Bill };
std::string_view creatureFeatureName(CreatureFeatureKind kind);
std::span<const std::string_view> creatureFeatureShapes(CreatureFeatureKind kind);

struct CreatureFeature {
    CreatureFeatureKind kind = CreatureFeatureKind::Ears;
    int shape = 0;        // CreatureEars, CreatureHorns... by kind
    float size = 1.0f;
    float chance = 1.0f;  // how many individuals have it (antlers on some deer)
    std::optional<Dye> paint;  // default: its part's paint (ears, horns, tail, wool...)
};

// Body proportions, in meters at size 1 (each plan has its own defaults, see the data
// file's header).
struct BodyParams {
    float length = 0.8f;      // body, nose-to-tail axis
    float height = 0.5f;      // body
    float width = 0.5f;       // body
    float legs = 0.3f;        // visible leg below the body
    float thickness = 0.07f;  // leg radius
    float head = 0.2f;        // head radius
    float neck = 0.15f;       // neck length
    float slope = 40.0f;      // neck angle above horizontal, degrees
    float snout = 1.0f;       // muzzle or beak length, relative
    float tilt = 0.0f;        // body pitch, degrees (+ = front up)
    float feet = 1.0f;        // hoof or paw length, relative (rabbits: big hind feet)
};
BodyParams defaultBodyParams(BodyPlan plan);

// A color variant: overrides some paints; individuals pick one by weight.
struct CreatureLook {
    std::string name;
    float weight = 1.0f;
    CreaturePaints paints;
};

struct CreatureAttackDef {
    float damage = 0.0f;     // 0: it never attacks
    float range = 1.0f;      // meters from its edge to the target's
    float cooldown = 1.6f;   // seconds between attacks
    float windup = 0.4f;     // seconds of wind-up before the strike
    float knockback = 4.0f;  // m/s pushed into the target
};

struct Habitat {
    std::uint8_t grounds = 0x1f;  // bit per Ground (grass, dirt, sand, rock, snow)
    float forestMin = 0.0f, forestMax = 1.0f;  // NatureFields::forest (clearings punched in)
    float regionMin = 0.0f, regionMax = 1.0f;  // NatureFields::forestRegion (woodland at large)
    float meadowMin = 0.0f, meadowMax = 1.0f;
    float coldMin = 0.0f, coldMax = 1.0f;
    float shoreMin = 0.0f, shoreMax = 1.0f;  // NatureFields::shore (reed beds where high)
    float water = 0.0f;  // > 0: open water within this many meters (at most kWaterSearch)
    float heightMin = 0.5f, heightMax = 200.0f;  // meters above sea level
    bool allows(Ground g) const { return (grounds >> static_cast<int>(g)) & 1u; }
};

struct CreatureDef {
    std::string id;
    std::string name;
    CreatureKind kind = CreatureKind::Animal;
    BodyPlan plan = BodyPlan::Quadruped;
    BodyParams body;
    bool hasBody = false;
    float size = 1.0f;                     // multiplies every body measure
    float varyMin = 0.92f, varyMax = 1.08f;  // individual size spread
    CreaturePaints paints;
    std::vector<CreatureLook> looks;       // at least one after parsing
    std::vector<CreatureFeature> features;
    Gait gait = Gait::Walk;
    float walkSpeed = 1.2f, runSpeed = 4.0f;  // m/s
    float health = 5.0f;
    CreatureAttackDef attack;
    Temper temper = Temper::Skittish;
    float alert = 10.0f;  // notices the player within this (meters)
    float flee = 25.0f;   // runs until this far from the threat
    float leash = 40.0f;  // gives up a chase this far from home
    GroupKind group = GroupKind::Alone;
    int groupMin = 1, groupMax = 1;
    float roam = 18.0f;   // wanders this far from home
    Habitat habitat;
    SettlementRule settlements = SettlementRule::Any;
    float settlementDistance = 0.0f;  // near: within this of a settlement's edge; away: at least this
    std::uint8_t settlementKinds = 0x7;  // near: bit per SettlementKind (hut, village, town)
    float weight = 1.0f;  // how common, among the species that fit a spot
    std::string loot;     // loot table (data/loot.txt); empty: drops nothing
    std::optional<bool> solid;  // blocks the player; default: bigger ones do
    bool grazes = true;   // lowers its head to graze (or peck, or sniff) when idle
    bool swims = false;   // paddles on the water's surface instead of stopping at the shore

    // The paint of a part for a look, falling back along the part's defaults
    // (belly -> body, snout -> head, feet -> legs...).
    Dye paint(CreaturePart part, int look) const;
    const CreatureFeature* feature(CreatureFeatureKind which) const;
};

// --- the database --------------------------------------------------------------------------

class CreatureDb {
public:
    // Parses the format documented at the top of data/creatures.txt. Each bad line adds one
    // message to `errors` ("line 12: ..."); false if there were any (`out` is then
    // incomplete).
    static bool parse(std::string_view text, CreatureDb& out, std::vector<std::string>& errors);

    const CreatureDef* find(std::string_view id) const;
    int indexOf(std::string_view id) const;  // -1 if there's none
    std::span<const CreatureDef> species() const { return species_; }
    std::size_t size() const { return species_.size(); }
    bool empty() const { return species_.empty(); }
    void add(CreatureDef def) { species_.push_back(std::move(def)); }

    // Every material and loot table the data names, for checking them.
    std::vector<std::string> materials() const;

private:
    friend class CreatureParser;
    std::vector<CreatureDef> species_;
};

// The game's creature data: data/creatures.txt. F5 reloads it.
class CreatureData {
public:
    // On any error it logs every problem, keeps the previous data and returns false.
    bool load(const std::string& path);
    const CreatureDb& db() const { return db_; }

private:
    CreatureDb db_;
};

}  // namespace rpg
