#include "game/creatures/genome.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace rpg {
namespace {

constexpr std::string_view kPartKinds[] = {"ears", "horns", "tusks", "wings", "mane", "crest", "wool", "spots", "beard", "nose"};
static_assert(std::size(kPartKinds) == kCreaturePartKinds);

constexpr std::string_view kEarStyles[] = {"round", "pointed", "long", "floppy"};
constexpr std::string_view kHornStyles[] = {"nubs", "curled", "antlers", "swept", "single"};
constexpr std::string_view kTuskStyles[] = {"tusks", "fangs"};
constexpr std::string_view kWingStyles[] = {"feather", "bat", "fairy"};
constexpr std::string_view kManeStyles[] = {"ruff", "ridge"};
constexpr std::string_view kCrestStyles[] = {"comb", "tuft", "spines", "cap"};
constexpr std::string_view kWoolStyles[] = {"puffs"};
constexpr std::string_view kSpotStyles[] = {"patches", "dots", "stripes"};
constexpr std::string_view kBeardStyles[] = {"tuft"};
constexpr std::string_view kNoseStyles[] = {"button", "pig", "beak", "bill", "nostrils"};

constexpr std::string_view kColorNames[] = {"body", "belly", "head", "snout", "legs", "feet",  "ears",  "inner", "horns",
                                            "tail", "tip",   "spots", "wool", "mane", "crest", "wings", "eyes"};
static_assert(std::size(kColorNames) == kCreatureColors);

constexpr GeneKind S = GeneKind::Scalar, C = GeneKind::Choice, P = GeneKind::Color;
constexpr std::uint8_t pal(Pal p) {
    return static_cast<std::uint8_t>(p);
}
float levelOn(GeneScale scale, float lo, float hi, float value) {
    switch (scale) {
        case GeneScale::None: break;
        case GeneScale::Linear: return (value - lo) / (hi - lo) * 63.0f;
        case GeneScale::Log: return std::log(std::max(value, 1e-6f) / lo) / std::log(hi / lo) * 63.0f;
        case GeneScale::Square: return std::sqrt(std::max(value, 0.0f) / hi) * 63.0f;
        case GeneScale::Factor: return 32.0f + 31.0f * std::log(std::max(value, 1e-6f)) / std::log(hi);
    }
    return value;
}

// Every gene's name, kind and scale, in the order of Gene. The neutral levels make a plain
// four-legged creature.
struct GeneTable {
    std::array<GeneInfo, kGeneCount> info;
    std::array<std::string, kGeneCount> names;

