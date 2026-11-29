#include "game/world/settlement_layout.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <span>
#include <vector>

#include "game/world/terrain.h"

namespace rpg::settlement {
namespace {

constexpr float kPi = engine::kPi;
constexpr float kTwoPi = engine::kTwoPi;

// Random draws come one per statement (or inside braces, which run left to right): the
// order of function arguments is up to the compiler, and layouts must match everywhere.

// Building pads: flat this far past the walls, then blending out. The margin stays under
// half the 3 m kept between village houses, so neighbors' pads barely touch. Towns are
// leveled whole, so their buildings need no pads.
constexpr float kVillageMargin = 1.2f, kVillageBlend = 4.5f;
constexpr float kNoPad = -1.0f;

constexpr std::array<Pal, 7> kShutterColors = {Pal::Sky, Pal::Mint, Pal::Rose, Pal::Butter,
                                               Pal::Lavender, Pal::Peach, Pal::Denim};
constexpr std::array<WallLook, 7> kPlasters = {WallLook::PlasterCream, WallLook::PlasterPeach, WallLook::PlasterButter,
                                               WallLook::PlasterPink,  WallLook::PlasterMint,  WallLook::PlasterSky,
                                               WallLook::PlasterLavender};
constexpr std::array<RoofLook, 8> kTiles = {RoofLook::TilePink,     RoofLook::TileSky,   RoofLook::TileMint,
                                            RoofLook::TileLavender, RoofLook::TilePeach, RoofLook::TileButter,
                                            RoofLook::TileClay,     RoofLook::TileSlate};

// Distance between two rectangles (0 if they touch).
float rectGap(Vec2 ca, Vec2 ha, float yawA, Vec2 cb, Vec2 hb, float yawB) {
    if (rectsOverlap(ca, ha, yawA, cb, hb, yawB, 0.0f)) return 0.0f;
    const Vec2 corners[4] = {toWorld(ca, yawA, {-ha.x, -ha.y}), toWorld(ca, yawA, {ha.x, -ha.y}), toWorld(ca, yawA, {ha.x, ha.y}),
                             toWorld(ca, yawA, {-ha.x, ha.y})};
    float best = 1e9f;
    for (int i = 0; i < 4; ++i) best = std::min(best, segmentRectDistance(corners[i], corners[(i + 1) % 4], cb, hb, yawB));
    return best;
}

template <typename T, std::size_t N>
T pickOf(const std::array<T, N>& list, Dice& dice) {
    return list[static_cast<std::size_t>(dice.pick(static_cast<int>(N)))];
}

// A road as a polyline, measured along its length.
struct Arm {
    std::vector<Vec2> points;
    float halfWidth = 1.2f;

    float length() const {
        float total = 0.0f;
        for (std::size_t i = 0; i + 1 < points.size(); ++i) total += engine::length(points[i + 1] - points[i]);
        return total;
    }
    struct Point {
        Vec2 position;
        Vec2 tangent;
    };
    Point at(float distance) const {
        for (std::size_t i = 0; i + 1 < points.size(); ++i) {
            const Vec2 seg = points[i + 1] - points[i];
            const float len = engine::length(seg);
            if (distance <= len || i + 2 == points.size()) {
                const float t = engine::clamp(distance / std::max(len, 1e-4f), 0.0f, 1.0f);
                return {points[i] + seg * t, seg / std::max(len, 1e-4f)};
            }
            distance -= len;
        }
        return {points.front(), {1.0f, 0.0f}};
    }
    Vec2 closest(Vec2 q) const {
        Vec2 best = points.front();
        float bestD = 1e9f;
        for (std::size_t i = 0; i + 1 < points.size(); ++i) {
            const Vec2 a = points[i], ab = points[i + 1] - a;
            const float t = engine::clamp(engine::dot(q - a, ab) / std::max(engine::dot(ab, ab), 1e-6f), 0.0f, 1.0f);
            const Vec2 p = a + ab * t;
            const float d = engine::length(q - p);
            if (d < bestD) {
                bestD = d;
                best = p;
            }
        }
        return best;
    }
};

struct Blocker {
    Vec2 center;
    float radius = 0.0f;
};

class Layout {
public:
    Layout(std::uint32_t seed, const Site& site, Settlement& s) : seed_(seed), site_(site), s_(s), dice_{site.hash} {
        s_.id = site.id;
        s_.kind = site.kind;
        s_.name = settlementName(engine::hashCombine(site.hash, 0x9a3eu), site.kind);
        s_.center = site.center;
        s_.baseHeight = site.baseHeight;
        s_.baseSlope = site.baseSlope;
        // Clamp the ground plane: settlements sit on gentle slopes even on steeper sites.
        const float maxSlope = site.kind == SettlementKind::Town ? 0.0f : (site.kind == SettlementKind::Village ? 0.08f : 0.12f);
        const float slope = engine::length(s_.baseSlope);
        if (slope > maxSlope) s_.baseSlope = slope > 0.0f ? s_.baseSlope * (maxSlope / slope) : s_.baseSlope;
        s_.keep = site.kind == SettlementKind::Town ? 0.0f : (site.kind == SettlementKind::Village ? 0.3f : 0.5f);
        s_.radius = site.radius;
        s_.influence = site.radius + 20.0f;
    }

    void run() {
        switch (site_.kind) {
            case SettlementKind::Hut: hut(); break;
            case SettlementKind::Village: village(); break;
            case SettlementKind::Town: town(); break;
        }
        // Past the radius the terrain eases back to the raw one. Where that rises or falls
        // far from the settlement's plane, ease over a longer way, so no slope gets steep.
        float deviation = 0.0f;
        for (int k = 0; k < 24; ++k) {
            const Vec2 p = s_.center + direction(kTwoPi * static_cast<float>(k) / 24.0f) * (s_.radius + 8.0f);
            deviation = std::max(deviation, std::fabs(raw(p) - plane(p)));
        }
        const float blend = s_.influence - s_.radius;
        s_.influence = std::min(site_.maxInfluence, s_.radius + std::max(blend, deviation * 3.5f));
    }

private:
    // --- terrain ----------------------------------------------------------------------------
    float raw(Vec2 p) const { return rawTerrainHeight(seed_, p.x, p.y); }
    float plane(Vec2 p) const { return s_.baseHeight + engine::dot(s_.baseSlope, p - s_.center); }
    // The softened ground inside the settlement (Settlement::shapeHeight before pads).
    float gentle(Vec2 p) const {
        const float pl = plane(p);
        return pl + (raw(p) - pl) * s_.keep;
    }

    // --- occupancy ----------------------------------------------------------------------------
    std::array<Vec2, 4> corners(const Building& b) const {
        const Vec2 h = b.halfSize;
        return {toWorld(b.center, b.yaw, {-h.x, -h.y}), toWorld(b.center, b.yaw, {h.x, -h.y}),
                toWorld(b.center, b.yaw, {h.x, h.y}), toWorld(b.center, b.yaw, {-h.x, h.y})};
    }

    // Room for a building: inside `limit` of the center, on dry ground that's close to the
    // softened height, clear of other buildings (by `gap`), paths, patches and props.
    bool buildingFits(const Building& b, float gap, float limit, float stripGap, float patchGap = 1.0f) const {
        const float centerHeight = gentle(b.center);
        for (const Vec2 c : corners(b)) {
            if (engine::length(c - s_.center) > limit) return false;
            if (raw(c) < kSeaLevel + 1.0f || std::fabs(gentle(c) - centerHeight) > 1.6f) return false;
        }
        if (raw(b.center) < kSeaLevel + 1.0f) return false;
        // Around the pad, where it blends out, the ground stays near its height.
        const float ring = engine::length(b.halfSize) + 3.5f;
        for (int k = 0; k < 8; ++k) {
            const Vec2 p = b.center + direction(kTwoPi * static_cast<float>(k) / 8.0f) * ring;
            if (std::fabs(gentle(p) - centerHeight) > 1.8f) return false;
        }
        for (const Building& o : s_.buildings) {
            if (rectsOverlap(b.center, b.halfSize, b.yaw, o.center, o.halfSize, o.yaw, gap)) return false;
        }
        // Pads close to each other must be close in height, so the ground between them
        // stays gentle (villages; towns are level).
        if (s_.kind == SettlementKind::Village) {
            const float height = s_.shapeHeight(b.center.x, b.center.y, raw(b.center));
            for (const GroundPad& pad : s_.pads) {
                const float apart =
                    rectGap(b.center, b.halfSize, b.yaw, pad.center, pad.halfSize, pad.yaw) - pad.margin - kVillageMargin;
                const float allowed = 0.25f + 0.25f * std::max(apart, 0.0f);
                if (apart < pad.blend + kVillageBlend && std::fabs(pad.height - height) > allowed) {
                    return false;
                }
            }
        }
        for (const GroundStrip& strip : s_.strips) {
            if (segmentRectDistance(strip.a, strip.b, b.center, b.halfSize, b.yaw) <
                std::max(strip.halfWidthA, strip.halfWidthB) + stripGap) {
                return false;
            }
        }
        for (const GroundPatch& patch : s_.patches) {
            if (rectsOverlap(b.center, b.halfSize, b.yaw, patch.center, patch.halfSize, patch.yaw, patchGap)) return false;
        }
        for (const Blocker& blocker : blockers_) {
            if (b.distance(blocker.center) < blocker.radius + 0.4f) return false;
        }
        return true;
    }

