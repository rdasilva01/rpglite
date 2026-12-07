#include "game/creatures/genome_mix.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>

#include "engine/math/hash.h"

namespace rpg {
namespace {

// What each roll decides (a cross's and a variation's seeds are their own, so the numbers may meet).
enum Axis : std::uint32_t {
    kBuild = 1,
    kSpine = 2,
    kTail = 3,
    kTailFrom = 4,
    kGirth = 5,
    kSkull = 6,
    kLength = 7,
    kMuzzle = 8,
    kMuzzleSection = 9,
    kLeg = 10,
    kLegThick = 11,
    kTailLength = 12,
    kTailThick = 13,
    kSize = 14,
    kPair = 20,     // + limb pair
    kFoot = 30,     // + limb pair
    kPart = 40,     // + part group
    kPartLean = 70, // + part group
    kEach = 0x1000, // + gene: its own mutation or noise
};

int spineOf(const Genome& g) {
    return std::clamp<int>(g[Gene::Spine], 1, kMaxSpineBones);
}
int limbsOf(const Genome& g) {
    return std::clamp<int>(g[Gene::Limbs], 0, kMaxLimbPairs);
}
int segmentsOf(const Genome& g, int pair) {
    return std::clamp<int>(g[limbGene(pair, LimbGene::Segments)], 1, kMaxLimbSegments);
}
int tailOf(const Genome& g) {
    return std::clamp<int>(g[Gene::TailBones], 0, kMaxTailBones);
}
float level(const Genome& g, Gene gene) {
    return static_cast<float>(g[gene]);
}
std::uint8_t toLevel(Gene gene, float v) {
    return static_cast<std::uint8_t>(std::clamp(static_cast<int>(std::lround(v)), 0, static_cast<int>(geneInfo(gene).max)));
}

// A spine's genes as levels between the whole ones.
struct SpineLevels {
    std::array<float, kMaxSpineBones> length{}, bend{}, width{}, height{};
};

// A genome's spine as if it had n bones: the same length, sections and curve, its joints
// spread evenly along its bones (so the rump stays the rump and the skull the skull).
SpineLevels spineAs(const Genome& g, int n) {
    SpineLevels out;
    const int m = spineOf(g);
    if (m == n) {
        for (int b = 0; b < n; ++b) {
            const auto i = static_cast<std::size_t>(b);
            out.length[i] = level(g, boneGene(b, BoneGene::Length));
            out.bend[i] = level(g, boneGene(b, BoneGene::Bend));
            out.width[i] = level(g, boneGene(b, BoneGene::Width));
            out.height[i] = level(g, boneGene(b, BoneGene::Height));
        }
        return out;
    }
    // Each bone's length and pitch (its bends added up), and the sections at its joints.
    std::array<float, kMaxSpineBones> length{}, pitch{};
    std::array<float, kMaxSpineBones + 1> width{}, height{};
    width[0] = level(g, Gene::RumpWidth), height[0] = level(g, Gene::RumpHeight);
    float turned = 0.0f;
    for (int b = 0; b < m; ++b) {
        const auto i = static_cast<std::size_t>(b);
        length[i] = g.value(boneGene(b, BoneGene::Length));
        turned += g.value(boneGene(b, BoneGene::Bend));
        pitch[i] = turned;
        width[i + 1] = level(g, boneGene(b, BoneGene::Width));
        height[i + 1] = level(g, boneGene(b, BoneGene::Height));
    }
    float before = 0.0f;
    for (int j = 0; j < n; ++j) {
        const auto o = static_cast<std::size_t>(j);
        const float from = static_cast<float>(j * m) / static_cast<float>(n), to = static_cast<float>((j + 1) * m) / static_cast<float>(n);
        float span = 0.0f, pitched = 0.0f;
        for (int b = 0; b < m; ++b) {
            const auto i = static_cast<std::size_t>(b);
            const float share = std::min(to, static_cast<float>(b + 1)) - std::max(from, static_cast<float>(b));
            if (share <= 0.0f) continue;
            span += length[i] * share;
            pitched += pitch[i] * length[i] * share;
        }
        const float here = span > 0.0f ? pitched / span : before;
        out.length[o] = geneLevelExact(boneGene(j, BoneGene::Length), span);
        out.bend[o] = geneLevelExact(boneGene(j, BoneGene::Bend), here - before);
        before = here;
        const int joint = std::min(static_cast<int>(to), m - 1);
        const float f = to - static_cast<float>(joint);
        const auto i = static_cast<std::size_t>(joint);
        out.width[o] = width[i] + (width[i + 1] - width[i]) * f;
        out.height[o] = height[i] + (height[i + 1] - height[i]) * f;
    }
    return out;
}

// All of a spine's bones together, meters.
float spineLength(const Genome& g) {
    float total = 0.0f;
    for (int b = 0; b < spineOf(g); ++b) total += g.value(boneGene(b, BoneGene::Length));
    return total;
}

}  // namespace

Genome crossGenomes(const Genome& base, const Genome& other, const CrossRule& rule, std::uint32_t seed) {
    Genome child = base;
    const auto roll = [&](std::uint32_t axis) { return engine::unitFloat(engine::hashCombine(seed, axis)); };
    const auto lean = [&](std::uint32_t axis) { return rule.leanMin + (rule.leanMax - rule.leanMin) * roll(axis); };
    // A measure between the two, now and then a level off.
    const auto mix = [&](Gene gene, float mine, float theirs, float w) {
        float v = mine + (theirs - mine) * w;
        const std::uint32_t h = engine::hashCombine(seed, kEach + static_cast<std::uint32_t>(gene));
        if (engine::unitFloat(h) < rule.mutate) v += engine::hash32(h) % 2U == 0U ? 1.0f : -1.0f;
        child[gene] = toLevel(gene, v);
    };
    const auto blend = [&](std::initializer_list<Gene> genes, float w) {
        for (const Gene gene : genes) mix(gene, level(base, gene), level(other, gene), w);
    };
    const auto take = [&](std::initializer_list<Gene> genes) {
        for (const Gene gene : genes) child[gene] = other[gene];
    };

    // The build's single measures, and the numbers.
    blend({Gene::Pep, Gene::Size, Gene::HeadBend, Gene::Muzzle, Gene::MuzzleWidth, Gene::MuzzleHeight, Gene::NoseTip,
           Gene::MuzzleSet, Gene::EyeSize, Gene::Health, Gene::Attack, Gene::Speed, Gene::Defense, Gene::Bold, Gene::Wary},
          lean(kBuild));

    // The spine, bone by bone, the other's read at the base's count.
    const int n = spineOf(base);
    {
        const float w = lean(kSpine);
        const SpineLevels theirs = spineAs(other, n);
        blend({Gene::RumpWidth, Gene::RumpHeight}, w);
        for (int b = 0; b < n; ++b) {
            const auto i = static_cast<std::size_t>(b);
            mix(boneGene(b, BoneGene::Length), level(base, boneGene(b, BoneGene::Length)), theirs.length[i], w);
            mix(boneGene(b, BoneGene::Bend), level(base, boneGene(b, BoneGene::Bend)), theirs.bend[i], w);
            mix(boneGene(b, BoneGene::Width), level(base, boneGene(b, BoneGene::Width)), theirs.width[i], w);
            mix(boneGene(b, BoneGene::Height), level(base, boneGene(b, BoneGene::Height)), theirs.height[i], w);
        }
    }

    // Limbs: each pair toward the other's pair of its kind nearest along the spine.
    const int theirSpine = spineOf(other);
    for (int k = 0; k < limbsOf(base); ++k) {
        const float where = static_cast<float>(base[limbGene(k, LimbGene::At)]) / static_cast<float>(n);
        int match = -1;
        float nearest = 9.0f;
        for (int j = 0; j < limbsOf(other); ++j) {
            if (other[limbGene(j, LimbGene::Kind)] != base[limbGene(k, LimbGene::Kind)]) continue;
            const float d = std::fabs(static_cast<float>(other[limbGene(j, LimbGene::At)]) / static_cast<float>(theirSpine) - where);
            if (d < nearest) match = j, nearest = d;
        }
        if (match < 0) continue;
        const float w = lean(kPair + static_cast<std::uint32_t>(k));
        const auto pair = [&](LimbGene which, int index = 0) {
            mix(limbGene(k, which, index), level(base, limbGene(k, which, index)), level(other, limbGene(match, which, index)), w);
        };
        const int shared = std::min(segmentsOf(base, k), segmentsOf(other, match));
        pair(LimbGene::Side), pair(LimbGene::Set), pair(LimbGene::Rake), pair(LimbGene::Foot), pair(LimbGene::Thick);
        for (int i = 0; i < shared; ++i) pair(LimbGene::Length, i), pair(LimbGene::Thick, i + 1);
        for (int i = 0; i + 1 < shared; ++i) pair(LimbGene::Bend, i);
    }

    // The tail: one's bones and colors, sized to the base's body; where both have one its
    // measures lean toward the other one's.
    {
        // The other's tail at the base's size, as levels.
        const float fit = std::clamp(spineLength(base) / std::max(spineLength(other), 1e-3f), 0.4f, 2.5f);
        const float theirLength = geneLevelExact(Gene::TailLength, other.value(Gene::TailLength) * fit);
        std::array<float, kMaxTailBones + 1> theirThick{};
        for (int j = 0; j <= kMaxTailBones; ++j) {
            theirThick[static_cast<std::size_t>(j)] = geneLevelExact(tailThickGene(j), other.value(tailThickGene(j)) * fit);
        }
        const bool taken = roll(kTailFrom) < rule.partChance && !(rule.keepParts && tailOf(other) == 0);
        const int bones = taken ? tailOf(other) : tailOf(base);
        const int others = taken ? tailOf(base) : tailOf(other);
        if (taken) {
            take({Gene::TailBones, Gene::TailColor, Gene::TipColor, Gene::TailElement, Gene::TailRaise, Gene::TailCurl, Gene::TailFlat});
            child[Gene::TailLength] = toLevel(Gene::TailLength, theirLength);
            for (int j = 0; j <= kMaxTailBones; ++j) child[tailThickGene(j)] = toLevel(tailThickGene(j), theirThick[static_cast<std::size_t>(j)]);
        }
        if (bones > 0 && others > 0) {
            // From the one whose tail it is toward the other one's.
            const float w = lean(kTail);
            const auto from = [&](Gene gene) { return taken ? level(other, gene) : level(base, gene); };
            const auto toward = [&](Gene gene) { return taken ? level(base, gene) : level(other, gene); };
            for (const Gene gene : {Gene::TailRaise, Gene::TailCurl, Gene::TailFlat}) mix(gene, from(gene), toward(gene), w);
            mix(Gene::TailLength, taken ? theirLength : level(base, Gene::TailLength), taken ? level(base, Gene::TailLength) : theirLength, w);
            for (int j = 0; j <= bones; ++j) {
                // The other one's thickness at this joint's place along its own tail.
                const float t = static_cast<float>(j * others) / static_cast<float>(bones);
                const int joint = std::min(static_cast<int>(t), others - 1);
                const float f = t - static_cast<float>(joint);
                const auto thick = [&](int i) {
                    return taken ? level(base, tailThickGene(i)) : theirThick[static_cast<std::size_t>(i)];
                };
                const float there = thick(joint) + (thick(joint + 1) - thick(joint)) * f;
                const float here = taken ? theirThick[static_cast<std::size_t>(j)] : level(base, tailThickGene(j));
                mix(tailThickGene(j), here, there, w);
            }
        }
    }

    // Parts pass whole: a style with its colors and its element. A size leans between the
    // two only where both have the same style.
    std::uint32_t group = 0;
    const auto part = [&](Gene style, Gene size, std::initializer_list<Gene> with) {
        const std::uint32_t index = group++;
        const float chance = index == 0 && rule.coatChance >= 0.0f ? rule.coatChance : rule.partChance;
        // (Every creature has a nose: its style 0 is one too.)
        const bool lost = rule.keepParts && style != Gene::Count && style != Gene::Nose && other[style] == 0;
        const bool theirs = roll(kPart + index) < chance && !lost;
        if (size != Gene::Count && base[style] == other[style]) {
            mix(size, level(base, size), level(other, size), lean(kPartLean + index));
        } else if (theirs && size != Gene::Count) {
            child[size] = other[size];
        }
        if (!theirs) return;
        if (style != Gene::Count) child[style] = other[style];
        take(with);
    };
    part(Gene::Count, Gene::Count, {Gene::Coat, Gene::BodyColor, Gene::BellyColor, Gene::HeadColor, Gene::LegColor, Gene::CoatElement});
    part(Gene::Count, Gene::Count, {Gene::FeetColor, Gene::FeetElement});
    part(Gene::Ears, Gene::EarSize, {Gene::EarColor, Gene::InnerColor, Gene::EarElement});
    part(Gene::Horns, Gene::HornSize, {Gene::HornColor, Gene::HornElement});
    part(Gene::Tusks, Gene::TuskSize, {});
    part(Gene::Mane, Gene::ManeSize, {Gene::ManeColor, Gene::ManeElement});
    part(Gene::Crest, Gene::CrestSize, {Gene::CrestColor, Gene::CrestElement});
    part(Gene::Wool, Gene::WoolSize, {Gene::WoolColor});
    part(Gene::Spots, Gene::SpotSize, {Gene::SpotColor, Gene::Pattern});
    part(Gene::Beard, Gene::BeardSize, {});
    part(Gene::Nose, Gene::NoseSize, {Gene::SnoutColor});
    part(Gene::Count, Gene::Count, {Gene::EyeColor, Gene::Blush});
    child[Gene::Aspect] = 0;
    return child;
}

Genome varyBuild(const Genome& genome, float amount, std::uint32_t seed) {
    Genome g = genome;
    const float s = std::clamp(amount, kVaryLeast, 1.0f);
    // A spread that grows with the amount (and is gone where a small amount takes it under 0).
    const auto spread = [&](float least, float more) { return std::max(0.0f, least + more * s); };
    // A roll around 0 with a spread of 1, shaped like a bell (four hashes added: no
    // transcendental functions, so it is the same on every machine), never past 2.
    const auto bell = [&](std::uint32_t axis) {
        std::uint32_t h = engine::hashCombine(seed, axis);
        float sum = 0.0f;
        for (int i = 0; i < 4; ++i) {
            sum += engine::unitFloat(h);
            h = engine::hash32(h);
        }
        return std::clamp((sum - 2.0f) * 1.7320508f, -2.0f, 2.0f);
    };
    // A gene moved by an offset shared with others, plus noise of its own.
    const auto bump = [&](Gene gene, float offset, float noise) {
        const float own = noise > 0.0f ? noise * bell(kEach + static_cast<std::uint32_t>(gene)) : 0.0f;
        g[gene] = toLevel(gene, level(g, gene) + offset + own);
    };

    const int n = spineOf(g);
    const float girth = spread(1.2f, 3.2f) * bell(kGirth);
    bump(Gene::RumpWidth, girth, spread(0.3f, 0.6f));
    bump(Gene::RumpHeight, girth, spread(0.3f, 0.6f));
    for (int b = 0; b + 1 < n; ++b) {
        bump(boneGene(b, BoneGene::Width), girth, spread(0.3f, 0.6f));
        bump(boneGene(b, BoneGene::Height), girth, spread(0.3f, 0.6f));
    }
    const float skull = 0.5f * girth + spread(0.8f, 2.2f) * bell(kSkull);
    bump(boneGene(n - 1, BoneGene::Width), skull, 0.3f);
    bump(boneGene(n - 1, BoneGene::Height), skull, 0.3f);
    const float length = spread(1.2f, 3.2f) * bell(kLength);
    for (int b = 0; b < n; ++b) {
        bump(boneGene(b, BoneGene::Length), length, spread(0.3f, 0.6f));
        bump(boneGene(b, BoneGene::Bend), 0.0f, spread(0.2f, 0.8f));
    }
    bump(Gene::Muzzle, spread(1.2f, 3.5f) * bell(kMuzzle), 0.0f);
    const float muzzle = spread(0.8f, 2.2f) * bell(kMuzzleSection);
    bump(Gene::MuzzleWidth, muzzle, 0.3f);
    bump(Gene::MuzzleHeight, muzzle, 0.3f);
    bump(Gene::HeadBend, 0.0f, spread(0.4f, 1.2f));

    const float leg = spread(1.2f, 3.5f) * bell(kLeg);
    const float thick = 0.6f * girth + spread(0.8f, 1.8f) * bell(kLegThick);
    for (int k = 0; k < limbsOf(g); ++k) {
        const int segments = segmentsOf(g, k);
        const float pair = leg + spread(0.4f, 1.2f) * bell(kPair + static_cast<std::uint32_t>(k));
        for (int i = 0; i < segments; ++i) bump(limbGene(k, LimbGene::Length, i), pair, 0.3f);
        for (int i = 0; i <= segments; ++i) bump(limbGene(k, LimbGene::Thick, i), thick, 0.3f);
        for (int i = 0; i + 1 < segments; ++i) bump(limbGene(k, LimbGene::Bend, i), 0.0f, spread(0.2f, 1.0f));
        bump(limbGene(k, LimbGene::Rake), 0.0f, spread(0.3f, 0.8f));
        bump(limbGene(k, LimbGene::Foot), spread(0.8f, 1.8f) * bell(kFoot + static_cast<std::uint32_t>(k)), 0.0f);
    }
    if (const int tail = tailOf(g); tail > 0) {
        bump(Gene::TailLength, spread(1.5f, 4.5f) * bell(kTailLength), 0.0f);
        const float tailThick = spread(1.2f, 3.0f) * bell(kTailThick);
        for (int j = 0; j <= tail; ++j) bump(tailThickGene(j), tailThick, 0.3f);
        bump(Gene::TailRaise, 0.0f, spread(0.8f, 2.5f));
        bump(Gene::TailCurl, 0.0f, spread(0.8f, 2.5f));
    }
    bump(Gene::Size, spread(1.2f, 3.2f) * bell(kSize), 0.0f);
    bump(Gene::Pep, 0.0f, spread(0.8f, 2.0f));
    bump(Gene::EyeSize, 0.0f, spread(0.8f, 2.0f));
    for (std::size_t k = 0; k < kCreaturePartKinds; ++k) {
        const auto kind = static_cast<CreaturePartKind>(k);
        if (g[partStyleGene(kind)] != 0 || kind == CreaturePartKind::Nose) bump(partSizeGene(kind), 0.0f, spread(1.5f, 3.5f));
    }
    for (const Gene gene : {Gene::Health, Gene::Attack, Gene::Speed, Gene::Defense, Gene::Bold, Gene::Wary}) {
        bump(gene, 0.0f, spread(1.5f, 3.0f));
    }
    return g;
}

}  // namespace rpg
