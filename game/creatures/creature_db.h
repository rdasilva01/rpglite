#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "game/creatures/genome.h"
#include "game/world/terrain.h"

namespace rpg {

// --- what data/creatures.txt describes --------------------------------------------------------
//
// Animals and monsters are data. Every individual is built from a genome (genome.h); the
// data file gives the elements genomes may carry and the families wild ones come from: a
// family is a skeleton (skeleton.h: its typical one) with how far its individuals stray
// from it, the parts and colors they may have, plus how it moves, fights, behaves, groups
// up and where it lives.
// creature_genes.cpp makes the wild genomes, creature_builder.cpp builds the shapes,
// creatures.cpp runs them.

enum class CreatureKind : std::uint8_t { Animal, Monster };
// How it treats the player:
//   passive     ignores the player; runs off when hit
//   skittish    notices the player (sooner when they sprint), watches, then flees with its group
//   neutral     ignores the player until hit, then fights back with its group (flees when hurt)
//   aggressive  notices, chases, circles and attacks, up to its leash
enum class Temper : std::uint8_t { Passive, Skittish, Neutral, Aggressive };
// Alone: each wanders on its own (a pair of rabbits). Herds, flocks and packs follow a leader.
enum class GroupKind : std::uint8_t { Alone, Herd, Flock, Pack };
enum class SettlementRule : std::uint8_t { Any, Near, Away };

std::string_view temperName(Temper temper);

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
    float blossomMin = 0.0f, blossomMax = 1.0f;  // NatureFields::blossom (blossom groves)
    float water = 0.0f;  // > 0: open water within this many meters (at most kWaterSearch)
    float heightMin = 0.5f, heightMax = 200.0f;  // meters above sea level
    bool allows(Ground g) const { return (grounds >> static_cast<int>(g)) & 1u; }
};

// --- elements and aspects ---------------------------------------------------------------------
//
// Elements are data: a few base ones in a circle of strengths (each `strong` against
// another), hybrids made `from` two of them (or more: the prism carries all), which count
// as every element they're made of. A genome's Element gene is an index into the list, so
// the list is append-only, like the styles in genome.h. Aspects are a second, separate
// list (the Aspect gene): not something a wild creature is born with, a pet earns one by
// how it's raised. Both show on the body the same way: colors, parts from the vocabulary
// below and drifting particles.

// The marks an aspect may put on a creature (creature_builder.cpp builds them on any body
// plan), in its colors.
enum class ElementPart : std::uint8_t {
    Speckles,  // flecks scattered over the body
    Crescent,  // a crescent on the forehead
    Disc,      // a round mark on the forehead
    Rays,      // a crown of rays round the back of the head
    Arc,       // a crescent moon standing on the crown, its horns up
    Count
};
inline constexpr std::size_t kElementParts = static_cast<std::size_t>(ElementPart::Count);
std::string_view elementPartName(ElementPart part);
// How a base element shapes the parts that carry it (creature_builder.cpp): what grows on
// an ear, a tail, a mane... and how the coat is marked.
//   flames    tongues of flame; a warm glow rising from the belly
//   feathers  plumes and feathers; soft streaks along the coat
//   stone     plates, studs and clubs; mottled patches of rock
//   bolts     zigzags and spikes; jagged stripes
//   fins      fins, webs and frills; a pale underside under a shine line
enum class ElementShape : std::uint8_t { None, Flames, Feathers, Stone, Bolts, Fins, Count };
// The particles that drift off a creature (creature_aura.cpp).
enum class ElementAura : std::uint8_t { None, Embers, Snow, Sparks, Motes, Leaves, Dust, Drops, Steam, Gusts, Count };