    // Room for a round thing of `radius` at p. Plaza props (onPaint) may stand on paint.
    bool circleFree(Vec2 p, float radius, bool onPaint = false) const {
        if (raw(p) < kSeaLevel + 0.8f) return false;
        for (const Building& b : s_.buildings) {
            if (b.distance(p) < radius + 0.08f) return false;  // the plinth sticks out 0.12
        }
        if (!onPaint) {
            for (const GroundStrip& strip : s_.strips) {
                float half = 0.0f;
                if (stripDistance(strip, p, &half) < half + radius) return false;
            }
            for (const GroundPatch& patch : s_.patches) {
                if (patchDistance(patch, p) < radius) return false;
            }
        }
        for (const Blocker& blocker : blockers_) {
            if (engine::length(p - blocker.center) < radius + blocker.radius) return false;
        }
        return true;
    }

    // Room for a rectangle (gardens, fields).
    bool rectFree(Vec2 center, Vec2 half, float yaw) const {
        for (const Vec2 l : {Vec2{-half.x, -half.y}, Vec2{half.x, -half.y}, Vec2{half.x, half.y}, Vec2{-half.x, half.y}}) {
            if (raw(toWorld(center, yaw, l)) < kSeaLevel + 1.0f) return false;
        }
        for (const Building& b : s_.buildings) {
            if (rectsOverlap(center, half, yaw, b.center, b.halfSize, b.yaw, 1.0f)) return false;
        }
        for (const GroundStrip& strip : s_.strips) {
            if (segmentRectDistance(strip.a, strip.b, center, half, yaw) < std::max(strip.halfWidthA, strip.halfWidthB) + 0.4f) {
                return false;
            }
        }
        for (const GroundPatch& patch : s_.patches) {
            if (rectsOverlap(center, half, yaw, patch.center, patch.halfSize, patch.yaw, 0.8f)) return false;
        }
        for (const Blocker& blocker : blockers_) {
            if (rectDistance(blocker.center, center, half, yaw) < blocker.radius) return false;
        }
        return true;
    }

    // Whether a straight path from a to b stays clear of every building but `own`.
    bool pathClear(Vec2 a, Vec2 b, int own) const {
        for (std::size_t i = 0; i < s_.buildings.size(); ++i) {
            if (static_cast<int>(i) == own) continue;
            const Building& o = s_.buildings[i];
            if (segmentRectDistance(a, b, o.center, o.halfSize, o.yaw) < 0.8f) return false;
        }
        for (const Blocker& blocker : blockers_) {
            const Vec2 ab = b - a;
            const float t = engine::clamp(engine::dot(blocker.center - a, ab) / std::max(engine::dot(ab, ab), 1e-6f), 0.0f, 1.0f);
            if (engine::length(blocker.center - (a + ab * t)) < blocker.radius + 0.5f) return false;
        }
        return true;
    }

    // --- adding things --------------------------------------------------------------------------
    // Adds a building standing on the ground shaped so far (pads included, so it agrees
    // with its neighbors), and a pad under it unless margin is kNoPad.
    int addBuilding(Building b, float margin, float blend) {
        b.baseHeight = s_.shapeHeight(b.center.x, b.center.y, raw(b.center));
        b.detail = engine::hashCombine(site_.hash, static_cast<std::uint32_t>(s_.buildings.size()) * 7919u + 13u);
        const int index = static_cast<int>(s_.buildings.size());
        s_.buildings.push_back(b);
        if (margin >= 0.0f) {
            GroundPad pad;
            pad.center = b.center;
            pad.halfSize = b.halfSize;
            pad.yaw = b.yaw;
            pad.height = b.baseHeight;
            pad.margin = margin;
            pad.blend = blend;
            pad.reach = engine::length(b.halfSize) + margin + blend + 0.1f;
            s_.pads.push_back(pad);
        }
        if (b.kind != BuildingKind::MarketHall) spot(SpotKind::Door, b.doorFront(), b.yaw, index);
        return index;
    }

    void addProp(PropKind kind, int variant, Vec2 p, float yaw, float blockRadius, float scale = 1.0f) {
        s_.props.push_back({kind, static_cast<std::uint8_t>(variant), p, yaw, scale});
        if (blockRadius > 0.0f) blockers_.push_back({p, blockRadius});
    }

    // A prop in a building's local frame, if there's room: `clear` is how far it reaches
    // toward the walls and paths around it, `block` how much room it keeps for itself.
    bool tryProp(const Building& b, PropKind kind, int variant, Vec2 local, float localYaw, float clear, float block,
                 bool onPaint = false) {
        const Vec2 p = toWorld(b.center, b.yaw, local);
        if (!circleFree(p, clear, onPaint)) return false;
        addProp(kind, variant, p, b.yaw + localYaw, block);
        return true;
    }

    // A chest standing with its back to a wall (its depth across the wall).
    bool tryChest(const Building& b, Vec2 local, float localYaw, const char* table, const char* name) {
        const Vec2 p = toWorld(b.center, b.yaw, local);
        if (!circleFree(p, 0.34f)) return false;
        s_.chests.push_back({p, b.yaw + localYaw, table, name});
        blockers_.push_back({p, 0.65f});
        return true;
    }

    void spot(SpotKind kind, Vec2 p, float yaw, int building = -1) { s_.spots.push_back({kind, p, yaw, building}); }

    void strip(Vec2 a, Vec2 b, float halfA, float halfB, Paint paint, bool ragged = true) {
        s_.strips.push_back({a, b, halfA, halfB, paint, ragged});
    }

    void path(const Arm& arm, Paint paint, float endHalfWidth, bool ragged = true) {
        for (std::size_t i = 0; i + 1 < arm.points.size(); ++i) {
            const bool last = i + 2 == arm.points.size();
            strip(arm.points[i], arm.points[i + 1], arm.halfWidth, last ? endHalfWidth : arm.halfWidth, paint, ragged);
        }
    }

    // A road leaving `start` toward `angle`, bending a little at each of its segments.
    Arm makeArm(Vec2 start, float angle, float length, float halfWidth, int segments, float bend) {
        Arm arm;
        arm.halfWidth = halfWidth;
        arm.points.push_back(start);
        float heading = angle;
        Vec2 p = start;
        for (int k = 0; k < segments; ++k) {
            heading += dice_.range(-bend, bend);
            p = p + direction(heading) * (length / static_cast<float>(segments));
            arm.points.push_back(p);
        }
        return arm;
    }

    // A row of fence sections around a rectangle (in its local frame), with a gate gap in
    // the middle of side `gate` (0 front -z, 1 right +x, 2 back +z, 3 left -x; -1 none).
    void fenceAround(Vec2 center, Vec2 half, float yaw, int variant, int gate) {
        constexpr float kSection = 2.0f;
        const Vec2 sides[4][2] = {{{-half.x, -half.y}, {half.x, -half.y}},
                                  {{half.x, -half.y}, {half.x, half.y}},
                                  {{half.x, half.y}, {-half.x, half.y}},
                                  {{-half.x, half.y}, {-half.x, -half.y}}};
        for (int side = 0; side < 4; ++side) {
            const Vec2 a = sides[side][0], b = sides[side][1];
            const float length = engine::length(b - a);
            const int count = std::max(1, static_cast<int>(std::ceil(length / kSection - 0.15f)));
            const float step = length / static_cast<float>(count);
            const Vec2 dir = (b - a) / length;
            const float sectionYaw = yaw + std::atan2(-dir.y, dir.x);
            for (int k = 0; k < count; ++k) {
                if (side == gate && k == count / 2) continue;
                const Vec2 local = a + dir * (step * (static_cast<float>(k) + 0.5f));
                addProp(PropKind::Fence, variant, toWorld(center, yaw, local), sectionYaw, 0.0f,
                        std::min(1.0f, step / kSection + 0.02f));
            }
        }
    }

    // A bed of crops: tilled soil with rows along local x, maybe fenced.
    void cropBed(Vec2 center, Vec2 half, float yaw, int crop, int fence, int gate) {
        s_.patches.push_back({center, half, yaw, 0.0f, Paint::Soil});
        constexpr float kRowSpacing = 0.9f, kRowLength = 1.5f;
        const int rows = std::max(1, static_cast<int>(std::floor(2.0f * half.y / kRowSpacing)));
        const float spacing = 2.0f * half.y / static_cast<float>(rows);
        const int perRow = std::max(1, static_cast<int>(std::round(2.0f * half.x / kRowLength)));
        const float pieceLength = 2.0f * half.x / static_cast<float>(perRow);
        const float scale = engine::clamp(pieceLength / kRowLength, 0.8f, 1.15f);
        for (int r = 0; r < rows; ++r) {
            const float z = -half.y + spacing * (static_cast<float>(r) + 0.5f);
            for (int k = 0; k < perRow; ++k) {
                const float x = -half.x + pieceLength * (static_cast<float>(k) + 0.5f);
                addProp(PropKind::CropRow, crop, toWorld(center, yaw, {x, z}), yaw, 0.0f, scale);
            }
        }
        if (fence >= 0) fenceAround(center, half + Vec2{0.45f, 0.45f}, yaw, fence, gate);
        blockers_.push_back({center, std::min(half.x, half.y)});
    }

