#include "game/creatures/creature_genes.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

#include "engine/core/sort.h"
#include "engine/math/hash.h"
#include "engine/math/scalar.h"
#include "game/creatures/genome_mix.h"

namespace rpg {
namespace {

// What each hash axis decides (the strain's and the individual's use the same numbers).
enum Axis : std::uint32_t {
    kSize = 1,
    kPep = 2,
    kBody = 10,        // + body gene index
    kPartSize = 40,    // + part kind
    kPartStyle = 60,   // + part kind
    kPartChance = 80,  // + part kind
    kLook = 100,
    kColor = 120,      // + the color part the pick comes from
    kStat = 150,       // + 0..5: health, attack, speed, defense, bold, wary
    kPower = 160,
    kElemental = 170,
    kPattern = 180,
    kEyes = 181,
    kRare = 200,       // + index of the family's part line (three axes each, 100 apart)
    kRareElement = 600,  // + element
    kFierce = 900,       // the wild's fierceness: + gene, and the individual's own share of it
    kStray = 0x8000u,  // a second roll of an axis
};

constexpr float kStrainShare = 0.36f;      // how far a strain sits from the middle of a range (of its width)
constexpr float kIndividualShare = 0.14f;  // how far individuals stray around their strain
constexpr float kFavorite = 0.86f;         // how many individuals take their strain's style or color
constexpr float kChanceBias = 1.1f;        // how much a strain bends the chance of a part only some have
constexpr float kLookBoost = 6.0f;         // a strain's favorite look is this many times as common
constexpr float kSecondElement = 0.08f;    // how many elemental individuals have a part of another element too

std::uint32_t idHash(std::uint64_t id) {
    return engine::hashCombine(static_cast<std::uint32_t>(id), static_cast<std::uint32_t>(id >> 32));
}

// An index into n alternatives, the first the most common: weights 1, 1/2, 1/3...
std::size_t favoriteOf(std::size_t n, float roll) {
    float total = 0.0f;
    for (std::size_t i = 0; i < n; ++i) total += 1.0f / static_cast<float>(i + 1);
    float pick = roll * total;
    for (std::size_t i = 0; i < n; ++i) {
        const float w = 1.0f / static_cast<float>(i + 1);
        if (pick < w) return i;
        pick -= w;
    }
    return n - 1;
}

// The land's element on an individual: elements belong to parts, and most wild parts are
// plain. For some individuals (more of them in some regions) the land's element shows on
// one to three of their parts (more where the strain runs strong), and now and then one
// more part has caught another element. A rare find anywhere: a pure one, every part of it.
// `strain` and `self` are the hashes its strain's and its own rolls come from.
void landElement(Genome& g, const CreatureDb& db, const CreatureDef& def, std::uint32_t strain, std::uint32_t self,
                 const WildSpot& spot, WildNotes* notes) {
    const auto region = [&](std::uint32_t axis) { return engine::unitFloat(engine::hashCombine(strain, axis)); };
    const auto own = [&](std::uint32_t axis) { return engine::unitFloat(engine::hashCombine(self, axis)); };
    const std::span<const ElementDef> elements = db.elements();
    if (spot.element > 0 && def.elemental > 0.0f) {
        float chance = def.elemental;
        if (chance < 1.0f) chance = std::pow(chance, std::exp(-kChanceBias * (2.0f * region(kElemental) - 1.0f)));
        if (own(kElemental) < chance) {
            const float much = 0.6f * region(kPower) + 0.4f * own(kPower);
            applyElement(g, db, spot.element, 1 + std::min(2, static_cast<int>(much * 3.0f)), engine::hashCombine(self, kPower));
            if (own(kPower + kStray) < kSecondElement) {
                const std::vector<int>& mine = elements[static_cast<std::size_t>(spot.element)].bases;
                std::vector<int> others;
                for (std::size_t e = 1; e < elements.size(); ++e) {
                    if (db.baseElement(static_cast<int>(e)) && std::find(mine.begin(), mine.end(), static_cast<int>(e)) == mine.end()) {
                        others.push_back(static_cast<int>(e));
                    }
                }
                for (std::size_t i = 0; i < kElementSlots && !others.empty(); ++i) {
                    const auto slot = static_cast<ElementSlot>((i + engine::hashCombine(self, kPower + 1) % kElementSlots) % kElementSlots);
                    if (!slotPresent(g, slot) || g[slotGene(slot)] != 0) continue;
                    g[slotGene(slot)] = static_cast<std::uint8_t>(others[engine::hashCombine(self, kPower + 2) % others.size()]);
                    // The land's element stays its main one: a stray that would take over
                    // (a bigger part than the land's only one) tries a smaller part.
                    const int main = elementsOf(db, g).main();
                    if (std::find(mine.begin(), mine.end(), main) != mine.end()) break;
                    g[slotGene(slot)] = 0;
                }
            }
        }
    }
    for (std::size_t e = 1; e < elements.size(); ++e) {
        if (elements[e].rare <= 0.0f || own(kRareElement + static_cast<std::uint32_t>(e)) >= elements[e].rare) continue;
        if (static_cast<int>(e) != spot.element && notes) notes->rareElement = true;
        applyElement(g, db, static_cast<int>(e), static_cast<int>(kElementSlots), engine::hashCombine(self, kRareElement));
    }
}

}  // namespace

int strainRegionOf(float coordinate) {
    return static_cast<int>(std::floor(coordinate / kStrainRegion));
}

bool elementFits(const ElementDef& element, const HabitatSample& sample) {
    return std::any_of(element.habitats.begin(), element.habitats.end(),
                       [&](const Habitat& h) { return habitatAllows(h, sample); });
}

int habitatElement(const CreatureDb& db, std::uint32_t seed, int family, int regionX, int regionZ,
                   const HabitatSample& sample) {
    if (family < 0 || family >= static_cast<int>(db.size())) return 0;
    const CreatureDef& def = db.species()[static_cast<std::size_t>(family)];
    const std::span<const ElementDef> elements = db.elements();
    // An element's weight for this family here: 0 where its habitats don't fit.
    const auto weightOf = [&](std::size_t e) {
        if (!elementFits(elements[e], sample)) return 0.0f;
        return elements[e].weight * (e < def.affinity.size() ? def.affinity[e] : 1.0f);
    };
    float total = 0.0f;
    for (std::size_t e = 1; e < elements.size(); ++e) total += weightOf(e);
    if (total <= 0.0f) return 0;
    float pick = total * engine::unitFloat(engine::hash2(regionX, regionZ,
                                                         engine::hashCombine(engine::hashCombine(seed, 0xE1E3u), def.key())));
    int last = 0;
    for (std::size_t e = 1; e < elements.size(); ++e) {
        const float w = weightOf(e);
        if (w <= 0.0f) continue;
        last = static_cast<int>(e);
        if (pick < w) return last;
        pick -= w;
    }
    return last;
}

void applyElement(Genome& g, const CreatureDb& db, int element, int parts, std::uint32_t seed) {
    for (std::size_t i = 0; i < kElementSlots; ++i) g[slotGene(static_cast<ElementSlot>(i))] = 0;
    if (element <= 0 || element >= static_cast<int>(db.elements().size())) return;
    const std::vector<int>& bases = db.element(element).bases;
    if (bases.empty()) return;
    // The slots it has, shuffled.
    std::array<ElementSlot, kElementSlots> slots{};
    std::size_t count = 0;
    for (std::size_t i = 0; i < kElementSlots; ++i) {
        if (slotPresent(g, static_cast<ElementSlot>(i))) slots[count++] = static_cast<ElementSlot>(i);
    }
    const auto rank = [&](ElementSlot slot) { return engine::hashCombine(seed, 0x5107u + static_cast<std::uint32_t>(slot)); };
    engine::sortFew(slots.begin(), slots.begin() + count, [&](ElementSlot x, ElementSlot y) { return rank(x) < rank(y); });
    const std::size_t take = std::min(count, std::max<std::size_t>(bases.size(), static_cast<std::size_t>(std::max(parts, 1))));
    for (std::size_t i = 0; i < take; ++i) g[slotGene(slots[i])] = static_cast<std::uint8_t>(bases[i % bases.size()]);
}

void keepFace(Genome& g) {
    const int n = std::clamp<int>(g[Gene::Spine], 1, kMaxSpineBones);
    const Gene skullWidth = boneGene(n - 1, BoneGene::Width), skullHeight = boneGene(n - 1, BoneGene::Height);
    // Sections share one scale, so a share of a thickness is a number of levels under it.
    const int under = static_cast<int>(geneLevelExact(Gene::RumpWidth, 0.1f) - geneLevelExact(Gene::RumpWidth, 0.1f * kSkullShare));
    int wide = g[Gene::RumpWidth], tall = g[Gene::RumpHeight];
    for (int b = 0; b + 1 < n; ++b) {
        wide = std::max<int>(wide, g[boneGene(b, BoneGene::Width)]);
        tall = std::max<int>(tall, g[boneGene(b, BoneGene::Height)]);
    }
    g[skullWidth] = static_cast<std::uint8_t>(std::max<int>(g[skullWidth], wide - under));
    g[skullHeight] = static_cast<std::uint8_t>(std::max<int>(g[skullHeight], tall - under));
    // Where the head faces, in the plane it nods in: 0 level, up positive.
    const Skeleton sk = buildSkeleton(skeletonOf(g));
    const float pitch = std::atan2(sk.forward.y, -sk.forward.z) * (180.0f / engine::kPi);
    const float kept = std::clamp(pitch, -kFaceDown, kFaceUp);
    if (kept != pitch) g.set(Gene::HeadBend, g.value(Gene::HeadBend) + kept - pitch);
}

// One of a family's looks (by weight) and, of each part its typical creature has, one of
// that part's styles: the typical genome wears the first of each.
void pickVariant(Genome& g, const CreatureDef& def, std::uint32_t seed) {
    const auto roll = [&](std::uint32_t salt) { return engine::unitFloat(engine::hashCombine(seed, salt)); };
    const auto oneOf = [&](std::size_t n, std::uint32_t salt) {
        return std::min(n - 1, static_cast<std::size_t>(roll(salt) * static_cast<float>(n)));
    };
    for (const FamilyPart& p : def.parts) {
        if (p.rare || p.styles.size() < 2 || g[partStyleGene(p.kind)] == 0) continue;
        g[partStyleGene(p.kind)] = p.styles[oneOf(p.styles.size(), 0x57E0u + static_cast<std::uint32_t>(p.kind))];
    }
    int look = 0;
    if (def.looks.size() > 1) {
        float total = 0.0f;
        for (const CreatureLook& l : def.looks) total += l.weight;
        float pick = roll(0x100Cu) * total;
        look = static_cast<int>(def.looks.size()) - 1;
        for (std::size_t i = 0; i < def.looks.size(); ++i) {
            if (pick < def.looks[i].weight) {
                look = static_cast<int>(i);
                break;
            }
            pick -= def.looks[i].weight;
        }
    }
    for (std::size_t c = 0; c < kCreatureColors; ++c) {
        const auto part = static_cast<CreatureColor>(c);
        const ColorPicks& picks = def.colors(part, look);
        // (Parts that follow another one's color take the same pick of it.)
        g[colorGene(part)] = picks[oneOf(picks.size(), 0xC010u + static_cast<std::uint32_t>(def.colorSource(part, look)))];
    }
}

Genome strayGenome(const CreatureDb& db, int family, int other, float wild, std::uint32_t seed, int third, float recolor, bool wings) {
    if (family < 0 || family >= static_cast<int>(db.size())) return {};
    const CreatureDef& def = db.species()[static_cast<std::size_t>(family)];
    const float w = std::clamp(wild, 0.0f, 1.0f);
    const float s = std::clamp(wild - 1.0f, 0.0f, 1.0f);  // past 1: how strange
    const auto known = [&](int f) { return f >= 0 && f < static_cast<int>(db.size()) && f != family; };
    const auto roll = [&](std::uint32_t salt) { return engine::unitFloat(engine::hashCombine(seed, salt)); };
    const auto typical = [&](int f) { return baseGenome(db.species()[static_cast<std::size_t>(f)]); };
    Genome g = typical(family);
    // What its family holds on to: a share of its build, and the parts it names.
    const float give = 1.0f - std::clamp(def.keeps, 0.0f, 1.0f);
    if (w > kCrossFrom) pickVariant(g, def, engine::hashCombine(seed, 0x0A11u));
    const Genome own = g;
    if (w > kCrossFrom && known(other)) {
        CrossRule rule{(0.25f * w + 0.15f * s) * give, (0.4f * w + 0.2f * s) * give, 0.45f * w + 0.3f * s, 0.25f};
        // (A family that holds on to its build wears another's coat less often too.)
        rule.coatChance = recolor < 0.0f || give >= 1.0f ? recolor : recolor * (0.4f + 0.6f * give);
        rule.keepParts = true;
        g = crossGenomes(g, typical(other), rule, engine::hashCombine(seed, 0xC2055u));
    }
    const auto keepOwn = [&] {
        for (std::size_t k = 0; k < kCreaturePartKinds; ++k) {
            if (!((def.keptParts >> k) & 1u)) continue;
            const auto kind = static_cast<CreaturePartKind>(k);
            g[partStyleGene(kind)] = own[partStyleGene(kind)];
            g[partSizeGene(kind)] = own[partSizeGene(kind)];
        }
    };
    keepOwn();
    if (s > 0.0f) {
        // A part or two of a third family's, on the body as it is.
        if (known(third) && third != other) {
            CrossRule rule{0.0f, 0.0f, 0.2f + 0.3f * s, 0.0f};
            rule.coatChance = 0.0f;
            rule.keepParts = true;
            g = crossGenomes(g, typical(third), rule, engine::hashCombine(seed, 0x3D1Bu));
            keepOwn();
        }
        // Parts nobody gave it: one, two for the strangest.
        constexpr CreaturePartKind kExtras[] = {CreaturePartKind::Horns, CreaturePartKind::Crest, CreaturePartKind::Mane,
                                                CreaturePartKind::Tusks, CreaturePartKind::Spots, CreaturePartKind::Beard};
        const std::uint32_t first = engine::hashCombine(seed, 0xE87Au);
        int extras = s > 0.5f ? 2 : 1;
        for (std::uint32_t i = 0; i < std::size(kExtras) && extras > 0; ++i) {
            const CreaturePartKind kind = kExtras[(first + i) % std::size(kExtras)];
            if (g[partStyleGene(kind)] != 0 || roll(0xE880u + i) > 0.3f + 0.4f * s) continue;
            const std::size_t styles = creaturePartStyles(kind).size();  // (its style 0 is "none")
            if (styles < 2) continue;
            g[partStyleGene(kind)] = static_cast<std::uint8_t>(1U + engine::hashCombine(seed, 0xE890u + i) % (styles - 1));
            g.set(partSizeGene(kind), 0.95f + 0.3f * roll(0xE8A0u + i));
            --extras;
        }
        // Wings, on the strangest that have a pair of limbs to spare (where they may have them).
        if (wings && s > 0.5f && g[Gene::Wings] == 0 && roll(0x3195u) < 0.35f * s) {
            g.set(Gene::WingSize, 0.9f + 0.25f * roll(0x3196u));
            const std::size_t styles = creaturePartStyles(CreaturePartKind::Wings).size();
            g[Gene::Wings] = static_cast<std::uint8_t>(1U + engine::hashCombine(seed, 0x3197u) % (styles - 1));
            if (!growWings(g, g.value(Gene::WingSize))) g[Gene::Wings] = 0;
        }
        // An element of its own, showing on a few of its parts: a base one, or a hybrid for
        // the strangest. Never one made of more than two (the prism): that one is bred, or a
        // single creature's rare find, not what a whole kind of animal is.
        if (roll(0xE1E0u) < 0.3f + 0.6f * s) {
            std::vector<int> elements;
            for (std::size_t e = 1; e < db.elements().size(); ++e) {
                if (s > 0.6f || db.baseElement(static_cast<int>(e))) elements.push_back(static_cast<int>(e));
            }
            if (!elements.empty()) {
                int element = elements[engine::hashCombine(seed, 0xE1E1u) % elements.size()];
                if (db.element(element).from.size() > 2) {
                    std::erase_if(elements, [&](int e) { return db.element(e).from.size() > 2; });
                    element = elements.empty() ? 0 : elements[engine::hashCombine(seed, 0xE1E3u) % elements.size()];
                }
                applyElement(g, db, element, 2 + static_cast<int>(2.0f * s), engine::hashCombine(seed, 0xE1E2u));
            }
        }
    }
    // Its build varies (less, the more its family holds on to), but its head doesn't shrink
    // far: a face is what makes it an animal.
    const Genome before = g;
    g = varyBuild(g, (0.25f + 0.4f * w + 0.35f * s) * (0.4f + 0.6f * give), engine::hashCombine(seed, 0x7A2Fu));
    const int skull = std::clamp<int>(g[Gene::Spine], 1, kMaxSpineBones) - 1;
    for (const Gene gene : {boneGene(skull, BoneGene::Width), boneGene(skull, BoneGene::Height)}) {
        g[gene] = static_cast<std::uint8_t>(std::max<int>(g[gene], before[gene] - 4));
    }
    keepFace(g);
    return g;
}

Genome randomGenome(const CreatureDb& db, int family, std::uint32_t seed, float wild, int* other) {
    if (other) *other = -1;
    if (wild > 2.0f) return chaosGenome(db, family, seed);
    if (family < 0 || family >= static_cast<int>(db.size())) return {};
    // Toward one of its own sort: an animal toward another animal, a monster toward another
    // monster (or it would lose what makes it one).
    const CreatureKind sort = db.species()[static_cast<std::size_t>(family)].kind;
    std::vector<int> others;
    for (int f = 0; f < static_cast<int>(db.size()); ++f) {
        if (f != family && db.species()[static_cast<std::size_t>(f)].kind == sort) others.push_back(f);
    }
    const int toward = others.empty() ? -1 : others[engine::hashCombine(seed, 0x07E2u) % others.size()];
    // Past wild 1 a third one gives a part or two.
    int third = -1;
    if (wild > 1.0f && others.size() > 1) {
        third = others[engine::hashCombine(seed, 0x07E3u) % others.size()];
        if (third == toward) third = others[(engine::hashCombine(seed, 0x07E3u) + 1U) % others.size()];
    }
    if (other && std::clamp(wild, 0.0f, 1.0f) > kCrossFrom) *other = toward;
    return strayGenome(db, family, toward, wild, seed, third);
}

Genome chaosGenome(const CreatureDb& db, int family, std::uint32_t seed) {
    Genome g;
    if (family < 0 || family >= static_cast<int>(db.size())) return g;
    g.family = db.species()[static_cast<std::size_t>(family)].key();
    std::vector<int> bases;
    for (std::size_t e = 1; e < db.elements().size(); ++e) {
        if (db.baseElement(static_cast<int>(e))) bases.push_back(static_cast<int>(e));
    }
    // (The fearsome parts aren't rolled: they stay as every creature has them, none.)
    for (std::size_t i = 0; i < kBaseGenes; ++i) {
        const auto gene = static_cast<Gene>(i);
        const GeneInfo& info = geneInfo(gene);
        const std::uint32_t h = engine::hashCombine(seed, 0x4A9D0u + static_cast<std::uint32_t>(i));
        if (info.kind == GeneKind::Color) {
            g[gene] = static_cast<std::uint8_t>(h % static_cast<std::uint32_t>(Pal::Count));
        } else if (info.kind == GeneKind::Scalar && i >= static_cast<std::size_t>(Gene::Spine) && i < static_cast<std::size_t>(Gene::Ears)) {
            // A measure of the skeleton: within a broad band round the plain creature's.
            const int level = static_cast<int>(info.neutral) + static_cast<int>(h % 29U) - 14;
            g[gene] = static_cast<std::uint8_t>(std::clamp(level, 0, static_cast<int>(info.max)));
        } else {
            g[gene] = static_cast<std::uint8_t>(h % (static_cast<std::uint32_t>(info.max) + 1U));
        }
    }
    // Parts: each kind there half the time; each slot plain half the time, else any base element.
    for (std::size_t k = 0; k < kCreaturePartKinds; ++k) {
        const auto kind = static_cast<CreaturePartKind>(k);
        if (kind != CreaturePartKind::Nose && engine::hashCombine(seed, 0x7A27u + static_cast<std::uint32_t>(k)) % 2U == 0U) {
            g[partStyleGene(kind)] = 0;
        }
    }
    // (Of at most `most` elements between them: one fewer than the smallest element made of
    // more than two takes, so no random creature is the prism.)
    std::size_t most = bases.size();
    for (const ElementDef& e : db.elements()) {
        if (e.from.size() > 2) most = std::min(most, e.from.size() - 1);
    }
    std::vector<int> used;
    for (std::size_t i = 0; i < kElementSlots; ++i) {
        const std::uint32_t h = engine::hashCombine(seed, 0xE1E0u + static_cast<std::uint32_t>(i));
        int element = bases.empty() || h % 2U == 0U ? 0 : bases[(h >> 8) % bases.size()];
        if (element != 0 && std::find(used.begin(), used.end(), element) == used.end()) {
            if (used.size() < most) used.push_back(element);
            else element = used[(h >> 16) % used.size()];
        }
        g[slotGene(static_cast<ElementSlot>(i))] = static_cast<std::uint8_t>(element);
    }
    g[Gene::Aspect] = static_cast<std::uint8_t>(engine::hashCombine(seed, 0xA59u) % 6U == 0U && db.aspects().size() > 1
                                                    ? 1U + engine::hashCombine(seed, 0xA5Au) % (db.aspects().size() - 1)
                                                    : 0U);
    g[Gene::Size] = geneInfo(Gene::Size).neutral;
    g[Gene::Spine] = static_cast<std::uint8_t>(std::max<int>(g[Gene::Spine], 1));
    for (int k = 0; k < kMaxLimbPairs; ++k) {
        g[limbGene(k, LimbGene::Segments)] = static_cast<std::uint8_t>(std::max<int>(g[limbGene(k, LimbGene::Segments)], 1));
        g[limbGene(k, LimbGene::At)] = static_cast<std::uint8_t>(std::min<int>(g[limbGene(k, LimbGene::At)], g[Gene::Spine]));
    }
    if (hasLimb(g, LimbKind::Wing) && g[Gene::Wings] == 0) g[Gene::Wings] = static_cast<std::uint8_t>(WingStyle::Feather);
    // A face that reads: a skull no thinner than the joint before it, facing ahead.
    const int skull = g[Gene::Spine] - 1;
    const auto atLeast = [&](Gene gene, Gene than) { g[gene] = std::max(g[gene], g[than]); };
    atLeast(boneGene(skull, BoneGene::Width), skull > 0 ? boneGene(skull - 1, BoneGene::Width) : Gene::RumpWidth);
    atLeast(boneGene(skull, BoneGene::Height), skull > 0 ? boneGene(skull - 1, BoneGene::Height) : Gene::RumpHeight);
    keepFace(g);
    return g;
}

bool growWings(Genome& g, float size) {
    if (hasLimb(g, LimbKind::Wing)) return true;
    SkeletonPlan p = skeletonOf(g);
    if (p.limbs >= kMaxLimbPairs) return false;
    // From the shoulders: where its foremost limbs hang, or the middle of a spine without any.
    int at = p.spine / 2;
    float body = 0.0f;
    for (int k = 0; k < p.limbs; ++k) at = std::max(at, p.limb[static_cast<std::size_t>(k)].at);
    for (int b = 0; b < p.spine; ++b) body += p.bones[static_cast<std::size_t>(b)].length;
    at = std::min(at, p.spine);
    const float thick = at == 0 ? p.rumpHeight : p.bones[static_cast<std::size_t>(at - 1)].height;
    LimbPlan& l = p.limb[static_cast<std::size_t>(p.limbs++)];
    l = {};
    l.kind = LimbKind::Wing;
    l.at = at, l.foot = 0.0f;
    if (g[Gene::Wings] == static_cast<std::uint8_t>(WingStyle::Bat)) {
        // A wing of skin: an upper arm, a forearm and a hand, which folds in a Z (LimbPlan::
        // membrane). The hand is about as long as the body behind the shoulder, so the folded
        // wing ends at the rump.
        float trunk = 0.0f;
        for (int b = 0; b < at; ++b) trunk += p.bones[static_cast<std::size_t>(b)].length;
        const float hand = std::max(0.85f * trunk, 0.35f * body) * size;
        l.segments = 3;
        l.side = 0.6f, l.set = 0.7f;
        l.length = {0.57f * hand, 0.64f * hand, hand};
        l.thick = {0.34f * thick, 0.28f * thick, 0.22f * thick, 0.14f * thick};
        l.bend = {0.0f, 0.0f};
    } else {
        l.segments = 2;
        l.side = 0.7f, l.set = 0.55f;
        l.length = {0.34f * body * size, 0.4f * body * size, 0.1f};
        l.thick = {0.34f * thick, 0.22f * thick, 0.12f * thick, 0.1f * thick};
        l.bend = {-40.0f, 0.0f};
        l.rake = 14.0f;
    }
    setSkeleton(g, p);
    return true;
}

void applyAspect(Genome& g, const CreatureDb& db, int aspect) {
    if (aspect <= 0 || aspect >= static_cast<int>(db.aspects().size())) {
        g[Gene::Aspect] = 0;
        return;
    }
    g[Gene::Aspect] = static_cast<std::uint8_t>(aspect);
    const ElementDef& a = db.aspect(aspect);
    for (std::size_t c = 0; c < kCreatureColors; ++c) {
        if (a.accent[c] >= 0) g[colorGene(static_cast<CreatureColor>(c))] = static_cast<std::uint8_t>(kAspectColor + a.accent[c]);
    }
}

Genome wildGenome(const CreatureDb& db, int family, std::uint32_t seed, std::uint64_t id, const WildSpot& spot,
                  WildNotes* notes) {
    Genome g;
    if (notes) *notes = {};
    if (family < 0 || family >= static_cast<int>(db.size())) return g;
    const CreatureDef& def = db.species()[static_cast<std::size_t>(family)];
    g.family = def.key();
    const std::uint32_t strain =
        engine::hash2(spot.regionX, spot.regionZ, engine::hashCombine(engine::hashCombine(seed, 0x57A1Du), def.key()));
    const std::uint32_t self = engine::hashCombine(engine::hashCombine(seed, 0x6E0E5u), idHash(id));
    const auto region = [&](std::uint32_t axis) { return engine::unitFloat(engine::hashCombine(strain, axis)); };
    const auto own = [&](std::uint32_t axis) { return engine::unitFloat(engine::hashCombine(self, axis)); };
    // A measure within a range: the strain's place in it, and the individual around that.
    const auto measure = [&](Range r, std::uint32_t axis) {
        const float s = 2.0f * region(axis) - 1.0f;
        const float stray = own(axis) + own(axis + kStray) - 1.0f;  // -1..1, mostly near 0
        return engine::lerp(r.lo, r.hi, engine::clamp(0.5f + kStrainShare * s + kIndividualShare * stray, 0.0f, 1.0f));
    };
    // The strain's favorite of n alternatives for most, any of them for the rest.
    const auto alternative = [&](std::size_t n, std::uint32_t axis) -> std::size_t {
        if (n <= 1) return 0;
        if (own(axis) < kFavorite) return favoriteOf(n, region(axis));
        return std::min(n - 1, static_cast<std::size_t>(own(axis + kStray) * static_cast<float>(n)));
    };

    // Body: the family's skeleton, each strain a little its own (stockier, longer, leggier, a
    // bigger head, more tail) and each individual around its strain.
    // How lively it is: its own, a little its strain's (how it moves at all follows from its body).
    g.set(Gene::Pep, measure({0.75f, 1.3f}, kPep));
    g.set(Gene::Size, measure({def.varyMin, def.varyMax}, kSize));
    {
        SkeletonPlan p = def.skeleton;
        const auto factor = [&](std::uint32_t axis) { return measure({1.0f - def.spread, 1.0f + def.spread}, kBody + axis); };
        const float girth = factor(0), reach = factor(1), legs = factor(2), head = factor(3), tail = factor(4), wings = factor(5);
        p.rumpWidth *= girth, p.rumpHeight *= girth;
        for (int b = 0; b < p.spine; ++b) {
            SpineBonePlan& bone = p.bones[static_cast<std::size_t>(b)];
            const float around = b + 1 == p.spine ? head : girth;  // the last joint is the skull
            bone.length *= reach, bone.width *= around, bone.height *= around;
        }
        p.muzzle *= head * factor(6), p.muzzleWidth *= head, p.muzzleHeight *= head;
        p.tailLength *= tail;
        for (float& thick : p.tailThick) thick *= std::sqrt(tail) * girth;
        for (int k = 0; k < p.limbs; ++k) {
            LimbPlan& l = p.limb[static_cast<std::size_t>(k)];
            for (float& length : l.length) length *= l.kind == LimbKind::Wing ? wings : legs;
            for (float& thick : l.thick) thick *= girth;
        }
        setSkeleton(g, p);
    }

    // Parts: the family's own, then a rare find over them.
    g[Gene::Nose] = static_cast<std::uint8_t>(NoseStyle::Button);
    for (std::size_t i = 0; i < def.parts.size(); ++i) {
        const FamilyPart& p = def.parts[i];
        if (p.rare || p.styles.empty()) continue;
        const auto k = static_cast<std::uint32_t>(p.kind);
        float chance = p.chance;
        if (chance > 0.0f && chance < 1.0f) {  // more of them in some regions, fewer in others
            chance = std::pow(chance, std::exp(-kChanceBias * (2.0f * region(kPartChance + k) - 1.0f)));
        }
        if (chance < 1.0f && own(kPartChance + k) >= chance) continue;
        g[partStyleGene(p.kind)] = p.styles[alternative(p.styles.size(), kPartStyle + k)];
        g.set(partSizeGene(p.kind), measure(p.size, kPartSize + k));
    }
    for (std::size_t i = 0; i < def.parts.size(); ++i) {
        const FamilyPart& p = def.parts[i];
        if (!p.rare || p.styles.empty()) continue;
        const auto axis = kRare + static_cast<std::uint32_t>(i);
        if (own(axis) >= p.chance) continue;
        const auto n = static_cast<float>(p.styles.size());
        g[partStyleGene(p.kind)] = p.styles[std::min(p.styles.size() - 1, static_cast<std::size_t>(own(axis + 100u) * n))];
        g.set(partSizeGene(p.kind), engine::lerp(p.size.lo, p.size.hi, own(axis + 200u)));
        if (notes) notes->rarePart = static_cast<int>(p.kind);
    }
    // Wings are limbs: whoever has the part grows a pair, and whoever has the limbs wears something on them.
    if (g[Gene::Wings] != 0 && !growWings(g, g.value(Gene::WingSize))) g[Gene::Wings] = 0;
    if (hasLimb(g, LimbKind::Wing) && g[Gene::Wings] == 0) g[Gene::Wings] = static_cast<std::uint8_t>(WingStyle::Feather);

    // Colors: a look (the strain's favorite is the common one there), then each part's pick.
    int look = 0;
    if (def.looks.size() > 1) {
        const auto pickLook = [&](float roll, int boosted) {
            float total = 0.0f;
            for (std::size_t i = 0; i < def.looks.size(); ++i) {
                total += def.looks[i].weight * (static_cast<int>(i) == boosted ? kLookBoost : 1.0f);
            }
            float pick = roll * total;
            for (std::size_t i = 0; i < def.looks.size(); ++i) {
                const float w = def.looks[i].weight * (static_cast<int>(i) == boosted ? kLookBoost : 1.0f);
                if (pick < w) return static_cast<int>(i);
                pick -= w;
            }
            return static_cast<int>(def.looks.size()) - 1;
        };
        look = pickLook(own(kLook), pickLook(region(kLook), -1));
    }
    for (std::size_t c = 0; c < kCreatureColors; ++c) {
        const auto part = static_cast<CreatureColor>(c);
        const ColorPicks& picks = def.colors(part, look);
        const auto source = static_cast<std::uint32_t>(def.colorSource(part, look));
        g[colorGene(part)] = picks[alternative(picks.size(), kColor + source)];
    }
    g[Gene::Coat] = static_cast<std::uint8_t>(def.coat);
    g[Gene::Pattern] = static_cast<std::uint8_t>(std::min(63.0f, own(kPattern) * 64.0f));
    g.set(Gene::EyeSize, measure({0.92f, 1.1f}, kEyes));
    g[Gene::Blush] = def.fierce() ? 0 : 1;

    // Stats and temper leanings.
    g.set(Gene::Health, measure({0.86f, 1.16f}, kStat + 0));
    g.set(Gene::Attack, measure({0.86f, 1.16f}, kStat + 1));
    g.set(Gene::Speed, measure({0.92f, 1.09f}, kStat + 2));
    g.set(Gene::Defense, measure({0.86f, 1.16f}, kStat + 3));
    g.set(Gene::Bold, measure({-0.6f, 0.6f}, kStat + 4));
    g.set(Gene::Wary, measure({-0.6f, 0.6f}, kStat + 5));

    landElement(g, db, def, strain, self, spot, notes);
    applyFierceness(g, def, spot.fierce, engine::hashCombine(self, kFierce));
    return g;
}

Genome wildIndividual(const CreatureDb& db, const Genome& typical, std::uint32_t kind, std::uint32_t seed, std::uint64_t id,
                      const WildSpot& spot, WildNotes* notes) {
    if (notes) *notes = {};
    const int family = db.indexOfKey(typical.family);
    if (family < 0) return typical;
    const std::uint32_t strain = engine::hash2(spot.regionX, spot.regionZ, engine::hashCombine(engine::hashCombine(seed, 0x57A1Eu), kind));
    const std::uint32_t self = engine::hashCombine(engine::hashCombine(seed, 0x6E0E6u), idHash(id));
    Genome g = varyBuild(varyBuild(typical, kStrainVary, strain), kIndividualVary, self);
    g[Gene::Pattern] = static_cast<std::uint8_t>(engine::hashCombine(self, kPattern) % 64U);
    landElement(g, db, db.species()[static_cast<std::size_t>(family)], strain, self, spot, notes);
    // Its kind's fierceness is in its typical genome; each one is a level or so its own. Where
    // the wild has none (the first band, where an animal of the next one now and then strays
    // in), it has none either: everything there is the creature it always was.
    if (spot.fierce <= 0.0f) {
        for (std::size_t i = kBaseGenes; i < kGeneCount; ++i) g.genes[i] = geneInfo(static_cast<Gene>(i)).neutral;
        return g;
    }
    for (const Gene gene : {Gene::Fierce, Gene::Claws}) {
        if (g[gene] == 0) continue;
        const int stray = static_cast<int>(engine::hashCombine(self, kFierce + static_cast<std::uint32_t>(gene)) % 5U) - 2;
        g[gene] = static_cast<std::uint8_t>(std::clamp(static_cast<int>(g[gene]) + stray, 1, 63));
    }
    return g;
}

void applyFierceness(Genome& g, const CreatureDef& def, float fierceness, std::uint32_t self) {
    const float f = engine::clamp(fierceness, 0.0f, 1.0f) * def.menaceShare();
    if (f <= 0.0f) return;
    const auto own = [&](std::uint32_t axis) { return engine::lerp(0.88f, 1.12f, engine::unitFloat(engine::hashCombine(self, axis))); };
    const auto raise = [&](Gene gene, float to) {
        g[gene] = std::max(g[gene], static_cast<std::uint8_t>(geneLevel(gene, engine::clamp(to, 0.0f, 1.0f))));
    };
    raise(Gene::Fierce, f * own(1));
    raise(Gene::Claws, f * own(2));
    if (g[Gene::Horns] != 0) raise(Gene::Crown, std::min(f * 2.5f * kWildCrown, kWildCrown));
    const bool fanged = g[Gene::Tusks] == static_cast<std::uint8_t>(TuskStyle::Fangs);
    if (def.temper == Temper::Aggressive || fanged) raise(Gene::Teeth, kWildTeeth * f);
}

namespace {

// How far each leg pair of a body stands folded, 0 straight .. 1, as its way of going is
// read from it (locomotion.h: without what bending the legs outward folds); -1: not a leg.
std::array<float, kMaxLimbPairs> legFolds(const Genome& genome) {
    std::array<float, kMaxLimbPairs> folds;
    folds.fill(-1.0f);
    const Skeleton sk = buildSkeleton(skeletonOf(genome));
    for (std::size_t k = 0; k < sk.limbs.size() && k < folds.size(); ++k) {
        const SkeletonLimb& l = sk.limbs[k];
        if (l.kind != LimbKind::Leg) continue;
        float full = 0.0f;
        for (int i = 0; i < l.segments; ++i) full += l.length[static_cast<std::size_t>(i)];
        const float standing = length(l.joint[static_cast<std::size_t>(l.segments)] - l.joint[0]);
        folds[k] = l.fold >= 0.0f ? l.fold : (full > 1e-5f ? engine::clamp(1.0f - standing / full, 0.0f, 1.0f) : 0.0f);
    }
    return folds;
}

}  // namespace

Genome greaten(const CreatureDb& db, const Genome& from, std::uint32_t seed, float amount) {
    const int family = db.indexOfKey(from.family);
    if (family < 0 || amount <= 0.0f) return from;
    const CreatureDef& def = db.species()[static_cast<std::size_t>(family)];
    amount = std::min(amount, 1.0f);
    Genome to = from;
    const auto roll = [&](std::uint32_t salt) { return engine::unitFloat(engine::hashCombine(seed, 0x62EA7u + salt)); };
    const auto between = [&](float lo, float hi, std::uint32_t salt) { return engine::lerp(lo, hi, roll(salt)); };
    const auto raise = [&](Gene gene, float value) {
        to[gene] = std::max(to[gene], static_cast<std::uint8_t>(geneLevel(gene, value)));
    };
    const auto scale = [&](Gene gene, float factor) { to.set(gene, to.value(gene) * factor); };
    const bool scaled = from[Gene::Coat] == static_cast<std::uint8_t>(Coat::Scales);
    const bool horned = from[Gene::Horns] != 0;
    const float share = std::max(def.menaceShare(), 0.25f);  // (a great sheep is still some of a monster)
    const int spine = std::clamp<int>(from[Gene::Spine], 1, kMaxSpineBones);
    const int limbs = std::clamp<int>(from[Gene::Limbs], 0, kMaxLimbPairs);
    const auto kindOf = [&](int k) { return static_cast<LimbKind>(std::min<int>(from[limbGene(k, LimbGene::Kind)], 2)); };
    const auto segments = [&](int k) { return std::clamp<int>(from[limbGene(k, LimbGene::Segments)], 1, kMaxLimbSegments); };
    const bool skinWings = from[Gene::Wings] == static_cast<std::uint8_t>(WingStyle::Bat);

    // The face and what grows on the head.
    raise(Gene::Fierce, 1.0f);
    raise(Gene::Teeth, engine::lerp(0.55f, 1.0f, share) * between(0.9f, 1.0f, 1));
    raise(Gene::Crown, horned ? between(0.8f, 1.0f, 2) : scaled ? between(0.55f, 0.85f, 2) : share * between(0.3f, 0.5f, 2));
    raise(Gene::ChinSpikes, scaled ? between(0.75f, 1.0f, 3) : share * between(0.35f, 0.7f, 3));
    if (horned) scale(Gene::HornSize, 1.25f);
    if (from[Gene::Tusks] != 0) scale(Gene::TuskSize, 1.25f);
    // The skull: a longer, flatter, wider wedge, the muzzle set higher on it.
    const float wedge = scaled ? 1.0f : 0.4f;
    scale(boneGene(spine - 1, BoneGene::Height), engine::lerp(1.0f, 0.86f, wedge));
    scale(boneGene(spine - 1, BoneGene::Width), engine::lerp(1.0f, 1.04f, wedge));
    if (from.value(Gene::Muzzle) > 0.03f) {
        scale(Gene::Muzzle, engine::lerp(1.0f, 1.8f, wedge));
        scale(Gene::MuzzleHeight, engine::lerp(1.0f, 1.22f, wedge));
        scale(Gene::MuzzleWidth, engine::lerp(1.0f, 0.88f, wedge));  // (cheeks in: a narrow face from the front)
        to.set(Gene::MuzzleSet, engine::lerp(from.value(Gene::MuzzleSet), std::max(from.value(Gene::MuzzleSet), -0.05f), wedge));
    }

    // The body: bigger, on thicker legs with claws; a scaled one's front legs bent outward.
    scale(Gene::Size, (scaled ? kGreatSize : kGreatSizeFur) * between(0.95f, 1.05f, 4));
    raise(Gene::Claws, between(0.8f, 1.0f, 5));
    int legs = 0, front = -1;
    for (int k = 0; k < limbs; ++k) {
        if (kindOf(k) != LimbKind::Leg) continue;
        ++legs;
        if (front < 0 || from[limbGene(k, LimbGene::At)] > from[limbGene(front, LimbGene::At)]) front = k;
    }
    // The posture of a great dragon: the chest carried up on longer front legs and the head
    // high on a long neck rising in an S, over a deep chest, a tucked waist and heavy
    // shoulders and thighs. By the seed most stand upright and some stay long and low; a
    // scaled animal without wings only leans that way.
    const int at = front >= 0 ? std::clamp<int>(from[limbGene(front, LimbGene::At)], 0, spine) : 0;
    const int neck = spine - 1 - at;  // the bones from the shoulders to the skull
    float reach = 1.0f;               // how much longer the front legs are for it
    if (scaled && legs >= 2 && at >= 1 && neck >= 1) {
        const float lean = skinWings ? 1.0f : kGreatLean;
        const bool low = roll(12) < kGreatLow;
        const float chest = (low ? between(3.0f, 8.0f, 13) : between(16.0f, 26.0f, 13)) * lean;
        // The trunk slopes up to the shoulders (the tail keeps its line).
        float turned = 0.0f, lifted = 0.0f, climb = 0.0f;
        for (int i = 0; i < at; ++i) {
            const Gene bend = boneGene(i, BoneGene::Bend);
            const float length = from.value(boneGene(i, BoneGene::Length));
            turned += engine::radians(from.value(bend));
            climb -= length * std::sin(turned);
            to.set(bend, from.value(bend) + chest / static_cast<float>(at));
            lifted += engine::radians(to.value(bend));
            climb += length * std::sin(lifted);
        }
        to.set(Gene::TailRaise, from.value(Gene::TailRaise) + (to.value(boneGene(0, BoneGene::Bend)) - from.value(boneGene(0, BoneGene::Bend))));
        // The neck: longer, thicker, and rising steeply (stretched forward on a low one); the
        // skull turns back down by as much, so the face looks where it did.
        float rose = 0.0f;
        for (int i = at; i < spine - 1; ++i) rose += from.value(boneGene(i, BoneGene::Bend));
        const float rising = engine::lerp(rose, low ? between(22.0f, 34.0f, 14) : between(54.0f, 66.0f, 14), lean);
        const float longer = engine::lerp(1.0f, low ? between(1.4f, 1.65f, 15) : between(1.5f, 1.8f, 15), lean);
        float added = chest;
        for (int i = at; i < spine - 1; ++i) {
            const Gene bend = boneGene(i, BoneGene::Bend);
            const float part = neck == 1 ? 1.0f : (i == at ? 0.7f : 0.3f / static_cast<float>(neck - 1));
            const float was = to.value(bend);
            to.set(bend, rising * part);
            added += to.value(bend) - was;
            scale(boneGene(i, BoneGene::Length), longer);
            const float thick = engine::lerp(1.0f, i == at ? 1.3f : 1.2f, lean);
            scale(boneGene(i, BoneGene::Width), thick), scale(boneGene(i, BoneGene::Height), thick);
        }
        const Gene skull = boneGene(spine - 1, BoneGene::Bend);
        to.set(skull, from.value(skull) - added);
        // A deep chest (the section at the shoulders) over the waist as it was, and a heavier rump.
        const float deep = between(0.7f, 1.0f, 16) * lean;
        const Gene chestHigh = boneGene(at - 1, BoneGene::Height);
        const float high = to.value(chestHigh);
        scale(chestHigh, engine::lerp(1.0f, 1.4f, deep)), scale(boneGene(at - 1, BoneGene::Width), engine::lerp(1.0f, 1.22f, deep));
        scale(Gene::RumpWidth, engine::lerp(1.0f, 1.1f, deep)), scale(Gene::RumpHeight, engine::lerp(1.0f, 1.1f, deep));
        // The front legs reach the ground from the raised shoulders (their hips hang from the
        // chest's section, which is deeper now).
        float leg = 0.0f;
        for (int i = 0; i < segments(front); ++i) leg += from.value(limbGene(front, LimbGene::Length, i));
        const auto hang = [&](const Genome& of, float trunk, float section) {
            const float tilt = trunk + 0.5f * engine::radians(of.value(boneGene(at, BoneGene::Bend)));  // (the joint's own up)
            return of.value(limbGene(front, LimbGene::Set)) * section * std::cos(tilt);
        };
        climb += hang(to, lifted, to.value(chestHigh)) - hang(from, turned, high);
        reach = std::max(1.0f, 1.0f + climb / std::max(leg, 0.02f));
    }
    const float bent = scaled ? between(0.55f, 0.72f, 6) : 0.16f;
    for (int k = 0; k < limbs; ++k) {
        if (kindOf(k) == LimbKind::Wing) continue;
        // (Heavier where they join the body.)
        for (int i = 0; i <= segments(k); ++i) scale(limbGene(k, LimbGene::Thick, i), scaled && i == 0 ? 1.4f : (scaled && i == 1 ? 1.25f : 1.15f));
        if (kindOf(k) != LimbKind::Leg || legs < 2 || segments(k) < 2) continue;
        const float s = k == front ? bent : 0.4f * bent;
        raise(sprawlGene(k), s);
        // (As much longer as bending out lowers it, so it stands as tall as it did.)
        const float taller = (k == front ? reach : 1.0f) / ((1.0f - kSprawlFold * s) * std::cos(kSprawlTilt * s));
        for (int i = 0; i < segments(k); ++i) scale(limbGene(k, LimbGene::Length, i), taller);
    }
    // It goes the way its kind does: a body's way of going is read from how its legs stand
    // (locomotion.h: hind legs folded much more than the front ones leap), and a leg's length
    // moves in steps of 7%, so the front legs take the level at which the others stand as
    // folded against them as they did (in the model that is drawn: meshGenome).
    if (front >= 0 && legs >= 2) {
        const std::array<float, kMaxLimbPairs> were = legFolds(from);
        const auto off = [&](const Genome& of) {
            const std::array<float, kMaxLimbPairs> now = legFolds(meshGenome(of));
            const std::size_t f = static_cast<std::size_t>(front);
            float most = -1.0f;
            for (std::size_t k = 0; k < now.size(); ++k) {
                if (k != f && now[k] >= 0.0f && were[k] >= 0.0f) most = std::max(most, now[k] - were[k]);
            }
            return most - (now[f] - were[f]);  // over 0: the front legs are too short
        };
        const auto moved = [&](int levels) {
            Genome of = to;
            for (int i = 0; i < segments(front); ++i) {
                const Gene gene = limbGene(front, LimbGene::Length, i);
                of[gene] = static_cast<std::uint8_t>(std::clamp<int>(to[gene] + levels, 0, geneInfo(gene).max));
            }
            return of;
        };
        const float start = off(to);
        const int way = start > 0.0f ? 1 : -1;
        int best = 0;
        float least = std::fabs(start);
        for (int step = 1; step <= 10; ++step) {
            const float now = off(moved(way * step));
            if (std::fabs(now) < least) least = std::fabs(now), best = way * step;
            if ((now > 0.0f) != (start > 0.0f)) break;
        }
        to = moved(best);
    }
    raise(Gene::SpineRun, scaled ? between(0.85f, 1.0f, 7) : share * between(0.2f, 0.34f, 7));
    if (scaled) raise(Gene::Plates, between(0.85f, 1.0f, 8));
    if (scaled && from[Gene::TailBones] >= 2) {
        if (to[Gene::TailTip] == 0) to[Gene::TailTip] = static_cast<std::uint8_t>(1 + std::min(static_cast<int>(roll(9) * 3.0f), 2));
        raise(Gene::TailTipSize, between(0.7f, 1.0f, 10));
        scale(Gene::TailLength, 1.12f);
    }

    // Dark accents on most: black feet, spines and tail tip (horns, claws and teeth stay as
    // they are, so they show against them; a mane too: a black ruff is a collar).
    const bool dark = roll(17) < kGreatDark;
    if (dark) {
        for (const Gene gene : {Gene::FeetColor, Gene::CrestColor, Gene::TipColor}) to[gene] = static_cast<std::uint8_t>(Pal::Black);
    }

    // Wings of skin: bigger, carried raised, in a skin of their own (a dark one, mostly).
    if (skinWings) {
        raise(Gene::WingCarry, 1.0f);
        for (int k = 0; k < limbs; ++k) {
            if (kindOf(k) != LimbKind::Wing) continue;
            for (int i = 0; i < segments(k); ++i) scale(limbGene(k, LimbGene::Length, i), 1.6f);
            for (int i = 0; i <= segments(k); ++i) scale(limbGene(k, LimbGene::Thick, i), 1.25f);
        }
        scale(Gene::WingSize, 1.3f);
        if (to[Gene::WingSkin] == 0) {
            constexpr Pal kSkins[] = {Pal::Violet, Pal::Denim, Pal::Slate, Pal::Forest, Pal::Umber, Pal::Bark, Pal::Black, Pal::Rose, Pal::Slate, Pal::Violet};
            to[Gene::WingSkin] = static_cast<std::uint8_t>(static_cast<int>(kSkins[engine::hashCombine(seed, 0x51C1u) % std::size(kSkins)]) + 1);
        }
    }

    // Part of the way: every measure that share of its way; what can only switch (the tail's
    // part, whose size grows from nothing; colors and the wings' skin, from half way) switches.
    Genome g = from;
    for (std::size_t i = 0; i < kGeneCount; ++i) {
        const Gene gene = static_cast<Gene>(i);
        if (to.genes[i] == from.genes[i]) continue;
        if (gene == Gene::WingSkin || geneInfo(gene).kind == GeneKind::Color) {
            if (amount >= 0.5f) g.genes[i] = to.genes[i];
        } else if (geneInfo(gene).kind != GeneKind::Scalar) {
            g.genes[i] = to.genes[i];
        } else {
            g.genes[i] = static_cast<std::uint8_t>(std::lround(engine::lerp(static_cast<float>(from.genes[i]), static_cast<float>(to.genes[i]), amount)));
        }
    }
    clampGenome(g);
    keepFace(g);
    return g;
}

Genome greatGenome(const CreatureDb& db, int family, std::uint32_t seed, float amount) {
    if (family < 0 || family >= static_cast<int>(db.size())) return {};
    const CreatureDef& def = db.species()[static_cast<std::size_t>(family)];
    Genome g = baseGenome(def);
    pickVariant(g, def, engine::hashCombine(seed, 0x6A11u));
    return greaten(db, g, seed, amount);
}

CreatureStats creatureStats(const CreatureDb& db, const CreatureDef& def, const Genome& genome) {
    const ElementMix mix = elementsOf(db, genome);
    const ElementDef& e = db.element(mix.named);
    const ElementDef& a = db.aspect(genome[Gene::Aspect]);
    CreatureStats s;
    s.element = mix.named;
    s.elemental = mix.parts > 0 ? static_cast<float>(mix.elemental) / static_cast<float>(mix.parts) : 0.0f;
    // Its element leans its numbers as far as its parts are elemental.
    const auto lean = [&](float factor) { return engine::lerp(1.0f, factor, s.elemental); };
    s.health = def.health * genome.value(Gene::Health) * lean(e.health) * a.health;
    s.damage = def.attack.damage * genome.value(Gene::Attack) * lean(e.attack) * a.attack;
    const float speed = genome.value(Gene::Speed) * lean(e.speed) * a.speed;
    s.walkSpeed = def.walkSpeed * speed;
    s.runSpeed = def.runSpeed * speed;
    s.defense = std::max(0.25f, genome.value(Gene::Defense) * lean(e.defense) * a.defense);
    s.bold = genome.value(Gene::Bold);
    s.wary = genome.value(Gene::Wary);
    s.alert = def.alert * (1.0f + 0.2f * s.wary);   // watchful ones notice from farther
    s.flee = def.flee * (1.0f - 0.15f * s.bold);    // timid ones run farther
    s.leash = def.leash * (1.0f + 0.15f * s.bold);  // fierce ones chase farther
    return s;
}

}  // namespace rpg
