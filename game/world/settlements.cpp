#include "game/world/settlements.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <unordered_map>

#include "engine/math/hash.h"
#include "game/world/settlement_layout.h"

namespace rpg {
namespace {

using engine::Vec2;
using settlement::Dice;
using settlement::smoothstep;

enum class Grid : std::uint8_t { Region = 1, Hut = 2 };

// A settlement's influence (radius + blend) stays this far inside its cell, so a point
// only ever needs the settlement of its own cell. Layouts keep within it.
constexpr float kRegionMargin = 116.0f;
constexpr float kHutMargin = 26.0f;
constexpr float kHutFromVillages = 60.0f;  // lone huts keep this far beyond a village's influence

// How far settlement things keep nature away (SettlementGround), in meters.
constexpr float kBuildingPaved = 0.4f;  // the walls and plinth
constexpr float kBuildingClear = 4.0f;  // tree canopies stay off the roofs
constexpr float kStripClear = 1.8f;
constexpr float kPatchClear = 1.5f;
constexpr float kChestClear = 1.2f;

float propClearRadius(PropKind kind) {
    switch (kind) {
        case PropKind::Fence: return 1.15f;
        case PropKind::Well: return 2.0f;
        case PropKind::Fountain: return 2.6f;
        case PropKind::MarketStall: return 2.2f;
        case PropKind::Haystack: return 1.6f;
        case PropKind::CropRow: return 1.0f;
        case PropKind::RoundTree: return 1.0f;
        default: return 1.0f;
    }
}

std::uint64_t makeId(Grid grid, int cx, int cz) {
    return (static_cast<std::uint64_t>(grid) << 60) |
           ((static_cast<std::uint64_t>(static_cast<std::uint32_t>(cx)) & 0x3fffffffULL) << 30) |
           (static_cast<std::uint64_t>(static_cast<std::uint32_t>(cz)) & 0x3fffffffULL);
}

std::int32_t signExtend30(std::uint64_t bits) {
    const auto v = static_cast<std::int32_t>(static_cast<std::uint32_t>(bits << 2));
    return v >> 2;
}

// --- names ---------------------------------------------------------------------------------

constexpr std::string_view kPrefixes[] = {
    "Brin",   "Bramble", "Ash",    "Ashen",  "Thorn",   "Thistle", "Willow", "Hazel",  "Mallow", "Fennel",
    "Elder",  "Oak",     "Rose",   "Lark",   "Mist",    "Dun",     "Kel",    "Amber",  "Bell",   "Clover",
    "Fern",   "Glen",    "Honey",  "Ivy",    "Maple",   "Nettle",  "Pebble", "Raven",  "Sorrel", "Wren",
    "Yarrow", "Cinder",  "Copper", "Dew",    "Ember",   "Frost",   "Gold",   "Heather", "Holly", "Juniper",
    "Linden", "Moss",    "Pine",   "Rowan",  "Sage",    "Tansy",   "Brindle", "Merry", "Dapple", "Silver",
    "Briar",  "Alder",   "Birch",  "Cedar",  "Starling", "Marigold", "Bracken", "Primrose", "Lavender", "Sunny",
};
constexpr std::string_view kVillageSuffixes[] = {
    "brook", "dale", "field", "ford", "stead", "wick", "ley", "mere", "thorpe", "by",
    "combe", "hollow", "wood", "worth", "hill", "well", "cott", "meadow", "green", "hurst",
};
constexpr std::string_view kTownSuffixes[] = {
    "moor", "haven", "bury", "gate", "ton", "burgh", "minster", "hold", "crest", "march",
    "bridge", "fall", "spire", "watch", "keep", "ford", "vale", "stow",
};
constexpr std::string_view kFirstNames[] = {
    "Mara",  "Odo",   "Tilda",  "Bren",   "Fenna", "Garrick", "Hilde", "Ivo",    "Jory",  "Linnea",
    "Merrin", "Nell", "Osric",  "Pim",    "Rook",  "Sable",   "Tobin", "Una",    "Wendel", "Yara",
    "Ansel", "Briar", "Cole",   "Dalia",  "Edda",  "Finch",   "Greta", "Hob",    "Isolde", "Jasper",
    "Kit",   "Lotte", "Milo",   "Nim",    "Oona",  "Perrin",  "Quinn", "Rosalind", "Silas", "Thea",
    "Ulric", "Vesna", "Wilma",  "Bram",   "Clem",
};
constexpr std::string_view kTrades[] = {
    "Woodcutter's", "Hermit's", "Herbalist's", "Hunter's", "Trapper's",
    "Beekeeper's",  "Forester's", "Shepherd's", "Charcoal Burner's", "Basket Weaver's",
};

template <std::size_t N>
std::string_view pickFrom(const std::string_view (&list)[N], Dice& dice) {
    return list[static_cast<std::size_t>(dice.pick(static_cast<int>(N)))];
}

// Prefix + suffix, without a doubled letter at the seam ("Bell" + "ley" -> "Belley").
std::string compound(std::string_view prefix, std::string_view suffix) {
    std::string name(prefix);
    if (!name.empty() && !suffix.empty() &&
        std::tolower(static_cast<unsigned char>(name.back())) == static_cast<unsigned char>(suffix.front())) {
        suffix.remove_prefix(1);
    }
    name += suffix;
    return name;
}

// --- sites ---------------------------------------------------------------------------------

struct Fit {
    bool ok = false;
    float base = 0.0f;
    Vec2 slope;
    float score = 0.0f;
};

struct FitRules {
    float maxResidual;
    float maxSlope;
    float minInner;   // every sample within the radius stays this high above the sea
    float minEdge;    // just outside it
    float maxCenter;  // no settlements up on mountains
};

// Fits a plane to the raw terrain around `c`: flat enough, dry and low enough?
Fit fitSite(std::uint32_t seed, Vec2 c, float radius, const FitRules& rules) {
    // The center, then rings at half the radius and the radius (symmetric, so the plane's
    // least-squares fit separates: mean height, and slopes from the x and z moments).
    float sum = 0.0f, sx = 0.0f, sz = 0.0f, sxx = 0.0f, szz = 0.0f;
    std::array<float, 21> heights{};
    std::array<Vec2, 21> offsets{};
    int n = 0;
    const auto sample = [&](Vec2 offset) {
        const float h = rawTerrainHeight(seed, c.x + offset.x, c.y + offset.y);
        heights[static_cast<std::size_t>(n)] = h;
        offsets[static_cast<std::size_t>(n)] = offset;
        ++n;
        sum += h;
        sx += offset.x * h;
        sz += offset.y * h;
        sxx += offset.x * offset.x;
        szz += offset.y * offset.y;
        return h;
    };
    Fit fit;
    if (sample({0.0f, 0.0f}) > rules.maxCenter) return fit;
    for (int k = 0; k < 8; ++k) sample(settlement::direction(engine::kTwoPi * static_cast<float>(k) / 8.0f) * (0.5f * radius));
    for (int k = 0; k < 12; ++k) {
        sample(settlement::direction(engine::kTwoPi * (static_cast<float>(k) + 0.5f) / 12.0f) * radius);
    }
    fit.base = sum / static_cast<float>(n);
    fit.slope = {sx / sxx, sz / szz};
    float residual = 0.0f;
    for (int i = 0; i < n; ++i) {
        const float h = heights[static_cast<std::size_t>(i)];
        if (h < kSeaLevel + rules.minInner || h > rules.maxCenter + 8.0f) return fit;
        residual = std::max(residual, std::fabs(h - fit.base - engine::dot(fit.slope, offsets[static_cast<std::size_t>(i)])));
    }
    const float slope = engine::length(fit.slope);
    if (residual > rules.maxResidual || slope > rules.maxSlope) return fit;
    for (int k = 0; k < 8; ++k) {
        const Vec2 p = c + settlement::direction(engine::kTwoPi * static_cast<float>(k) / 8.0f) * (radius + 12.0f);
        if (rawTerrainHeight(seed, p.x, p.y) < kSeaLevel + rules.minEdge) return fit;
    }
    fit.ok = true;
    fit.score = residual + 30.0f * slope;
    return fit;
}

SettlementPtr finishSite(std::uint32_t seed, const settlement::Site& site) {
    auto s = std::make_shared<Settlement>();
    settlement::layoutSettlement(seed, site, *s);
    return s;
}

// The village or town of a region cell, if it has one.
SettlementPtr generateRegion(std::uint32_t seed, int cx, int cz) {
    Dice dice{engine::hash2(cx, cz, engine::hashCombine(seed, 0x5e771eu))};
    const float roll = dice.next();
    if (roll >= 0.8f) return nullptr;
    const SettlementKind wanted = roll < 0.22f ? SettlementKind::Town : SettlementKind::Village;

    std::array<Vec2, 6> candidates;
    const float span = kRegionCell - 2.0f * kRegionMargin;
    for (Vec2& c : candidates) {
        c = {static_cast<float>(cx) * kRegionCell + kRegionMargin + dice.next() * span,
             static_cast<float>(cz) * kRegionCell + kRegionMargin + dice.next() * span};
    }
    const int townCount = 15 + dice.pick(26);
    const int villageCount = 5 + dice.pick(8);
    const std::uint32_t layoutHash = engine::hashCombine(dice.state, 0x1a7u);

    for (const SettlementKind kind : {SettlementKind::Town, SettlementKind::Village}) {
        if (kind == SettlementKind::Town && wanted != SettlementKind::Town) continue;
        const bool town = kind == SettlementKind::Town;
        const int count = town ? townCount : villageCount;
        const float radius = town ? std::min(48.0f + static_cast<float>(count) * 0.8f, 80.0f)
                                  : 24.0f + static_cast<float>(count) * 1.6f;
        const FitRules rules = town ? FitRules{4.5f, 0.07f, 3.0f, 1.0f, 24.0f} : FitRules{4.0f, 0.13f, 2.2f, 0.6f, 26.0f};
        Fit best;
        Vec2 bestCenter;
        for (const Vec2 c : candidates) {
            const Fit fit = fitSite(seed, c, radius, rules);
            if (fit.ok && (!best.ok || fit.score < best.score)) {
                best = fit;
                bestCenter = c;
            }
        }
        if (!best.ok) continue;
        settlement::Site site;
        site.kind = kind;
        site.id = makeId(Grid::Region, cx, cz);
        site.center = bestCenter;
        site.baseHeight = best.base;
        site.baseSlope = best.slope;
        site.radius = radius;
        site.count = count;
        site.hash = layoutHash;
        site.maxInfluence = kRegionMargin;
        return finishSite(seed, site);
    }
    return nullptr;
}

const Settlement* cellSettlementRaw(std::uint32_t seed, Grid grid, int cx, int cz);

// The lone hut of a hut cell, if it has one: at a forest edge, its back to the trees.
SettlementPtr generateHut(std::uint32_t seed, int cx, int cz) {
    Dice dice{engine::hash2(cx, cz, engine::hashCombine(seed, 0x40717u))};
    if (dice.next() >= 0.6f) return nullptr;
    const float span = kHutCell - 2.0f * kHutMargin;
    for (int attempt = 0; attempt < 12; ++attempt) {
        const Vec2 p{static_cast<float>(cx) * kHutCell + kHutMargin + dice.next() * span,
                     static_cast<float>(cz) * kHutCell + kHutMargin + dice.next() * span};
        const float here = forestRegion(seed, p.x, p.y);
        if (here < 0.04f || here > 0.45f) continue;
        Vec2 toForest;
        float most = 0.0f;
        for (int k = 0; k < 8; ++k) {
            const Vec2 dir = settlement::direction(engine::kTwoPi * static_cast<float>(k) / 8.0f);
            const float f = forestRegion(seed, p.x + dir.x * 22.0f, p.y + dir.y * 22.0f);
            most = std::max(most, f);
            toForest += dir * (f - here);
        }
        if (most < 0.72f || engine::length(toForest) < 1e-3f) continue;

        // Away from villages and towns (their region cell, and the neighbors it might border).
        bool crowded = false;
        const int rx0 = static_cast<int>(std::floor((p.x - 140.0f) / kRegionCell));
        const int rx1 = static_cast<int>(std::floor((p.x + 140.0f) / kRegionCell));
        const int rz0 = static_cast<int>(std::floor((p.y - 140.0f) / kRegionCell));
        const int rz1 = static_cast<int>(std::floor((p.y + 140.0f) / kRegionCell));
        for (int rz = rz0; rz <= rz1 && !crowded; ++rz) {
            for (int rx = rx0; rx <= rx1 && !crowded; ++rx) {
                if (const Settlement* s = cellSettlementRaw(seed, Grid::Region, rx, rz)) {
                    crowded = engine::length(p - s->center) < s->influence + kHutFromVillages;
                }
            }
        }
        if (crowded) continue;

        const Fit fit = fitSite(seed, p, 9.0f, FitRules{2.2f, 0.2f, 2.0f, 1.0f, 26.0f});
        if (!fit.ok) continue;
        settlement::Site site;
        site.kind = SettlementKind::Hut;
        site.id = makeId(Grid::Hut, cx, cz);
        site.center = p;
        site.baseHeight = fit.base;
        site.baseSlope = fit.slope;
        site.radius = 9.0f;
        site.count = 1;
        site.maxInfluence = kHutMargin;
        site.facing = engine::normalize(Vec2{-toForest.x, -toForest.y});
        site.hash = engine::hashCombine(dice.state, 0x407u);
        return finishSite(seed, site);
    }
    return nullptr;
}

// --- cache ---------------------------------------------------------------------------------

struct CellKey {
    std::uint32_t seed = 0;
    std::int32_t cx = 0, cz = 0;
    Grid grid = Grid::Region;
    bool operator==(const CellKey&) const = default;
};
struct CellKeyHash {
    std::size_t operator()(const CellKey& k) const {
        return engine::hashCombine(engine::hash2(k.cx, k.cz, k.seed), static_cast<std::uint32_t>(k.grid));
    }
};

// Per thread, so it needs no locking. Results (including "no settlement here") are kept;
// the map is dropped when it grows past kMaxEntries. The last hit per grid answers
// terrainHeight's runs of nearby points without hashing.
struct Cache {
    static constexpr std::size_t kMaxEntries = 8192;
    std::unordered_map<CellKey, SettlementPtr, CellKeyHash> map;
    std::array<CellKey, 3> lastKey{};
    std::array<SettlementPtr, 3> lastValue{};
    std::array<bool, 3> lastValid{};
};
thread_local Cache tCache;

SettlementPtr cellSettlement(std::uint32_t seed, Grid grid, int cx, int cz) {
    Cache& cache = tCache;
    const auto slot = static_cast<std::size_t>(grid);
    const CellKey key{seed, cx, cz, grid};
    if (cache.lastValid[slot] && cache.lastKey[slot] == key) return cache.lastValue[slot];
    SettlementPtr value;
    if (const auto found = cache.map.find(key); found != cache.map.end()) {
        value = found->second;
    } else {
        value = grid == Grid::Region ? generateRegion(seed, cx, cz) : generateHut(seed, cx, cz);
        if (cache.map.size() >= Cache::kMaxEntries) cache.map.clear();
        cache.map.emplace(key, value);
    }
    cache.lastKey[slot] = key;
    cache.lastValue[slot] = value;
    cache.lastValid[slot] = true;
    return value;
}

// The same, without touching the reference count: the cache's last-hit slot keeps the
// settlement alive until the next lookup on that grid.
const Settlement* cellSettlementRaw(std::uint32_t seed, Grid grid, int cx, int cz) {
    Cache& cache = tCache;
    const auto slot = static_cast<std::size_t>(grid);
    if (cache.lastValid[slot] && cache.lastKey[slot] == CellKey{seed, cx, cz, grid}) return cache.lastValue[slot].get();
    cellSettlement(seed, grid, cx, cz);
    return cache.lastValue[slot].get();
}

float cellSize(Grid grid) {
    return grid == Grid::Region ? kRegionCell : kHutCell;
}

// Calls fn(settlement) for the settlement of every cell of `grid` overlapping the rectangle.
template <typename Fn>
void forCells(std::uint32_t seed, Grid grid, float x0, float z0, float x1, float z1, Fn fn) {
    const float size = cellSize(grid);
    const int cx0 = static_cast<int>(std::floor(x0 / size)), cx1 = static_cast<int>(std::floor(x1 / size));
    const int cz0 = static_cast<int>(std::floor(z0 / size)), cz1 = static_cast<int>(std::floor(z1 / size));
    for (int cz = cz0; cz <= cz1; ++cz) {
        for (int cx = cx0; cx <= cx1; ++cx) {
            if (SettlementPtr s = cellSettlement(seed, grid, cx, cz)) fn(std::move(s));
        }
    }
}

// --- ground classification ------------------------------------------------------------------

SettlementGround classify(const Settlement& s, Vec2 p) {
    SettlementGround g = SettlementGround::Wild;
    const auto raise = [&](SettlementGround level) { g = std::max(g, level); };
    if (s.contains(p)) raise(SettlementGround::Grounds);
    for (const Building& b : s.buildings) {
        if (engine::length(p - b.center) > engine::length(b.halfSize) + kBuildingClear) continue;
        const float d = b.distance(p);
        if (d <= kBuildingPaved) return SettlementGround::Paved;
        if (d <= kBuildingClear) raise(SettlementGround::Clear);
    }
    for (const Building& w : s.walls) {
        if (engine::length(p - w.center) > engine::length(w.halfSize) + kStripClear) continue;
        const float d = w.distance(p);
        if (d <= kBuildingPaved) return SettlementGround::Paved;
        if (d <= kStripClear) raise(SettlementGround::Clear);
    }
    for (const GroundStrip& strip : s.strips) {
        float half = 0.0f;
        const float d = settlement::stripDistance(strip, p, &half);
        if (d <= half) return SettlementGround::Paved;
        if (d <= half + kStripClear) raise(SettlementGround::Clear);
    }
    for (const GroundPatch& patch : s.patches) {
        const float d = settlement::patchDistance(patch, p);
        if (d <= 0.0f) return SettlementGround::Paved;
        if (d <= kPatchClear) raise(SettlementGround::Clear);
    }
    for (const SettlementProp& prop : s.props) {
        if (engine::length(p - prop.position) <= propClearRadius(prop.kind) * prop.scale) raise(SettlementGround::Clear);
    }
    for (const SettlementChest& chest : s.chests) {
        if (engine::length(p - chest.position) <= kChestClear) raise(SettlementGround::Clear);
    }
    return g;
}

// --- ground paint ---------------------------------------------------------------------------

constexpr int kMaxClip = 24;

struct ClipPolygon {
    std::array<Vec2, kMaxClip> p;
    int n = 0;
};

float cross2(Vec2 a, Vec2 b) {
    return a.x * b.y - a.y * b.x;
}

// Sutherland-Hodgman: keeps the part of `poly` inside the triangle abc.
ClipPolygon clipToTriangle(const ClipPolygon& poly, Vec2 a, Vec2 b, Vec2 c) {
    const float orient = cross2(b - a, c - a) > 0.0f ? 1.0f : -1.0f;
    const Vec2 tri[3] = {a, b, c};
    ClipPolygon in = poly;
    ClipPolygon out;
    for (int e = 0; e < 3 && in.n > 0; ++e) {
        const Vec2 e0 = tri[e], e1 = tri[(e + 1) % 3];
        const auto side = [&](Vec2 q) { return orient * cross2(e1 - e0, q - e0); };
        out.n = 0;
        for (int i = 0; i < in.n; ++i) {
            const Vec2 cur = in.p[static_cast<std::size_t>(i)];
            const Vec2 prev = in.p[static_cast<std::size_t>((i + in.n - 1) % in.n)];
            const float sc = side(cur), sp = side(prev);
            if ((sc >= 0.0f) != (sp >= 0.0f) && out.n < kMaxClip) {
                const float t = sp / (sp - sc);
                out.p[static_cast<std::size_t>(out.n++)] = prev + (cur - prev) * t;
            }
            if (sc >= 0.0f && out.n < kMaxClip) out.p[static_cast<std::size_t>(out.n++)] = cur;
        }
        in = out;
    }
    return in;
}

class Painter {
public:
    Painter(const ChunkGround& ground, std::vector<TerrainVertex>& vertices, std::vector<std::uint32_t>& indices)
        : ground_(ground), vertices_(vertices), indices_(indices), x0_(ground.originX()), z0_(ground.originZ()) {}