    // A garden bed beside or behind a house, if there's room.
    void garden(const Building& b, int fence) {
        const Vec2 half{dice_.range(1.5f, 2.3f), dice_.range(1.0f, 1.5f)};
        const int first = dice_.pick(3);
        const int crop = dice_.pick(4);
        for (int k = 0; k < 3; ++k) {
            const int where = (first + k) % 3;  // 0 behind, 1 left, 2 right
            Vec2 local;
            int gate = 0;
            // The fence stands 0.45 m outside the bed; rectFree keeps that 1 m clear of walls.
            if (where == 0) {
                local = {dice_.range(-0.4f, 0.4f) * b.halfSize.x, b.halfSize.y + 1.9f + half.y};
                gate = 0;  // toward the house
            } else {
                const float side = where == 1 ? -1.0f : 1.0f;
                local = {side * (b.halfSize.x + 1.9f + half.x), dice_.range(-0.2f, 0.5f) * b.halfSize.y};
                gate = where == 1 ? 1 : 3;
            }
            const Vec2 c = toWorld(b.center, b.yaw, local);
            if (!rectFree(c, half + Vec2{0.5f, 0.5f}, b.yaw)) continue;
            cropBed(c, half, b.yaw, crop, fence, gate);
            return;
        }
    }

    // Barrels, crates, a woodpile, a bench and maybe a chest around a house.
    void houseClutter(const Building& b, float barrelChance, float crateChance, float woodChance, float benchChance,
                      float chestChance, const char* chestTable, const char* chestName) {
        const float hw = b.halfSize.x, hd = b.halfSize.y;
        const float side = dice_.chance(0.5f) ? -1.0f : 1.0f;
        if (dice_.chance(barrelChance)) {
            const int n = 1 + dice_.pick(3);
            for (int k = 0; k < n; ++k) {
                const int variant = dice_.pick(2);
                const float turn = dice_.range(0.0f, kTwoPi);
                tryProp(b, PropKind::Barrel, variant, {side * (hw + 0.5f), -hd + 0.45f + 0.7f * static_cast<float>(k)}, turn,
                        0.36f, 0.36f);
            }
        }
        if (dice_.chance(crateChance)) {
            const int variant = dice_.pick(3);
            const float turn = dice_.range(-0.2f, 0.2f);
            tryProp(b, PropKind::Crate, variant, {-side * (hw + 0.62f), hd - 0.6f}, turn, 0.5f, 0.6f);
        }
        if (dice_.chance(woodChance)) {
            tryProp(b, PropKind::Woodpile, 0, {-side * (hw + 0.56f), dice_.range(-0.3f, 0.3f) * hd}, kPi * 0.5f, 0.42f, 0.9f);
        }
        if (dice_.chance(benchChance)) {
            const float x = b.doorOffset + (b.doorOffset > 0.0f ? -1.0f : 1.0f) * 1.7f;
            if (std::fabs(x) + 0.8f < hw) tryProp(b, PropKind::Bench, 0, {x, -hd - 0.45f}, 0.0f, 0.3f, 0.8f);
        }
        if (dice_.chance(chestChance)) {
            // Behind the house, against the back wall, or by a side wall near the back.
            if (!tryChest(b, {dice_.range(-0.5f, 0.5f) * hw, hd + 0.6f}, kPi, chestTable, chestName)) {
                tryChest(b, {side * (hw + 0.6f), hd - 0.7f}, side > 0.0f ? -kPi * 0.5f : kPi * 0.5f, chestTable, chestName);
            }
        }
    }

    // --- building looks --------------------------------------------------------------------------
    Building cottageLook(Building b) {
        b.storyHeight = dice_.range(2.4f, 2.6f);
        b.chimney = dice_.chance(0.6f);
        b.hasShutters = dice_.chance(0.5f);
        b.shutters = pickOf(kShutterColors, dice_);
        b.flowerBoxes = dice_.chance(0.3f);
        b.doorLook = static_cast<DoorLook>(dice_.pick(static_cast<int>(DoorLook::Count)));
        const float style = dice_.next();
        if (style < 0.36f) {  // pastel plaster, dark timber frame, tiles
            b.wall = b.upperWall = pickOf(kPlasters, dice_);
            b.timberFrame = true;
            b.roofLook = pickOf(kTiles, dice_);
        } else if (style < 0.58f) {  // wooden, thatch or shingles
            b.wall = b.upperWall = WallLook::Planks;
            b.roofLook = dice_.chance(0.6f) ? RoofLook::Thatch : RoofLook::Shingles;
        } else if (style < 0.78f) {  // fieldstone below, plaster above
            b.wall = WallLook::Fieldstone;
            b.upperWall = pickOf(kPlasters, dice_);
            b.timberFrame = dice_.chance(0.5f);
            b.roofLook = dice_.chance(0.5f) ? RoofLook::Thatch : pickOf(kTiles, dice_);
        } else {  // plain plaster under thatch
            b.wall = b.upperWall = pickOf(kPlasters, dice_);
            b.roofLook = RoofLook::Thatch;
        }
        if (b.stories == 1 && b.wall == WallLook::Fieldstone) b.upperWall = b.wall;
        b.roof = b.stories > 1 && dice_.chance(0.2f) ? RoofShape::Hip : RoofShape::Gable;
        b.ridgeAlongDepth = b.roof == RoofShape::Gable && dice_.chance(0.18f);
        b.porch = b.stories == 1 && dice_.chance(0.3f);
        b.doorOffset = dice_.chance(0.45f) ? 0.0f : (dice_.chance(0.5f) ? -1.0f : 1.0f) * b.halfSize.x * 0.38f;
        return b;
    }

    Building villageHouse() {
        Building b;
        b.kind = dice_.chance(0.42f) ? BuildingKind::House : BuildingKind::Cottage;
        b.stories = b.kind == BuildingKind::House ? 2 : 1;
        b.halfSize = b.kind == BuildingKind::House ? Vec2{dice_.range(2.9f, 3.8f), dice_.range(2.4f, 3.1f)}
                                                   : Vec2{dice_.range(2.6f, 3.5f), dice_.range(2.1f, 2.8f)};
        return cottageLook(b);
    }

    Building townHouse(float distance) {
        Building b;
        const bool inner = distance < 30.0f;
        b.kind = inner && dice_.chance(0.35f) ? BuildingKind::Shop : BuildingKind::TownHouse;
        const float r = dice_.next();
        b.stories = inner ? (r < 0.4f ? 3 : 2) : (r < 0.25f ? 1 : (r < 0.85f ? 2 : 3));
        b.halfSize = {dice_.range(2.3f, 3.4f), dice_.range(3.0f, 4.3f)};
        b.storyHeight = dice_.range(2.5f, 2.75f);
        const float ground = dice_.next();
        b.wall = ground < 0.3f ? WallLook::Stone : (ground < 0.52f ? WallLook::Brick : pickOf(kPlasters, dice_));
        b.upperWall = dice_.chance(0.8f) ? pickOf(kPlasters, dice_) : WallLook::Brick;
        if (b.stories == 1) b.upperWall = b.wall;
        b.timberFrame = dice_.chance(0.45f);
        b.roofLook = pickOf(kTiles, dice_);
        b.roof = b.halfSize.x > 3.1f && dice_.chance(0.5f) ? RoofShape::Hip : RoofShape::Gable;
        b.ridgeAlongDepth = b.roof == RoofShape::Gable && b.halfSize.x < 2.9f && dice_.chance(0.6f);
        b.jetty = b.stories > 1 && b.upperWall != WallLook::Brick && dice_.chance(0.5f) ? 0.35f : 0.0f;
        b.hasShutters = dice_.chance(0.5f);
        b.shutters = pickOf(kShutterColors, dice_);
        b.flowerBoxes = dice_.chance(0.4f);
        b.chimney = dice_.chance(0.55f);
        b.doorLook = static_cast<DoorLook>(dice_.pick(static_cast<int>(DoorLook::Count)));
        b.doorOffset = b.kind == BuildingKind::Shop || dice_.chance(0.5f)
                           ? (dice_.chance(0.5f) ? -1.0f : 1.0f) * (b.halfSize.x - 0.95f)
                           : 0.0f;
        return b;
    }

    Building tavern() {
        Building b;
        b.kind = BuildingKind::Tavern;
        b.stories = 2;
        b.halfSize = {dice_.range(4.4f, 4.9f), dice_.range(3.6f, 4.0f)};
        b.storyHeight = 2.8f;
        b.wall = dice_.chance(0.5f) ? WallLook::Stone : WallLook::Fieldstone;
        b.upperWall = pickOf(kPlasters, dice_);
        b.timberFrame = true;
        b.roof = RoofShape::Hip;
        b.roofLook = dice_.chance(0.5f) ? RoofLook::TileClay : (dice_.chance(0.5f) ? RoofLook::TileSlate : RoofLook::TileSky);
        b.chimney = true;
        b.hasShutters = true;
        b.shutters = pickOf(kShutterColors, dice_);
        b.flowerBoxes = true;
        b.doorLook = DoorLook::Wood;
        b.doorOffset = 0.0f;
        return b;
    }

    Building marketHall() {
        Building b;
        b.kind = BuildingKind::MarketHall;
        b.stories = 2;
        b.halfSize = {dice_.range(4.2f, 4.6f), dice_.range(3.0f, 3.4f)};
        b.storyHeight = 2.9f;
        b.wall = WallLook::Stone;
        b.upperWall = pickOf(kPlasters, dice_);
        b.timberFrame = true;
        b.roof = RoofShape::Hip;
        b.roofLook = dice_.chance(0.5f) ? RoofLook::TileSlate : RoofLook::TileClay;
        b.hasShutters = dice_.chance(0.5f);
        b.shutters = pickOf(kShutterColors, dice_);
        b.chimney = false;
        return b;
    }

