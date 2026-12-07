#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "engine/math/hash.h"
#include "game/creatures/skeleton.h"
#include "game/palette.h"

namespace rpg {

// --- the vocabulary genes pick from ------------------------------------------------------------
//
// Every list here is append-only: genomes are kept as numbers (in saves and on command
// lines), so a style keeps its number for good. New ones go last.

// The texture of the coat on the body, head, legs, ears, tail and wings (the materials
// fur_<color>, feathers_<color> and scales_<color>; wool always uses wool_<color>). A scaled
// creature's belly is plain: smooth skin in its belly color.
enum class Coat : std::uint8_t { Plain, Fur, Feathers, Scales };
inline constexpr int kCoats = 4;

// Parts: a style (0 = the creature has none) and a size each, on whatever skeleton the
// creature has (see creature_builder.h). The tail isn't one: it is bones (skeleton.h). Wings
// are limbs; the part is what they carry.
enum class EarStyle : std::uint8_t { None, Round, Pointed, Long, Floppy };
enum class HornStyle : std::uint8_t { None, Nubs, Curled, Antlers, Swept, Single };
enum class TuskStyle : std::uint8_t { None, Tusks, Fangs };
enum class WingStyle : std::uint8_t { None, Feather, Bat, Fairy };
enum class ManeStyle : std::uint8_t { None, Ruff, Ridge };
enum class CrestStyle : std::uint8_t { None, Comb, Tuft, Spines, Cap };
enum class WoolStyle : std::uint8_t { None, Puffs };
enum class SpotStyle : std::uint8_t { None, Patches, Dots, Stripes };
enum class BeardStyle : std::uint8_t { None, Tuft };
// The nose has no "none": every face has one.
enum class NoseStyle : std::uint8_t { Button, Pig, Beak, Bill, Nostrils };
// What the end of the tail carries (its own gene, with a size that starts at nothing).
enum class TailTipStyle : std::uint8_t { None, Blade, Club, Spikes };
inline constexpr int kTailTipStyles = 4;
std::string_view tailTipStyleName(TailTipStyle style);

enum class CreaturePartKind : std::uint8_t { Ears, Horns, Tusks, Wings, Mane, Crest, Wool, Spots, Beard, Nose, Count };
inline constexpr std::size_t kCreaturePartKinds = static_cast<std::size_t>(CreaturePartKind::Count);
std::string_view creaturePartKindName(CreaturePartKind kind);
// The style names of a part kind as data files write them, in enum order without "none"
// (so name i is style i + 1; the nose's name i is style i).
std::span<const std::string_view> creaturePartStyles(CreaturePartKind kind);
// The style a name means (0 = none for "none"), or nothing if the kind has no such style.
std::optional<int> creaturePartStyle(CreaturePartKind kind, std::string_view name);
std::string_view creaturePartStyleName(CreaturePartKind kind, int style);

// The parts of the body that take a color.
enum class CreatureColor : std::uint8_t {
    Body, Belly, Head, Snout, Legs, Feet, Ears, Inner, Horns, Tail, Tip, Spots, Wool, Mane, Crest, Wings, Eyes, Count
};
inline constexpr std::size_t kCreatureColors = static_cast<std::size_t>(CreatureColor::Count);
std::string_view creatureColorName(CreatureColor part);

// Elements belong to parts. Each of these slots carries one base element of its own, or
// none (plain): the coat (the body's skin, fur or wool, with the head and the legs), and
// the parts that stand out from it. A slot whose part the creature doesn't have (no horns)
// carries nothing. The smaller details (tusks, beard, nose, spots, wool) follow the coat.
// What a creature is called and how well it does with each element follow from its slots
// (elementsOf, creature_db.h). Append-only, like everything a genome numbers.
enum class ElementSlot : std::uint8_t { Coat, Ears, Horns, Tail, Wings, Mane, Crest, Feet, Count };
inline constexpr std::size_t kElementSlots = static_cast<std::size_t>(ElementSlot::Count);
std::string_view elementSlotName(ElementSlot slot);
// The slot a painted part belongs to (its element's colors are what `element` paints it).
ElementSlot colorSlot(CreatureColor part);

// A color gene is a palette pick: 0..29 a Pal entry, or one of the three colors of the
// element of the part's own slot (kElementColor + 0 main, + 1 light, + 2 dark; a plain
// slot: the plain element's) or of the creature's aspect (kAspectColor + 0..2).
inline constexpr std::uint8_t kElementColor = 32;
inline constexpr std::uint8_t kAspectColor = 36;
inline constexpr std::uint8_t kColorGeneMax = kAspectColor + 2;
constexpr bool validColorGene(int v) {
    return (v >= 0 && v < static_cast<int>(Pal::Count)) || (v >= kElementColor && v <= kElementColor + 2) ||
           (v >= kAspectColor && v <= kAspectColor + 2);
}

// --- genes ---------------------------------------------------------------------------------------
//
// A genome is the family plus kGeneCount genes, each a level 0..max (max <= 63) of one of
// three kinds:
//   Scalar  a measure on a fixed scale: geneValue(gene, level) is meters, degrees or a
//           factor. Blend two by averaging levels, mutate by nudging, grow by raising.
//   Choice  one of a vocabulary above (or a seed): pass one parent's on unchanged.
//   Color   a palette pick (see kElementColor): pass on unchanged.
// The slots' elements and the Aspect are choices from the data file's lists, which are
// append-only too.
//
// The layout (new genes go before Count; words written before they existed read them as
// their neutral level):
//   Pep, Size                  how lively it moves: calm (below 1) .. bouncy (how it moves at
//                              all comes from its skeleton: locomotion.h); the whole
//                              creature's scale. Neither is in the mesh: a model serves all
//   Spine .. the limbs         the skeleton (skeleton.h): every count, and the measures of the
//                              most joints there can be, so the genes of a bone or a limb it
//                              doesn't have yet lie dormant until a count is turned up:
//     Spine, RumpWidth, RumpHeight, then per bone (boneGene): Length, Bend, Width, Height
//     HeadBend, Muzzle, MuzzleWidth, MuzzleHeight, NoseTip, MuzzleSet
//     TailBones, TailLength, TailRaise, TailCurl, a thickness per joint (tailThickGene), TailFlat
//     Limbs, then per pair (limbGene): Kind, At, Segments, Side, Set, three lengths, four
//     thicknesses, two bends, Rake, Foot
//   Ears, EarSize .. Nose, NoseSize   the 10 parts, a style and a size each
//   Coat, Pattern, EyeSize, Blush     coat texture, the seed that scatters spots and wool,
//                                     eye size, blushing cheeks
//   BodyColor .. EyeColor (17)        a color per CreatureColor
//   CoatElement .. FeetElement (8)    each ElementSlot's element: 0 plain, else an index into
//                                     the data's elements, a base one (anything else reads as
//                                     plain)
//   Aspect                            the aspect a pet earned by how it was raised (an index
//                                     into the data's aspects; 0: none, as every wild creature)
//   Health, Attack, Speed, Defense    factors on the family's base numbers
//   Bold, Wary                        temper leanings around the family's usual (0): -1 timid ..
//                                     +1 fierce; -1 trusting .. +1 watchful
//   Fierce .. TailTipSize             the fearsome parts (kBaseGenes on): every one grows in from
//                                     nothing, level by level, and at 0 the creature is exactly
//                                     what the genes before them make it:
//     Fierce          the face: eyes narrow, slant and slit, brow ridges grow over them, the
//                     blush goes, a jaw line runs back under the eye and the jaw opens
//     Teeth           a row of teeth along the jaw, from the middle of the row toward its ends
//     Crown           more pairs of horns behind the first, fanned back and down to the cheeks
//                     (a body with horns)
//     ChinSpikes      spikes under the chin and along the jaw's corner
//     Sprawl (per limb pair)  a leg's elbow or knee points out to the side, its foot set
//                     outside the shoulder
//     Claws           toes with claws on feet and hands
//     WingCarry       wings carried raised and half open instead of folded on the flank
//     WingSkin        the color of a wing's skin between arm and fingers: 0 the wings' own,
//                     else a palette entry + 1
//     Plates          bands of plates down the underside, throat to tail
//     SpineRun        a crest of spines runs on down the back and the tail (a crest of spines)
//     TailTip, TailTipSize   a part on the tail's end (TailTipStyle), and its size from nothing
inline constexpr int kBoneGenes = 4;
inline constexpr int kLimbGenes = 16;
enum class Gene : std::uint8_t {
    Pep, Size,
    Spine, RumpWidth, RumpHeight,
    Bones,  // kMaxSpineBones x kBoneGenes
    HeadBend = Bones + kBoneGenes * kMaxSpineBones, Muzzle, MuzzleWidth, MuzzleHeight, NoseTip, MuzzleSet,
    TailBones, TailLength, TailRaise, TailCurl,
    TailThick,  // kMaxTailBones + 1
    TailFlat = TailThick + kMaxTailBones + 1,
    Limbs,
    LimbGenes,  // kMaxLimbPairs x kLimbGenes
    Ears = LimbGenes + kLimbGenes * kMaxLimbPairs, EarSize, Horns, HornSize, Tusks, TuskSize, Wings, WingSize, Mane, ManeSize,
    Crest, CrestSize, Wool, WoolSize, Spots, SpotSize, Beard, BeardSize, Nose, NoseSize,
    Coat, Pattern, EyeSize, Blush,
    BodyColor, BellyColor, HeadColor, SnoutColor, LegColor, FeetColor, EarColor, InnerColor, HornColor,
    TailColor, TipColor, SpotColor, WoolColor, ManeColor, CrestColor, WingColor, EyeColor,
    CoatElement, EarElement, HornElement, TailElement, WingElement, ManeElement, CrestElement, FeetElement,
    Aspect,
    Health, Attack, Speed, Defense, Bold, Wary,
    Fierce, Teeth, Crown, ChinSpikes,
    Sprawl,  // kMaxLimbPairs
    Claws = Sprawl + kMaxLimbPairs, WingCarry, WingSkin, Plates, SpineRun, TailTip, TailTipSize,
    Count
};
// The genes every creature had before the fearsome parts: a word of this many characters is a
// whole creature, and the genes after them are only written while one of them isn't neutral.
inline constexpr std::size_t kBaseGenes = static_cast<std::size_t>(Gene::Fierce);
constexpr Gene sprawlGene(int pair) {
    return static_cast<Gene>(static_cast<int>(Gene::Sprawl) + pair);
}
// A spine bone's genes, and a limb pair's (Length, Thick and Bend are the first of 3, 4 and 2).
enum class BoneGene : std::uint8_t { Length, Bend, Width, Height };
enum class LimbGene : std::uint8_t { Kind, At, Segments, Side, Set, Length, Thick = Length + 3, Bend = Thick + 4, Rake = Bend + 2, Foot };
constexpr Gene boneGene(int bone, BoneGene which) {
    return static_cast<Gene>(static_cast<int>(Gene::Bones) + kBoneGenes * bone + static_cast<int>(which));
}
constexpr Gene tailThickGene(int joint) {
    return static_cast<Gene>(static_cast<int>(Gene::TailThick) + joint);
}
constexpr Gene limbGene(int pair, LimbGene which, int index = 0) {
    return static_cast<Gene>(static_cast<int>(Gene::LimbGenes) + kLimbGenes * pair + static_cast<int>(which) + index);
}
inline constexpr std::size_t kGeneCount = static_cast<std::size_t>(Gene::Count);
inline constexpr int kGeneLevels = 64;  // every gene is 0..63 at most: one character of a genome word

enum class GeneKind : std::uint8_t { Scalar, Choice, Color };
// How a scalar gene's level maps to its value.
enum class GeneScale : std::uint8_t {
    None,      // not a scalar
    Linear,    // lo + (hi - lo) * level / 63
    Log,       // lo * (hi / lo) ^ (level / 63): the same relative step everywhere
    Square,    // hi * (level / 63)^2: from 0, finer near it (legs, necks)
    Factor,    // hi ^ ((level - 32) / 31): 1 at level 32, hi at 63, 1 / hi near 0
};
struct GeneInfo {
    std::string_view name;
    GeneKind kind = GeneKind::Scalar;
    std::uint8_t max = 63;      // the highest level
    std::uint8_t neutral = 32;  // the level of a plain creature: what a missing gene reads as
    GeneScale scale = GeneScale::None;
    float lo = 0.0f, hi = 1.0f;
};
const GeneInfo& geneInfo(Gene gene);
// A scalar gene's value at a level, and the nearest level to a value (clamped to the scale).
float geneValue(Gene gene, int level);
int geneLevel(Gene gene, float value);
// Where a value sits on a scalar gene's scale, between levels (clamped to the scale): what
// blending two measures works with.
float geneLevelExact(Gene gene, float value);

constexpr Gene partStyleGene(CreaturePartKind kind) {
    return static_cast<Gene>(static_cast<int>(Gene::Ears) + 2 * static_cast<int>(kind));
}
constexpr Gene partSizeGene(CreaturePartKind kind) {
    return static_cast<Gene>(static_cast<int>(Gene::EarSize) + 2 * static_cast<int>(kind));
}
constexpr Gene slotGene(ElementSlot slot) {
    return static_cast<Gene>(static_cast<int>(Gene::CoatElement) + static_cast<int>(slot));
}
constexpr Gene colorGene(CreatureColor part) {
    return static_cast<Gene>(static_cast<int>(Gene::BodyColor) + static_cast<int>(part));
}

// The key of a family: a hash of its id, so a genome doesn't depend on the order of the
// data file.
constexpr std::uint32_t familyKey(std::string_view id) {
    const std::uint32_t h = engine::hashString(id);
    return h == 0 ? 1U : h;
}

struct Genome {
    std::uint32_t family = 0;  // familyKey(id): whose behaviour and base stats it has; 0: none
    std::array<std::uint8_t, kGeneCount> genes;