    GeneTable() {
        const auto put = [&](Gene g, std::string name, GeneInfo i) {
            names[static_cast<std::size_t>(g)] = std::move(name);
            info[static_cast<std::size_t>(g)] = i;
        };
        const auto choice = [](int max, int neutral = 0) {
            return GeneInfo{{}, C, static_cast<std::uint8_t>(max), static_cast<std::uint8_t>(neutral), GeneScale::None, 0.0f, 0.0f};
        };
        const auto scalar = [](GeneScale scale, float lo, float hi, float neutral) {
            const int level = std::clamp(static_cast<int>(std::lround(levelOn(scale, lo, hi, neutral))), 0, 63);
            return GeneInfo{{}, S, 63, static_cast<std::uint8_t>(level), scale, lo, hi};
        };
        const auto color = [](Pal neutral) { return GeneInfo{{}, P, kColorGeneMax, pal(neutral), GeneScale::None, 0.0f, 0.0f}; };
        const GeneInfo section = scalar(GeneScale::Log, 0.01f, 0.6f, 0.12f);
        const GeneInfo factor = {{}, S, 63, 32, GeneScale::Factor, 0.0f, 1.45f};

        put(Gene::Pep, "pep", {{}, S, 63, 32, GeneScale::Factor, 0.0f, 1.6f});
        put(Gene::Size, "size", {{}, S, 63, 32, GeneScale::Factor, 0.0f, 2.8f});
        put(Gene::Spine, "spine", choice(kMaxSpineBones, 3));
        put(Gene::RumpWidth, "rump_width", section);
        put(Gene::RumpHeight, "rump_height", section);
        for (int b = 0; b < kMaxSpineBones; ++b) {
            const std::string name = "bone" + std::to_string(b + 1);
            put(boneGene(b, BoneGene::Length), name + "_length", scalar(GeneScale::Log, 0.02f, 0.9f, 0.2f));
            put(boneGene(b, BoneGene::Bend), name + "_bend", scalar(GeneScale::Linear, -93.0f, 96.0f, 0.0f));
            put(boneGene(b, BoneGene::Width), name + "_width", section);
            put(boneGene(b, BoneGene::Height), name + "_height", section);
        }
        put(Gene::HeadBend, "head_bend", scalar(GeneScale::Linear, -126.0f, 63.0f, 0.0f));
        put(Gene::Muzzle, "muzzle", scalar(GeneScale::Square, 0.0f, 0.6f, 0.12f));
        put(Gene::MuzzleWidth, "muzzle_width", scalar(GeneScale::Log, 0.008f, 0.4f, 0.06f));
        put(Gene::MuzzleHeight, "muzzle_height", scalar(GeneScale::Log, 0.008f, 0.4f, 0.05f));
        put(Gene::NoseTip, "nose_tip", scalar(GeneScale::Linear, 0.2f, 1.25f, 0.6f));
        put(Gene::MuzzleSet, "muzzle_set", scalar(GeneScale::Linear, -0.9f, 0.675f, -0.25f));
        put(Gene::TailBones, "tail_bones", choice(kMaxTailBones, 0));
        put(Gene::TailLength, "tail_length", scalar(GeneScale::Log, 0.03f, 1.6f, 0.3f));
        put(Gene::TailRaise, "tail_raise", scalar(GeneScale::Linear, -90.0f, 99.0f, 0.0f));
        put(Gene::TailCurl, "tail_curl", scalar(GeneScale::Linear, -62.0f, 64.0f, 0.0f));
        for (int j = 0; j <= kMaxTailBones; ++j) {
            put(tailThickGene(j), "tail_thick" + std::to_string(j + 1), scalar(GeneScale::Log, 0.005f, 0.35f, 0.04f));
        }
        put(Gene::TailFlat, "tail_flat", {{}, S, 63, 32, GeneScale::Factor, 0.0f, 4.0f});
        put(Gene::Limbs, "limbs", choice(kMaxLimbPairs, 2));
        for (int k = 0; k < kMaxLimbPairs; ++k) {
            const std::string name = "limb" + std::to_string(k + 1);
            constexpr float kThick[] = {0.07f, 0.05f, 0.04f, 0.035f};
            put(limbGene(k, LimbGene::Kind), name + "_kind", choice(2));
            put(limbGene(k, LimbGene::At), name + "_at", choice(kMaxSpineBones, k == 0 ? 0 : k == 1 ? 2 : 1));
            put(limbGene(k, LimbGene::Segments), name + "_segments", choice(kMaxLimbSegments, 2));
            put(limbGene(k, LimbGene::Side), name + "_side", scalar(GeneScale::Linear, 0.0f, 1.26f, 0.6f));
            put(limbGene(k, LimbGene::Set), name + "_set", scalar(GeneScale::Linear, -0.96f, 0.93f, -0.3f));
            for (int i = 0; i < kMaxLimbSegments; ++i) {
                put(limbGene(k, LimbGene::Length, i), name + "_length" + std::to_string(i + 1), scalar(GeneScale::Log, 0.015f, 0.9f, 0.18f));
            }
            for (int i = 0; i <= kMaxLimbSegments; ++i) {
                put(limbGene(k, LimbGene::Thick, i), name + "_thick" + std::to_string(i + 1), scalar(GeneScale::Log, 0.006f, 0.35f, kThick[i]));
            }
            for (int i = 0; i + 1 < kMaxLimbSegments; ++i) {
                put(limbGene(k, LimbGene::Bend, i), name + "_bend" + std::to_string(i + 1), scalar(GeneScale::Linear, -124.0f, 128.0f, 0.0f));
            }
            put(limbGene(k, LimbGene::Rake), name + "_rake", scalar(GeneScale::Linear, -62.0f, 64.0f, 0.0f));
            put(limbGene(k, LimbGene::Foot), name + "_foot", scalar(GeneScale::Linear, 0.0f, 2.52f, 1.0f));
        }
        for (std::size_t k = 0; k < kCreaturePartKinds; ++k) {
            const auto kind = static_cast<CreaturePartKind>(k);
            const std::string name(kPartKinds[k]);
            put(partStyleGene(kind), name, choice(static_cast<int>(creaturePartStyles(kind).size()) - (kind == CreaturePartKind::Nose ? 1 : 0)));
            put(partSizeGene(kind), name + "_size", {{}, S, 63, 32, GeneScale::Factor, 0.0f, 2.4f});
        }
        put(Gene::Coat, "coat", choice(kCoats - 1));
        put(Gene::Pattern, "pattern", choice(63));
        put(Gene::EyeSize, "eye_size", {{}, S, 63, 32, GeneScale::Factor, 0.0f, 1.35f});
        put(Gene::Blush, "blush", choice(1, 1));
        constexpr Pal kNeutral[] = {Pal::Stone, Pal::Stone, Pal::Stone, Pal::Stone, Pal::Stone, Pal::Stone, Pal::Stone, Pal::Pink, Pal::Cream,
                                    Pal::Stone, Pal::Stone, Pal::Umber, Pal::Cream, Pal::Stone, Pal::Rose, Pal::Stone, Pal::Black};
        static_assert(std::size(kNeutral) == kCreatureColors);
        for (std::size_t c = 0; c < kCreatureColors; ++c) {
            put(colorGene(static_cast<CreatureColor>(c)), std::string(kColorNames[c]) + "_color", color(kNeutral[c]));
        }
        for (std::size_t e = 0; e < kElementSlots; ++e) {
            const auto slot = static_cast<ElementSlot>(e);
            put(slotGene(slot), std::string(elementSlotName(slot)) + "_element", choice(63));
        }
        put(Gene::Aspect, "aspect", choice(63));
        put(Gene::Health, "health", factor);
        put(Gene::Attack, "attack", factor);
        put(Gene::Speed, "speed", {{}, S, 63, 32, GeneScale::Factor, 0.0f, 1.25f});
        put(Gene::Defense, "defense", factor);
        put(Gene::Bold, "bold", {{}, S, 63, 32, GeneScale::Linear, -1.0f, 0.96875f});  // 0 at level 32
        put(Gene::Wary, "wary", {{}, S, 63, 32, GeneScale::Linear, -1.0f, 0.96875f});
        // The fearsome parts: each from nothing (level 0) to all of it.
        const GeneInfo grows = {{}, S, 63, 0, GeneScale::Linear, 0.0f, 1.0f};
        put(Gene::Fierce, "fierce", grows);
        put(Gene::Teeth, "teeth", grows);
        put(Gene::Crown, "crown", grows);
        put(Gene::ChinSpikes, "chin_spikes", grows);
        for (int k = 0; k < kMaxLimbPairs; ++k) put(sprawlGene(k), "limb" + std::to_string(k + 1) + "_sprawl", grows);
        put(Gene::Claws, "claws", grows);
        put(Gene::WingCarry, "wing_carry", grows);
        put(Gene::WingSkin, "wing_skin", choice(static_cast<int>(Pal::Count)));
        put(Gene::Plates, "plates", grows);
        put(Gene::SpineRun, "spine_run", grows);
        put(Gene::TailTip, "tail_tip", choice(kTailTipStyles - 1));
        put(Gene::TailTipSize, "tail_tip_size", grows);
        for (std::size_t i = 0; i < kGeneCount; ++i) info[i].name = names[i];
    }
};
const GeneTable& geneTable() {
    static const GeneTable table;
    return table;
}
static_assert(kGeneAlphabet.size() == static_cast<std::size_t>(kGeneLevels));

int roundTo(int level, int step, int max) {
    if (step <= 1) return level;
    return std::min(((level + step / 2) / step) * step, max);
}

}  // namespace