    // --- huts ------------------------------------------------------------------------------------
    void hut() {
        const Vec2 c = s_.center;
        Building b;
        b.kind = BuildingKind::Hut;
        b.center = c;
        b.yaw = yawFacing(site_.facing) + dice_.range(-0.15f, 0.15f);
        b.stories = 1;
        b.storyHeight = 2.15f;
        b.halfSize = {dice_.range(1.9f, 2.4f), dice_.range(1.6f, 2.0f)};
        b.wall = b.upperWall = dice_.chance(0.7f) ? WallLook::Logs : WallLook::Planks;
        b.roofLook = dice_.chance(0.72f) ? RoofLook::Thatch : RoofLook::Shingles;
        b.roof = RoofShape::Gable;
        b.chimney = dice_.chance(0.5f);
        b.hasShutters = dice_.chance(0.35f);
        b.shutters = pickOf(kShutterColors, dice_);
        b.flowerBoxes = dice_.chance(0.2f);
        b.doorLook = dice_.chance(0.7f) ? DoorLook::Wood : static_cast<DoorLook>(1 + dice_.pick(3));
        b.doorOffset = dice_.chance(0.5f) ? 0.0f : (dice_.chance(0.5f) ? -0.55f : 0.55f);
        const int index = addBuilding(b, 2.0f, 5.0f);
        const Building& hut = s_.buildings[static_cast<std::size_t>(index)];
        const float hw = hut.halfSize.x, hd = hut.halfSize.y;

        // A trodden yard in front, and a path wandering off into the open.
        const Vec2 yard = toWorld(c, hut.yaw, {hut.doorOffset * 0.5f, -hd - 2.4f});
        s_.patches.push_back({yard, {2.4f, 2.0f}, hut.yaw, 1.2f, Paint::Path});
        Arm out = makeArm(toWorld(c, hut.yaw, {hut.doorOffset * 0.3f, -hd - 4.0f}),
                          std::atan2(hut.facing().y, hut.facing().x), 7.0f, 0.65f, 2, 0.35f);
        path(out, Paint::Path, 0.2f);
        s_.heart = yard;
        s_.heartRadius = 1.8f;
        s_.approach = toWorld(c, hut.yaw, {0.0f, -hd - 11.0f});

        const float side = dice_.chance(0.5f) ? -1.0f : 1.0f;
        if (dice_.chance(0.75f)) {
            tryProp(hut, PropKind::Woodpile, 0, {side * (hw + 0.56f), dice_.range(-0.3f, 0.5f)}, kPi * 0.5f, 0.42f, 0.9f);
        }
        if (dice_.chance(0.6f)) {
            const Vec2 p = toWorld(c, hut.yaw, {-side * dice_.range(1.3f, 2.0f), -hd - dice_.range(2.4f, 3.4f)});
            if (circleFree(p, 0.45f, true)) addProp(PropKind::Stump, 0, p, dice_.range(0.0f, kTwoPi), 0.45f);
        }
        if (dice_.chance(0.45f)) {
            const float x = hut.doorOffset + (hut.doorOffset > 0.0f ? -0.95f : 0.95f);
            const int variant = dice_.pick(2);
            const float turn = dice_.range(0.0f, kTwoPi);
            tryProp(hut, PropKind::Barrel, variant, {x, -hd - 0.48f}, turn, 0.36f, 0.36f);
        }
        if (dice_.chance(0.25f)) {
            tryProp(hut, PropKind::Bench, 0, {-side * (hw - 0.6f) * 0.5f, -hd - 0.45f}, 0.0f, 0.3f, 0.8f);
        }
        if (dice_.chance(0.35f)) garden(hut, 0);
        if (dice_.chance(0.15f)) {
            const Vec2 p = toWorld(c, hut.yaw, {-side * (hw + 3.2f), hd + 1.0f});
            if (circleFree(p, 1.1f)) addProp(PropKind::Haystack, 0, p, dice_.range(0.0f, kTwoPi), 1.1f);
        }
        if (dice_.chance(0.7f)) {
            const float turn = side > 0.0f ? kPi * 0.5f : -kPi * 0.5f;
            if (!tryChest(hut, {-side * (hw + 0.6f), hd - 0.55f}, turn, "hut_chest", "Old Chest")) {
                tryChest(hut, {0.0f, hd + 0.6f}, kPi, "hut_chest", "Old Chest");
            }
        }
        spot(SpotKind::Plaza, yard, hut.yaw + kPi);
        spot(SpotKind::Plaza, toWorld(yard, hut.yaw, {1.3f, 0.3f}), hut.yaw + kPi * 0.8f);
        spot(SpotKind::Plaza, toWorld(yard, hut.yaw, {-1.3f, 0.3f}), hut.yaw - kPi * 0.8f);
        s_.radius = 12.0f;  // the yard and the start of its path
        s_.influence = 22.0f;
    }