    // A convex polygon, laid on the chunk's ground triangles it covers.
    void polygon(std::span<const Vec2> corners, float layer, float lift) {
        Vec2 lo = corners[0], hi = corners[0];
        for (const Vec2 c : corners) {
            lo = {std::min(lo.x, c.x), std::min(lo.y, c.y)};
            hi = {std::max(hi.x, c.x), std::max(hi.y, c.y)};
        }
        const int i0 = std::max(0, static_cast<int>(std::floor((lo.x - x0_) / kQuadSize)));
        const int i1 = std::min(kChunkQuads - 1, static_cast<int>(std::floor((hi.x - x0_) / kQuadSize)));
        const int j0 = std::max(0, static_cast<int>(std::floor((lo.y - z0_) / kQuadSize)));
        const int j1 = std::min(kChunkQuads - 1, static_cast<int>(std::floor((hi.y - z0_) / kQuadSize)));
        if (i0 > i1 || j0 > j1) return;
        ClipPolygon subject;
        for (const Vec2 c : corners) {
            if (subject.n < kMaxClip) subject.p[static_cast<std::size_t>(subject.n++)] = c;
        }
        for (int j = j0; j <= j1; ++j) {
            for (int i = i0; i <= i1; ++i) {
                const float xa = x0_ + static_cast<float>(i) * kQuadSize, za = z0_ + static_cast<float>(j) * kQuadSize;
                const engine::Vec3 v00{xa, ground_.height(i, j), za};
                const engine::Vec3 v10{xa + kQuadSize, ground_.height(i + 1, j), za};
                const engine::Vec3 v01{xa, ground_.height(i, j + 1), za + kQuadSize};
                const engine::Vec3 v11{xa + kQuadSize, ground_.height(i + 1, j + 1), za + kQuadSize};
                if (ground_.splitsMainDiagonal(i, j)) {
                    triangle(subject, v00, v01, v11, layer, lift);
                    triangle(subject, v00, v11, v10, layer, lift);
                } else {
                    triangle(subject, v00, v01, v10, layer, lift);
                    triangle(subject, v10, v01, v11, layer, lift);
                }
            }
        }
    }

private:
    void triangle(const ClipPolygon& subject, engine::Vec3 a, engine::Vec3 b, engine::Vec3 c, float layer, float lift) {
        const Vec2 a2{a.x, a.z}, b2{b.x, b.z}, c2{c.x, c.z};
        const ClipPolygon clipped = clipToTriangle(subject, a2, b2, c2);
        if (clipped.n < 3) return;
        float area = 0.0f;
        for (int k = 1; k + 1 < clipped.n; ++k) {
            area += cross2(clipped.p[static_cast<std::size_t>(k)] - clipped.p[0],
                           clipped.p[static_cast<std::size_t>(k + 1)] - clipped.p[0]);
        }
        if (std::fabs(area) < 1e-4f) return;
        // Heights on the triangle's plane (barycentric).
        const float d = cross2(b2 - a2, c2 - a2);
        const auto heightAt = [&](Vec2 q) {
            const float wb = cross2(q - a2, c2 - a2) / d;
            const float wc = cross2(b2 - a2, q - a2) / d;
            return a.y + (b.y - a.y) * wb + (c.y - a.y) * wc;
        };
        const auto base = static_cast<std::uint32_t>(vertices_.size());
        for (int k = 0; k < clipped.n; ++k) {
            const Vec2 q = clipped.p[static_cast<std::size_t>(k)];
            vertices_.push_back({{q.x, heightAt(q) + lift, q.y}, layer});
        }
        // Counter-clockwise from above (cross product's y > 0), like the terrain.
        const bool flip = area > 0.0f;  // cross2 in (x, z) is the negated y of the 3D cross product
        for (int k = 1; k + 1 < clipped.n; ++k) {
            const auto k1 = base + static_cast<std::uint32_t>(k), k2 = k1 + 1;
            if (flip) {
                indices_.insert(indices_.end(), {base, k2, k1});
            } else {
                indices_.insert(indices_.end(), {base, k1, k2});
            }
        }
    }