struct ElementDef {
    std::string id;
    std::string name;
    std::array<Pal, 3> colors{Pal::Pink, Pal::PinkLight, Pal::Rose};  // main, light, dark
    // A base element: how the parts that carry it are shaped.
    ElementShape shape = ElementShape::None;
    // An aspect: the parts it recolors (-1 untouched, else which of its three colors the
    // part's color gene follows: kAspectColor + this), and its marks: -1 none, else the
    // color (0 main, 1 light, 2 dark) the mark is mostly drawn in, and how big it is.
    std::array<std::int8_t, kCreatureColors> accent;
    std::array<std::int8_t, kElementParts> parts;
    std::array<float, kElementParts> partSize;
    ElementAura aura = ElementAura::None;
    float auraRate = 1.0f;    // particles a second, near the player
    float health = 1.0f, attack = 1.0f, speed = 1.0f, defense = 1.0f;  // stat leanings
    std::vector<Habitat> habitats;  // where wild creatures carry it (any may fit); none: nowhere
    float weight = 1.0f;            // how common, among the elements that fit a spot
    float rare = 0.0f;              // the chance a wild creature anywhere carries it instead
    std::vector<int> from;          // a hybrid: the elements it's made of (empty: a base element)
    std::vector<int> strong;        // the elements it's strong against (the circle)
    std::vector<int> bases;         // the base elements it counts as: itself, or what it's made of
    std::vector<std::string> names; // the words a species that carries it is named with ("Ember": Emberfleece)

    ElementDef() {
        accent.fill(-1);
        parts.fill(-1);
        partSize.fill(1.0f);
    }
    bool has(ElementPart part) const { return parts[static_cast<std::size_t>(part)] >= 0; }
    bool hybrid() const { return !from.empty(); }
    // The three colors as a part draws them: its own first, then the other two.
    std::array<Pal, 3> partColors(ElementPart part) const;
};

// --- families ----------------------------------------------------------------------------------

struct Range {
    float lo = 0.0f, hi = 0.0f;
    float mid() const { return 0.5f * (lo + hi); }
};

// Color genes a part may take: alternatives, the first the most common. Empty: the part
// follows another (belly, head, legs, tail, wings -> body; snout, ears -> head; feet ->
// legs; mane, tip -> belly) or has a fixed default.
using ColorPicks = std::vector<std::uint8_t>;
using FamilyPaints = std::array<ColorPicks, kCreatureColors>;

// A coordinated color variant: overrides some paints; individuals pick one by weight.
struct CreatureLook {
    std::string name;
    float weight = 1.0f;
    FamilyPaints paints;
};

// A part the family's individuals may have.
struct FamilyPart {
    CreaturePartKind kind = CreaturePartKind::Ears;
    std::vector<std::uint8_t> styles;  // alternatives, the first the most common
    Range size{1.0f, 1.0f};
    float chance = 1.0f;  // how many individuals have it (antlers on some deer)
    bool rare = false;    // a rare find: rolled at exactly its chance, whatever the region, over the regular part
};

// What sort of animal a family is, for each world's own animals (the `world` block): one of
// those is its family crossed toward another of its kind, so a bird stays a bird.
enum class AnimalKind : std::uint8_t { None, Mammal, Bird, Reptile };
std::string_view animalKindName(AnimalKind kind);

// Each world's own animals (world_animals.h), as the `world` block of the data sets them.
struct WorldBand {
    float from = 0.0f;  // meters from the world's spawn where it starts
    float wild = 0.5f;  // how far its animals stray from their families (strayGenome: 0..2, past 1 strange)
    int animals = 0;    // how many the world has for it
    std::vector<int> always;  // families it always has an animal of (they come first among its animals)
};
struct WorldRules {
    std::vector<WorldBand> bands;  // by `from`, ascending; none: every group is its family
    // How many of the groups whose family has an animal there are that animal: this share
    // at the spawn, rising to `shareFar` by `shareBy` meters.
    float shareNear = 0.1f, shareFar = 0.75f, shareBy = 1500.0f;
    float mixFrom = 0.6f;  // animals at least this wild may lean toward another kind's family
    float recolor = 0.6f;  // how often an animal wears the coat of the family it leans toward
    // The far wilds: from `chaosFrom` meters on, this share of individuals are fully random.
    float chaosFrom = 6000.0f, chaosShare = 0.0f;
    // How fierce the wild is where each band starts, 0..1 (the `fierce` line; none: nowhere):
    // straight lines between the bands' starts and level past the last, so a first value of
    // 0 twice keeps the whole first band as it always was.
    std::vector<float> fierce;
    float fierceAt(float distance) const;
};

