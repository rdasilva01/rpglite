#include "game/creatures/creature_spawn.h"

#include <cmath>

#include "engine/math/hash.h"
#include "engine/math/scalar.h"
#include "game/creatures/creature_builder.h"
#include "game/creatures/creature_genes.h"
#include "game/creatures/world_animals.h"
#include "game/world/settlements.h"

namespace rpg {
namespace {

using engine::Vec2;

constexpr float kAttemptChance = 0.55f;    // how often an attempt places a group at all
constexpr float kGroupSpacing = 36.0f;     // groups of one cell keep this far apart
constexpr float kSettlementSearch = 400.0f;

// A short stream of random numbers, seeded by a stateless hash (like props' Dice).
struct Dice {
    std::uint32_t state;
    float next() {
        state = engine::hash32(state + 0x9e3779b9U);
        return engine::unitFloat(state);
    }
    float range(float lo, float hi) { return lo + (hi - lo) * next(); }
};

bool inRange(float v, float lo, float hi) {
    return v >= lo && v <= hi;
}

// Dry, walkable, and not inside a building or wall.
bool standable(std::uint32_t seed, Vec2 p) {
    const SurfacePoint s = terrainSurface(seed, p.x, p.y);
    if (s.height < kSeaLevel + 0.3f || s.normal.y < 0.72f) return false;
    if (const SettlementPtr settlement = settlementAt(seed, p.x, p.y, 4.0f)) {
        for (const auto* list : {&settlement->buildings, &settlement->walls}) {
            for (const Building& b : *list) {
                if (b.contains(p, 1.2f)) return false;
            }
        }
    }
    return true;
}

}  // namespace

std::uint64_t creatureId(int cellX, int cellZ, int attempt, int member) {
    return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(cellX) & 0xffffffu) << 40) |
           (static_cast<std::uint64_t>(static_cast<std::uint32_t>(cellZ) & 0xffffffu) << 16) |
           (static_cast<std::uint64_t>(attempt & 0xff) << 8) | static_cast<std::uint64_t>((member + 1) & 0x7f);
}

std::uint64_t creatureGroupId(int cellX, int cellZ, int attempt) {
    return (creatureId(cellX, cellZ, attempt, 0) & ~std::uint64_t{0xff}) | 0x80u;
}

int spawnCellOf(float coordinate) {
    return static_cast<int>(std::floor(coordinate / kSpawnCell));
}

HabitatSample sampleHabitat(std::uint32_t seed, float x, float z) {
    HabitatSample s;
    const SurfacePoint surface = terrainSurface(seed, x, z);
    s.height = surface.height;
    s.up = surface.normal.y;
    s.ground = groundAt(seed, x, z);
    s.fields = natureFieldsAt(seed, x, z);
    // Open water (deeper than wading) around it: 8 directions at a few distances.
    for (const float r : {6.0f, 14.0f, 22.0f, kWaterSearch}) {
        for (int k = 0; k < 8 && s.water > kWaterSearch; ++k) {
            const float a = engine::kTwoPi * static_cast<float>(k) / 8.0f;
            if (terrainHeight(seed, x + std::cos(a) * r, z + std::sin(a) * r) < kSeaLevel - 0.4f) s.water = r;
        }
        if (s.water <= kWaterSearch) break;
    }
    for (const SettlementPtr& settlement : settlementsNear(seed, x, z, kSettlementSearch)) {
        const float gap = engine::length(Vec2{x, z} - settlement->center) - settlement->radius;
        float& slot = s.gap[static_cast<int>(settlement->kind)];
        slot = std::min(slot, gap);
    }
    return s;
}

bool habitatAllows(const Habitat& h, const HabitatSample& s) {
    if (!h.allows(s.ground) || s.up < 0.72f) return false;
    if (!inRange(s.height - kSeaLevel, h.heightMin, h.heightMax)) return false;
    if (!inRange(s.fields.forest, h.forestMin, h.forestMax)) return false;
    if (!inRange(s.fields.forestRegion, h.regionMin, h.regionMax)) return false;
    if (!inRange(s.fields.meadow, h.meadowMin, h.meadowMax)) return false;
    if (!inRange(s.fields.cold, h.coldMin, h.coldMax)) return false;
    if (!inRange(s.fields.shore, h.shoreMin, h.shoreMax)) return false;
    if (!inRange(s.fields.blossom, h.blossomMin, h.blossomMax)) return false;
    return h.water <= 0.0f || s.water <= h.water;
}