std::string_view creaturePartKindName(CreaturePartKind kind) {
    const auto i = static_cast<std::size_t>(kind);
    return i < kCreaturePartKinds ? kPartKinds[i] : "";
}

std::span<const std::string_view> creaturePartStyles(CreaturePartKind kind) {
    switch (kind) {
        case CreaturePartKind::Ears: return kEarStyles;
        case CreaturePartKind::Horns: return kHornStyles;
        case CreaturePartKind::Tusks: return kTuskStyles;
        case CreaturePartKind::Wings: return kWingStyles;
        case CreaturePartKind::Mane: return kManeStyles;
        case CreaturePartKind::Crest: return kCrestStyles;
        case CreaturePartKind::Wool: return kWoolStyles;
        case CreaturePartKind::Spots: return kSpotStyles;
        case CreaturePartKind::Beard: return kBeardStyles;
        case CreaturePartKind::Nose: return kNoseStyles;
        case CreaturePartKind::Count: break;
    }
    return {};
}

std::optional<int> creaturePartStyle(CreaturePartKind kind, std::string_view name) {
    const int first = kind == CreaturePartKind::Nose ? 0 : 1;
    if (name == "none" && first == 1) return 0;
    const std::span<const std::string_view> styles = creaturePartStyles(kind);
    for (std::size_t i = 0; i < styles.size(); ++i) {
        if (styles[i] == name) return static_cast<int>(i) + first;
    }
    return std::nullopt;
}

