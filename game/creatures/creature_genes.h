#pragma once

#include <cstdint>

#include "game/creatures/creature_db.h"
#include "game/creatures/creature_spawn.h"

namespace rpg {

// --- wild genomes ----------------------------------------------------------------------------------
//
// Every wild creature's genome is a pure function of (world seed, creature id) and of where
// its group lives: the family's ranges, biased by the regional strain, with the land's
// element, and now and then a rare find.
//
// Strains: the world is cut into squares of kStrainRegion meters. In each, a hash of
// (seed, family, region) picks where in every range the family's individuals sit there
// (longer legs, bigger ears), which look and which styles they favor, and how often they
// have the parts only some do. Individuals stray a little around that, so the sheep of one
// valley look related to each other and different from the next valley's.

inline constexpr float kStrainRegion = 384.0f;
int strainRegionOf(float coordinate);  // the region index along one axis

// Where an individual comes from.
struct WildSpot {
    int regionX = 0, regionZ = 0;  // its strain's region (strainRegionOf of its group's home)
    int element = 0;               // the element the land gives its family there (habitatElement); 0: none
    float fierce = 0.0f;           // how fierce the wild is at its group's home (WorldRules::fierceAt); 0: as ever
};

// Whether an element's habitats fit a point.
bool elementFits(const ElementDef& element, const HabitatSample& sample);
// The element the land gives a family around a point: one of those whose habitat fits, by
// weight, picked per (seed, family, region) so neighboring groups agree. 0 (plain) if none fits.
int habitatElement(const CreatureDb& db, std::uint32_t seed, int family, int regionX, int regionZ,
                   const HabitatSample& sample);

// What made an individual a find, if anything.
struct WildNotes {
    int rarePart = -1;         // the CreaturePartKind a `rare` line gave it, or -1
    bool rareElement = false;  // every part of it carries an element, which its land doesn't give
};

Genome wildGenome(const CreatureDb& db, int family, std::uint32_t seed, std::uint64_t id, const WildSpot& spot,
                  WildNotes* notes = nullptr);
// An individual of a kind that has a typical genome of its own (one of a world's own animals,
// world_animals.h; `kind` is that animal's key): the genome with its strain's and its own
// small variation of build (varyBuild: the valley's, then less than a level of its own), a
// coat pattern of its own, and the land's element as wildGenome gives it. Its kind's
// fierceness (see below) is in the typical genome, a level or so its own in each one; where
// the wild has none (`spot.fierce` 0: the first band, where an animal of the next one now
// and then strays in) it has none of the fearsome genes either.
inline constexpr float kStrainVary = -0.1f, kIndividualVary = -0.3f;
Genome wildIndividual(const CreatureDb& db, const Genome& typical, std::uint32_t kind, std::uint32_t seed, std::uint64_t id,
                      const WildSpot& spot, WildNotes* notes = nullptr);

// Makes a genome a creature of an element (any of the data's: a base one, a hybrid, the
// prism; 0: plain), on `parts` of the slots it has: every slot is cleared, then that many
// (at least one for each base element it's made of, at most all it has: kElementSlots is
// "every one", a pure creature) get the element's base elements in turn, so elementsOf
// names it that element whenever it has the parts for it. `seed` picks which slots.
void applyElement(Genome& genome, const CreatureDb& db, int element, int parts, std::uint32_t seed);
// A generated creature keeps a face that reads at a distance (the builder does the rest:
// creature_builder.h): its skull is at least kSkullShare as thick as the thickest of its
// body, and its head faces between kFaceDown below level and kFaceUp above it (the head's
// bend gives way). Every generator ends with it; the families' own genomes pass unchanged.
inline constexpr float kSkullShare = 0.45f;
inline constexpr float kFaceDown = 60.0f, kFaceUp = 30.0f;  // degrees
void keepFace(Genome& genome);

// A creature that strays from its family's typical one (baseGenome) by `wild`, 0..2: the
// recipe random creatures and each world's own animals share.
//   - Up to kCrossFrom only its build differs. Above it is crossed toward another family
//     (`other`; -1: none): its measures lean up to 40% x wild that way and each part passes
//     whole from it with a chance of 45% x wild (crossGenomes: the layout stays its own
//     family's, and it never loses a part it has: a cross only adds and swaps). `recolor`
//     is how often it wears the other's coat instead (under 0: as often as any part).
//   - Past 1 it grows strange, by wild - 1: it leans further (up to 60%, parts 75%), a part
//     or two come from a third family (`third`; -1: none), it grows a part or two nobody
//     gave it (horns, a crest, a mane, tusks, spots, a beard; the strangest now and then
//     wings) and more and more often carries an element of its own on a few parts: a base
//     one, or a hybrid for the strangest. Never one made of more than two (the prism): no
//     kind of animal is that; it is bred, or one creature's rare find (wildGenome).
//   - Then its build varies as a whole (varyBuild, by 0.25 + 0.4 x wild, up to 1 at wild 2).
//   - Its family holds on to what its `keeps` line says: that share of its build (the
//     measures lean and the build varies that much less) and the parts it names, as it has them.
//   - Above kCrossFrom it wears one of its family's looks and, of each part its typical
//     creature has, one of that part's styles: its own, by the seed.
//   - `wings` false: it grows none (it keeps the ones its family has).
// A pure function of its arguments; always a valid genome of `family`.
inline constexpr float kCrossFrom = 0.3f;
Genome strayGenome(const CreatureDb& db, int family, int other, float wild, std::uint32_t seed, int third = -1, float recolor = -1.0f,
                   bool wings = true);
// A random creature of a family, close to it: strayGenome toward another family of its sort
// the seed picks, an animal toward an animal, a monster toward a monster (`other`, where
// given, receives it: -1 when it wasn't crossed). wild 0 is the family with a build of its
// own, 1 as far as an animal that makes sense strays, up to 2 strange; above 2 it is
// chaosGenome instead.
inline constexpr float kRandomWild = 0.6f;
Genome randomGenome(const CreatureDb& db, int family, std::uint32_t seed, float wild = kRandomWild, int* other = nullptr);
// A fully random creature of a family, for stress tests of the skin and the locomotion:
// every count, part, color and slot's element rolled freely, the skeleton's measures within
// a broad band round the plain creature's (so it is any number of spine bones, tail bones
// and limb pairs of any kind), a pure function of the seed. Its parts carry one base
// element too few between them to make it the prism. The far wilds have a few (the data's
// `chaos`); nothing else like it lives in the wild.
Genome chaosGenome(const CreatureDb& db, int family, std::uint32_t seed);
// Grows a pair of wings on a genome that has none: a new pair of limbs at its shoulders,
// sized to its body (`size`: the wing part's), laid out for the wing style it has by then (a
// bat's: three bones that fold in a Z, LimbPlan::membrane). False when it has no pair to
// spare; true when it had wings already.
bool growWings(Genome& genome, float size = 1.0f);
// Gives a genome an aspect, as a pet earns one: the aspect gene, and the aspect's accent
// parts following its colors (0 takes it away; parts that followed it keep doing so, and
// read as the "none" aspect's colors).
void applyAspect(Genome& genome, const CreatureDb& db, int aspect);

// --- fierceness -------------------------------------------------------------------------------------
//
// The fearsome genes (genome.h: Fierce .. TailTipSize) are neutral in every family's typical
// creature. Two things raise them:
//   - The wild: the farther from the world's spawn, the fiercer its animals look (the data's
//     `fierce` line: none in the first band, at most about half far out). Only the face
//     (Fierce), claws, on a horned one the crown's first extra pair at most, and on a hunter
//     a few teeth: the top half of every gene, and the rest of them, are kept for great forms.
//   - Great forms: what a final evolution looks like (greaten, greatGenome). Nothing in the
//     wild is one.

// A creature of a family as fierce as the wild is somewhere (`fierceness` 0..1, as
// WorldRules::fierceAt gives it): the family's menaceShare of it on the genes above, each a
// little its own by `self`. Only those genes change, and only upward; 0 changes nothing.
void applyFierceness(Genome& genome, const CreatureDef& def, float fierceness, std::uint32_t self);
// How much of the wild's genes may show: the crown's first extra pair (an even level just
// under the third of the range where the second begins: models are built from even levels,
// meshGenome, and an odd one there would round up into the second pair's tip), and of the
// teeth this much of the wild's fierceness (at most half the range: three or four a side).
inline constexpr float kWildCrown = 20.0f / 63.0f, kWildTeeth = 0.9f;

// A creature grown toward the great form of its kind by `amount` 0..1 (0: itself; 1: all of
// it), every measure and every fearsome gene moving that share of its way, so the steps
// between are creatures too: a fierce face on a longer, flatter wedge of a skull (scaled
// ones most), teeth, a crown of horns and cheek and chin spikes, claws, spines running on
// down the back, a bigger body on thicker legs; for one with scales front legs bent out to
// the sides (and lengthened by as much as that lowers it), belly plates and a part on the
// tail's end; for one with wings of skin bigger wings carried raised, in a skin color of
// their own (from half way). A scaled one with wings also takes a great dragon's posture: the
// chest carried up on longer front legs and the head high on a longer, thicker neck rising in
// a curve, over a deeper chest and a heavier rump; by the seed kGreatLow of them stay long and
// low, and a scaled animal without wings only leans that way (kGreatLean). Most (kGreatDark)
// get black feet, spines and tail tip. `seed` picks what a great form may choose (the
// posture, the tail's part, the wings' skin, how far each part goes).
// It goes the way its kind does: the front legs take the length (a level is 7%) at which the
// other legs stand as folded against them as they did, in the model that is drawn, so a
// raised chest or a leg bent outward makes no hopper of a walker (locomotion.h reads a
// body's way of going from how its legs stand).
// It never loses or shrinks what it has, keeps its coat, its layout and its family, and ends
// with keepFace. Pure.
Genome greaten(const CreatureDb& db, const Genome& from, std::uint32_t seed, float amount = 1.0f);
// The great form of a family: its typical creature in one of its looks (by the seed), greatened.
Genome greatGenome(const CreatureDb& db, int family, std::uint32_t seed, float amount = 1.0f);
inline constexpr float kGreatSize = 1.7f;  // how much bigger a scaled great form is (others kGreatSizeFur)
inline constexpr float kGreatSizeFur = 1.4f;
inline constexpr float kGreatLow = 0.25f;   // the share of great dragons that stay long and low (the others stand upright)
inline constexpr float kGreatLean = 0.3f;   // how much of a great dragon's posture a scaled animal without wings takes
inline constexpr float kGreatDark = 0.65f;  // the share of great forms with black feet, spines and tail tip

// --- stats -----------------------------------------------------------------------------------------

// An individual's numbers: its family's, scaled by its stat genes and the leanings of its
// element (as far as its parts are elemental) and its aspect.
struct CreatureStats {
    float health = 1.0f;
    float damage = 0.0f;
    float walkSpeed = 1.0f, runSpeed = 4.0f;
    float defense = 1.0f;  // blows land as damage / defense
    float alert = 10.0f, flee = 25.0f, leash = 40.0f;  // senses, by its temper leanings
    float bold = 0.0f, wary = 0.0f;                    // the leanings themselves, -1..1
    int element = 0;          // what its parts make it (ElementMix::named): 0 plain
    float elemental = 0.0f;   // the share of its parts that carry an element, 0..1
};
CreatureStats creatureStats(const CreatureDb& db, const CreatureDef& def, const Genome& genome);

}  // namespace rpg
