#include "game/creatures/world_animals.h"

#include <algorithm>
#include <cmath>
#include <string_view>

#include "engine/math/hash.h"
#include "engine/math/scalar.h"
#include "game/player/player.h"
#include "game/world/terrain.h"

namespace rpg {
namespace {

using engine::Vec2;

constexpr float kOtherWay = 0.16f;     // an animal's share in the direction opposite its own
constexpr float kBandBefore = 0.3f;    // the band before's animals, against this band's
constexpr float kBandJitter = 0.15f;   // how far a group reads its distance off, either way: bands run into each other

// Names: a word for how it looks or where it lives, and one for a part it has. A species
// that carries an element is named for it (the element's `names` in the data, or those of
// what it is made of), and only such a species: the words below say nothing of fire, frost
// or storm. The second word is a part it really has.
constexpr std::string_view kFirst[] = {"Moss",   "Alder",  "Dusk",   "Brindle", "Thistle", "Pale",   "Marsh",  "Hazel",
                                       "Honey",  "Silver", "Russet", "Amber",   "Hollow",  "Briar",  "Fern",   "Tansy",
                                       "Dapple", "Sorrel", "Tawny",  "Willow",  "Heather", "Sedge",  "Mallow", "Bramble",
                                       "Clover", "Umber",  "Reed",   "Sable",   "Copper",  "Ivory",  "Shadow", "Meadow"};

struct NameWords {
    std::string_view first, second;
};

NameWords nameOf(const CreatureDb& db, const Genome& g, AnimalKind kind, std::uint32_t hash) {
    std::vector<std::string_view> first;
    if (const int element = elementsOf(db, g).named; element > 0) {
        const ElementDef& e = db.element(element);
        for (const std::string& word : e.names) first.push_back(word);
        if (first.empty()) {
            for (const int base : e.bases) {
                for (const std::string& word : db.element(base).names) first.push_back(word);
            }
        }
    }
    std::vector<std::string_view> second{"back"};
    const auto has = [&](CreaturePartKind part) { return g[partStyleGene(part)] != 0; };
    if (g[Gene::TailBones] > 0) second.push_back("tail");
    if (has(CreaturePartKind::Horns)) second.push_back("horn");
    if (has(CreaturePartKind::Tusks)) second.push_back("tusk");
    if (has(CreaturePartKind::Mane) && !has(CreaturePartKind::Wool)) second.push_back("mane");  // (a fleece hides it)
    if (has(CreaturePartKind::Crest)) second.push_back("crest");
    if (has(CreaturePartKind::Wool)) second.push_back("fleece");
    if (has(CreaturePartKind::Spots)) second.push_back("coat");
    switch (kind) {
        case AnimalKind::Bird:
            second.insert(second.end(), {"wing", "feather", "strider"});
            second.push_back(g[Gene::Nose] == static_cast<std::uint8_t>(NoseStyle::Bill) ? "bill" : "beak");
            break;
        case AnimalKind::Reptile: second.insert(second.end(), {"scale", "claw", "basker"}); break;
        default:
            second.insert(second.end(), {"snout", "paw", "foot", "runner"});
            if (has(CreaturePartKind::Wings) && hasLimb(g, LimbKind::Wing)) second.push_back("wing");  // (a strange one that grew them)
            break;
    }
    const std::string_view a = first.empty() ? kFirst[hash % std::size(kFirst)] : first[hash % first.size()];
    return {a, second[engine::hash32(hash) % second.size()]};
}

}  // namespace

Vec2 worldSpawn(std::uint32_t seed) {
    const engine::Vec3 at = findSpawn([seed](float x, float z) { return terrainSurfaceHeight(seed, x, z); });
    return {at.x, at.z};
}

WorldAnimals makeWorldAnimals(std::uint32_t seed, const CreatureDb& db) {
    WorldAnimals out;
    out.spawn = worldSpawn(seed);
    const WorldRules& rules = db.world();
    const std::span<const CreatureDef> families = db.species();
    // The families an animal may lean toward: those with a kind. And be based on: those the
    // wild places (farm animals stay what they are), in an order of this world's own.
    std::vector<int> bases, others;
    for (int f = 0; f < static_cast<int>(families.size()); ++f) {
        const CreatureDef& def = families[static_cast<std::size_t>(f)];
        if (def.animal == AnimalKind::None) continue;
        others.push_back(f);
        if (def.settlements != SettlementRule::Near) bases.push_back(f);
    }
    if (bases.empty()) return out;
    const std::uint32_t world = engine::hashCombine(seed, 0xA171A15u);
    const auto rank = [&](int f) { return engine::hashCombine(world, families[static_cast<std::size_t>(f)].key()); };
    std::sort(bases.begin(), bases.end(), [&](int a, int b) { return rank(a) < rank(b); });

    std::size_t turn = 0;
    for (std::size_t b = 0; b < rules.bands.size(); ++b) {
        const WorldBand& band = rules.bands[b];
        for (int i = 0; i < band.animals; ++i) {
            WorldAnimal a;
            a.index = static_cast<int>(out.animals.size());
            a.key = engine::hashCombine(world, static_cast<std::uint32_t>(a.index) + 1U);
            a.band = static_cast<int>(b);
            a.wild = band.wild;
            a.family = bases[turn++ % bases.size()];  // every family has its turn before one comes again
            a.kind = families[static_cast<std::size_t>(a.family)].animal;
            // Toward one of its own kind while it is tame; any kind's further out.
            std::vector<int> toward;
            for (const bool sameKind : {band.wild < rules.mixFrom, false}) {
                for (const int f : others) {
                    if (f != a.family && (!sameKind || families[static_cast<std::size_t>(f)].animal == a.kind)) toward.push_back(f);
                }
                if (!toward.empty()) break;
            }
            if (!toward.empty()) a.other = toward[engine::hashCombine(a.key, 0x07E2u) % toward.size()];
            // The strange ones have a part or two of a third family's.
            if (a.wild > 1.0f && toward.size() > 1) {
                const std::uint32_t pick = engine::hashCombine(a.key, 0x07E3u);
                a.third = toward[pick % toward.size()];
                if (a.third == a.other) a.third = toward[(pick + 1U) % toward.size()];
            }
            a.genome = strayGenome(db, a.family, a.other, a.wild, a.key, a.third, rules.recolor);
            a.heading = engine::unitFloat(engine::hashCombine(a.key, 0xD12Eu)) * engine::kTwoPi - engine::kPi;
            // A name no other of this world has, and while there are words left a first word
            // of its own (two of one element may have to share one).
            for (std::uint32_t k = 0; k < 12; ++k) {
                const NameWords words = nameOf(db, a.genome, a.kind, engine::hashCombine(a.key, 0x4A3Eu + k));
                a.name = std::string(words.first) + std::string(words.second);
                const auto anyOther = [&](auto&& same) { return std::any_of(out.animals.begin(), out.animals.end(), same); };
                if (anyOther([&](const WorldAnimal& o) { return o.name == a.name; })) continue;
                if (k >= 8 || !anyOther([&](const WorldAnimal& o) { return o.name.starts_with(words.first); })) break;
            }
            out.animals.push_back(std::move(a));
        }
    }
    return out;
}

const WorldAnimals& worldAnimals(std::uint32_t seed, const CreatureDb& db) {
    struct Kept {
        std::uint32_t seed = 0, stamp = 0;
        bool made = false;
        WorldAnimals world;
    };
    thread_local Kept kept;
    if (!kept.made || kept.seed != seed || kept.stamp != db.stamp()) {
        kept.world = makeWorldAnimals(seed, db);
        kept.seed = seed, kept.stamp = db.stamp(), kept.made = true;
    }
    return kept.world;
}

int worldBandAt(const WorldRules& rules, float distance) {
    int band = -1;
    for (std::size_t b = 0; b < rules.bands.size(); ++b) {
        if (rules.bands[b].from <= distance) band = static_cast<int>(b);
    }
    return band;
}

float worldShareAt(const WorldRules& rules, float distance) {
    const float t = std::clamp(distance / std::max(rules.shareBy, 1.0f), 0.0f, 1.0f);
    return engine::lerp(rules.shareNear, rules.shareFar, t * t * (3.0f - 2.0f * t));
}

int worldAnimalAt(const WorldAnimals& world, const CreatureDb& db, int family, Vec2 home, std::uint32_t hash) {
    if (world.animals.empty() || family < 0 || family >= static_cast<int>(db.size())) return -1;
    if (db.species()[static_cast<std::size_t>(family)].settlements == SettlementRule::Near) return -1;
    const WorldRules& rules = db.world();
    const Vec2 from = home - world.spawn;
    const float distance = engine::length(from);
    const auto roll = [&](std::uint32_t axis) { return engine::unitFloat(engine::hashCombine(hash, axis)); };
    const int band = worldBandAt(rules, distance * (1.0f - kBandJitter + 2.0f * kBandJitter * roll(1)));
    if (band < 0) return -1;
    // Each animal of the family that lives here, by how much this is its side of the world.
    const float heading = std::atan2(from.y, from.x);
    float total = 0.0f;
    const auto weightOf = [&](const WorldAnimal& a) {
        if (a.family != family || (a.band != band && a.band != band - 1)) return 0.0f;
        const float facing = 0.5f + 0.5f * std::cos(heading - a.heading);
        return (a.band == band ? 1.0f : kBandBefore) * (kOtherWay + (1.0f - kOtherWay) * facing);
    };
    for (const WorldAnimal& a : world.animals) total += weightOf(a);
    if (total <= 0.0f) return -1;
    // Against the family itself: the share of this distance, less where no animal is at home.
    float pick = roll(2) * std::max(total, 1.0f) / std::max(worldShareAt(rules, distance), 1e-6f);
    for (const WorldAnimal& a : world.animals) {
        const float w = weightOf(a);
        if (w <= 0.0f) continue;
        if (pick < w) return a.index;
        pick -= w;
    }
    return -1;
}

}  // namespace rpg