std::string_view creaturePartStyleName(CreaturePartKind kind, int style) {
    const int first = kind == CreaturePartKind::Nose ? 0 : 1;
    const std::span<const std::string_view> styles = creaturePartStyles(kind);
    const int i = style - first;
    if (i < 0) return "none";
    return i < static_cast<int>(styles.size()) ? styles[static_cast<std::size_t>(i)] : "";
}

std::string_view creatureColorName(CreatureColor part) {
    const auto i = static_cast<std::size_t>(part);
    return i < kCreatureColors ? kColorNames[i] : "";
}

const GeneInfo& geneInfo(Gene gene) {
    return geneTable().info[std::min(static_cast<std::size_t>(gene), kGeneCount - 1)];
}

float geneValue(Gene gene, int level) {
    const GeneInfo& g = geneInfo(gene);
    const float l = static_cast<float>(std::clamp(level, 0, static_cast<int>(g.max)));
    switch (g.scale) {
        case GeneScale::None: return l;
        case GeneScale::Linear: return g.lo + (g.hi - g.lo) * l / 63.0f;
        case GeneScale::Log: return g.lo * std::pow(g.hi / g.lo, l / 63.0f);
        case GeneScale::Square: return g.hi * (l / 63.0f) * (l / 63.0f);
        case GeneScale::Factor: return std::pow(g.hi, (l - 32.0f) / 31.0f);
    }
    return l;
}

int geneLevel(Gene gene, float value) {
    const GeneInfo& g = geneInfo(gene);
    return std::clamp(static_cast<int>(std::lround(levelOn(g.scale, g.lo, g.hi, value))), 0, static_cast<int>(g.max));
}

float geneLevelExact(Gene gene, float value) {
    const GeneInfo& g = geneInfo(gene);
    return std::clamp(levelOn(g.scale, g.lo, g.hi, value), 0.0f, static_cast<float>(g.max));
}

Genome::Genome() {
    const GeneTable& table = geneTable();
    for (std::size_t i = 0; i < kGeneCount; ++i) genes[i] = table.info[i].neutral;
}

std::size_t GenomeHash::operator()(const Genome& g) const {
    std::uint32_t h = engine::hash32(g.family);
    for (std::size_t i = 0; i + 3 < kGeneCount; i += 4) {
        h = engine::hashCombine(h, static_cast<std::uint32_t>(g.genes[i]) | (static_cast<std::uint32_t>(g.genes[i + 1]) << 8) |
                                       (static_cast<std::uint32_t>(g.genes[i + 2]) << 16) |
                                       (static_cast<std::uint32_t>(g.genes[i + 3]) << 24));
    }
    for (std::size_t i = kGeneCount - kGeneCount % 4; i < kGeneCount; ++i) h = engine::hashCombine(h, g.genes[i]);
    return h;
}

bool validGenome(const Genome& genome) {
    for (std::size_t i = 0; i < kGeneCount; ++i) {
        const GeneInfo& g = geneTable().info[i];
        if (genome.genes[i] > g.max) return false;
        if (g.kind == GeneKind::Color && !validColorGene(genome.genes[i])) return false;
    }
    return true;
}

void clampGenome(Genome& genome) {
    for (std::size_t i = 0; i < kGeneCount; ++i) {
        const GeneInfo& g = geneTable().info[i];
        genome.genes[i] = std::min(genome.genes[i], g.max);
        if (g.kind == GeneKind::Color && !validColorGene(genome.genes[i])) genome.genes[i] = pal(Pal::Cream);
    }
}

std::string encodeGenes(const Genome& genome) {
    std::size_t count = kGeneCount;
    while (count > kBaseGenes && genome.genes[count - 1] == geneTable().info[count - 1].neutral) --count;
    std::string word(count, '0');
    for (std::size_t i = 0; i < count; ++i) word[i] = kGeneAlphabet[std::min<std::size_t>(genome.genes[i], 63)];
    return word;
}

std::optional<Gene> geneNamed(std::string_view name) {
    const GeneTable& table = geneTable();
    for (std::size_t i = 0; i < kGeneCount; ++i) {
        if (table.names[i] == name) return static_cast<Gene>(i);
    }
    return std::nullopt;
}

bool setGene(Genome& genome, std::string_view name, int level) {
    const std::optional<Gene> gene = geneNamed(name);
    if (!gene) return false;
    const GeneInfo& g = geneInfo(*gene);
    if (level < 0 || level > g.max || (g.kind == GeneKind::Color && !validColorGene(level))) return false;
    genome[*gene] = static_cast<std::uint8_t>(level);
    return true;
}