bool habitatFits(const CreatureDef& def, const HabitatSample& s) {
    if (def.weight <= 0.0f) return false;
    if (!habitatAllows(def.habitat, s)) return false;
    switch (def.settlements) {
        case SettlementRule::Any: return true;
        case SettlementRule::Away: return s.nearestGap() >= def.settlementDistance;
        case SettlementRule::Near: {
            float best = 1e9f;
            for (int k = 0; k < 3; ++k) {
                if (def.settlementKinds & (1u << k)) best = std::min(best, s.gap[k]);
            }
            return best <= def.settlementDistance;
        }
    }
    return true;
}

std::vector<SpawnGroup> spawnGroupsInCell(std::uint32_t seed, int cellX, int cellZ, const CreatureDb& db) {
    std::vector<SpawnGroup> groups;
    if (db.empty()) return groups;
    const std::uint32_t cellHash = engine::hash2(cellX, cellZ, engine::hashCombine(seed, 0xC4EA7u));
    const Vec2 origin{static_cast<float>(cellX) * kSpawnCell, static_cast<float>(cellZ) * kSpawnCell};
    std::vector<float> weights(db.size());
    const WorldAnimals& world = worldAnimals(seed, db);
    const WorldRules& rules = db.world();

    for (int attempt = 0; attempt < kSpawnAttempts; ++attempt) {
        Dice dice{engine::hashCombine(cellHash, static_cast<std::uint32_t>(attempt))};
        if (dice.next() > kAttemptChance) continue;
        const Vec2 p = origin + Vec2{dice.range(0.08f, 0.92f), dice.range(0.08f, 0.92f)} * kSpawnCell;
        const float pickRoll = dice.next();
        const float sizeRoll = dice.next();
        const float groupYaw = dice.range(0.0f, engine::kTwoPi);
        bool crowded = false;
        for (const SpawnGroup& g : groups) crowded = crowded || engine::length(g.home - p) < kGroupSpacing;
        if (crowded) continue;

        // Which species fit here, by weight.
        const HabitatSample sample = sampleHabitat(seed, p.x, p.y);
        if (sample.height < kSeaLevel + 0.5f) continue;
        // (A family of the far country lives only within its range of the world's spawn.)
        const float fromSpawn = engine::length(p - world.spawn);
        float total = 0.0f;
        for (std::size_t i = 0; i < db.size(); ++i) {
            const CreatureDef& family = db.species()[i];
            weights[i] = family.inRange(fromSpawn) && habitatFits(family, sample) ? family.weight : 0.0f;
            total += weights[i];
        }
        if (total <= 0.0f) continue;
        int species = -1;
        float pick = pickRoll * total;
        for (std::size_t i = 0; i < db.size() && species < 0; ++i) {
            if (weights[i] <= 0.0f) continue;
            if (pick < weights[i]) species = static_cast<int>(i);
            pick -= weights[i];
        }
        if (species < 0) species = static_cast<int>(db.size()) - 1;
        const CreatureDef& def = db.species()[static_cast<std::size_t>(species)];
        // The family itself, or one of this world's own animals based on it (rolls of their
        // own, so the rest of the group is rolled as it always was).
        const std::uint32_t worldHash = engine::hashCombine(engine::hashCombine(cellHash, 0x3A17u), static_cast<std::uint32_t>(attempt));
        const int animal = worldAnimalAt(world, db, species, p, worldHash);
        const WorldAnimal* own = animal >= 0 ? &world.animals[static_cast<std::size_t>(animal)] : nullptr;
        const CreatureShape shape = own ? creatureShape(meshGenome(own->genome)) : creatureShape(def);
        const bool farWilds = rules.chaosShare > 0.0f && def.animal != AnimalKind::None && def.settlements != SettlementRule::Near &&
                              engine::length(p - world.spawn) >= rules.chaosFrom;

        SpawnGroup group;
        group.id = creatureGroupId(cellX, cellZ, attempt);
        group.species = species;
        group.animal = animal;
        group.home = p;
        group.roam = def.roam;
        const int size = def.groupMin + std::min(static_cast<int>(sizeRoll * static_cast<float>(def.groupMax - def.groupMin + 1)),
                                                 def.groupMax - def.groupMin);
        const float spacing = std::max(1.0f, 3.2f * shape.radius) * (def.group == GroupKind::Alone ? 2.0f : 1.0f);
        // Every member's genes: the strain of the region around the group's home, and the
        // element the land gives the family there.
        WildSpot wild;
        wild.regionX = strainRegionOf(p.x), wild.regionZ = strainRegionOf(p.y);
        wild.element = habitatElement(db, seed, species, wild.regionX, wild.regionZ, sample);
        wild.fierce = rules.fierceAt(fromSpawn);  // (the farther from the spawn, the fiercer)
        const bool keepAway = def.settlements == SettlementRule::Away;

        for (int m = 0; m < size; ++m) {
            const std::uint64_t id = creatureId(cellX, cellZ, attempt, m);
            Dice md{engine::hashCombine(engine::hashCombine(cellHash, static_cast<std::uint32_t>(attempt) + 101u),
                                        static_cast<std::uint32_t>(m))};
            // A sunflower spread around the point, a few tries if the spot is bad.
            const float baseAngle = static_cast<float>(m) * 2.39996f + md.range(-0.3f, 0.3f);
            const float dist = m == 0 ? 0.0f : spacing * std::sqrt(static_cast<float>(m) + 0.3f) * md.range(0.8f, 1.2f);
            std::optional<Vec2> spot;
            for (int k = 0; k < 4 && !spot; ++k) {
                const float a = baseAngle + 1.3f * static_cast<float>(k);
                const float d = dist + 2.0f * static_cast<float>(k);
                const Vec2 q = p + Vec2{std::cos(a), std::sin(a)} * d;
                if (!standable(seed, q)) continue;
                if (keepAway && sampleHabitat(seed, q.x, q.y).nearestGap() < def.settlementDistance * 0.6f) continue;
                spot = q;
            }
            // Two rolls that once picked a look and a size: the yaw keeps its place in the
            // stream, so every creature stands and faces as it did before genomes.
            md.next();
            md.next();
            const float yawJitter = md.range(-0.6f, 0.6f);
            if (!spot) continue;
            SpawnMember member;
            member.id = id;
            member.position = *spot;
            member.yaw = groupYaw + yawJitter;
            member.genome = own ? wildIndividual(db, own->genome, own->key, seed, id, wild) : wildGenome(db, species, seed, id, wild);
            // The far wilds: now and then something nobody has a name for.
            if (farWilds) {
                const std::uint32_t odd = engine::hashCombine(worldHash, 0xC4A05u + static_cast<std::uint32_t>(m));
                if (engine::unitFloat(odd) < rules.chaosShare) member.genome = chaosGenome(db, species, engine::hash32(odd));
            }
            group.members.push_back(member);
        }
        if (!group.members.empty()) groups.push_back(std::move(group));
    }
    return groups;
}

