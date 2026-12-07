#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "engine/math/vec.h"
#include "game/creatures/creature_db.h"
#include "game/creatures/creature_genes.h"

namespace rpg {

// --- each world's own animals ---------------------------------------------------------------------
//
// Besides the families of the data, every world has a roster of animals of its own, made
// from its seed: species, not one-off individuals. Each is based on a family (whose
// behaviour, habitat, groups, loot and base stats it has: it is that family in the
// simulation) and has a typical genome of its own: its family's crossed toward another
// family and its build varied as a whole (strayGenome), so it reads as a mammal or a bird
// that could exist. Its individuals are that genome with a small variation each
// (wildIndividual), so the player meets a herd of the same animal.
//
// How strange the wild is depends on how far from the world's spawn it lies. The data's
// `world` block cuts the distance into bands (WorldRules): each has its own animals, wilder
// from band to band (the first lean only toward families of their own kind: a mammal toward
// a mammal; from `mix` on toward any), and each animal is most at home in one direction from
// the spawn, so north and south differ. Near the spawn they are little more than a color
// and build of their own; past wild 1 they grow strange: parts of a third family, parts
// nobody gave them, wings, an element of their own. Where a family fits the land, its group
// is the family itself or one of the world's animals based on it: rarely at the spawn,
// mostly far out (`share`). Farm animals (families a settlement rule places `near`) are
// always themselves.
//
// Families with a `range` (the drake) live only that far from the spawn: an animal is based
// on one, and leans toward one, only in the bands that start within it, and a band may
// name families it always has an animal of (its `band` line: every world's far bands have a
// dragon of their own). Where a kind has a winged family that lives only far out (the
// reptiles' drake), that range is where the kind's wings begin: nearer the spawn none of
// that kind's animals grows wings, and none has both horns and tusks unless its family
// does. So lizards and snakes live from the spawn on, and what reads as a dragon only far.
//
// Names are two words ("Mossback"): the second a part the animal really has (a horn only on
// one with horns, a fleece only on one with wool, a wing only on a winged one, a scale only
// on a scaled one), the first a word for how it looks or
// where it lives, or, for an animal that carries an element, one of that element's `names`
// in the data ("Emberfleece" is of fire or magma). No other animal gets an element's word.

struct WorldAnimal {
    int index = 0;           // its place in the roster
    std::uint32_t key = 0;   // a hash of (seed, index): what its individuals' strains are rolled with
    std::string name;        // "Mossback"
    int family = 0;          // the family it is based on: an index into the CreatureDb
    int other = -1;          // the family it leans toward (-1: none)
    int third = -1;          // past wild 1: another one a part or two come from (-1: none)
    AnimalKind kind = AnimalKind::None;
    int band = 0;            // an index into WorldRules::bands
    float wild = 0.5f;       // its band's
    float heading = 0.0f;    // the direction from the spawn it is most at home in, radians (atan2(z, x))
    float from = 0.0f;       // meters from the spawn: it lives no nearer (its family's range; one that grew wings: its kind's wings')
    Genome genome;           // its typical member
};

struct WorldAnimals {
    engine::Vec2 spawn;  // the world's spawn point (x, z)
    std::vector<WorldAnimal> animals;  // by band, then as rolled
};

// Where a world's player starts (findSpawn on the seed's terrain), as (x, z).
engine::Vec2 worldSpawn(std::uint32_t seed);

// A world's roster: a pure function of (seed, data). worldAnimals keeps the last one asked
// for (per thread; a reloaded db is another one), so its reference only holds until the
// next call with another seed or db: copy what must last. makeWorldAnimals always makes it.
WorldAnimals makeWorldAnimals(std::uint32_t seed, const CreatureDb& db);
const WorldAnimals& worldAnimals(std::uint32_t seed, const CreatureDb& db);

// The band a distance from the spawn lies in (-1: before the first, or there are none).
int worldBandAt(const WorldRules& rules, float distance);
// How many of the groups there are the world's animals rather than their families.
float worldShareAt(const WorldRules& rules, float distance);

// What a group of a family living at `home` is: one of the roster (its index), or -1: the
// family itself. `hash` gives its rolls (the group's own). An animal of the band there
// comes up with the share of that distance in the direction it is at home in, and down to
// a sixth of it the other way; the band before's now and then, so bands run into each other.
int worldAnimalAt(const WorldAnimals& world, const CreatureDb& db, int family, engine::Vec2 home, std::uint32_t hash);

}  // namespace rpg