    // --- villages ----------------------------------------------------------------------------------
    void village() {
        const Vec2 c = s_.center;
        const float R = site_.radius;
        const float theta = dice_.range(0.0f, kTwoPi);
        const float green = dice_.range(4.6f, 5.6f);

        // The green: trodden earth around the well, flattened.
        s_.patches.push_back({c, {green, green}, theta, green * 0.55f, Paint::Path});
        s_.pads.push_back({c, {green, green}, theta, gentle(c), 0.8f, 5.0f, green * 1.5f + 6.0f});
        addProp(PropKind::Well, dice_.pick(4), c, theta, 1.5f);
        for (int k = 0; k < 4; ++k) {
            const Vec2 d = direction(theta + kPi * 0.25f + kPi * 0.5f * static_cast<float>(k));
            spot(SpotKind::Well, c + d * 1.9f, yawFacing(-d));
        }
        s_.heart = c;
        s_.heartRadius = green;

        // Roads: through the green, and a branch or two.
        std::vector<Arm> arms;
        const float start = green * 0.6f;
        const float roadLength = R + 14.0f;
        arms.push_back(makeArm(c + direction(theta) * start, theta, roadLength - start, 1.3f, 4, 0.2f));
        arms.push_back(makeArm(c + direction(theta + kPi) * start, theta + kPi, roadLength - start, 1.3f, 4, 0.2f));
        const float branchSide = dice_.chance(0.5f) ? 1.0f : -1.0f;
        if (site_.count >= 7) {
            const float a = theta + branchSide * (kPi * 0.5f + dice_.range(-0.3f, 0.3f));
            arms.push_back(makeArm(c + direction(a) * start, a, R + 8.0f - start, 1.1f, 3, 0.25f));
        }
        if (site_.count >= 10 && dice_.chance(0.6f)) {
            const float a = theta - branchSide * (kPi * 0.5f + dice_.range(-0.3f, 0.3f));
            arms.push_back(makeArm(c + direction(a) * start, a, R + 4.0f - start, 1.0f, 3, 0.25f));
        }
        for (const Arm& arm : arms) path(arm, Paint::Path, 0.35f);

        // Houses along the roads, facing them, nearest the green first.
        struct Slot {
            Building b;
            float order;
            int arm;
        };
        std::vector<Slot> slots;
        for (std::size_t ai = 0; ai < arms.size(); ++ai) {
            const Arm& arm = arms[ai];
            const float length = std::min(arm.length(), R);
            for (const float side : {-1.0f, 1.0f}) {
                float s = green * 0.5f + dice_.range(1.0f, 4.0f);
                while (s < length - 3.0f) {
                    Building b = villageHouse();
                    const Arm::Point q = arm.at(s + b.halfSize.x);
                    const Vec2 n = perpendicular(q.tangent) * side;
                    b.center = q.position + n * (arm.halfWidth + dice_.range(2.0f, 4.0f) + b.halfSize.y);
                    b.yaw = yawFacing(-n) + dice_.range(-0.07f, 0.07f);
                    slots.push_back({b, s + dice_.range(0.0f, 8.0f), static_cast<int>(ai)});
                    s += 2.0f * b.halfSize.x + dice_.range(3.0f, 7.0f);
                }
            }
        }
        std::sort(slots.begin(), slots.end(), [](const Slot& a, const Slot& b) { return a.order < b.order; });
        int placed = 0;
        for (const Slot& slot : slots) {
            if (placed >= site_.count) break;
            if (!buildingFits(slot.b, 3.0f, R, 1.4f)) continue;
            const int index = addBuilding(slot.b, kVillageMargin, kVillageBlend);
            ++placed;
            const Building& b = s_.buildings[static_cast<std::size_t>(index)];
            const Vec2 from = b.door() + b.facing() * 0.3f;
            const Vec2 to = arms[static_cast<std::size_t>(slot.arm)].closest(from);
            if (engine::length(to - from) < 9.0f && pathClear(from, to, index)) strip(from, to, 0.55f, 0.6f, Paint::Path);
        }
        // Any left over go around the green, facing it, with a path to it.
        for (int attempt = 0; attempt < 40 && placed < site_.count; ++attempt) {
            Building b = villageHouse();
            const float a = dice_.range(0.0f, kTwoPi);
            const Vec2 d = direction(a);
            b.center = c + d * dice_.range(green + 9.0f, R - 4.0f);
            b.yaw = yawFacing(-d) + dice_.range(-0.15f, 0.15f);
            if (!buildingFits(b, 3.0f, R, 1.4f)) continue;
            const Vec2 from = b.door() + b.facing() * 0.3f;
            const Vec2 to = c + engine::normalize(from - c) * (green - 0.5f);
            if (!pathClear(from, to, -1)) continue;
            addBuilding(b, kVillageMargin, kVillageBlend);
            ++placed;
            strip(from, to, 0.55f, 0.6f, Paint::Path);
        }

        // Things around the houses.
        for (std::size_t i = 0; i < s_.buildings.size(); ++i) {
            const Building b = s_.buildings[i];
            if (dice_.chance(0.45f)) garden(b, dice_.chance(0.5f) ? 1 : 0);
            houseClutter(b, 0.4f, 0.25f, 0.3f, 0.25f, 0.45f, "village_chest", "Village Chest");
            if (b.porch || b.flowerBoxes) {
                if (dice_.chance(0.5f)) {
                    tryProp(b, PropKind::Planter, dice_.pick(2), {b.doorOffset + 1.05f, -b.halfSize.y - 0.34f}, 0.0f, 0.24f,
                            0.5f);
                }
            }
        }

        // The green: benches, lamps and maybe a blossom tree, between the roads.
        const auto onRoad = [&](Vec2 p, float r) {
            for (const GroundStrip& s : s_.strips) {
                float half = 0.0f;
                if (stripDistance(s, p, &half) < half + r) return true;
            }
            return false;
        };
        for (int k = 0; k < 8; ++k) {
            const float a = theta + kPi * 0.125f + kPi * 0.25f * static_cast<float>(k);
            const Vec2 d = direction(a);
            if (k % 2 == 0) {
                const Vec2 p = c + d * (green - 0.9f);
                if (!onRoad(p, 1.0f) && dice_.chance(0.7f) && circleFree(p, 0.55f, true)) {
                    addProp(PropKind::Bench, 0, p, yawFacing(-d), 0.55f);
                    spot(SpotKind::Bench, c + d * (green - 1.6f), yawFacing(-d));
                }
            } else if (k == 1 || k == 5) {
                const Vec2 p = c + d * (green + 0.6f);
                if (!onRoad(p, 0.5f) && circleFree(p, 0.3f, true)) addProp(PropKind::LampPost, 0, p, a, 0.3f);
            } else if (k == 3 && dice_.chance(0.6f)) {
                const Vec2 p = c + d * (green + 3.2f);
                if (!onRoad(p, 2.0f) && circleFree(p, 2.0f)) {
                    addProp(PropKind::RoundTree, dice_.chance(0.6f) ? 3 : 0, p, a, 2.0f, 0.9f);
                }
            }
        }
        for (int k = 0; k < 6; ++k) {
            const Vec2 d = direction(theta + kTwoPi * static_cast<float>(k) / 6.0f + 0.3f);
            spot(SpotKind::Plaza, c + d * (green * 0.62f), yawFacing(d));
        }

        // Fields and haystacks out by the edge.
        float extent = green + 8.0f;
        for (const Building& b : s_.buildings) {
            extent = std::max(extent, engine::length(b.center - c) + engine::length(b.halfSize) + 2.0f);
        }
        const int fields = dice_.chance(0.6f) ? 1 + dice_.pick(2) : 0;
        for (int f = 0, tries = 0; f < fields && tries < 8; ++tries) {
            const Arm& arm = arms[static_cast<std::size_t>(dice_.pick(static_cast<int>(arms.size())))];
            const float side = dice_.chance(0.5f) ? -1.0f : 1.0f;
            const Vec2 half{dice_.range(3.0f, 4.5f), dice_.range(2.4f, 3.4f)};
            const float along = std::min(arm.length() - 4.0f, extent - green * 0.5f + dice_.range(-4.0f, 4.0f));
            const Arm::Point q = arm.at(along);
            const Vec2 n = perpendicular(q.tangent) * side;
            const Vec2 center = q.position + n * (arm.halfWidth + 1.8f + half.y);
            const float yaw = std::atan2(-q.tangent.y, q.tangent.x);
            if (engine::length(center - c) + engine::length(half) > R + 12.0f) continue;
            if (!rectFree(center, half + Vec2{0.8f, 0.8f}, yaw)) continue;
            const int crop = dice_.chance(0.5f) ? 1 : dice_.pick(4);
            const int fence = dice_.chance(0.5f) ? 0 : -1;
            cropBed(center, half, yaw, crop, fence, side > 0.0f ? 0 : 2);
            extent = std::max(extent, engine::length(center - c) + engine::length(half) + 1.0f);
            for (int h = 0; h < 2; ++h) {
                if (!dice_.chance(0.6f)) continue;
                const Vec2 p = center + rotate({(h == 0 ? 1.0f : -1.0f) * (half.x + 2.2f), dice_.range(-1.0f, 1.0f)}, yaw);
                if (circleFree(p, 1.1f)) addProp(PropKind::Haystack, 0, p, dice_.range(0.0f, kTwoPi), 1.1f);
            }
            ++f;
        }

        // Signposts where the roads leave, naming the village.
        s_.radius = extent;
        for (const Arm& arm : arms) {
            const float along = std::min(arm.length() - 2.0f, extent - green * 0.5f + 2.0f);
            const Arm::Point q = arm.at(along);
            const Vec2 p = q.position + perpendicular(q.tangent) * (arm.halfWidth + 0.8f);
            if (circleFree(p, 0.3f)) addProp(PropKind::Signpost, 0, p, std::atan2(-q.tangent.y, q.tangent.x), 0.3f);
            for (float s = green; s < along; s += 8.0f) {
                const Arm::Point r = arm.at(s);
                spot(SpotKind::Street, r.position, std::atan2(-r.tangent.x, -r.tangent.y));
            }
        }
        s_.approach = arms[0].at(std::min(arms[0].length(), extent + 2.0f)).position;
        float reach = extent;
        for (const GroundStrip& s : s_.strips) {
            reach = std::max({reach, engine::length(s.a - c) + s.halfWidthA, engine::length(s.b - c) + s.halfWidthB});
        }
        s_.influence = std::max(extent + 18.0f, reach + 4.0f);
    }