std::optional<SpawnGroup> nearestSpawnGroup(std::uint32_t seed, Vec2 from, const CreatureDb& db, int species,
                                            float maxDistance, int animal) {
    const int cx = spawnCellOf(from.x), cz = spawnCellOf(from.y);
    const int rings = static_cast<int>(std::ceil(maxDistance / kSpawnCell));
    std::optional<SpawnGroup> best;
    float bestDistance = maxDistance;
    // A family of the far country (and a world animal that lives no nearer): cells wholly
    // nearer the world's spawn than that hold none.
    const WorldAnimals& world = worldAnimals(seed, db);
    float least = species >= 0 && species < static_cast<int>(db.size()) ? db.species()[static_cast<std::size_t>(species)].rangeFrom : 0.0f;
    if (animal >= 0 && animal < static_cast<int>(world.animals.size())) least = std::max(least, world.animals[static_cast<std::size_t>(animal)].from);
    const Vec2 spawn = world.spawn;
    for (int ring = 0; ring <= rings; ++ring) {
        // Anything found in an earlier ring is closer than all of this ring's cells.
        if (best && static_cast<float>(ring - 1) * kSpawnCell > bestDistance) break;
        for (int j = -ring; j <= ring; ++j) {
            for (int i = -ring; i <= ring; ++i) {
                if (std::max(std::abs(i), std::abs(j)) != ring) continue;
                if (least > 0.0f) {
                    const Vec2 center{(static_cast<float>(cx + i) + 0.5f) * kSpawnCell, (static_cast<float>(cz + j) + 0.5f) * kSpawnCell};
                    if (engine::length(center - spawn) + 0.75f * kSpawnCell < least) continue;
                }
                for (SpawnGroup& g : spawnGroupsInCell(seed, cx + i, cz + j, db)) {
                    if (species >= 0 && g.species != species) continue;
                    if (animal == kAnyWorldAnimal ? g.animal < 0 : g.animal != animal) continue;
                    const float d = engine::length(g.home - from);
                    if (d < bestDistance) {
                        bestDistance = d;
                        best = std::move(g);
                    }
                }
            }
        }
    }
    return best;
}

}  // namespace rpg
