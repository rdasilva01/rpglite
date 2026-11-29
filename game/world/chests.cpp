#include "game/world/chests.h"

#include <algorithm>
#include <array>
#include <cmath>

#include "engine/gfx/shader.h"
#include "engine/math/hash.h"
#include "engine/math/mat4.h"
#include "engine/math/scalar.h"
#include "game/items/items.h"
#include "game/items/loot.h"
#include "game/palette.h"
#include "game/world/settlements.h"

namespace rpg {
namespace {

using engine::MeshData;
using engine::Surface;
using engine::Vec2;
using engine::Vec3;

constexpr float kTreasureChance = 0.1f;   // of the chunks in forest land
constexpr float kChunkMargin = 6.0f;      // treasure stays this far inside its chunk
constexpr float kClearance = 1.0f;        // from colliders (trunks, rocks)
constexpr float kBushClearance = 1.5f;
constexpr float kLidOverhang = 0.012f;

Surface paint(Pal entry) {
    return engine::flatSurface(engine::toRgba8(color(entry)));
}

struct ChestLook {
    Surface wood, trim, lock, ink, inside;
};

ChestLook chestLook(const MaterialLookup& layerOf) {
    const int planks = layerOf ? layerOf("planks") : -1;
    return {planks >= 0 ? engine::texturedSurface(planks, 0.5f) : paint(Pal::Bark), paint(Pal::Umber),
            paint(Pal::Yellow), paint(Pal::Black), paint(Pal::Black)};
}

// A quad whose winding is fixed so it faces away from `inside`. Corner order a-b runs
// along the texture's u (keep it along x so planks run lengthwise).
void outwardQuad(MeshData& m, Vec3 inside, Vec3 a, Vec3 b, Vec3 c, Vec3 d, const Surface& s) {
    const Vec3 n = engine::cross(b - a, d - a);
    if (engine::dot(n, (a + b + c + d) * 0.25f - inside) >= 0.0f) {
        m.addQuad(a, b, c, d, s);
    } else {
        m.addQuad(b, a, d, c, s);
    }
}

void outwardTriangle(MeshData& m, Vec3 inside, Vec3 a, Vec3 b, Vec3 c, const Surface& s) {
    const Vec3 n = engine::cross(b - a, c - a);
    if (engine::dot(n, (a + b + c) / 3.0f - inside) >= 0.0f) {
        m.addTriangle(a, b, c, s);
    } else {
        m.addTriangle(a, c, b, s);
    }
}

// A convex profile in the (z, y) plane extruded along x from x0 to x1, closed at both ends.
void addPrism(MeshData& m, std::span<const Vec2> profile, float x0, float x1, const Surface& sides,
              const Surface& ends) {
    Vec2 c{};
    for (const Vec2 p : profile) c += p;
    c = c / static_cast<float>(profile.size());
    const Vec3 inside{0.5f * (x0 + x1), c.y, c.x};
    for (std::size_t i = 0; i < profile.size(); ++i) {
        const Vec2 p = profile[i], q = profile[(i + 1) % profile.size()];
        outwardQuad(m, inside, {x0, p.y, p.x}, {x1, p.y, p.x}, {x1, q.y, q.x}, {x0, q.y, q.x}, sides);
    }
    for (const float x : {x0, x1}) {
        const Vec3 center{x, c.y, c.x};
        for (std::size_t i = 0; i < profile.size(); ++i) {
            const Vec2 p = profile[i], q = profile[(i + 1) % profile.size()];
            outwardTriangle(m, inside, center, {x, p.y, p.x}, {x, q.y, q.x}, ends);
        }
    }
}

// The lid's cross-section in hinge space: z from 0 (the back) to -depth (the front), a
// box with its top edges beveled.
std::array<Vec2, 6> lidProfile(float grow) {
    const float d = 2.0f * (kChestHalfDepth + kLidOverhang);
    const float h = kChestHeight - kChestBodyHeight;
    return {{{grow, -grow},
             {-d - grow, -grow},
             {-d - grow, 0.45f * h},
             {-d + 0.12f, h + grow},
             {-0.12f, h + grow},
             {grow, 0.45f * h}}};
}

float easeLid(float t) {
    t = engine::clamp(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

}  // namespace

std::uint64_t chestId(std::string_view kind, std::int32_t a, std::int32_t b, std::uint32_t index) {
    const std::uint32_t h = engine::hashCombine(
        engine::hashCombine(engine::hashString(kind), static_cast<std::uint32_t>(a)), static_cast<std::uint32_t>(b));
    const std::uint32_t lo = engine::hashCombine(h, index);
    const std::uint32_t hi = engine::hashCombine(lo, 0xc4e57u);
    const std::uint64_t id = (static_cast<std::uint64_t>(hi) << 32) | lo;
    return id ? id : 1;
}

Chest& Chests::place(const ChestPlacement& placement) {
    const auto [it, inserted] = chests_.try_emplace(placement.id);
    if (inserted) it->second.placement = placement;
    return it->second;
}

Chest* Chests::find(std::uint64_t id) {
    const auto found = chests_.find(id);
    return found == chests_.end() ? nullptr : &found->second;
}

const Chest* Chests::find(std::uint64_t id) const {
    const auto found = chests_.find(id);
    return found == chests_.end() ? nullptr : &found->second;
}

Container& Chests::contents(Chest& chest, const ItemDb& db, const LootTables& loot, std::uint32_t worldSeed) {
    if (!chest.filled) {
        chest.filled = true;
        chest.contents = Container(chest.placement.slots);
        if (const LootTable* table = loot.find(chest.placement.lootTable)) {
            const std::uint64_t id = chest.placement.id;
            const std::uint32_t seed =
                engine::hashCombine(engine::hashCombine(worldSeed, static_cast<std::uint32_t>(id)),
                                    static_cast<std::uint32_t>(id >> 32));
            scatterInto(chest.contents, rollLoot(*table, seed), db, seed);
        }
    }
    return chest.contents;
}

Chest& Chests::restore(const ChestPlacement& placement, Container contents, bool filled) {
    Chest& chest = chests_[placement.id];
    chest.placement = placement;
    chest.contents = std::move(contents);
    chest.filled = filled;
    chest.open = false;
    chest.lid = chest.prevLid = 0.0f;
    return chest;
}

void Chests::setOpen(std::uint64_t id, bool open) {
    if (Chest* chest = find(id)) chest->open = open;
}

void Chests::tick(float dt) {
    for (auto& [id, chest] : chests_) {
        chest.prevLid = chest.lid;
        const float target = chest.open ? 1.0f : 0.0f;
        const float step = kLidSpeed * dt;
        chest.lid = chest.lid < target ? std::min(target, chest.lid + step) : std::max(target, chest.lid - step);
    }
}

void Chests::near(Vec3 point, float radius, std::vector<const Chest*>& out) const {
    for (const auto& [id, chest] : chests_) {
        const Vec3 p = chest.placement.position;
        if (std::hypot(p.x - point.x, p.z - point.z) <= radius) out.push_back(&chest);
    }
}

void Chests::collidersNear(float x, float z, float radius, std::vector<Collider>& out) const {
    const float reach = std::hypot(kChestHalfWidth, kChestHalfDepth);
    for (const auto& [id, chest] : chests_) {
        const Vec3 p = chest.placement.position;
        if (std::hypot(p.x - x, p.z - z) <= radius + reach) out.push_back(chestCollider(chest.placement));
    }
}

Collider chestCollider(const ChestPlacement& placement) {
    const Vec3 p = placement.position;
    Collider c = Collider::box({p.x, p.z}, {kChestHalfWidth, kChestHalfDepth}, placement.yaw);
    c.bottom = p.y - 0.5f;
    c.top = p.y + kChestHeight;
    return c;
}

float chestBaseHeight(const SurfaceFn& ground, Vec2 center, float yaw) {
    const float c = std::cos(yaw), s = std::sin(yaw);
    float lowest = ground(center.x, center.y).height;
    for (const float lx : {-kChestHalfWidth, kChestHalfWidth}) {
        for (const float lz : {-kChestHalfDepth, kChestHalfDepth}) {
            // rotationY: local (x, z) -> (c*x + s*z, -s*x + c*z)
            lowest = std::min(lowest, ground(center.x + c * lx + s * lz, center.y - s * lx + c * lz).height);
        }
    }
    return lowest - 0.02f;
}

std::optional<ChestPlacement> treasureChestFor(const ChunkGround& ground, std::span<const PropInstance> props) {
    const ChunkCoord coord = ground.coord();
    std::uint32_t state = engine::hash2(coord.x, coord.z, engine::hashCombine(ground.seed(), 0xc4e57u));
    const auto next = [&] {
        state = engine::hash32(state + 0x9e3779b9U);
        return engine::unitFloat(state);
    };
    if (next() >= kTreasureChance) return std::nullopt;

    const SurfaceFn surface = [&](float x, float z) {
        const ChunkGround::Sample s = ground.sample(x, z);
        return SurfacePoint{s.height, s.normal};
    };
    const float span = kChunkSize - 2.0f * kChunkMargin;
    for (int attempt = 0; attempt < 16; ++attempt) {
        const float x = ground.originX() + kChunkMargin + next() * span;
        const float z = ground.originZ() + kChunkMargin + next() * span;
        const float yaw = next() * engine::kTwoPi;
        if (forestRegion(ground.seed(), x, z) < 0.5f) continue;
        if (settlementGroundAt(ground.seed(), x, z) != SettlementGround::Wild) continue;
        const ChunkGround::Sample s = ground.sample(x, z);
        if ((s.ground != Ground::Grass && s.ground != Ground::Dirt) || s.height < kSeaLevel + 1.5f || s.normal.y < 0.9f) {
            continue;
        }
        const bool clear = std::none_of(props.begin(), props.end(), [&](const PropInstance& prop) {
            const float d = std::hypot(prop.position.x - x, prop.position.z - z);
            if (const std::optional<Collider> c = propCollider(prop)) {
                const float reach = c->shape == Collider::Shape::Circle ? c->radius : engine::length(c->halfExtents);
                return d < reach + kClearance + kChestHalfWidth;
            }
            return prop.kind == PropKind::Bush && d < kBushClearance * prop.scale + kChestHalfWidth;
        });
        if (!clear) continue;
        ChestPlacement p;
        p.id = chestId("treasure", coord.x, coord.z, 0);
        p.position = {x, chestBaseHeight(surface, {x, z}, yaw), z};
        p.yaw = yaw;
        p.lootTable = "treasure_chest";
        p.name = "Treasure Chest";
        return p;
    }
    return std::nullopt;
}

std::vector<ChestPlacement> settlementChestsFor(const ChunkGround& ground) {
    std::vector<ChestPlacement> out;
    const SurfaceFn surface = [&](float x, float z) {
        const ChunkGround::Sample s = ground.sample(x, z);
        return SurfacePoint{s.height, s.normal};
    };
    for (const SettlementPtr& s : settlementsInChunk(ground.seed(), ground.coord())) {
        for (std::size_t i = 0; i < s->chests.size(); ++i) {
            const SettlementChest& chest = s->chests[i];
            if (chunkAt(chest.position.x, chest.position.y) != ground.coord()) continue;
            ChestPlacement p;
            p.id = chestId(settlementKindName(s->kind), s->cellX(), s->cellZ(), static_cast<std::uint32_t>(i));
            p.position = {chest.position.x, chestBaseHeight(surface, chest.position, chest.yaw), chest.position.y};
            p.yaw = chest.yaw;
            p.lootTable = chest.lootTable;
            p.name = chest.name;
            out.push_back(std::move(p));
        }
    }
    return out;
}

// --- model ------------------------------------------------------------------------------

MeshData ChestModel::bodyMesh(const MaterialLookup& layerOf) {
    const ChestLook look = chestLook(layerOf);
    const float w = kChestHalfWidth, d = kChestHalfDepth, h = kChestBodyHeight;
    MeshData m;
    m.addBox({0.0f, 0.5f * h - 0.002f, 0.0f}, {w, 0.5f * h - 0.002f, d}, look.wood);  // under the rim's top
    // Dark trim: corner posts, a bottom band and a rim under the lid.
    const float post = 0.035f, out = 0.012f;
    for (const float sx : {-1.0f, 1.0f}) {
        for (const float sz : {-1.0f, 1.0f}) {
            m.addBox({sx * (w - post + out), 0.5f * h, sz * (d - post + out)}, {post, 0.5f * h, post}, look.trim);
        }
    }
    m.addBox({0.0f, 0.03f, 0.0f}, {w + out, 0.03f, d + out}, look.trim);
    m.addBox({0.0f, h - 0.025f, 0.0f}, {w + out, 0.025f, d + out}, look.trim);
    // The inside, seen when the lid is open: a dark floor just under the rim.
    const float wall = 0.035f;
    m.addQuad({-w + wall, h + 0.002f, d - wall}, {w - wall, h + 0.002f, d - wall}, {w - wall, h + 0.002f, -d + wall},
              {-w + wall, h + 0.002f, -d + wall}, look.inside);
    // The lock plate below the lid's hasp, with a keyhole.
    m.addBox({0.0f, h - 0.075f, -d - 0.016f}, {0.065f, 0.06f, 0.012f}, look.lock);
    m.addBox({0.0f, h - 0.085f, -d - 0.03f}, {0.014f, 0.03f, 0.004f}, look.ink);
    return m;
}

MeshData ChestModel::lidMesh(const MaterialLookup& layerOf) {
    const ChestLook look = chestLook(layerOf);
    const float w = kChestHalfWidth + kLidOverhang;
    MeshData m;
    const std::array<Vec2, 6> lid = lidProfile(0.0f);
    addPrism(m, lid, -w, w, look.wood, look.wood);
    // Two bands over the lid, standing out a little, and the hasp at the front.
    const std::array<Vec2, 6> band = lidProfile(0.012f);
    for (const float x : {-0.27f, 0.27f}) addPrism(m, band, x - 0.035f, x + 0.035f, look.trim, look.trim);
    const float front = -2.0f * (kChestHalfDepth + kLidOverhang);
    m.addBox({0.0f, 0.02f, front - 0.014f}, {0.045f, 0.05f, 0.012f}, look.lock);
    return m;
}

void ChestModel::build(const MaterialLookup& layerOf) {
    body_.upload(bodyMesh(layerOf));
    lid_.upload(lidMesh(layerOf));
}

void ChestModel::draw(GLint modelLocation, const Chests& chests, float alpha, Vec3 eye, float maxDistance) const {
    chests.forEach([&](const Chest& chest) {
        const Vec3 p = chest.placement.position;
        if (std::hypot(p.x - eye.x, p.z - eye.z) > maxDistance) return;
        const engine::Mat4 base = engine::translation(p) * engine::rotationY(chest.placement.yaw);
        engine::setUniform(modelLocation, base);
        body_.draw();
        const float open = easeLid(engine::lerp(chest.prevLid, chest.lid, alpha)) * kChestLidOpenAngle;
        engine::setUniform(modelLocation, base *
                                              engine::translation({0.0f, kChestBodyHeight, kChestHalfDepth + kLidOverhang}) *
                                              engine::rotationX(open));
        lid_.draw();
    });
}

}  // namespace rpg