    Genome();  // a plain creature: every gene at its neutral level
    std::uint8_t operator[](Gene g) const { return genes[static_cast<std::size_t>(g)]; }
    std::uint8_t& operator[](Gene g) { return genes[static_cast<std::size_t>(g)]; }
    // A scalar gene's value (geneValue of its level).
    float value(Gene g) const { return geneValue(g, (*this)[g]); }
    // Sets a scalar gene to the level nearest a value.
    void set(Gene g, float v) { (*this)[g] = static_cast<std::uint8_t>(geneLevel(g, v)); }
    bool operator==(const Genome&) const = default;
};
struct GenomeHash {
    std::size_t operator()(const Genome& g) const;
};

// Every gene within its range (colors: a palette entry or an element color).
bool validGenome(const Genome& genome);
// Out-of-range genes pulled back in (colors that mean nothing become Cream).
void clampGenome(Genome& genome);

// The genes as text: one character per gene, in order, from kGeneAlphabet (level 0 is
// '0', 10 'A', 36 'a', 62 '_', 63 '+'): the kBaseGenes first, then the fearsome ones up to
// the last that isn't neutral (so a creature without them has the word it always had).
// decodeGenes reads a word back: missing genes at the end keep their neutral level and
// characters past the last gene are ignored (words from older and newer versions both
// read); a character that isn't a level of its gene fails. The family isn't in the word:
// CreatureDb::genomeWord puts its id in front.
// setGene sets one gene by its name (geneInfo's) to a level, for command lines and data:
// false if there is no such gene or the level isn't one of its levels.
inline constexpr std::string_view kGeneAlphabet = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz_+";
std::string encodeGenes(const Genome& genome);
bool decodeGenes(std::string_view word, Genome& genome);
std::optional<Gene> geneNamed(std::string_view name);
bool setGene(Genome& genome, std::string_view name, int level);

// --- what the genes say ----------------------------------------------------------------------------

struct PartForm {
    int style = 0;  // 0: none (the nose: its first style)
    float size = 1.0f;
    explicit operator bool() const { return style != 0; }
};

// A genome decoded into plain measures: what the builder and the simulation read.
struct CreatureForm {
    float pep = 1.0f;   // the Pep gene: calm .. bouncy
    float size = 1.0f;  // the Size gene: scales the whole model
    SkeletonPlan skeleton;
    std::array<PartForm, kCreaturePartKinds> parts;
    Coat coat = Coat::Plain;
    std::uint32_t pattern = 0;
    float eyeSize = 1.0f;
    bool blush = true;
    std::array<std::uint8_t, kCreatureColors> colors{};  // color genes (see kElementColor)
    // Each slot's element gene, 0 where the creature has no such part (see slotPresent).
    std::array<std::uint8_t, kElementSlots> elements{};
    int aspect = 0;
    // The fearsome parts, each 0 (none: the creature as the genes above make it) .. 1.
    float fierce = 0.0f;      // the face
    float teeth = 0.0f;       // the row of teeth
    float crown = 0.0f;       // more pairs of horns
    float chinSpikes = 0.0f;
    float claws = 0.0f;
    float plates = 0.0f;      // the belly's
    float spineRun = 0.0f;    // how far past the neck the spines run on
    int wingSkin = 0;         // 0: the wings' color; else a palette entry + 1
    TailTipStyle tailTip = TailTipStyle::None;
    float tailTipSize = 0.0f;

