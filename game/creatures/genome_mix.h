#pragma once

#include <cstdint>

#include "game/creatures/genome.h"

namespace rpg {

// --- crossing and varying genomes ---------------------------------------------------------------
//
// Two pure rules that make a new genome out of others'. Random creatures and each world's
// own animals are made with them (strayGenome, creature_genes.h), and breeding will be.
// Both give a valid genome for valid ones, and the same one for the same seed.

// How a cross goes.
struct CrossRule {
    // How far measures lean toward the other (0: the base's, 1: the other's): a roll in this
    // range each for the build, the spine, every pair of limbs and the tail.
    float leanMin = 0.35f, leanMax = 0.65f;
    float partChance = 0.5f;  // how often a part comes from the other
    float mutate = 0.25f;     // how often a blended measure ends a level off
    float coatChance = -1.0f; // how often the coat (its texture and colors) does; under 0: as often as any part
    bool keepParts = false;   // a part the base has is never lost to the other's lack of one: the cross only adds and swaps
};

// `base` crossed toward `other`:
//   - The body's layout stays the base's: its family, how many spine bones, limb pairs and
//     segments it has, what kind each pair is and where it hangs. Wings are limbs, so they
//     and what they carry stay too.
//   - Measures lean toward the other's. The spine is read as if the other had the base's
//     number of bones (the same length, sections and curve, its joints spread evenly along
//     it); a pair of limbs leans toward the other's pair of the same kind nearest along the
//     spine (none: it stays as it is); the stats and tempers lean too.
//   - Every part passes whole from one of the two, with its colors and its element: the coat
//     (its texture and the body's, belly's, head's and legs' colors), the feet, ears, horns,
//     tusks, mane, crest, wool, spots, beard, the nose with the snout's color, the eyes, and
//     the tail (its bones, colors and measures, sized to the base's body; where both have
//     one, its measures lean toward the other one's, joint by joint).
//   - The aspect is earned, not passed on: none.
Genome crossGenomes(const Genome& base, const Genome& other, const CrossRule& rule, std::uint32_t seed);

// The build varied as a whole, `amount` 0 (a little) .. 1 (a lot): one offset each for the
// girth (every spine section; the skull follows at half and has its own, the limbs'
// thickness follows at 60%), the body's length, the muzzle's length, the muzzle's section,
// the limbs' length, the tail's length, the tail's thickness and the overall size, with only
// a level or so of noise per joint, so bodies stay smooth. Offsets are in gene levels, about
// (1.2 + 3.2 x amount) of spread, never past two spreads. Counts, kinds, styles, colors and
// elements don't change. An amount under 0 (down to kVaryLeast) is less than a level: the
// difference between the individuals of one kind.
inline constexpr float kVaryLeast = -0.3f;
Genome varyBuild(const Genome& genome, float amount, std::uint32_t seed);

}  // namespace rpg