    const ChunkGround& ground_;
    std::vector<TerrainVertex>& vertices_;
    std::vector<std::uint32_t>& indices_;
    float x0_, z0_;
};

void paintStrip(Painter& painter, const GroundStrip& strip, float layer, float lift) {
    const Vec2 ab = strip.b - strip.a;
    const float length = engine::length(ab);
    if (length < 1e-3f) return;
    const Vec2 dir = ab / length;
    const Vec2 side = settlement::perpendicular(dir);
    const int pieces = std::max(1, static_cast<int>(std::ceil(length / 1.6f)));
    const auto widthAt = [&](int k) {
        const float t = static_cast<float>(k) / static_cast<float>(pieces);
        float w = engine::lerp(strip.halfWidthA, strip.halfWidthB, t);
        if (strip.ragged && k > 0 && k < pieces) {
            const Vec2 p = strip.a + ab * t;
            const std::uint32_t h = engine::hash2(static_cast<int>(std::floor(p.x * 10.0f)),
                                                  static_cast<int>(std::floor(p.y * 10.0f)), 0x9a7du);
            w *= 0.86f + 0.28f * engine::unitFloat(h);
        }
        return w;
    };
    for (int k = 0; k < pieces; ++k) {
        const Vec2 p0 = strip.a + ab * (static_cast<float>(k) / static_cast<float>(pieces));
        const Vec2 p1 = strip.a + ab * (static_cast<float>(k + 1) / static_cast<float>(pieces));
        const float w0 = widthAt(k), w1 = widthAt(k + 1);
        const std::array<Vec2, 4> quad = {p0 + side * w0, p1 + side * w1, p1 - side * w1, p0 - side * w0};
        painter.polygon(quad, layer, lift);
    }
    // Round the ends, so joints between pieces of a path close up.
    for (const auto& [center, w] : {std::pair{strip.a, strip.halfWidthA}, std::pair{strip.b, strip.halfWidthB}}) {
        if (w < 0.2f) continue;
        std::array<Vec2, 8> cap;
        for (int k = 0; k < 8; ++k) {
            const float a = engine::kTwoPi * (static_cast<float>(k) + 0.5f) / 8.0f;
            cap[static_cast<std::size_t>(k)] = center + settlement::direction(a) * w;
        }
        painter.polygon(cap, layer, lift);
    }
}

void paintPatch(Painter& painter, const GroundPatch& patch, float layer, float lift) {
    const float hx = patch.halfSize.x, hz = patch.halfSize.y;
    const float c = std::min(patch.chamfer, std::min(hx, hz));
    std::array<Vec2, 8> corners;
    int n = 0;
    if (c > 0.01f) {
        for (const Vec2 l : {Vec2{-hx + c, -hz}, Vec2{hx - c, -hz}, Vec2{hx, -hz + c}, Vec2{hx, hz - c}, Vec2{hx - c, hz},
                             Vec2{-hx + c, hz}, Vec2{-hx, hz - c}, Vec2{-hx, -hz + c}}) {
            corners[static_cast<std::size_t>(n++)] = settlement::toWorld(patch.center, patch.yaw, l);
        }
    } else {
        for (const Vec2 l : {Vec2{-hx, -hz}, Vec2{hx, -hz}, Vec2{hx, hz}, Vec2{-hx, hz}}) {
            corners[static_cast<std::size_t>(n++)] = settlement::toWorld(patch.center, patch.yaw, l);
        }
    }
    painter.polygon(std::span<const Vec2>(corners.data(), static_cast<std::size_t>(n)), layer, lift);
}

}  // namespace

// --- names and kinds -------------------------------------------------------------------------

std::string_view settlementKindName(SettlementKind kind) {
    switch (kind) {
        case SettlementKind::Hut: return "hut";
        case SettlementKind::Village: return "village";
        case SettlementKind::Town: return "town";
    }
    return "";
}

std::string_view buildingKindName(BuildingKind kind) {
    switch (kind) {
        case BuildingKind::Hut: return "hut";
        case BuildingKind::Cottage: return "cottage";
        case BuildingKind::House: return "house";
        case BuildingKind::TownHouse: return "town house";
        case BuildingKind::Shop: return "shop";
        case BuildingKind::Tavern: return "tavern";
        case BuildingKind::MarketHall: return "market hall";
        case BuildingKind::TownWall: return "town wall";
        case BuildingKind::TownFence: return "town fence";
    }
    return "";
}

std::string settlementName(std::uint32_t hash, SettlementKind kind) {
    Dice dice{engine::hashCombine(hash, 0x4a3e5u)};
    if (kind == SettlementKind::Hut) {
        if (dice.chance(0.55f)) {
            const float r = dice.next();
            const std::string owner(pickFrom(kFirstNames, dice));
            return owner + "'s " + (r < 0.5f ? "Hut" : (r < 0.8f ? "Cabin" : "Lodge"));
        }
        const std::string trade(pickFrom(kTrades, dice));
        return trade + (dice.chance(0.6f) ? " Hut" : " Cabin");
    }
    const bool town = kind == SettlementKind::Town;
    const std::string_view prefix = pickFrom(kPrefixes, dice);
    std::string name = compound(prefix, town ? pickFrom(kTownSuffixes, dice) : pickFrom(kVillageSuffixes, dice));
    const float r = dice.next();
    if (town) {
        if (r < 0.07f) return "Old " + name;
        if (r < 0.11f) return "New " + name;
    } else {
        if (r < 0.09f) return "Little " + name;
        if (r < 0.13f) return "Upper " + name;
        if (r < 0.17f) return "Lower " + name;
    }
    return name;
}

// --- buildings -------------------------------------------------------------------------------

Vec2 Building::door() const {
    return settlement::toWorld(center, yaw, {doorOffset, -halfSize.y});
}

Vec2 Building::facing() const {
    return settlement::facingOf(yaw);
}

bool Building::contains(Vec2 p, float margin) const {
    const Vec2 l = settlement::toLocal(center, yaw, p);
    return std::fabs(l.x) <= halfSize.x + margin && std::fabs(l.y) <= halfSize.y + margin;
}

float Building::distance(Vec2 p) const {
    return settlement::rectDistance(p, center, halfSize, yaw);
}

// --- settlements ---------------------------------------------------------------------------------

float Settlement::shapeHeight(float x, float z, float raw) const {
    const Vec2 p{x, z};
    const Vec2 d = p - center;
    const float dist2 = engine::dot(d, d);
    if (dist2 >= influence * influence) return raw;
    // Inside the radius the bumps soften toward the fitted plane; past it they come back.
    const float plane = baseHeight + engine::dot(baseSlope, d);
    const float gentle = plane + (raw - plane) * keep;
    float h = engine::lerp(raw, gentle, 1.0f - smoothstep(radius, influence, std::sqrt(dist2)));
    // Pads: flat at their height, blended out over their margin. Overlapping blends mix
    // their heights with weights w^8, so each pad stays (nearly) flat where it's fully on.
    float strongest = 0.0f, sumW = 0.0f, sumWH = 0.0f;
    for (const GroundPad& pad : pads) {
        const Vec2 e = p - pad.center;
        if (engine::dot(e, e) >= pad.reach * pad.reach) continue;
        const float sd = settlement::rectDistance(p, pad.center, pad.halfSize, pad.yaw) - pad.margin;
        if (sd >= pad.blend) continue;
        const float w = 1.0f - smoothstep(0.0f, pad.blend, sd);
        float w8 = w * w;
        w8 *= w8;
        w8 *= w8;
        sumW += w8;
        sumWH += w8 * pad.height;
        strongest = std::max(strongest, w);
    }
    if (strongest > 0.0f && sumW > 0.0f) h = engine::lerp(h, sumWH / sumW, strongest);
    return h;
}

std::int32_t Settlement::cellX() const {
    return signExtend30((id >> 30) & 0x3fffffffULL);
}

std::int32_t Settlement::cellZ() const {
    return signExtend30(id & 0x3fffffffULL);
}

// --- queries -------------------------------------------------------------------------------------

std::vector<SettlementPtr> settlementsNear(std::uint32_t seed, float x, float z, float radius) {
    std::vector<std::pair<float, SettlementPtr>> found;
    const Vec2 p{x, z};
    for (const Grid grid : {Grid::Region, Grid::Hut}) {
        forCells(seed, grid, x - radius, z - radius, x + radius, z + radius, [&](SettlementPtr s) {
            const float d = engine::length(s->center - p);
            if (d <= s->influence + radius) found.emplace_back(d, std::move(s));
        });
    }
    std::sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<SettlementPtr> out;
    out.reserve(found.size());
    for (auto& entry : found) out.push_back(std::move(entry.second));
    return out;
}

SettlementPtr settlementAt(std::uint32_t seed, float x, float z, float margin) {
    for (SettlementPtr& s : settlementsNear(seed, x, z, margin)) {
        if (s->contains({x, z}, margin)) return std::move(s);
    }
    return nullptr;
}

SettlementPtr nearestSettlement(std::uint32_t seed, float x, float z, SettlementKind kind, float maxDistance) {
    const Grid grid = kind == SettlementKind::Hut ? Grid::Hut : Grid::Region;
    const float size = cellSize(grid);
    const int cx = static_cast<int>(std::floor(x / size)), cz = static_cast<int>(std::floor(z / size));
    const int rings = static_cast<int>(std::ceil(maxDistance / size));
    SettlementPtr best;
    float bestDistance = maxDistance;
    for (int ring = 0; ring <= rings; ++ring) {
        // Cells in this ring are at least (ring - 1) cells away: stop once that beats the best.
        if (best && static_cast<float>(ring - 1) * size > bestDistance) break;
        for (int dz = -ring; dz <= ring; ++dz) {
            for (int dx = -ring; dx <= ring; ++dx) {
                if (std::max(std::abs(dx), std::abs(dz)) != ring) continue;
                const SettlementPtr s = cellSettlement(seed, grid, cx + dx, cz + dz);
                if (!s || s->kind != kind) continue;
                const float d = engine::length(s->center - Vec2{x, z});
                if (d <= bestDistance) {
                    bestDistance = d;
                    best = s;
                }
            }
        }
    }
    return best;
}

std::vector<SettlementPtr> settlementsInChunk(std::uint32_t seed, ChunkCoord coord) {
    const float x0 = static_cast<float>(coord.x) * kChunkSize, z0 = static_cast<float>(coord.z) * kChunkSize;
    const float x1 = x0 + kChunkSize, z1 = z0 + kChunkSize;
    std::vector<SettlementPtr> out;
    for (const Grid grid : {Grid::Region, Grid::Hut}) {
        forCells(seed, grid, x0, z0, x1, z1, [&](SettlementPtr s) {
            const float dx = std::max({x0 - s->center.x, 0.0f, s->center.x - x1});
            const float dz = std::max({z0 - s->center.y, 0.0f, s->center.y - z1});
            if (dx * dx + dz * dz < s->influence * s->influence) out.push_back(std::move(s));
        });
    }
    return out;
}

float shapeTerrain(std::uint32_t seed, float x, float z, float raw) {
    const auto shape = [&](Grid grid) {
        const float size = cellSize(grid);
        const Settlement* s = cellSettlementRaw(seed, grid, static_cast<int>(std::floor(x / size)),
                                                static_cast<int>(std::floor(z / size)));
        if (s) raw = s->shapeHeight(x, z, raw);
    };
    shape(Grid::Region);
    shape(Grid::Hut);
    return raw;
}

std::vector<BuildingRef> buildingsInChunk(std::uint32_t seed, ChunkCoord coord) {
    std::vector<BuildingRef> out;
    for (const SettlementPtr& s : settlementsInChunk(seed, coord)) {
        for (const bool wall : {false, true}) {
            const std::vector<Building>& list = wall ? s->walls : s->buildings;
            for (std::size_t i = 0; i < list.size(); ++i) {
                const Vec2 c = list[i].center;
                if (chunkAt(c.x, c.y) == coord) out.push_back({s, static_cast<int>(i), wall});
            }
        }
    }
    return out;
}

SettlementGround settlementGroundAt(std::uint32_t seed, float x, float z) {
    SettlementGround g = SettlementGround::Wild;
    for (const SettlementPtr& s : settlementsNear(seed, x, z, 0.0f)) g = std::max(g, classify(*s, {x, z}));
    return g;
}

void clearSettlementCache() {
    tCache = Cache{};
}

// --- mask ----------------------------------------------------------------------------------------

SettlementMask::SettlementMask(std::uint32_t seed, ChunkCoord coord) : settlements_(settlementsInChunk(seed, coord)) {
    if (settlements_.empty()) return;
    x0_ = static_cast<float>(coord.x) * kChunkSize;
    z0_ = static_cast<float>(coord.z) * kChunkSize;
    cells_.assign(static_cast<std::size_t>(kCells * kCells), 0);

    for (const SettlementPtr& sp : settlements_) {
        const Settlement& s = *sp;
        const auto kindBits = static_cast<std::uint8_t>((static_cast<int>(s.kind) + 1) << 4);
        const auto raise = [&](int i, int j, SettlementGround level) {
            std::uint8_t& cell = cells_[static_cast<std::size_t>(j * kCells + i)];
            const auto current = static_cast<SettlementGround>(cell & 15);
            const std::uint8_t kind = (cell & 0xf0) ? (cell & 0xf0) : kindBits;
            cell = static_cast<std::uint8_t>(static_cast<std::uint8_t>(std::max(current, level)) | kind);
        };
        // Calls fn(i, j, cell center) for the cells within [lo, hi].
        const auto cells = [&](Vec2 lo, Vec2 hi, auto fn) {
            const int i0 = std::max(0, static_cast<int>(std::floor((lo.x - x0_) / kCell)));
            const int i1 = std::min(kCells - 1, static_cast<int>(std::floor((hi.x - x0_) / kCell)));
            const int j0 = std::max(0, static_cast<int>(std::floor((lo.y - z0_) / kCell)));
            const int j1 = std::min(kCells - 1, static_cast<int>(std::floor((hi.y - z0_) / kCell)));
            for (int j = j0; j <= j1; ++j) {
                for (int i = i0; i <= i1; ++i) {
                    fn(i, j, Vec2{x0_ + (static_cast<float>(i) + 0.5f) * kCell, z0_ + (static_cast<float>(j) + 0.5f) * kCell});
                }
            }
        };

        const auto box = [](Vec2 c, float r) { return std::pair{c - Vec2{r, r}, c + Vec2{r, r}}; };
        constexpr float kGrow = 0.36f;  // half a cell's diagonal: what a cell's center may miss

        {
            const auto [lo, hi] = box(s.center, s.radius);
            cells(lo, hi, [&](int i, int j, Vec2 p) {
                if (s.contains(p, kGrow)) raise(i, j, SettlementGround::Grounds);
            });
        }
        for (const Building& b : s.buildings) {
            const auto [lo, hi] = box(b.center, engine::length(b.halfSize) + kBuildingClear);
            cells(lo, hi, [&](int i, int j, Vec2 p) {
                const float d = b.distance(p);
                if (d <= kBuildingPaved + kGrow) {
                    raise(i, j, SettlementGround::Paved);
                } else if (d <= kBuildingClear) {
                    raise(i, j, SettlementGround::Clear);
                }
            });
        }
        for (const Building& w : s.walls) {
            const auto [lo, hi] = box(w.center, engine::length(w.halfSize) + kStripClear);
            cells(lo, hi, [&](int i, int j, Vec2 p) {
                const float d = w.distance(p);
                if (d <= kBuildingPaved + kGrow) {
                    raise(i, j, SettlementGround::Paved);
                } else if (d <= kStripClear) {
                    raise(i, j, SettlementGround::Clear);
                }
            });
        }
        for (const GroundStrip& strip : s.strips) {
            const float reach = std::max(strip.halfWidthA, strip.halfWidthB) + kStripClear;
            const Vec2 lo{std::min(strip.a.x, strip.b.x) - reach, std::min(strip.a.y, strip.b.y) - reach};
            const Vec2 hi{std::max(strip.a.x, strip.b.x) + reach, std::max(strip.a.y, strip.b.y) + reach};
            cells(lo, hi, [&](int i, int j, Vec2 p) {
                float half = 0.0f;
                const float d = settlement::stripDistance(strip, p, &half);
                if (d <= half + kGrow) {
                    raise(i, j, SettlementGround::Paved);
                } else if (d <= half + kStripClear) {
                    raise(i, j, SettlementGround::Clear);
                }
            });
        }
        for (const GroundPatch& patch : s.patches) {
            const auto [lo, hi] = box(patch.center, engine::length(patch.halfSize) + kPatchClear);
            cells(lo, hi, [&](int i, int j, Vec2 p) {
                const float d = settlement::patchDistance(patch, p);
                if (d <= kGrow) {
                    raise(i, j, SettlementGround::Paved);
                } else if (d <= kPatchClear) {
                    raise(i, j, SettlementGround::Clear);
                }
            });
        }
        for (const SettlementProp& prop : s.props) {
            const float r = propClearRadius(prop.kind) * prop.scale;
            const auto [lo, hi] = box(prop.position, r);
            cells(lo, hi, [&](int i, int j, Vec2 p) {
                if (engine::length(p - prop.position) <= r) raise(i, j, SettlementGround::Clear);
            });
        }
        for (const SettlementChest& chest : s.chests) {
            const auto [lo, hi] = box(chest.position, kChestClear);
            cells(lo, hi, [&](int i, int j, Vec2 p) {
                if (engine::length(p - chest.position) <= kChestClear) raise(i, j, SettlementGround::Clear);
            });
        }
    }
}

SettlementGround SettlementMask::at(float x, float z) const {
    if (cells_.empty()) return SettlementGround::Wild;
    const int i = static_cast<int>(std::floor((x - x0_) / kCell)), j = static_cast<int>(std::floor((z - z0_) / kCell));
    if (i < 0 || j < 0 || i >= kCells || j >= kCells) return SettlementGround::Wild;
    return static_cast<SettlementGround>(cells_[static_cast<std::size_t>(j * kCells + i)] & 15);
}

SettlementKind SettlementMask::kindAt(float x, float z) const {
    if (cells_.empty()) return SettlementKind::Village;
    const int i = std::clamp(static_cast<int>(std::floor((x - x0_) / kCell)), 0, kCells - 1);
    const int j = std::clamp(static_cast<int>(std::floor((z - z0_) / kCell)), 0, kCells - 1);
    const int bits = cells_[static_cast<std::size_t>(j * kCells + i)] >> 4;
    return bits > 0 ? static_cast<SettlementKind>(bits - 1) : SettlementKind::Village;
}

// --- paint -----------------------------------------------------------------------------------------

void appendGroundPaint(const ChunkGround& ground, const TerrainLayers& layers, std::vector<TerrainVertex>& vertices,
                       std::vector<std::uint32_t>& indices) {
    const std::vector<SettlementPtr> settlements = settlementsInChunk(ground.seed(), ground.coord());
    if (settlements.empty()) return;
    Painter painter(ground, vertices, indices);
    const auto layerOr = [](int layer, int fallback) { return static_cast<float>(std::max(layer >= 0 ? layer : fallback, 0)); };
    // Cobble first: where paints overlap, the first one drawn wins the depth test. Each is
    // also lifted a little more than the next.
    struct PaintStyle {
        Paint paint;
        float layer;
        float lift;
    };
    const PaintStyle styles[] = {
        {Paint::Cobble, layerOr(layers.cobble, layers.rock), 0.05f},
        {Paint::Path, layerOr(layers.path, layers.dirt), 0.04f},
        {Paint::Soil, layerOr(layers.soil, layers.dirt), 0.035f},
    };
    for (const PaintStyle& style : styles) {
        for (const SettlementPtr& s : settlements) {
            for (const GroundPatch& patch : s->patches) {
                if (patch.paint == style.paint) paintPatch(painter, patch, style.layer, style.lift);
            }
            for (const GroundStrip& strip : s->strips) {
                if (strip.paint == style.paint) paintStrip(painter, strip, style.layer, style.lift);
            }
        }
    }
}

}  // namespace rpg