struct CreatureDef {
    std::string id;
    std::string name;
    CreatureKind kind = CreatureKind::Animal;
    AnimalKind animal = AnimalKind::None;  // set by the world block's `kind` lines
    SkeletonPlan skeleton;  // the typical body
    bool hasBody = false;   // its spine was given
    float spread = 0.1f;    // how far individuals' measures stray from it (0.1: a tenth either way)
    float varyMin = 0.92f, varyMax = 1.08f;  // the Size gene's range
    Coat coat = Coat::Plain;
    FamilyPaints paints;
    std::vector<CreatureLook> looks;         // at least one after parsing
    std::vector<FamilyPart> parts;
    float elemental = 0.25f;                 // how many wild individuals carry their land's element
    std::vector<float> affinity;             // per element: a factor on its weight for this family (empty: 1)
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
    float weight = 1.0f;  // how common, among the families that fit a spot
    // How far from the world's spawn its groups live (meters; rangeTo 0: no end): a family of
    // the far country never spawns nearer, and no world animal is based on it in a nearer band.
    float rangeFrom = 0.0f, rangeTo = 0.0f;
    bool inRange(float distance) const { return distance >= rangeFrom && (rangeTo <= 0.0f || distance < rangeTo); }
    // What a world animal based on it keeps of it: this share of its build (0: its measures
    // lean toward other families as far as its band says; 1: only parts and colors change),
    // and these parts as the family has them, bit per CreaturePartKind (a cross never swaps
    // them for another family's).
    float keeps = 0.0f;
    std::uint16_t keptParts = 0;
    // How much of the wild's fierceness it takes, 0..1 (the `menace` line; under 0: by what
    // it is, menaceShare).
    float menace = -1.0f;
    std::string loot;     // loot table (data/loot.txt); empty: drops nothing
    std::optional<bool> solid;  // blocks the player; default: bigger ones do
    bool grazes = true;   // lowers its head to graze (or peck, or sniff) when idle
    bool swims = false;   // paddles on the water's surface instead of stopping at the shore

    std::uint32_t key() const { return familyKey(id); }
    // A hunter on four legs or more, or one of a kind that always shows its fangs: the kind
    // without blushing cheeks.
    bool fierce() const;
    // The share of the wild's fierceness it shows (creature_genes.h): its `menace`, else by
    // its temper: hunters all of it, ones that fight back most, skittish and passive ones a
    // touch; farm animals (placed `near` settlements) none.
    float menaceShare() const;
    // The colors a part may take in a look, following the part's fallbacks. Never empty.
    const ColorPicks& colors(CreatureColor part, int look) const;
    // The part whose colors those are: itself, or the one it follows (parts that follow the
    // same one take the same pick).
    CreatureColor colorSource(CreatureColor part, int look) const;
    // The regular (not rare) part of a kind, if the family has one.
    const FamilyPart* part(CreaturePartKind kind) const;
};

// --- the database --------------------------------------------------------------------------

class CreatureDb {
public:
    CreatureDb();

    // Parses the format documented at the top of data/creatures.txt. Each bad line adds one
    // message to `errors` ("line 12: ..."); false if there were any (`out` is then
    // incomplete).
    static bool parse(std::string_view text, CreatureDb& out, std::vector<std::string>& errors);

    // Each world's own animals: the `world` block.
    const WorldRules& world() const { return world_; }
    // A number every parsed db gets, so what is worked out from one can be cached by it.
    std::uint32_t stamp() const { return stamp_; }

    const CreatureDef* find(std::string_view id) const;
    int indexOf(std::string_view id) const;      // -1 if there's none
    int indexOfKey(std::uint32_t familyKey) const;  // by Genome::family; -1 if there's none
    std::span<const CreatureDef> species() const { return species_; }  // the families
    std::size_t size() const { return species_.size(); }
    bool empty() const { return species_.empty(); }
    void add(CreatureDef def);