    // --- towns ---------------------------------------------------------------------------------------
    void town() {
        const Vec2 c = s_.center;
        const float R = site_.radius;
        const float theta = dice_.range(0.0f, kTwoPi);
        const float P = dice_.range(10.5f, 12.5f) + static_cast<float>(site_.count) * 0.04f;  // plaza half size
        const float W = 3.0f;  // street half width, sidewalks included: house fronts stand here
        constexpr float kUnder = 0.4f;  // the cobbles reach under the house plinths, so no grass shows between
        constexpr float kStreetGap = -kUnder - 0.05f, kPlazaGap = -2.0f * kUnder - 0.1f;
        const Vec2 axes[4] = {rotate({1, 0}, theta), rotate({0, 1}, theta), rotate({-1, 0}, theta), rotate({0, -1}, theta)};

        // The plaza: cobbles, flattened, the fountain (or a well) in the middle.
        s_.patches.push_back({c, {P + kUnder, P + kUnder}, theta, P * 0.3f, Paint::Cobble});
        s_.pads.push_back({c, {P, P}, theta, gentle(c), 1.0f, 7.0f, P * 1.5f + 8.1f});
        if (dice_.chance(0.75f)) {
            addProp(PropKind::Fountain, 0, c, theta, 2.2f);
        } else {
            addProp(PropKind::Well, dice_.pick(4), c, theta, 1.6f);
        }
        for (int k = 0; k < 6; ++k) {
            const Vec2 d = direction(kTwoPi * static_cast<float>(k) / 6.0f + theta);
            spot(SpotKind::Well, c + d * 2.5f, yawFacing(-d));
        }
        s_.heart = c;
        s_.heartRadius = P * 0.9f;

        // Streets out through the middle of each side (their far ends are set once the
        // town's size is known), and a ring street in bigger towns.
        std::array<std::size_t, 4> streets{};
        for (int k = 0; k < 4; ++k) {
            streets[static_cast<std::size_t>(k)] = s_.strips.size();
            strip(c + axes[k] * P, c + axes[k] * (R + 8.0f), W + kUnder, W + kUnder, Paint::Cobble, false);
        }
        const bool ring = site_.count >= 22;
        const float ringRadius = P + dice_.range(19.0f, 22.0f);
        std::vector<Vec2> ringPoints;
        if (ring) {
            for (int k = 0; k < 12; ++k) {
                ringPoints.push_back(toWorld(c, theta, direction(kTwoPi * (static_cast<float>(k) + 0.5f) / 12.0f) * ringRadius));
            }
            for (int k = 0; k < 12; ++k) {
                strip(ringPoints[static_cast<std::size_t>(k)], ringPoints[static_cast<std::size_t>((k + 1) % 12)], 2.3f + kUnder,
                      2.3f + kUnder, Paint::Cobble, false);
            }
        }

        // Stalls on the plaza, facing out toward the buildings.
        const int stalls = 3 + dice_.pick(4);
        const float stallAngles[] = {0.25f, 0.75f, 1.25f, 1.75f, 0.25f + 0.16f, 1.25f + 0.16f, 0.75f - 0.16f, 1.75f - 0.16f};
        for (int k = 0; k < stalls; ++k) {
            const Vec2 dLocal = direction(kPi * stallAngles[k]);
            const Vec2 d = rotate(dLocal, theta);
            const Vec2 p = c + d * (P * 0.64f);
            if (!circleFree(p, 1.4f, true)) continue;
            const float yaw = yawFacing(d);
            MarketStall stall;
            stall.position = p;
            stall.yaw = yaw;
            stall.vendor = toWorld(p, yaw, {0.0f, 0.75f});
            stall.customer = toWorld(p, yaw, {0.0f, -1.5f});
            stall.variant = dice_.pick(4);
            s_.stalls.push_back(stall);
            addProp(PropKind::MarketStall, stall.variant, p, yaw, 1.6f);
            spot(SpotKind::Vendor, stall.vendor, yaw);
        }
        // Benches between the fountain and the stalls, facing the fountain.
        for (int k = 0; k < 4; ++k) {
            const Vec2 d = rotate(direction(kPi * (0.25f + 0.5f * static_cast<float>(k)) + 0.5f), theta);
            const Vec2 p = c + d * 3.9f;
            if (dice_.chance(0.75f) && circleFree(p, 0.6f, true)) {
                addProp(PropKind::Bench, 0, p, yawFacing(-d), 0.6f);
                spot(SpotKind::Bench, c + d * 3.2f, yawFacing(-d));
            }
        }
        // Lamps in the plaza's corners.
        const float corner = P - P * 0.3f * 0.5f - 0.7f;
        for (const Vec2 l : {Vec2{corner, corner}, Vec2{-corner, corner}, Vec2{corner, -corner}, Vec2{-corner, -corner}}) {
            const Vec2 p = toWorld(c, theta, l);
            if (circleFree(p, 0.3f, true)) addProp(PropKind::LampPost, 0, p, theta, 0.3f);
        }

        // Buildings: first around the plaza (the tavern and the market hall among them),
        // then along the streets, always the free spot nearest the plaza next.
        int placed = 0;
        // The tavern and (in bigger towns) the market hall get the first free plaza slots,
        // town houses the rest. Slot k + 4h: plaza side k, left (h = 0) or right of its street.
        const auto frontage = [&](Building b, int slot) {
            const int k = slot % 4;
            const float h = slot < 4 ? -1.0f : 1.0f;
            const Vec2 out = axes[k], t = perpendicular(axes[k]);
            b.center = c + out * (P + 0.25f + b.halfSize.y) + t * (h * (W + 0.3f + b.halfSize.x));
            b.yaw = yawFacing(-out);
            if (!buildingFits(b, 0.8f, R, kStreetGap, kPlazaGap)) return false;
            addBuilding(b, kNoPad, 0.0f);
            ++placed;
            if (b.kind == BuildingKind::MarketHall) {
                s_.patches.push_back({b.center, b.halfSize + Vec2{0.3f, 0.3f}, b.yaw, 0.0f, Paint::Cobble});
                for (int i = 0; i < 3; ++i) {
                    const Vec2 under = toWorld(b.center, b.yaw, {(static_cast<float>(i) - 1.0f) * b.halfSize.x * 0.6f, 0.0f});
                    spot(SpotKind::Plaza, under, b.yaw + kPi);
                }
            }
            return true;
        };
        std::array<bool, 8> taken{};
        const int first = dice_.pick(8);
        for (const bool hall : {false, true}) {
            if (hall && site_.count < 18) continue;
            const Building special = hall ? marketHall() : tavern();
            for (int i = 0; i < 8; ++i) {
                const int slot = (first + i * 3 + (hall ? 4 : 0)) % 8;
                if (!taken[static_cast<std::size_t>(slot)] && frontage(special, slot)) {
                    taken[static_cast<std::size_t>(slot)] = true;
                    break;
                }
            }
        }
        for (int slot = 0; slot < 8 && placed < site_.count; ++slot) {
            if (taken[static_cast<std::size_t>(slot)]) continue;
            Building b = townHouse(P);
            b.halfSize.x = std::min(dice_.range(3.0f, 4.2f), (P - W) * 0.5f + 0.6f);
            b.stories = std::max(b.stories, 2);
            if (b.upperWall == b.wall && b.wall == WallLook::Stone) b.upperWall = pickOf(kPlasters, dice_);
            taken[static_cast<std::size_t>(slot)] = frontage(b, slot);
        }

        struct Row {
            Vec2 origin, dir;
            float halfWidth;
            float side;
            float cursor, end;
        };
        std::vector<Row> rows;
        for (int k = 0; k < 4; ++k) {
            for (const float side : {-1.0f, 1.0f}) rows.push_back({c, axes[k], W, side, P + 0.4f, R});
        }
        if (ring) {
            for (int k = 0; k < 12; ++k) {
                const Vec2 a = ringPoints[static_cast<std::size_t>(k)], b = ringPoints[static_cast<std::size_t>((k + 1) % 12)];
                const float len = engine::length(b - a);
                for (const float side : {-1.0f, 1.0f}) rows.push_back({a, (b - a) / len, 2.3f, side, 0.5f, len - 0.5f});
            }
        }
        while (placed < site_.count) {
            Row* next = nullptr;
            float nearest = 1e9f;
            for (Row& row : rows) {
                if (row.cursor >= row.end) continue;
                const float d = engine::length(row.origin + row.dir * row.cursor - c);
                if (d < nearest) {
                    nearest = d;
                    next = &row;
                }
            }
            if (!next) break;
            Row& row = *next;
            Building b = townHouse(nearest - P);
            const Vec2 n = perpendicular(row.dir) * row.side;
            b.center = row.origin + row.dir * (row.cursor + b.halfSize.x) + n * (row.halfWidth + 0.25f + b.halfSize.y);
            b.yaw = yawFacing(-n);
            if (buildingFits(b, 0.7f, R, kStreetGap, kPlazaGap)) {
                addBuilding(b, kNoPad, 0.0f);
                ++placed;
                row.cursor += 2.0f * b.halfSize.x + dice_.range(0.6f, 2.2f);
            } else {
                row.cursor += 1.2f;
            }
        }

        // Back gardens.
        for (std::size_t i = 0; i < s_.buildings.size(); ++i) {
            const Building b = s_.buildings[i];
            if (b.kind == BuildingKind::TownHouse && dice_.chance(0.3f)) garden(b, 1);
        }

        // The wall (or a fence in small towns) hugs the town: sector by sector it keeps a few
        // meters outside the buildings and gardens, smoothed into rounded bays. Gates where
        // the streets leave; the streets end there and go on as dirt roads.
        constexpr int kSectors = 36;
        std::array<float, kSectors> reach;
        reach.fill(P + 9.0f);
        const auto sectorOf = [&](Vec2 d) {
            const int i = static_cast<int>(std::floor(std::atan2(d.y, d.x) / kTwoPi * kSectors));
            return ((i % kSectors) + kSectors) % kSectors;
        };
        const auto cover = [&](Vec2 p, float extra) {
            const Vec2 d = p - c;
            float& r = reach[static_cast<std::size_t>(sectorOf(d))];
            r = std::max(r, engine::length(d) + extra);
        };
        for (const Building& b : s_.buildings) {
            for (const Vec2 point : corners(b)) cover(point, 3.5f);
        }
        for (const GroundPatch& g : s_.patches) {
            for (const Vec2 l : {Vec2{-1, -1}, Vec2{1, -1}, Vec2{1, 1}, Vec2{-1, 1}}) {
                cover(toWorld(g.center, g.yaw, {l.x * g.halfSize.x, l.y * g.halfSize.y}), 1.6f);
            }
        }
        for (const Vec2 p : ringPoints) cover(p, 3.5f);
        for (int pass = 0; pass < 3; ++pass) {  // no sudden drops between sectors
            const std::array<float, kSectors> was = reach;
            for (int i = 0; i < kSectors; ++i) {
                const float l = was[static_cast<std::size_t>((i + kSectors - 1) % kSectors)];
                const float r = was[static_cast<std::size_t>((i + 1) % kSectors)];
                float& here = reach[static_cast<std::size_t>(i)];
                here = std::max(here, std::max(l, r) - 3.5f);
            }
        }
        const auto sectorAngle = [&](int i) { return kTwoPi * (static_cast<float>(i) + 0.5f) / kSectors; };
        std::array<Vec2, kSectors> outline;
        for (int i = 0; i < kSectors; ++i) {
            outline[static_cast<std::size_t>(i)] = c + direction(sectorAngle(i)) * reach[static_cast<std::size_t>(i)];
        }
        // Where a street meets the outline.
        const auto gateDistance = [&](Vec2 axis) {
            float best = reach[0];
            for (int i = 0; i < kSectors; ++i) {
                const Vec2 a = outline[static_cast<std::size_t>(i)] - c;
                const Vec2 b = outline[static_cast<std::size_t>((i + 1) % kSectors)] - c;
                const Vec2 ab = b - a;
                const float denom = engine::dot(perpendicular(axis), ab);
                if (std::fabs(denom) < 1e-6f) continue;
                const float t = -engine::dot(perpendicular(axis), a) / denom;
                if (t < 0.0f || t > 1.0f) continue;
                const Vec2 hit = a + ab * t;
                if (engine::dot(hit, axis) > 0.0f) best = engine::length(hit);
            }
            return best;
        };
        std::array<float, 4> gates{};
        for (int k = 0; k < 4; ++k) gates[static_cast<std::size_t>(k)] = gateDistance(axes[k]);
        float wallRadius = 0.0f;
        for (const float r : reach) wallRadius = std::max(wallRadius, r);
        for (int k = 0; k < 4; ++k) {
            const float gate = gates[static_cast<std::size_t>(k)];
            GroundStrip& street = s_.strips[streets[static_cast<std::size_t>(k)]];
            street.b = c + axes[k] * (gate + 1.0f);
            Arm road = makeArm(c + axes[k] * (gate + 0.5f), std::atan2(axes[k].y, axes[k].x), 18.0f, 1.6f, 3, 0.18f);
            path(road, Paint::Path, 0.4f);
        }
        const bool stone = site_.count >= 22;
        const auto inGate = [&](Vec2 p, float pad) {
            for (int k = 0; k < 4; ++k) {
                const Vec2 d = p - c;
                const float across = std::fabs(engine::dot(d, perpendicular(axes[k])));
                if (engine::dot(d, axes[k]) > 0.0f && across < W + 0.6f + pad) return true;
            }
            return false;
        };
        const auto addRun = [&](Vec2 p0, Vec2 p1) {
            Building run;
            run.kind = stone ? BuildingKind::TownWall : BuildingKind::TownFence;
            run.center = (p0 + p1) * 0.5f;
            run.halfSize = {0.5f * engine::length(p1 - p0), stone ? 0.3f : 0.07f};
            run.yaw = std::atan2(-(p1 - p0).y, (p1 - p0).x);
            run.baseHeight = s_.baseHeight;
            run.stories = 1;
            run.storyHeight = stone ? 1.25f : 1.0f;
            run.wall = run.upperWall = WallLook::Fieldstone;
            run.detail = engine::hashCombine(site_.hash, 0x3a11u + static_cast<std::uint32_t>(s_.walls.size()));
            s_.walls.push_back(run);
        };
        // Each side of the outline, in pieces between the gates (walked in 25 cm steps).
        for (int i = 0; i < kSectors; ++i) {
            const Vec2 a = outline[static_cast<std::size_t>(i)], b = outline[static_cast<std::size_t>((i + 1) % kSectors)];
            const Vec2 ab = b - a;
            const int steps = std::max(1, static_cast<int>(std::ceil(engine::length(ab) / 0.25f)));
            int start = -1;
            for (int k = 0; k <= steps; ++k) {
                const bool open = inGate(a + ab * (static_cast<float>(k) / static_cast<float>(steps)), 0.0f);
                if (!open && start < 0) start = k;
                if ((open || k == steps) && start >= 0) {
                    const int end = open ? k - 1 : k;
                    if (end > start) {
                        addRun(a + ab * (static_cast<float>(start) / static_cast<float>(steps)),
                               a + ab * (static_cast<float>(end) / static_cast<float>(steps)));
                    }
                    start = -1;
                }
            }
        }
        for (int k = 0; k < 4; ++k) {
            const float gate = gates[static_cast<std::size_t>(k)];
            const Vec2 t = perpendicular(axes[k]);
            const Vec2 sign = c + axes[k] * (gate + 3.5f) + t * (W * 0.55f + 1.0f);
            if (circleFree(sign, 0.3f)) addProp(PropKind::Signpost, 0, sign, std::atan2(-axes[k].y, axes[k].x), 0.3f);
        }

        // Street lamps, blossom trees at the plaza corners, clutter by the doors, chests.
        std::vector<Vec2> doors;
        for (const Building& b : s_.buildings) doors.push_back(b.doorFront(0.6f));
        const auto nearDoor = [&](Vec2 p) {
            return std::any_of(doors.begin(), doors.end(), [&](Vec2 d) { return engine::length(d - p) < 1.6f; });
        };
        for (int k = 0; k < 4; ++k) {
            const Vec2 t = perpendicular(axes[k]);
            int n = 0;
            for (float s = P + 7.0f; s < gates[static_cast<std::size_t>(k)] - 2.0f; s += 15.0f, ++n) {
                const Vec2 p = c + axes[k] * s + t * ((n % 2 == 0 ? 1.0f : -1.0f) * (W - 0.45f));
                if (!nearDoor(p) && circleFree(p, 0.3f, true)) addProp(PropKind::LampPost, 0, p, theta, 0.3f);
                spot(SpotKind::Street, c + axes[k] * s, yawFacing(axes[k]));
            }
        }
        for (const Vec2 l : {Vec2{1, 1}, Vec2{-1, 1}, Vec2{1, -1}, Vec2{-1, -1}}) {
            const Vec2 p = toWorld(c, theta, l * (P + 0.8f));
            if (circleFree(p, 1.8f)) {
                const int variant = dice_.chance(0.6f) ? 3 : 0;
                addProp(PropKind::RoundTree, variant, p, dice_.range(0.0f, kTwoPi), 1.8f, 0.85f);
            }
        }
        for (std::size_t i = 0; i < s_.buildings.size(); ++i) {
            const Building b = s_.buildings[i];
            const float hd = b.halfSize.y;
            if (b.kind == BuildingKind::Tavern) {
                for (const float x : {-1.0f, 1.0f}) {
                    const int variant = dice_.pick(2);
                    const float along = x * (1.4f + dice_.range(0.0f, 0.6f));
                    const float turn = dice_.range(0.0f, kTwoPi);
                    tryProp(b, PropKind::Barrel, variant, {along, -hd - 0.48f}, turn, 0.36f, 0.4f, true);
                }
                tryProp(b, PropKind::Bench, 0, {b.halfSize.x - 1.5f, -hd - 0.45f}, 0.0f, 0.3f, 0.8f, true);
                if (!tryChest(b, {b.halfSize.x + 0.6f, hd - 0.8f}, -kPi * 0.5f, "town_chest", "Tavern Chest")) {
                    tryChest(b, {-b.halfSize.x - 0.6f, hd - 0.8f}, kPi * 0.5f, "town_chest", "Tavern Chest");
                }
            } else if (b.kind == BuildingKind::Shop) {
                const float x = b.doorOffset > 0.0f ? b.doorOffset - 1.4f : b.doorOffset + 1.4f;
                const int variant = dice_.pick(3);
                const float turn = dice_.range(-0.15f, 0.15f);
                tryProp(b, PropKind::Crate, variant, {x, -hd - 0.6f}, turn, 0.5f, 0.6f, true);
                if (dice_.chance(0.5f)) {
                    tryProp(b, PropKind::Barrel, dice_.pick(2), {x + (x > 0 ? 1.0f : -1.0f), -hd - 0.48f}, 0.0f, 0.36f, 0.4f,
                            true);
                }
            } else if (b.kind != BuildingKind::MarketHall) {
                if (b.flowerBoxes && dice_.chance(0.5f)) {
                    const float x = b.doorOffset + (b.doorOffset > 0.0f ? -1.05f : 1.05f);
                    tryProp(b, PropKind::Planter, dice_.pick(2), {x, -hd - 0.34f}, 0.0f, 0.24f, 0.5f, true);
                }
                if (dice_.chance(0.2f)) {
                    tryChest(b, {dice_.range(-0.4f, 0.4f) * b.halfSize.x, hd + 0.6f}, kPi, "town_chest", "Town Chest");
                }
                if (dice_.chance(0.25f)) {
                    const float x = b.halfSize.x * (dice_.chance(0.5f) ? 1.0f : -1.0f) * 0.8f;
                    tryProp(b, PropKind::Barrel, dice_.pick(2), {x, hd + 0.5f}, 0.0f, 0.36f, 0.4f);
                }
            }
        }

        // Trees in the yards between the streets.
        for (int attempt = 0; attempt < 40; ++attempt) {
            const float a = dice_.range(0.0f, kTwoPi);
            const float out = reach[static_cast<std::size_t>(sectorOf(direction(a)))] - 3.0f;
            const Vec2 p = c + direction(a) * dice_.range(P + 6.0f, out);
            if (circleFree(p, 2.3f)) {
                const int variant = dice_.chance(0.35f) ? 3 : dice_.pick(3);
                const float turn = dice_.range(0.0f, kTwoPi);
                addProp(PropKind::RoundTree, variant, p, turn, 2.3f, dice_.range(0.8f, 1.0f));
            }
        }

        // People on the plaza, around its middle and its edge, away from stalls and benches.
        for (const auto& [radius, count] : {std::pair{0.42f * P, 8}, std::pair{0.88f * P, 12}}) {
            for (int k = 0; k < count; ++k) {
                const Vec2 d = rotate(direction(kTwoPi * (static_cast<float>(k) + 0.25f) / static_cast<float>(count)), theta);
                const Vec2 p = c + d * radius;
                const bool free = std::none_of(blockers_.begin(), blockers_.end(),
                                               [&](const Blocker& b) { return engine::length(b.center - p) < b.radius + 0.6f; });
                if (free) spot(SpotKind::Plaza, p, yawFacing(d));
            }
        }
        s_.radius = wallRadius + 1.0f;
        s_.influence = wallRadius + 22.0f;
        s_.approach = c + axes[0] * (wallRadius + 6.0f);
    }

public:
    // --- crafting stations: a pass of its own, after the layout ---------------------------------
    // Towns get a smithy corner (a furnace and an anvil side by side) beside a shop, or else
    // beside a building near the plaza; villages a workbench beside a house and maybe a
    // campfire at the edge of the green. Its own dice, and it only appends to
    // Settlement::stations: the rest of the settlement is what the layout made, whatever this
    // pass does. Stations keep clear of buildings, walls, paths (towns may use the cobbles),
    // props, chests, doors, spots, and every straight walk villagers take between spots.
    void stations() {
        Dice dice{engine::hashCombine(site_.hash, 0x57a7105u)};
        for (const SettlementSpot& spot : s_.spots) {
            if (spot.kind != SpotKind::Vendor) walkSpots_.push_back(spot.position);
        }
        walkKnown_.assign(walkSpots_.size() * walkSpots_.size(), -1);
        if (site_.kind == SettlementKind::Town) {
            smithy(dice);
        } else if (site_.kind == SettlementKind::Village) {
            villageStations(dice);
        }
    }

private:
    static constexpr float kWalkReach = 24.0f;  // villagers link spots this far apart (npc/villagers.cpp)