std::string_view tailTipStyleName(TailTipStyle style) {
    constexpr std::string_view kNames[] = {"none", "blade", "club", "spikes"};
    static_assert(std::size(kNames) == kTailTipStyles);
    const auto i = static_cast<std::size_t>(style);
    return i < std::size(kNames) ? kNames[i] : std::string_view{};
}

bool decodeGenes(std::string_view word, Genome& genome) {
    Genome out;
    out.family = genome.family;
    for (std::size_t i = 0; i < word.size() && i < kGeneCount; ++i) {
        const std::size_t level = kGeneAlphabet.find(word[i]);
        if (level == std::string_view::npos) return false;
        const GeneInfo& g = geneTable().info[i];
        if (level > g.max || (g.kind == GeneKind::Color && !validColorGene(static_cast<int>(level)))) return false;
        out.genes[i] = static_cast<std::uint8_t>(level);
    }
    for (std::size_t i = kGeneCount; i < word.size(); ++i) {  // a newer version's genes: still a word
        if (kGeneAlphabet.find(word[i]) == std::string_view::npos) return false;
    }
    genome = out;
    return true;
}

SkeletonPlan skeletonOf(const Genome& g) {
    SkeletonPlan p;
    p.spine = std::clamp<int>(g[Gene::Spine], 1, kMaxSpineBones);
    p.rumpWidth = g.value(Gene::RumpWidth), p.rumpHeight = g.value(Gene::RumpHeight);
    for (int b = 0; b < kMaxSpineBones; ++b) {
        p.bones[static_cast<std::size_t>(b)] = {g.value(boneGene(b, BoneGene::Length)), g.value(boneGene(b, BoneGene::Bend)),
                                                g.value(boneGene(b, BoneGene::Width)), g.value(boneGene(b, BoneGene::Height))};
    }
    p.headBend = g.value(Gene::HeadBend);
    p.muzzle = g.value(Gene::Muzzle);
    p.muzzleWidth = g.value(Gene::MuzzleWidth), p.muzzleHeight = g.value(Gene::MuzzleHeight);
    p.nose = g.value(Gene::NoseTip), p.muzzleSet = g.value(Gene::MuzzleSet);
    p.tail = std::min<int>(g[Gene::TailBones], kMaxTailBones);
    p.tailLength = g.value(Gene::TailLength), p.tailRaise = g.value(Gene::TailRaise), p.tailCurl = g.value(Gene::TailCurl);
    for (int j = 0; j <= kMaxTailBones; ++j) p.tailThick[static_cast<std::size_t>(j)] = g.value(tailThickGene(j));
    p.tailFlat = g.value(Gene::TailFlat);
    p.limbs = std::min<int>(g[Gene::Limbs], kMaxLimbPairs);
    for (int k = 0; k < kMaxLimbPairs; ++k) {
        LimbPlan& l = p.limb[static_cast<std::size_t>(k)];
        l.kind = static_cast<LimbKind>(std::min<int>(g[limbGene(k, LimbGene::Kind)], 2));
        l.at = std::min<int>(g[limbGene(k, LimbGene::At)], kMaxSpineBones);
        l.segments = std::clamp<int>(g[limbGene(k, LimbGene::Segments)], 1, kMaxLimbSegments);
        l.side = g.value(limbGene(k, LimbGene::Side)), l.set = g.value(limbGene(k, LimbGene::Set));
        for (int i = 0; i < kMaxLimbSegments; ++i) l.length[static_cast<std::size_t>(i)] = g.value(limbGene(k, LimbGene::Length, i));
        for (int i = 0; i <= kMaxLimbSegments; ++i) l.thick[static_cast<std::size_t>(i)] = g.value(limbGene(k, LimbGene::Thick, i));
        for (int i = 0; i + 1 < kMaxLimbSegments; ++i) l.bend[static_cast<std::size_t>(i)] = g.value(limbGene(k, LimbGene::Bend, i));
        l.rake = g.value(limbGene(k, LimbGene::Rake)), l.foot = g.value(limbGene(k, LimbGene::Foot));
        l.membrane = l.kind == LimbKind::Wing && g[Gene::Wings] == static_cast<std::uint8_t>(WingStyle::Bat);
        l.sprawl = l.kind == LimbKind::Leg ? g.value(sprawlGene(k)) : 0.0f;
        l.carry = l.kind == LimbKind::Wing ? g.value(Gene::WingCarry) : 0.0f;
    }
    return p;
}