    // Elements: the first is always "plain" (no element), whatever the data says.
    std::span<const ElementDef> elements() const { return elements_; }
    const ElementDef& element(int index) const;  // out of range: plain
    int elementIndex(std::string_view id) const;  // -1 if there's none
    // Whether an element is one a part may carry: not plain, not made of others.
    bool baseElement(int index) const;
    // The hybrid made of exactly these two elements (in either order), or -1.
    int hybridOf(int a, int b) const;
    // How a blow of one element lands on a creature of another: strongFactor() when the
    // attacker is strong against the defender, weakFactor() when the defender is strong
    // against the attacker, 1 otherwise. A hybrid counts as every element it's made of, on
    // both sides; a strength and a weakness cancel (so the prism is never either). Plain
    // creatures neither have nor suffer an edge. Pure: a table built when the data loads.
    float elementFactor(int attacker, int defender) const;
    float strongFactor() const { return strongFactor_; }
    float weakFactor() const { return weakFactor_; }
    // Aspects: the first is always "none".
    std::span<const ElementDef> aspects() const { return aspects_; }
    const ElementDef& aspect(int index) const;  // out of range: none
    int aspectIndex(std::string_view id) const;  // -1 if there's none

    // A genome as one word, "<family id>.<genes>" (encodeGenes), and back. A family id alone
    // parses as that family's typical genome (baseGenome). Parsing also takes, after either,
    // "@<gene>=<level>" and "@<gene>~<value>" (that gene, by geneInfo's name, set to a level
    // or to the level nearest a value on its scale: "wolf@fierce~0.5@claws=20"), and then
    // ":<element>" and ":<aspect>" ("fox:fire", "sheep:steam:moon"): every part the creature
    // has carries that element (a hybrid's two in turn), under that aspect.
    std::string genomeWord(const Genome& genome) const;
    std::optional<Genome> parseGenome(std::string_view word, std::string* error = nullptr) const;

    // Every material the families' coats may use (fur_<color>, feathers_<color>,
    // wool_<color>) and every loot table named, for checking them.
    std::vector<std::string> materials() const;

private:
    friend class CreatureParser;
    std::vector<CreatureDef> species_;
    void buildFactors();

    std::vector<ElementDef> elements_;
    std::vector<ElementDef> aspects_;
    std::vector<float> factors_;  // elements x elements
    float strongFactor_ = 1.25f, weakFactor_ = 0.8f;
    WorldRules world_;
    std::uint32_t stamp_ = 0;
};

// The material of a coat in a color: "fur_peach", "wool_cream" ("" for a plain coat).
std::string coatMaterial(std::string_view coat, Pal color);
std::string_view coatName(Coat coat);
// --- what a creature's parts add up to -------------------------------------------------------------
//
// Elements belong to parts (ElementSlot). A creature is as much of an element as it has
// parts of it:
//   main    the base element most of its elemental parts are (ties: the one on the bigger
//           part: coat, tail, wings, mane, horns, ears, crest, feet);
//   second  the next;
//   named   what it's called: nothing (no elemental part); the main one; the hybrid of the
//           main and the second when the second has at least half as many parts as the
//           main; or the element made of more than two (the prism) when it has a part of
//           every one of them. Strengths and weaknesses go by this (CreatureDb::elementFactor).
//   affinity(element)  0..1, how well it does with an element: for a base one the share of
//           all its parts (plain ones count: they dilute) that are of it, so only a
//           creature whose every part is Fire reaches 1 at Fire; for a hybrid, the even mix
//           it has of all its parents (as many parts of each as of the rarest, over all
//           parts), so half Fire, half Water is 1 at Steam and 0.5 at each of the two.
struct ElementMix {
    struct Share {
        int element = 0;  // a base element (an index into the data's)
        int parts = 0;    // how many slots carry it
    };
    std::array<Share, kElementSlots> shares{};  // the base elements it has parts of, the main first
    int kinds = 0;      // how many of those
    int parts = 0;      // the slots it has (plain ones too)
    int elemental = 0;  // those that carry an element
    int named = 0;
    std::array<std::uint8_t, kElementSlots> slots{};  // each slot's base element; 0: plain, or no such part

    int main() const { return kinds > 0 ? shares[0].element : 0; }
    int second() const { return kinds > 1 ? shares[1].element : 0; }
    int count(int element) const;
    float affinity(const CreatureDb& db, int element) const;
};
ElementMix elementsOf(const CreatureDb& db, const Genome& genome);
// "Steam (Fire 3, Water 2)", "Fire (Fire 2)", "" for a plain creature.
std::string elementLabel(const CreatureDb& db, const ElementMix& mix);



// The typical member of a family: the middle of every range, its first look, the parts
// most individuals have, no element, neutral stats.
Genome baseGenome(const CreatureDef& def);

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