    // Whether villagers walk straight from spot i to spot j: close enough, and clear of
    // buildings, walls and solid props. A little more lenient than the villagers' own test,
    // so every walk they take counts here.
    bool walks(std::size_t i, std::size_t j) {
        signed char& known = walkKnown_[i * walkSpots_.size() + j];
        if (known >= 0) return known == 1;
        constexpr float kClearance = 0.3f;
        const Vec2 a = walkSpots_[i], b = walkSpots_[j];
        bool clear = true;
        for (const auto* list : {&s_.buildings, &s_.walls}) {
            for (const Building& o : *list) {
                clear = clear && segmentRectDistance(a, b, o.center, o.halfSize, o.yaw) >= kClearance;
            }
        }
        for (std::size_t k = 0; k < s_.props.size() && clear; ++k) {
            const SettlementProp& prop = s_.props[k];
            PropInstance instance;
            instance.kind = prop.kind;
            instance.variant = prop.variant;
            instance.position = {prop.position.x, 0.0f, prop.position.y};
            instance.yaw = prop.yaw;
            instance.scale = prop.scale;
            const std::optional<Collider> c = propCollider(instance);
            if (!c) continue;
            if (c->shape == Collider::Shape::Circle) {
                const Vec2 ab = b - a;
                const float t = engine::clamp(engine::dot(c->center - a, ab) / std::max(engine::dot(ab, ab), 1e-6f), 0.0f, 1.0f);
                clear = engine::length(c->center - (a + ab * t)) >= c->radius + kClearance;
            } else {
                clear = segmentRectDistance(a, b, c->center, c->halfExtents, c->yaw) >= kClearance;
            }
        }
        known = clear ? 1 : 0;
        walkKnown_[j * walkSpots_.size() + i] = known;
        return clear;
    }

