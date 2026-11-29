#include "game/world/props.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

#include "engine/math/hash.h"
#include "engine/math/noise.h"
#include "engine/math/scalar.h"
#include "game/world/settlements.h"

namespace rpg {
namespace {

using engine::Vec2;
using engine::Vec3;

constexpr float kNoTop = std::numeric_limits<float>::infinity();

// Collision sizes in model units (the instance's scale multiplies them). They match the
// models in prop_models.cpp: trunk radius at the base, rock radius a little inside the
// lumpy surface so the player can touch it. Radius 0: no collider.
struct ColliderSize {
    float radius = 0.0f;
    float height = 0.0f;  // top above the base
    float halfX = 0.0f;   // > 0: a box of halfX x halfZ instead of a circle
    float halfZ = 0.0f;
};

constexpr std::array<PropInfo, kPropKindCount> kPropInfo = {{
    // name, variants, detail, item, shadow, settlement
    {"round_tree", 4, false, "", true, false},
    {"pine_tree", 2, false, "", true, false},
    {"bush", 2, false, "", true, false},
    {"boulder", 3, false, "", true, false},
    {"rock", 3, false, "", true, false},
    {"stump", 1, false, "", false, false},
    {"log", 1, false, "", false, false},
    {"grass_tuft", 3, true, "", false, false},
    {"flower", 6, true, "flower", false, false},
    {"mushroom", 2, true, "mushroom", false, false},
    {"stick", 2, true, "stick", false, false},
    {"stone", 2, true, "stone", false, false},
    {"reeds", 2, true, "", false, false},
    {"barrel", 2, false, "", true, true},
    {"crate", 3, false, "", true, true},
    {"well", 4, false, "", true, true},
    {"fountain", 1, false, "", false, true},
    {"lamp_post", 1, false, "", false, true},
    {"bench", 1, false, "", true, true},
    {"signpost", 1, false, "", false, true},
    {"fence", 2, false, "", false, true},
    {"market_stall", 4, false, "", true, true},
    {"crop_row", 4, true, "", false, true},
    {"woodpile", 1, false, "", true, true},
    {"haystack", 1, false, "", true, true},
    {"planter", 2, false, "", false, true},
    {"ore_deposit", kOreTiers, false, "", true, false},
    {"workbench", 1, false, "", true, true},
    {"campfire", 1, false, "", false, true},
    {"furnace", 1, false, "", true, true},
    {"anvil", 1, false, "", true, true},
}};

constexpr std::array<ColliderSize, kPropKindCount> kColliders = {{
    {0.30f, kNoTop, 0.0f, 0.0f},  // round tree trunk
    {0.4f, kNoTop, 0.0f, 0.0f},   // pine trunk, plus the densest needles around it
    {},                           // bushes are soft: walk through
    {0.85f, 1.2f, 0.0f, 0.0f},    // boulder
    {0.34f, 0.45f, 0.0f, 0.0f},   // rock
    {0.36f, 0.45f, 0.0f, 0.0f},   // stump
    {0.30f, 0.55f, 0.0f, 0.0f},   // log: a box, see propCollider
    {}, {}, {}, {}, {}, {},
    {0.33f, 0.9f, 0.0f, 0.0f},    // barrel
    {0.0f, 0.9f, 0.44f, 0.44f},   // crate
    {0.95f, 2.6f, 0.0f, 0.0f},    // well
    {1.65f, 1.5f, 0.0f, 0.0f},    // fountain
    {0.14f, kNoTop, 0.0f, 0.0f},  // lamp post
    {0.0f, 0.85f, 0.8f, 0.26f},   // bench
    {0.12f, kNoTop, 0.0f, 0.0f},  // signpost
    {0.0f, 1.0f, 1.0f, 0.07f},    // fence section
    {0.0f, kNoTop, 1.25f, 0.55f}, // market stall
    {},                           // crops
    {0.0f, 0.9f, 0.85f, 0.4f},    // woodpile
    {0.95f, 1.8f, 0.0f, 0.0f},    // haystack
    {0.0f, 0.5f, 0.5f, 0.22f},    // planter
    {0.62f, 1.0f, 0.0f, 0.0f},    // ore deposit
    {0.0f, 0.95f, 0.74f, 0.36f},  // workbench
    {0.5f, 0.45f, 0.0f, 0.0f},    // campfire: its stone ring (low: hop over it)
    {0.0f, kNoTop, 0.66f, 0.6f},  // furnace
    {0.0f, 0.9f, 0.5f, 0.3f},     // anvil on its stump
}};

// Placement passes. A prop's slot is layer * 4096 + index (see makePropId).
enum Layer : std::uint32_t {
    kTreeLayer,  // trees, or a stump or log in their place
    kBushLayer,
    kRockLayer,
    kGrassLayer,
    kFlowerLayer,
    kMushroomLayer,  // children of trees
    kStickLayer,     // children of trees
    kStoneLayer,     // children of rocks, then loose stones
    kReedLayer,
    kSettlementLayer,  // wells, fences, stalls... from the settlement layouts
    kOreLayer,         // ore deposits (it never shifts the passes above)
    kStationLayer,     // the settlements' crafting stations (Settlement::stations), last of all
};
constexpr std::uint32_t kLayerSlots = 4096;

// Noise channels, distinct from the terrain's.
enum Channel : std::uint32_t { kForest = 101, kClearing, kMeadow, kCold, kBlossom, kShore };

// A short local stream of random numbers for one cell or one parent prop. Seeded by a
// stateless hash, so it's a pure function of its inputs.
struct Dice {
    std::uint32_t state;
    float next() {
        state = engine::hash32(state + 0x9e3779b9U);
        return engine::unitFloat(state);
    }
    float range(float lo, float hi) { return lo + (hi - lo) * next(); }
    int pick(int count) { return std::min(static_cast<int>(next() * static_cast<float>(count)), count - 1); }
};

float smoothstep(float edge0, float edge1, float x) {
    const float t = engine::clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

float slopeTangent(Vec3 normal) {
    const float y = std::max(normal.y, 0.2f);
    return std::sqrt(std::max(0.0f, 1.0f - y * y)) / y;
}

// Low-frequency fields (forest density, meadows...) sampled every 8 m over the chunk and
// interpolated. Their features are 40 m and up, so that's plenty, and much cheaper than
// evaluating the noise for every candidate.
class Fields {
public:
    static constexpr int kSteps = 8;
    static constexpr int kPoints = kSteps + 1;
    static constexpr float kSpacing = kChunkSize / kSteps;

    Fields(std::uint32_t seed, float x0, float z0) : x0_(x0), z0_(z0) {
        for (int j = 0; j < kPoints; ++j) {
            for (int i = 0; i < kPoints; ++i) {
                const float x = x0 + static_cast<float>(i) * kSpacing;
                const float z = z0 + static_cast<float>(j) * kSpacing;
                const std::size_t k = static_cast<std::size_t>(j * kPoints + i);
                const NatureFields f = natureFieldsAt(seed, x, z);
                forest_[k] = f.forest;
                meadow_[k] = f.meadow;
                cold_[k] = f.cold;
                blossom_[k] = f.blossom;
                shore_[k] = f.shore;
            }
        }
    }

    float forest(float x, float z) const { return at(forest_, x, z); }  // 0 open land .. 1 dense forest
    float meadow(float x, float z) const { return at(meadow_, x, z); }  // flower patches where high
    float cold(float x, float z) const { return at(cold_, x, z); }      // pines where high (with altitude)
    float blossom(float x, float z) const { return at(blossom_, x, z); }  // blossom groves where high
    float shore(float x, float z) const { return at(shore_, x, z); }    // reed beds where high

private:
    using Grid = std::array<float, static_cast<std::size_t>(kPoints * kPoints)>;

    float at(const Grid& grid, float x, float z) const {
        const float fx = engine::clamp((x - x0_) / kSpacing, 0.0f, static_cast<float>(kSteps) - 0.001f);
        const float fz = engine::clamp((z - z0_) / kSpacing, 0.0f, static_cast<float>(kSteps) - 0.001f);
        const int i = static_cast<int>(fx), j = static_cast<int>(fz);
        const float tx = fx - static_cast<float>(i), tz = fz - static_cast<float>(j);
        const auto g = [&](int a, int b) { return grid[static_cast<std::size_t>(b * kPoints + a)]; };
        return engine::lerp(engine::lerp(g(i, j), g(i + 1, j), tx), engine::lerp(g(i, j + 1), g(i + 1, j + 1), tx), tz);
    }

    float x0_, z0_;
    Grid forest_{}, meadow_{}, cold_{}, blossom_{}, shore_{};
};

bool fertile(Ground ground) {
    return ground == Ground::Grass || ground == Ground::Dirt;
}

Vec3 tiltToward(Vec3 normal, float amount) {
    return engine::normalize(engine::lerp(Vec3{0.0f, 1.0f, 0.0f}, normal, amount));
}

class Placer {
public:
    explicit Placer(const ChunkGround& ground)
        : ground_(ground),
          seed_(ground.seed()),
          coord_(ground.coord()),
          x0_(ground.originX()),
          z0_(ground.originZ()),
          fields_(ground.seed(), x0_, z0_),
          mask_(ground.seed(), ground.coord()) {
        trees_.fill(Vec3{0.0f, kNoTree, 0.0f});
    }

    std::vector<PropInstance> run() {
        if (ground_.maxHeight() < kSeaLevel - kMaxWaterDepth) return {};  // open sea
        out_.reserve(1024);
        placeTrees();
        placeBushes();
        placeRocks();
        placeGrass();
        placeFlowers();
        placeReeds();
        placeSettlementProps();
        placeOres();
        placeStations();
        return std::move(out_);
    }

private:
    static constexpr float kNoTree = -1e9f;
    static constexpr float kMaxWaterDepth = 0.3f;
    static constexpr int kTreeCells = 16;  // 4 m cells

    // Dice for cell (ci, cj) of a pass with `cellsPerChunk` cells per side. Hashing global
    // cell coordinates keeps neighboring chunks independent.
    Dice cellDice(Layer layer, int ci, int cj, int cellsPerChunk) const {
        const int gx = coord_.x * cellsPerChunk + ci;
        const int gz = coord_.z * cellsPerChunk + cj;
        return {engine::hash2(gx, gz, engine::hashCombine(seed_, 0x5000u + layer))};
    }

    Vec2 cellPoint(Dice& dice, int ci, int cj, float cellSize, float margin) const {
        return {x0_ + (static_cast<float>(ci) + dice.range(margin, 1.0f - margin)) * cellSize,
                z0_ + (static_cast<float>(cj) + dice.range(margin, 1.0f - margin)) * cellSize};
    }

    bool inside(Vec2 p) const {
        return p.x >= x0_ && p.x < x0_ + kChunkSize && p.y >= z0_ && p.y < z0_ + kChunkSize;
    }

    // Settlements keep big props (trees, rocks, bushes, wood) off their buildings, paths
    // and plazas, out of towns, and thin them out in villages. The thinning roll hashes the
    // position, so it doesn't shift the cell's dice.
    bool blockedBig(Vec2 p) const {
        if (mask_.empty()) return false;
        switch (mask_.at(p.x, p.y)) {
            case SettlementGround::Wild: return false;
            case SettlementGround::Grounds: {
                const SettlementKind kind = mask_.kindAt(p.x, p.y);
                if (kind == SettlementKind::Town) return true;
                if (kind == SettlementKind::Hut) return false;
                const std::uint32_t h = engine::hash2(static_cast<int>(std::floor(p.x * 4.0f)),
                                                      static_cast<int>(std::floor(p.y * 4.0f)),
                                                      engine::hashCombine(seed_, 0x7417u));
                return engine::unitFloat(h) > 0.35f;  // villages keep about a third
            }
            case SettlementGround::Clear:
            case SettlementGround::Paved: return true;
        }
        return false;
    }
    // Nothing at all grows on paths, plazas, beds and under buildings.
    bool blockedSmall(Vec2 p) const {
        return !mask_.empty() && mask_.at(p.x, p.y) == SettlementGround::Paved;
    }

    void add(PropKind kind, int variant, Layer layer, std::uint32_t index, Vec3 position, Vec3 up, float yaw,
             float scale) {
        PropInstance p;
        p.id = makePropId(coord_, layer * kLayerSlots + index);
        p.kind = kind;
        p.variant = static_cast<std::uint8_t>(variant);
        p.position = position;
        p.up = up;
        p.yaw = yaw;
        p.scale = scale;
        out_.push_back(p);
    }

    // Distance to the nearest tree trunk in this chunk, looking at nearby tree cells.
    float nearestTree(Vec2 p) const {
        const int ci = static_cast<int>((p.x - x0_) / 4.0f), cj = static_cast<int>((p.y - z0_) / 4.0f);
        float best = 1e9f;
        for (int j = std::max(cj - 1, 0); j <= std::min(cj + 1, kTreeCells - 1); ++j) {
            for (int i = std::max(ci - 1, 0); i <= std::min(ci + 1, kTreeCells - 1); ++i) {
                const Vec3 t = trees_[static_cast<std::size_t>(j * kTreeCells + i)];
                if (t.y == kNoTree) continue;
                best = std::min(best, std::hypot(t.x - p.x, t.z - p.y));
            }
        }
        return best;
    }

    // Small things scattered around a parent prop (sticks under trees, stones by rocks).
    // Children that would land outside the chunk are dropped, so every prop belongs to
    // exactly one chunk.
    template <typename Accept>
    void scatterAround(Vec3 center, Dice& dice, float minDist, float maxDist, Accept accept) {
        const float angle = dice.range(0.0f, engine::kTwoPi);
        const float dist = dice.range(minDist, maxDist);
        const Vec2 p{center.x + std::cos(angle) * dist, center.z + std::sin(angle) * dist};
        if (!inside(p)) return;
        const ChunkGround::Sample s = ground_.sample(p.x, p.y);
        if (s.height < kSeaLevel + 0.2f || s.normal.y < 0.7f) return;
        accept(p, s);
    }

    void placeTrees() {
        for (int cj = 0; cj < kTreeCells; ++cj) {
            for (int ci = 0; ci < kTreeCells; ++ci) {
                Dice dice = cellDice(kTreeLayer, ci, cj, kTreeCells);
                const Vec2 p = cellPoint(dice, ci, cj, 4.0f, 0.12f);
                const ChunkGround::Sample s = ground_.sample(p.x, p.y);
                if (!fertile(s.ground) || s.height < kSeaLevel + 1.3f || s.normal.y < 0.82f) continue;
                if (blockedBig(p)) continue;

                const float forest = fields_.forest(p.x, p.y);
                const float treeChance = forest * 0.55f + 0.015f;
                const float roll = dice.next();
                const float yaw = dice.range(0.0f, engine::kTwoPi);
                const auto index = static_cast<std::uint32_t>(cj * kTreeCells + ci);

                if (roll < treeChance) {
                    const float scale = dice.range(0.9f, 1.4f);
                    // Cold = high up, or in a cold patch: pines. Warm lowlands: round trees.
                    const float cold = s.height + (fields_.cold(p.x, p.y) - 0.5f) * 40.0f;
                    const bool pine = dice.next() < smoothstep(9.0f, 20.0f, cold);
                    // Sink the trunk so its downhill side doesn't float.
                    const float sink = 0.1f + 0.35f * scale * slopeTangent(s.normal);
                    const Vec3 base{p.x, s.height - sink, p.y};
                    if (pine) {
                        add(PropKind::PineTree, dice.pick(2), kTreeLayer, index, base, {0, 1, 0}, yaw, scale);
                    } else {
                        const float shape = dice.next();  // round 45%, slim birch 25%, wide 30%
                        int variant = shape < 0.45f ? 0 : (shape < 0.7f ? 1 : 2);
                        if (dice.next() < smoothstep(0.66f, 0.74f, fields_.blossom(p.x, p.y)) * 0.8f) variant = 3;
                        add(PropKind::RoundTree, variant, kTreeLayer, index, base, {0, 1, 0}, yaw, scale);
                    }
                    trees_[index] = base;
                    placeTreeLitter(base, scale, forest, index, Dice{engine::hashCombine(dice.state, 0x51U)});
                } else if (roll < treeChance + forest * 0.04f) {
                    // Old wood where a tree once stood.
                    const float scale = dice.range(0.85f, 1.2f);
                    if (dice.next() < 0.6f) {
                        const Vec3 base{p.x, s.height - 0.08f - 0.3f * slopeTangent(s.normal), p.y};
                        add(PropKind::Stump, 0, kTreeLayer, index, base, tiltToward(s.normal, 0.4f), yaw, scale);
                    } else {
                        const Vec3 base{p.x, s.height - 0.06f, p.y};
                        add(PropKind::Log, 0, kTreeLayer, index, base, s.normal, yaw, scale);
                    }
                }
            }
        }
    }

    // Sticks and mushrooms under a tree.
    void placeTreeLitter(Vec3 tree, float scale, float forest, std::uint32_t treeIndex, Dice dice) {
        for (std::uint32_t k = 0; k < 2; ++k) {
            if (dice.next() < (k == 0 ? 0.3f : 0.12f)) {
                scatterAround(tree, dice, 0.9f * scale, 3.2f * scale, [&](Vec2 p, const ChunkGround::Sample& s) {
                    if (!fertile(s.ground) || blockedSmall(p)) return;
                    // One draw per statement: argument evaluation order is unspecified.
                    const float size = dice.range(0.8f, 1.2f);
                    const float spin = dice.range(0.0f, engine::kTwoPi);
                    const int variant = dice.pick(2);
                    add(PropKind::Stick, variant, kStickLayer, treeIndex * 2 + k, {p.x, s.height, p.y}, s.normal, spin,
                        size);
                });
            }
        }
        for (std::uint32_t k = 0; k < 2; ++k) {
            if (dice.next() < 0.1f + 0.22f * forest) {
                scatterAround(tree, dice, 0.6f * scale, 2.0f * scale, [&](Vec2 p, const ChunkGround::Sample& s) {
                    if (!fertile(s.ground) || blockedSmall(p)) return;
                    add(PropKind::Mushroom, dice.next() < 0.4f ? 0 : 1, kMushroomLayer, treeIndex * 2 + k,
                        {p.x, s.height - 0.01f, p.y}, tiltToward(s.normal, 0.5f), dice.range(0.0f, engine::kTwoPi),
                        dice.range(0.75f, 1.3f));
                });
            }
        }
    }

    void placeBushes() {
        for (int cj = 0; cj < kTreeCells; ++cj) {
            for (int ci = 0; ci < kTreeCells; ++ci) {
                Dice dice = cellDice(kBushLayer, ci, cj, kTreeCells);
                const Vec2 p = cellPoint(dice, ci, cj, 4.0f, 0.1f);
                const ChunkGround::Sample s = ground_.sample(p.x, p.y);
                if (!fertile(s.ground) || s.height < kSeaLevel + 0.8f || s.normal.y < 0.75f) continue;
                const float forest = fields_.forest(p.x, p.y);
                const float edge = 4.0f * forest * (1.0f - forest);  // most at forest edges
                if (dice.next() >= 0.015f + 0.16f * edge + 0.05f * forest) continue;
                if (nearestTree(p) < 1.6f || blockedBig(p)) continue;
                const float scale = dice.range(0.7f, 1.3f);
                const int variant = dice.next() < 0.25f ? 1 : 0;
                add(PropKind::Bush, variant, kBushLayer, static_cast<std::uint32_t>(cj * kTreeCells + ci),
                    {p.x, s.height - 0.12f, p.y}, tiltToward(s.normal, 0.5f), dice.range(0.0f, engine::kTwoPi), scale);
            }
        }
    }

    void placeRocks() {
        for (int cj = 0; cj < kTreeCells; ++cj) {
            for (int ci = 0; ci < kTreeCells; ++ci) {
                Dice dice = cellDice(kRockLayer, ci, cj, kTreeCells);
                const Vec2 p = cellPoint(dice, ci, cj, 4.0f, 0.1f);
                const ChunkGround::Sample s = ground_.sample(p.x, p.y);
                if (s.height < kSeaLevel - kMaxWaterDepth || s.normal.y < 0.5f) continue;

                float boulder = 0.0f, rock = 0.0f;
                switch (s.ground) {
                    case Ground::Rock: boulder = 0.06f, rock = 0.12f; break;
                    case Ground::Snow: boulder = 0.008f, rock = 0.015f; break;
                    case Ground::Dirt: boulder = 0.02f, rock = 0.05f; break;
                    case Ground::Grass: boulder = 0.006f, rock = 0.02f; break;
                    case Ground::Sand: boulder = 0.0f, rock = 0.015f; break;
                }
                const float mountain = s.ground == Ground::Snow ? 0.0f : smoothstep(16.0f, 40.0f, s.height);
                boulder += 0.04f * mountain;
                rock += 0.05f * mountain;

                const float roll = dice.next();
                if (roll >= boulder + rock || nearestTree(p) < 1.8f || blockedBig(p)) {
                    placeLooseStone(dice, p, s, cj * kTreeCells + ci);
                    continue;
                }
                const auto index = static_cast<std::uint32_t>(cj * kTreeCells + ci);
                const bool big = roll < boulder;
                const float scale = big ? dice.range(0.6f, 1.5f) : dice.range(0.6f, 1.3f);
                const float yaw = dice.range(0.0f, engine::kTwoPi);
                const Vec3 base{p.x, s.height - (big ? 0.25f : 0.08f) * scale - 0.3f * scale * slopeTangent(s.normal),
                                p.y};
                add(big ? PropKind::Boulder : PropKind::Rock, dice.pick(3), kRockLayer, index, base,
                    tiltToward(s.normal, 0.6f), yaw, scale);

                // Pebbles that broke off.
                const int stones = big ? 1 + dice.pick(3) : dice.pick(2);
                for (int k = 0; k < stones; ++k) {
                    scatterAround(base, dice, (big ? 1.0f : 0.5f) * scale + 0.2f, (big ? 2.0f : 1.0f) * scale + 0.4f,
                                  [&](Vec2 q, const ChunkGround::Sample& t) {
                                      if (blockedSmall(q)) return;
                                      const float size = dice.range(0.7f, 1.3f);
                                      const float spin = dice.range(0.0f, engine::kTwoPi);
                                      const int variant = dice.pick(2);
                                      add(PropKind::Stone, variant, kStoneLayer,
                                          index * 4 + static_cast<std::uint32_t>(k), {q.x, t.height - 0.02f, q.y},
                                          t.normal, spin, size);
                                  });
                }
            }
        }
    }

    // A loose stone on bare ground, in a rock cell that has no rock.
    void placeLooseStone(Dice& dice, Vec2 p, const ChunkGround::Sample& s, int cell) {
        float chance = 0.0f;
        switch (s.ground) {
            case Ground::Rock: chance = 0.08f; break;
            case Ground::Dirt: chance = 0.07f; break;
            case Ground::Sand: chance = 0.03f; break;
            case Ground::Grass: chance = 0.012f; break;
            case Ground::Snow: chance = 0.0f; break;
        }
        if (s.height < kSeaLevel + 0.1f || dice.next() >= chance || blockedSmall(p)) return;
        const float size = dice.range(0.7f, 1.3f);
        const float spin = dice.range(0.0f, engine::kTwoPi);
        const int variant = dice.pick(2);
        add(PropKind::Stone, variant, kStoneLayer, 1024 + static_cast<std::uint32_t>(cell),
            {p.x, s.height - 0.02f, p.y}, s.normal, spin, size);
    }

    void placeGrass() {
        constexpr int kCells = 40;  // 1.6 m
        constexpr float kCell = kChunkSize / kCells;
        constexpr float kGrassChance = 0.62f;
        for (int cj = 0; cj < kCells; ++cj) {
            for (int ci = 0; ci < kCells; ++ci) {
                Dice dice = cellDice(kGrassLayer, ci, cj, kCells);
                const Vec2 p = cellPoint(dice, ci, cj, kCell, 0.0f);
                const float roll = dice.next();
                const float lush = fields_.meadow(p.x, p.y);
                const float density = (0.55f + 0.9f * lush) * (1.0f - 0.45f * fields_.forest(p.x, p.y));
                if (roll >= kGrassChance * density) continue;  // fails even on grass: skip the ground lookup
                const ChunkGround::Sample s = ground_.sample(p.x, p.y);
                const float chance = s.ground == Ground::Grass ? kGrassChance : (s.ground == Ground::Dirt ? 0.14f : 0.0f);
                if (roll >= chance * density || s.height < kSeaLevel + 0.4f || s.normal.y < 0.72f) continue;
                if (blockedSmall(p)) continue;
                add(PropKind::GrassTuft, dice.pick(3), kGrassLayer, static_cast<std::uint32_t>(cj * kCells + ci),
                    {p.x, s.height - 0.03f, p.y}, s.normal, dice.range(0.0f, engine::kTwoPi),
                    dice.range(0.75f, 1.15f) + 0.25f * lush);
            }
        }
    }

    void placeFlowers() {
        constexpr int kCells = 40;  // 1.6 m, up to two flowers each
        constexpr float kCell = kChunkSize / kCells;
        constexpr float kPatch = 9.0f;  // flowers in one patch mostly share a color
        const int colors = propInfo(PropKind::Flower).variants;
        for (int cj = 0; cj < kCells; ++cj) {
            for (int ci = 0; ci < kCells; ++ci) {
                Dice dice = cellDice(kFlowerLayer, ci, cj, kCells);
                for (std::uint32_t k = 0; k < 2; ++k) {
                    const Vec2 p = cellPoint(dice, ci, cj, kCell, 0.0f);
                    const float roll = dice.next();
                    const float meadow = smoothstep(0.55f, 0.7f, fields_.meadow(p.x, p.y));
                    const float chance = meadow * 0.6f * (1.0f - fields_.forest(p.x, p.y)) + 0.006f;
                    if (roll >= chance) continue;
                    const ChunkGround::Sample s = ground_.sample(p.x, p.y);
                    if (s.ground != Ground::Grass || s.height < kSeaLevel + 0.6f || s.normal.y < 0.8f) continue;
                    if (blockedSmall(p)) continue;
                    const std::uint32_t patch = engine::hash2(static_cast<int>(std::floor(p.x / kPatch)),
                                                              static_cast<int>(std::floor(p.y / kPatch)),
                                                              engine::hashCombine(seed_, kMeadow));
                    int color = static_cast<int>(patch % static_cast<std::uint32_t>(colors));
                    if (dice.next() < 0.2f) color = dice.pick(colors);
                    add(PropKind::Flower, color, kFlowerLayer, static_cast<std::uint32_t>(cj * kCells + ci) * 2 + k,
                        {p.x, s.height - 0.02f, p.y}, tiltToward(s.normal, 0.5f), dice.range(0.0f, engine::kTwoPi),
                        dice.range(0.8f, 1.2f));
                }
            }
        }
    }

    void placeReeds() {
        if (ground_.minHeight() > 1.0f) return;  // no shore here
        constexpr int kCells = 32;  // 2 m
        constexpr float kCell = kChunkSize / kCells;
        for (int cj = 0; cj < kCells; ++cj) {
            for (int ci = 0; ci < kCells; ++ci) {
                Dice dice = cellDice(kReedLayer, ci, cj, kCells);
                const Vec2 p = cellPoint(dice, ci, cj, kCell, 0.0f);
                const ChunkGround::Sample s = ground_.sample(p.x, p.y);
                if (s.height < kSeaLevel - kMaxWaterDepth || s.height > kSeaLevel + 0.3f || s.normal.y < 0.85f) continue;
                if (dice.next() >= 0.55f * smoothstep(0.42f, 0.58f, fields_.shore(p.x, p.y))) continue;
                if (blockedSmall(p)) continue;
                const float size = dice.range(0.8f, 1.2f);
                const float spin = dice.range(0.0f, engine::kTwoPi);
                const int variant = dice.pick(2);
                add(PropKind::Reeds, variant, kReedLayer, static_cast<std::uint32_t>(cj * kCells + ci),
                    {p.x, s.height - 0.05f, p.y}, {0, 1, 0}, spin, size);
            }
        }
    }

    // The props of every settlement touching the chunk, in layout order, for those whose
    // position lies in this chunk. Structures stand upright; long ones (fences, walls) sink
    // to the lower of their ends so they never float on a slope.
    void placeSettlementProps() {
        std::uint32_t index = 0;
        for (const SettlementPtr& settlement : mask_.settlements()) {
            for (const SettlementProp& sp : settlement->props) {
                if (!inside(sp.position)) continue;
                const ChunkGround::Sample s = ground_.sample(sp.position.x, sp.position.y);
                float base = s.height;
                Vec3 up{0.0f, 1.0f, 0.0f};
                float sink = 0.04f;
                if (sp.kind == PropKind::Fence || sp.kind == PropKind::Woodpile || sp.kind == PropKind::Bench ||
                    sp.kind == PropKind::MarketStall) {
                    const float half = sp.scale;
                    const Vec2 along{std::cos(sp.yaw) * half, -std::sin(sp.yaw) * half};
                    base = std::min({base, heightAt(sp.position + along), heightAt(sp.position - along)});
                    sink = 0.06f;
                } else if (sp.kind == PropKind::CropRow) {
                    up = tiltToward(s.normal, 0.5f);
                    sink = 0.03f;
                } else if (sp.kind == PropKind::RoundTree || sp.kind == PropKind::Stump) {
                    sink = 0.12f;
                }
                add(sp.kind, sp.variant, kSettlementLayer, index++, {sp.position.x, base - sink, sp.position.y}, up,
                    sp.yaw, sp.scale);
                if (index >= kLayerSlots) return;
            }
        }
    }

    // Ore deposits: sparse, on rocky and mountain ground, out of settlements and clear of
    // trees, rocks and the rest. The tier depends on the height, the cold and how remote
    // the spot is (oreTierAt). Runs last and only reads what the other passes placed, so
    // it never changes them.
    void placeOres() {
        constexpr int kCells = 8;  // 8 m
        constexpr float kCell = kChunkSize / kCells;
        constexpr float kMaxChance = 0.07f;
        if (ground_.maxHeight() < kSeaLevel + 3.0f) return;
        float gap = -1.0f;  // meters outside the nearest settlement; found on the first candidate
        for (int cj = 0; cj < kCells; ++cj) {
            for (int ci = 0; ci < kCells; ++ci) {
                Dice dice = cellDice(kOreLayer, ci, cj, kCells);
                const Vec2 p = cellPoint(dice, ci, cj, kCell, 0.15f);
                const float roll = dice.next();
                if (roll >= kMaxChance) continue;  // most cells have none: skip the ground lookup
                const ChunkGround::Sample s = ground_.sample(p.x, p.y);
                if (s.height < kSeaLevel + 3.0f || s.normal.y < 0.6f) continue;
                const float mountain = smoothstep(14.0f, 36.0f, s.height);
                float chance = 0.0f;
                switch (s.ground) {
                    case Ground::Rock: chance = kMaxChance; break;
                    case Ground::Snow: chance = 0.045f; break;
                    case Ground::Dirt: chance = 0.012f + 0.02f * mountain; break;
                    case Ground::Grass: chance = 0.02f * mountain; break;
                    case Ground::Sand: chance = 0.0f; break;
                }
                if (roll >= chance) continue;
                if (!mask_.empty() && mask_.at(p.x, p.y) != SettlementGround::Wild) continue;
                if (crowded(p, 2.4f)) continue;
                if (gap < 0.0f) gap = settlementGap();
                const float coldness = fields_.cold(p.x, p.y);
                const int tier = oreTierAt(s.height - kSeaLevel, coldness, gap, dice.next());
                const float scale = dice.range(0.85f, 1.15f);
                const float yaw = dice.range(0.0f, engine::kTwoPi);
                const Vec3 base{p.x, s.height - 0.12f * scale - 0.3f * scale * slopeTangent(s.normal), p.y};
                add(PropKind::OreDeposit, tier - 1, kOreLayer, static_cast<std::uint32_t>(cj * kCells + ci), base,
                    tiltToward(s.normal, 0.5f), yaw, scale);
            }
        }
    }

    // The settlements' crafting stations standing in this chunk (the smithy corners of towns,
    // the workbenches and campfires of villages), upright on the lowest ground under them.
    // Their own layer, after every other pass, so no other prop's id or place changes.
    void placeStations() {
        std::uint32_t index = 0;
        for (const SettlementPtr& settlement : mask_.settlements()) {
            for (const SettlementProp& sp : settlement->stations) {
                if (!inside(sp.position)) continue;
                const float c = std::cos(sp.yaw), sn = std::sin(sp.yaw);
                float base = ground_.sample(sp.position.x, sp.position.y).height;
                for (const Vec2 l : {Vec2{-0.5f, -0.4f}, Vec2{0.5f, -0.4f}, Vec2{0.5f, 0.4f}, Vec2{-0.5f, 0.4f}}) {
                    base = std::min(base, heightAt(sp.position + Vec2{c * l.x + sn * l.y, -sn * l.x + c * l.y}));
                }
                add(sp.kind, sp.variant, kStationLayer, index++, {sp.position.x, base - 0.03f, sp.position.y}, {0, 1, 0},
                    sp.yaw, sp.scale);
            }
        }
    }

    // Whether a big prop (or an ore deposit) already stands within `distance` of p.
    bool crowded(Vec2 p, float distance) const {
        for (const PropInstance& prop : out_) {
            if (propInfo(prop.kind).detail) continue;
            const float dx = prop.position.x - p.x, dz = prop.position.z - p.y;
            if (dx * dx + dz * dz < distance * distance) return true;
        }
        return false;
    }

    // Meters outside the nearest settlement's settled area, from the chunk's center
    // (deposits care about remoteness at the scale of hundreds of meters).
    float settlementGap() const {
        const Vec2 center{x0_ + 0.5f * kChunkSize, z0_ + 0.5f * kChunkSize};
        float gap = 1e9f;
        for (const SettlementPtr& s : settlementsNear(seed_, center.x, center.y, 520.0f)) {
            gap = std::min(gap, engine::length(center - s->center) - s->radius);
        }
        return gap;
    }

    // The rendered ground height, also just outside the chunk.
    float heightAt(Vec2 p) const {
        return inside(p) ? ground_.sample(p.x, p.y).height : terrainSurfaceHeight(seed_, p.x, p.y);
    }

    const ChunkGround& ground_;
    std::uint32_t seed_;
    ChunkCoord coord_;
    float x0_, z0_;
    Fields fields_;
    SettlementMask mask_;
    std::array<Vec3, static_cast<std::size_t>(kTreeCells * kTreeCells)> trees_;  // y = kNoTree: none
    std::vector<PropInstance> out_;
};

}  // namespace

const PropInfo& propInfo(PropKind kind) {
    return kPropInfo[static_cast<std::size_t>(kind)];
}

engine::Mat4 propTransform(const PropInstance& prop) {
    // Same as translation(position) * tilt * rotationY(yaw) * scaling(scale), written out:
    // chunks build hundreds of these, and Mat4 products are slow in Debug builds.
    // The tilt turns +Y onto `up` about axis k = Y x up (Rodrigues' formula).
    const Vec3 up = engine::normalize(prop.up);
    const Vec3 axis = engine::cross({0.0f, 1.0f, 0.0f}, up);
    const float sinA = engine::length(axis);
    const float cosA = up.y;
    const Vec3 k = sinA > 1e-6f ? axis / sinA : Vec3{1.0f, 0.0f, 0.0f};
    const auto tilt = [&](Vec3 v) {
        return v * cosA + engine::cross(k, v) * sinA + k * (engine::dot(k, v) * (1.0f - cosA));
    };
    const float c = std::cos(prop.yaw), s = std::sin(prop.yaw);
    const Vec3 x = tilt({c, 0.0f, -s}) * prop.scale;  // rotationY's columns, tilted and scaled
    const Vec3 y = up * prop.scale;
    const Vec3 z = tilt({s, 0.0f, c}) * prop.scale;
    engine::Mat4 m;
    float* a = m.m;  // column-major
    a[0] = x.x, a[1] = x.y, a[2] = x.z;
    a[4] = y.x, a[5] = y.y, a[6] = y.z;
    a[8] = z.x, a[9] = z.y, a[10] = z.z;
    a[12] = prop.position.x, a[13] = prop.position.y, a[14] = prop.position.z;
    return m;
}

std::optional<Collider> propCollider(const PropInstance& prop) {
    const ColliderSize size = kColliders[static_cast<std::size_t>(prop.kind)];
    if (size.radius <= 0.0f && size.halfX <= 0.0f) return std::nullopt;
    const Vec2 center{prop.position.x, prop.position.z};
    Collider c = prop.kind == PropKind::Log ? Collider::box(center, Vec2{kLogLength * 0.5f, size.radius} * prop.scale, prop.yaw)
                 : size.halfX > 0.0f        ? Collider::box(center, Vec2{size.halfX, size.halfZ} * prop.scale, prop.yaw)
                                            : Collider::circle(center, size.radius * prop.scale);
    c.bottom = prop.position.y - 1.0f;
    c.top = prop.position.y + size.height * prop.scale;
    c.propId = prop.id;
    return c;
}

std::uint64_t makePropId(ChunkCoord chunk, std::uint32_t slot) {
    const auto x = static_cast<std::uint64_t>(static_cast<std::uint32_t>(chunk.x) & 0xffffffU);
    const auto z = static_cast<std::uint64_t>(static_cast<std::uint32_t>(chunk.z) & 0xffffffU);
    return (x << 40) | (z << 16) | static_cast<std::uint64_t>((slot + 1) & 0xffffU);
}

ChunkCoord propIdChunk(std::uint64_t id) {
    // Sign-extend the 24-bit fields.
    const auto field = [](std::uint64_t bits) {
        const auto v = static_cast<std::int32_t>(static_cast<std::uint32_t>(bits << 8));
        return v >> 8;
    };
    return {field((id >> 40) & 0xffffffU), field((id >> 16) & 0xffffffU)};
}

std::vector<PropInstance> placeProps(const ChunkGround& ground) {
    return Placer(ground).run();
}

std::vector<PropInstance> placeProps(std::uint32_t seed, ChunkCoord coord) {
    return placeProps(ChunkGround(seed, coord));
}

int oreTierAt(float height, float cold, float settlementGap, float roll) {
    // What the spot allows, and how often each allowed tier comes up there.
    std::array<float, kOreTiers> weight{};
    weight[0] = 1.0f - 0.3f * smoothstep(20.0f, 50.0f, height);
    if (height > 14.0f || (height > 8.0f && cold > 0.55f)) weight[1] = settlementGap > 60.0f ? 0.55f : 0.0f;
    if (height > 24.0f && settlementGap > 200.0f) weight[2] = 0.32f;
    if (height > 34.0f && settlementGap > 320.0f) weight[3] = 0.2f;
    if (height > 46.0f && cold > 0.5f && settlementGap > 420.0f) weight[4] = 0.14f;
    float total = 0.0f;
    for (const float w : weight) total += w;
    float pick = engine::clamp(roll, 0.0f, 0.9999f) * total;
    for (int tier = 0; tier < kOreTiers; ++tier) {
        if (pick < weight[static_cast<std::size_t>(tier)]) return tier + 1;
        pick -= weight[static_cast<std::size_t>(tier)];
    }
    return 1;
}

float forestRegion(std::uint32_t seed, float x, float z) {
    // Same noise as Fields::forest_, before the clearings.
    return smoothstep(0.43f, 0.57f, engine::fbm(x / 260.0f, z / 260.0f, engine::hashCombine(seed, kForest), 3));
}

NatureFields natureFieldsAt(std::uint32_t seed, float x, float z) {
    const auto noise = [&](Channel channel, float scale, int octaves) {
        return engine::fbm(x / scale, z / scale, engine::hashCombine(seed, channel), octaves);
    };
    NatureFields f;
    // Forests come in big patches, with clearings punched into them.
    f.forestRegion = smoothstep(0.43f, 0.57f, noise(kForest, 260.0f, 3));
    const float clearing = smoothstep(0.30f, 0.42f, noise(kClearing, 55.0f, 2));
    f.forest = f.forestRegion * clearing;
    f.meadow = noise(kMeadow, 40.0f, 2);
    f.cold = noise(kCold, 110.0f, 2);
    f.blossom = noise(kBlossom, 140.0f, 2);
    f.shore = noise(kShore, 30.0f, 2);
    return f;
}

}  // namespace rpg