    const PartForm& part(CreaturePartKind kind) const { return parts[static_cast<std::size_t>(kind)]; }
};
CreatureForm formOf(const Genome& genome);
// The skeleton a genome describes, and the genes of a skeleton (measures go to the nearest
// level, so skeletonOf gives nearly the same plan back).
SkeletonPlan skeletonOf(const Genome& genome);
void setSkeleton(Genome& genome, const SkeletonPlan& plan);
// Whether a creature has the part a slot is: the coat always; a tail when it has tail
// bones; wings when a pair of its limbs are wings; feet when it has legs or arms.
bool slotPresent(const Genome& genome, ElementSlot slot);
// Whether one of its limb pairs is of a kind.
bool hasLimb(const Genome& genome, LimbKind kind);
// Whether it shows wings: the part, on a pair of wing limbs.
bool wingedGenome(const Genome& genome);

// The genome a model is built from: the genes that don't change the mesh (size, stats,
// temper, and the dormant genes of bones and limbs it doesn't have) at their neutral level,
// and measures rounded to every `step`-th level, so individuals that look the same share
// one mesh. The simulation takes its shape from the
// same genome, so what's drawn is what collides.
inline constexpr int kMeshStep = 2;
Genome meshGenome(const Genome& genome, int step = kMeshStep);

}  // namespace rpg