    // Whether a round thing of `radius` at p stands in the way of a villagers' walk.
    bool onWalk(Vec2 p, float radius) {
        constexpr float kMargin = 0.75f;  // their clearance and body, and a little room
        for (std::size_t i = 0; i < walkSpots_.size(); ++i) {
            for (std::size_t j = i + 1; j < walkSpots_.size(); ++j) {
                const Vec2 a = walkSpots_[i], ab = walkSpots_[j] - a;
                const float len2 = engine::dot(ab, ab);
                if (len2 > kWalkReach * kWalkReach || len2 < 0.25f) continue;
                const float t = engine::clamp(engine::dot(p - a, ab) / len2, 0.0f, 1.0f);
                if (engine::length(p - (a + ab * t)) >= radius + kMargin) continue;
                if (walks(i, j)) return true;
            }
        }
        return false;
    }

    // Room for a station of `radius` at p whose user stands at `front`.
    bool stationFits(Vec2 p, float radius, Vec2 front, bool onPaint) {
        if (!circleFree(p, radius, onPaint) || !circleFree(front, 0.35f, true)) return false;
        if (raw(p) < kSeaLevel + 1.0f || raw(front) < kSeaLevel + 1.0f) return false;
        if (std::fabs(gentle(p) - gentle(front)) > 0.6f) return false;
        for (const Building& w : s_.walls) {
            if (w.distance(p) < radius + 0.8f || w.distance(front) < 0.6f) return false;
        }
        for (const Building& b : s_.buildings) {
            if (engine::length(b.doorFront(0.6f) - p) < radius + 1.8f) return false;
            if (b.distance(front) < 0.45f) return false;
        }
        for (const SettlementSpot& spot : s_.spots) {
            if (engine::length(spot.position - p) < radius + 1.0f) return false;
        }
        for (const SettlementChest& chest : s_.chests) {
            if (engine::length(chest.position - p) < radius + 1.0f) return false;
        }
        return !onWalk(p, radius) && !onWalk(front, 0.3f);
    }

    void addStation(PropKind kind, Vec2 p, float yaw, float block) {
        s_.stations.push_back({kind, 0, p, yaw, 1.0f});
        blockers_.push_back({p, block});
    }

    // Places along a building's walls where a station can stand with its back to the wall:
    // the two sides from front to back, then the back. `outward` is the way it faces.
    struct WallSpot {
        Vec2 position, outward, along;  // along: the wall's direction (a second station goes there)
    };
    std::vector<WallSpot> wallSpots(const Building& b, float off, Dice& dice) const {
        std::vector<WallSpot> spots;
        const float hx = b.halfSize.x, hy = b.halfSize.y;
        const float first = dice.chance(0.5f) ? 1.0f : -1.0f;
        for (const float side : {first, -first}) {
            for (float z = -hy + 0.9f; z <= hy - 0.9f; z += 0.8f) {
                spots.push_back({toWorld(b.center, b.yaw, {side * (hx + off), z}), rotate({side, 0.0f}, b.yaw),
                                 rotate({0.0f, 1.0f}, b.yaw)});
            }
        }
        for (float x = -hx + 1.0f; x <= hx - 1.0f; x += 0.8f) {
            spots.push_back({toWorld(b.center, b.yaw, {x, hy + off}), rotate({0.0f, 1.0f}, b.yaw), rotate({1.0f, 0.0f}, b.yaw)});
        }
        return spots;
    }

    // A furnace and an anvil side by side against a wall, as near the plaza as there's room:
    // beside a shop if one is about as near, else beside any town house or the tavern.
    void smithy(Dice& dice) {
        std::vector<std::size_t> order;
        for (std::size_t i = 0; i < s_.buildings.size(); ++i) {
            const BuildingKind k = s_.buildings[i].kind;
            if (k == BuildingKind::Shop || k == BuildingKind::TownHouse || k == BuildingKind::Tavern) order.push_back(i);
        }
        const auto rank = [&](std::size_t i) {
            const Building& b = s_.buildings[i];
            return engine::length(b.center - s_.center) - (b.kind == BuildingKind::Shop ? 12.0f : 0.0f);
        };
        std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return rank(a) < rank(b); });
        constexpr float kFurnace = 0.9f, kAnvil = 0.6f, kApart = 2.3f;
        for (const std::size_t i : order) {
            const Building b = s_.buildings[i];
            for (const WallSpot& w : wallSpots(b, 1.05f, dice)) {
                const Vec2 furnace = w.position;
                const Vec2 anvil = w.position + w.along * kApart;
                const float yaw = yawFacing(w.outward);
                if (b.distance(anvil) < 0.5f) continue;
                if (!stationFits(furnace, kFurnace, furnace + w.outward * 1.5f, true)) continue;
                if (!stationFits(anvil, kAnvil, anvil + w.outward * 1.3f, true)) continue;
                addStation(PropKind::Furnace, furnace, yaw, kFurnace);
                addStation(PropKind::Anvil, anvil, yaw, kAnvil);
                return;
            }
        }
    }

    // A workbench beside a house, and maybe a campfire at the green's edge (else in a yard).
    void villageStations(Dice& dice) {
        std::vector<std::size_t> order(s_.buildings.size());
        for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
        std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
            return engine::length(s_.buildings[a].center - s_.center) < engine::length(s_.buildings[b].center - s_.center);
        });
        constexpr float kBench = 0.85f, kFire = 0.6f;
        bool placed = false;
        for (std::size_t n = 0; n < order.size() && !placed; ++n) {
            const Building b = s_.buildings[order[n]];
            for (const WallSpot& w : wallSpots(b, 0.95f, dice)) {
                if (!stationFits(w.position, kBench, w.position + w.outward * 1.4f, false)) continue;
                addStation(PropKind::Workbench, w.position, yawFacing(w.outward), kBench);
                placed = true;
                break;
            }
        }
        if (!dice.chance(0.65f)) return;
        const float green = s_.heartRadius;
        const float start = dice.range(0.0f, kTwoPi);
        for (int k = 0; k < 16; ++k) {
            const Vec2 d = direction(start + kTwoPi * static_cast<float>(k) / 16.0f);
            const Vec2 p = s_.heart + d * (green + 2.6f);
            if (!fireFits(p, kFire, -d)) continue;
            addStation(PropKind::Campfire, p, yawFacing(-d), kFire + 0.4f);
            return;
        }
        for (int attempt = 0; attempt < 24; ++attempt) {
            const Vec2 d = direction(dice.range(0.0f, kTwoPi));
            const Vec2 p = s_.heart + d * dice.range(green + 4.0f, std::max(green + 5.0f, s_.radius - 2.0f));
            if (!fireFits(p, kFire, -d)) continue;
            addStation(PropKind::Campfire, p, yawFacing(-d), kFire + 0.4f);
            return;
        }
    }

    // Room for a campfire: as for any station, and well away from walls and roofs.
    bool fireFits(Vec2 p, float radius, Vec2 toward) {
        for (const Building& b : s_.buildings) {
            if (b.distance(p) < 3.0f) return false;
        }
        return stationFits(p, radius, p + toward * 1.4f, false);
    }

    std::uint32_t seed_;
    const Site& site_;
    Settlement& s_;
    Dice dice_;
    std::vector<Blocker> blockers_;
    std::vector<Vec2> walkSpots_;         // the spots villagers walk between (stations pass)
    std::vector<signed char> walkKnown_;  // walks(i, j) once known: -1 not yet, 0 no, 1 yes
};

}  // namespace

void layoutSettlement(std::uint32_t seed, const Site& site, Settlement& out) {
    Layout layout(seed, site, out);
    layout.run();
    layout.stations();  // after everything else, with dice of its own: it changes nothing above
}

}  // namespace rpg::settlement
