#pragma once

#include <algorithm>
#include <cstdint>
#include <optional>
#include <vector>

#include "engine/math/vec.h"
#include "game/creatures/creature_db.h"
#include "game/world/props.h"
#include "game/world/terrain.h"

namespace rpg {

// --- where creatures live -----------------------------------------------------------------
//
// Groups come from spawn cells (kSpawnCell): what spawns in a cell, where, how many and how
// each member looks is a pure function of (world seed, cell), like props and settlements.
// A cell makes a few attempts; each lands on a point, and a species whose habitat fits the
// point (ground kind, forest, meadow, cold, height, distance to settlements) is picked by
// weight. Members stand around the point on dry, walkable ground, out of buildings.

inline constexpr float kSpawnCell = 96.0f;
inline constexpr int kSpawnAttempts = 5;  // per cell; at most this many groups
inline constexpr float kWaterSearch = 30.0f;  // how far sampleHabitat looks for water

// How an individual looks: a color variant, which features it has, and its size.
struct CreatureAppearance {
    int look = 0;
    std::uint32_t features = 0;  // bit i: def.features[i] (rollFeatures)
    float scale = 1.0f;
};

struct SpawnMember {
    std::uint64_t id = 0;  // stable: kill records use it
    engine::Vec2 position;
    float yaw = 0.0f;
    CreatureAppearance appearance;
};

struct SpawnGroup {
    std::uint64_t id = 0;
    int species = 0;       // index into the CreatureDb
    engine::Vec2 home;     // where the group wanders around
    float roam = 18.0f;
    std::vector<SpawnMember> members;  // the first leads herds, flocks and packs
};

// Creature ids pack the cell, the attempt and the member: bits 63-40 cell x, 39-16 cell z
// (24-bit two's complement each), 15-8 the attempt, 7-0 the member + 1. A group's id has
// 0x80 in the low byte. Never 0.
std::uint64_t creatureId(int cellX, int cellZ, int attempt, int member);
std::uint64_t creatureGroupId(int cellX, int cellZ, int attempt);
int spawnCellOf(float coordinate);  // the cell index along one axis

// What a point offers: the habitat rules read this.
struct HabitatSample {
    float height = 0.0f;  // rendered ground
    float up = 1.0f;      // ground normal's y
    Ground ground = Ground::Grass;
    NatureFields fields;
    float gap[3] = {1e9f, 1e9f, 1e9f};  // meters outside the nearest hut, village and town (< 0 inside)
    float water = 1e9f;                 // meters to open water, looking out to kWaterSearch
    float nearestGap() const { return std::min({gap[0], gap[1], gap[2]}); }
};
HabitatSample sampleHabitat(std::uint32_t seed, float x, float z);
bool habitatFits(const CreatureDef& def, const HabitatSample& sample);

// Every group of a cell, as a pure function of (seed, cell, data).
std::vector<SpawnGroup> spawnGroupsInCell(std::uint32_t seed, int cellX, int cellZ, const CreatureDb& db);

// The nearest group of a species, searching cells outward to maxDistance (start options).
std::optional<SpawnGroup> nearestSpawnGroup(std::uint32_t seed, engine::Vec2 from, const CreatureDb& db, int species,
                                            float maxDistance);

}  // namespace rpg