void setSkeleton(Genome& g, const SkeletonPlan& p) {
    g[Gene::Spine] = static_cast<std::uint8_t>(std::clamp(p.spine, 1, kMaxSpineBones));
    g.set(Gene::RumpWidth, p.rumpWidth), g.set(Gene::RumpHeight, p.rumpHeight);
    for (int b = 0; b < kMaxSpineBones; ++b) {
        const SpineBonePlan& bone = p.bones[static_cast<std::size_t>(b)];
        g.set(boneGene(b, BoneGene::Length), bone.length), g.set(boneGene(b, BoneGene::Bend), bone.bend);
        g.set(boneGene(b, BoneGene::Width), bone.width), g.set(boneGene(b, BoneGene::Height), bone.height);
    }
    g.set(Gene::HeadBend, p.headBend), g.set(Gene::Muzzle, p.muzzle);
    g.set(Gene::MuzzleWidth, p.muzzleWidth), g.set(Gene::MuzzleHeight, p.muzzleHeight);
    g.set(Gene::NoseTip, p.nose), g.set(Gene::MuzzleSet, p.muzzleSet);
    g[Gene::TailBones] = static_cast<std::uint8_t>(std::clamp(p.tail, 0, kMaxTailBones));
    g.set(Gene::TailLength, p.tailLength), g.set(Gene::TailRaise, p.tailRaise), g.set(Gene::TailCurl, p.tailCurl);
    for (int j = 0; j <= kMaxTailBones; ++j) g.set(tailThickGene(j), p.tailThick[static_cast<std::size_t>(j)]);
    g.set(Gene::TailFlat, p.tailFlat);
    g[Gene::Limbs] = static_cast<std::uint8_t>(std::clamp(p.limbs, 0, kMaxLimbPairs));
    for (int k = 0; k < kMaxLimbPairs; ++k) {
        const LimbPlan& l = p.limb[static_cast<std::size_t>(k)];
        g[limbGene(k, LimbGene::Kind)] = static_cast<std::uint8_t>(l.kind);
        g[limbGene(k, LimbGene::At)] = static_cast<std::uint8_t>(std::clamp(l.at, 0, kMaxSpineBones));
        g[limbGene(k, LimbGene::Segments)] = static_cast<std::uint8_t>(std::clamp(l.segments, 1, kMaxLimbSegments));
        g.set(limbGene(k, LimbGene::Side), l.side), g.set(limbGene(k, LimbGene::Set), l.set);
        for (int i = 0; i < kMaxLimbSegments; ++i) g.set(limbGene(k, LimbGene::Length, i), l.length[static_cast<std::size_t>(i)]);
        for (int i = 0; i <= kMaxLimbSegments; ++i) g.set(limbGene(k, LimbGene::Thick, i), l.thick[static_cast<std::size_t>(i)]);
        for (int i = 0; i + 1 < kMaxLimbSegments; ++i) g.set(limbGene(k, LimbGene::Bend, i), l.bend[static_cast<std::size_t>(i)]);
        g.set(limbGene(k, LimbGene::Rake), l.rake), g.set(limbGene(k, LimbGene::Foot), l.foot);
        // (A plan that says nothing of them leaves the genome's own: they aren't the skeleton's layout.)
        if (l.sprawl > 0.0f) g.set(sprawlGene(k), l.sprawl);
        if (l.carry > 0.0f) g.set(Gene::WingCarry, l.carry);
    }
}

bool hasLimb(const Genome& g, LimbKind kind) {
    const int pairs = std::min<int>(g[Gene::Limbs], kMaxLimbPairs);
    for (int k = 0; k < pairs; ++k) {
        if (g[limbGene(k, LimbGene::Kind)] == static_cast<std::uint8_t>(kind)) return true;
    }
    return false;
}

bool wingedGenome(const Genome& g) {
    return g[Gene::Wings] != 0 && hasLimb(g, LimbKind::Wing);
}

CreatureForm formOf(const Genome& g) {
    CreatureForm f;
    f.pep = g.value(Gene::Pep);
    f.size = g.value(Gene::Size);
    f.skeleton = skeletonOf(g);
    for (std::size_t k = 0; k < kCreaturePartKinds; ++k) {
        const auto kind = static_cast<CreaturePartKind>(k);
        const Gene style = partStyleGene(kind);
        f.parts[k].style = std::min<int>(g[style], geneInfo(style).max);
        f.parts[k].size = g.value(partSizeGene(kind));
    }
    f.coat = static_cast<Coat>(std::min<int>(g[Gene::Coat], kCoats - 1));
    f.pattern = g[Gene::Pattern];
    f.eyeSize = g.value(Gene::EyeSize);
    f.blush = g[Gene::Blush] != 0;
    for (std::size_t c = 0; c < kCreatureColors; ++c) {
        const std::uint8_t v = g[colorGene(static_cast<CreatureColor>(c))];
        f.colors[c] = validColorGene(v) ? v : pal(Pal::Cream);
    }
    for (std::size_t s = 0; s < kElementSlots; ++s) {
        const auto slot = static_cast<ElementSlot>(s);
        f.elements[s] = slotPresent(g, slot) ? g[slotGene(slot)] : 0;
    }
    f.aspect = g[Gene::Aspect];
    f.fierce = g.value(Gene::Fierce), f.teeth = g.value(Gene::Teeth);
    f.crown = g.value(Gene::Crown), f.chinSpikes = g.value(Gene::ChinSpikes);
    f.claws = g.value(Gene::Claws), f.plates = g.value(Gene::Plates), f.spineRun = g.value(Gene::SpineRun);
    f.wingSkin = std::min<int>(g[Gene::WingSkin], static_cast<int>(Pal::Count));
    f.tailTip = static_cast<TailTipStyle>(std::min<int>(g[Gene::TailTip], kTailTipStyles - 1));
    f.tailTipSize = f.tailTip == TailTipStyle::None ? 0.0f : g.value(Gene::TailTipSize);
    return f;
}

bool slotPresent(const Genome& g, ElementSlot slot) {
    const auto has = [&](CreaturePartKind kind) { return g[partStyleGene(kind)] != 0; };
    switch (slot) {
        case ElementSlot::Coat: return true;
        case ElementSlot::Ears: return has(CreaturePartKind::Ears);
        case ElementSlot::Horns: return has(CreaturePartKind::Horns);
        case ElementSlot::Tail: return g[Gene::TailBones] != 0;
        case ElementSlot::Wings: return hasLimb(g, LimbKind::Wing);
        case ElementSlot::Mane: return has(CreaturePartKind::Mane);
        case ElementSlot::Crest: return has(CreaturePartKind::Crest);
        case ElementSlot::Feet: return hasLimb(g, LimbKind::Leg) || hasLimb(g, LimbKind::Arm);
        case ElementSlot::Count: break;
    }
    return false;
}

std::string_view elementSlotName(ElementSlot slot) {
    constexpr std::string_view kNames[] = {"coat", "ears", "horns", "tail", "wings", "mane", "crest", "feet"};
    static_assert(std::size(kNames) == kElementSlots);
    const auto i = static_cast<std::size_t>(slot);
    return i < kElementSlots ? kNames[i] : std::string_view{};
}

ElementSlot colorSlot(CreatureColor part) {
    switch (part) {
        case CreatureColor::Feet: return ElementSlot::Feet;
        case CreatureColor::Ears:
        case CreatureColor::Inner: return ElementSlot::Ears;
        case CreatureColor::Horns: return ElementSlot::Horns;
        case CreatureColor::Tail:
        case CreatureColor::Tip: return ElementSlot::Tail;
        case CreatureColor::Mane: return ElementSlot::Mane;
        case CreatureColor::Crest: return ElementSlot::Crest;
        case CreatureColor::Wings: return ElementSlot::Wings;
        default: return ElementSlot::Coat;
    }
}

Genome meshGenome(const Genome& genome, int step) {
    Genome m = genome;
    const auto neutral = [&](Gene g) { m[g] = geneInfo(g).neutral; };
    const auto round = [&](Gene g, int by) { m[g] = static_cast<std::uint8_t>(roundTo(m[g], by, geneInfo(g).max)); };
    for (const Gene g : {Gene::Pep, Gene::Size, Gene::Health, Gene::Attack, Gene::Speed, Gene::Defense, Gene::Bold, Gene::Wary}) neutral(g);
    // The skeleton: its measures rounded, and the genes of what it doesn't have left out.
    for (int g = static_cast<int>(Gene::Spine); g < static_cast<int>(Gene::Ears); ++g) {
        if (geneInfo(static_cast<Gene>(g)).kind == GeneKind::Scalar) round(static_cast<Gene>(g), step);
    }
    const int spine = std::clamp<int>(m[Gene::Spine], 1, kMaxSpineBones);
    for (int b = spine; b < kMaxSpineBones; ++b) {
        for (int i = 0; i < kBoneGenes; ++i) neutral(boneGene(b, static_cast<BoneGene>(i)));
    }
    const int tail = std::min<int>(m[Gene::TailBones], kMaxTailBones);
    for (int j = tail + 1; j <= kMaxTailBones; ++j) neutral(tailThickGene(j));
    if (tail == 0) {
        for (const Gene g : {Gene::TailLength, Gene::TailRaise, Gene::TailCurl, Gene::TailFlat, tailThickGene(0)}) neutral(g);
    }
    if (tail < 2) neutral(Gene::TailCurl);
    const int pairs = std::min<int>(m[Gene::Limbs], kMaxLimbPairs);
    for (int k = 0; k < kMaxLimbPairs; ++k) {
        const int segments = k < pairs ? std::clamp<int>(m[limbGene(k, LimbGene::Segments)], 1, kMaxLimbSegments) : 0;
        if (k >= pairs) {
            for (int i = 0; i < kLimbGenes; ++i) neutral(limbGene(k, LimbGene::Kind, i));
            continue;
        }
        m[limbGene(k, LimbGene::At)] = static_cast<std::uint8_t>(std::min<int>(m[limbGene(k, LimbGene::At)], spine));
        for (int i = segments; i < kMaxLimbSegments; ++i) neutral(limbGene(k, LimbGene::Length, i));
        for (int i = segments + 1; i <= kMaxLimbSegments; ++i) neutral(limbGene(k, LimbGene::Thick, i));
        for (int i = std::max(segments - 1, 0); i + 1 < kMaxLimbSegments; ++i) neutral(limbGene(k, LimbGene::Bend, i));
    }
    if (m.value(Gene::Muzzle) <= 0.01f) {
        for (const Gene g : {Gene::MuzzleWidth, Gene::MuzzleHeight, Gene::NoseTip, Gene::MuzzleSet}) neutral(g);
    }
    round(Gene::EyeSize, 4);
    const auto has = [&](CreaturePartKind kind) { return m[partStyleGene(kind)] != 0; };
    for (std::size_t k = 0; k < kCreaturePartKinds; ++k) {
        const auto kind = static_cast<CreaturePartKind>(k);
        if (has(kind) || kind == CreaturePartKind::Nose) {
            round(partSizeGene(kind), step);
        } else {
            neutral(partSizeGene(kind));  // a part that isn't there has no size
        }
    }
    // Colors of parts that aren't there.
    if (!has(CreaturePartKind::Ears)) neutral(Gene::EarColor), neutral(Gene::InnerColor);
    // The fearsome parts: rounded like every measure, and left out where what they grow on isn't there.
    for (int g = static_cast<int>(kBaseGenes); g < static_cast<int>(kGeneCount); ++g) {
        if (geneInfo(static_cast<Gene>(g)).kind == GeneKind::Scalar) round(static_cast<Gene>(g), step);
    }
    for (int k = 0; k < kMaxLimbPairs; ++k) {
        if (k >= pairs || m[limbGene(k, LimbGene::Kind)] != static_cast<std::uint8_t>(LimbKind::Leg)) neutral(sprawlGene(k));
    }
    if (m.value(Gene::Muzzle) <= 0.01f) neutral(Gene::Teeth);
    if (!hasLimb(m, LimbKind::Leg) && !hasLimb(m, LimbKind::Arm)) neutral(Gene::Claws);
    if (!hasLimb(m, LimbKind::Wing)) neutral(Gene::WingCarry), neutral(Gene::WingSkin);
    if (tail == 0 || m[Gene::TailTip] == 0 || m[Gene::TailTipSize] == 0) neutral(Gene::TailTip), neutral(Gene::TailTipSize);
    const bool horny = m[Gene::Teeth] != 0 || m[Gene::Claws] != 0 || m[Gene::ChinSpikes] != 0 || m[Gene::TailTip] != 0 || m[Gene::Crown] != 0 ||
                       m[Gene::SpineRun] != 0;
    if (!has(CreaturePartKind::Horns) && !has(CreaturePartKind::Tusks) && !horny) neutral(Gene::HornColor);
    if (tail == 0) neutral(Gene::TailColor), neutral(Gene::TipColor);
    if (!has(CreaturePartKind::Wool)) neutral(Gene::WoolColor);
    if (!has(CreaturePartKind::Mane) && !has(CreaturePartKind::Beard)) neutral(Gene::ManeColor);
    if (!has(CreaturePartKind::Crest)) neutral(Gene::CrestColor);
    if (!hasLimb(m, LimbKind::Wing)) neutral(Gene::WingColor), neutral(Gene::Wings), neutral(Gene::WingSize);
    if (!has(CreaturePartKind::Spots)) neutral(Gene::SpotColor);
    if (pairs == 0) neutral(Gene::LegColor), neutral(Gene::FeetColor);
    // A slot without its part carries nothing.
    for (std::size_t s = 0; s < kElementSlots; ++s) {
        const auto slot = static_cast<ElementSlot>(s);
        if (!slotPresent(m, slot)) m[slotGene(slot)] = 0;
    }
    return m;
}

}  // namespace rpg
