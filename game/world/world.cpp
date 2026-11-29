#include "game/world/world.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "engine/platform/time.h"
#include "game/world/buildings.h"

namespace rpg {
namespace {

using engine::Vec3;

// The camera can be this far from the focus (the player), so detail meshes are built a
// bit beyond the detail distance.
constexpr float kFocusSlack = 20.0f;
// Detail meshes are freed only this much further out, so walking back and forth on a
// boundary doesn't rebuild them every frame.
constexpr float kDetailKeepMargin = 40.0f;
// How far a collider can reach from the point that puts it in a chunk: a big log's half
// length, half the diagonal of the biggest building, or half a town wall run.
constexpr float kMaxColliderReach = 12.0f;
// Foliage sways a little past its resting shape; bounds grow by this so culling never
// clips a swaying branch.
constexpr float kSwayMargin = 0.2f;
// Prop slots per placement layer (props.cpp's kLayerSlots; ids keep 16 bits for the slot).
constexpr std::uint32_t kLayerSlotsPerChunk = 4096;

// Chunks whose center is within `radius` chunks of `center`, nearest first.
std::vector<ChunkCoord> chunksInRange(ChunkCoord center, int radius) {
    std::vector<std::pair<int, ChunkCoord>> ranked;
    for (int dz = -radius; dz <= radius; ++dz) {
        for (int dx = -radius; dx <= radius; ++dx) {
            const int d2 = dx * dx + dz * dz;
            if (d2 <= radius * radius) {
                ranked.push_back({d2, {center.x + dx, center.z + dz}});
            }
        }
    }
    std::sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<ChunkCoord> coords;
    coords.reserve(ranked.size());
    for (const auto& entry : ranked) coords.push_back(entry.second);
    return coords;
}

// Horizontal distance from (x, z) to a chunk's square.
float distanceToChunk(ChunkCoord c, float x, float z) {
    const float x0 = static_cast<float>(c.x) * kChunkSize, z0 = static_cast<float>(c.z) * kChunkSize;
    const float dx = std::max({x0 - x, 0.0f, x - (x0 + kChunkSize)});
    const float dz = std::max({z0 - z, 0.0f, z - (z0 + kChunkSize)});
    return std::hypot(dx, dz);
}

// Uploads `data` (or empties the mesh) and returns its bounds, grown for sway.
void uploadWithBounds(engine::Mesh& mesh, const engine::MeshData& data, Vec3& lo, Vec3& hi) {
    if (data.vertices.empty()) {
        mesh.destroy();
        lo = hi = Vec3{};
        return;
    }
    lo = hi = data.vertices.front().position;
    for (const engine::LitVertex& v : data.vertices) {
        lo = {std::min(lo.x, v.position.x), std::min(lo.y, v.position.y), std::min(lo.z, v.position.z)};
        hi = {std::max(hi.x, v.position.x), std::max(hi.y, v.position.y), std::max(hi.z, v.position.z)};
    }
    lo -= Vec3{kSwayMargin, kSwayMargin, kSwayMargin};
    hi += Vec3{kSwayMargin, kSwayMargin, kSwayMargin};
    mesh.upload(data);
}

}  // namespace

void World::reset(std::uint32_t seed, const TerrainLayers& layers, const PropModels* models) {
    if (seed != seed_) {
        removed_.clear();
        harvested_.clear();
        placed_.clear();
        nextRegrow_ = 1e300;
    }
    seed_ = seed;
    layers_ = layers;
    models_ = models;
    chunks_.clear();
}

void World::restore(std::unordered_set<std::uint64_t> removed,
                    std::unordered_map<std::uint64_t, HarvestedProp> harvested,
                    std::unordered_map<std::uint64_t, PropInstance> placed) {
    removed_ = std::move(removed);
    harvested_ = std::move(harvested);
    placed_ = std::move(placed);
    nextRegrow_ = 1e300;
    for (const auto& [id, state] : harvested_) nextRegrow_ = std::min(nextRegrow_, state.regrowAt);
    chunks_.clear();
}

void World::load(ChunkCoord coord) {
    const std::uint64_t start = engine::nowNs();
    const ChunkGround ground(seed_, coord);
    const ChunkMeshData data = generateChunk(ground, layers_);

    Chunk chunk;
    chunk.coord = coord;
    chunk.ground = ground;
    chunk.props = placeProps(ground);
    for (const ChunkListener& listener : listeners_) listener(ground, chunk.props);
    if (!removed_.empty()) {
        std::erase_if(chunk.props, [&](const PropInstance& p) { return removed_.contains(p.id); });
    }
    if (!harvested_.empty()) {
        std::erase_if(chunk.props, [&](PropInstance& p) {
            const auto found = harvested_.find(p.id);
            return found != harvested_.end() && !applyHarvest(chunk, p, found->second);
        });
    }
    for (const auto& [id, prop] : placed_) {  // the player's, after generation and its listeners
        if (propIdChunk(id) == coord) chunk.props.push_back(prop);
    }
    chunk.buildings = buildingsInChunk(seed_, coord);
    rebuildColliders(chunk);
    buildPropMesh(chunk);
    if (gpu_) {
        std::vector<TerrainVertex> paint;
        std::vector<std::uint32_t> paintIndices;
        appendGroundPaint(ground, layers_, paint, paintIndices);
        if (!paint.empty()) {
            chunk.paintMesh.upload(paint.data(), paint.size(), terrainVertexLayout(), paintIndices);
            chunk.paintMin = chunk.paintMax = paint.front().position;
            for (const TerrainVertex& v : paint) {
                chunk.paintMin = {std::min(chunk.paintMin.x, v.position.x), std::min(chunk.paintMin.y, v.position.y),
                                  std::min(chunk.paintMin.z, v.position.z)};
                chunk.paintMax = {std::max(chunk.paintMax.x, v.position.x), std::max(chunk.paintMax.y, v.position.y),
                                  std::max(chunk.paintMax.z, v.position.z)};
            }
        }
    }
    generateNs_ += static_cast<double>(engine::nowNs() - start);
    ++generated_;

    if (gpu_) chunk.terrain.upload(data.vertices.data(), data.vertices.size(), terrainVertexLayout(), data.indices);
    chunk.boundsMin = data.boundsMin;
    chunk.boundsMax = data.boundsMax;
    chunks_[key(coord)] = std::move(chunk);
}

void World::rebuildColliders(Chunk& chunk) {
    chunk.colliders.clear();
    for (const PropInstance& prop : chunk.props) {
        if (const std::optional<Collider> c = propCollider(prop)) chunk.colliders.push_back(*c);
    }
    for (const BuildingRef& ref : chunk.buildings) appendBuildingColliders(ref.building(), chunk.colliders);
}

bool World::applyHarvest(Chunk& chunk, PropInstance& prop, const HarvestedProp& state) {
    chunk.dormant.push_back(prop);
    if (state.standIn == PropKind::Count) return false;
    prop.kind = state.standIn;
    prop.variant = state.standInVariant;
    prop.scale *= state.standInScale;
    return true;
}

void World::markDirty(Chunk& chunk, PropKind kind) {
    if (propInfo(kind).detail) {
        chunk.detailDirty = true;
    } else {
        chunk.propsDirty = true;
    }
}

bool World::harvestProp(std::uint64_t id, const HarvestedProp& state) {
    if (removed_.contains(id) || !harvested_.emplace(id, state).second) return false;
    nextRegrow_ = std::min(nextRegrow_, state.regrowAt);
    const auto found = chunks_.find(key(propIdChunk(id)));
    if (found == chunks_.end()) return true;  // not loaded: generation will apply it
    Chunk& chunk = found->second;
    const auto it = std::find_if(chunk.props.begin(), chunk.props.end(), [&](const PropInstance& p) { return p.id == id; });
    if (it == chunk.props.end()) return true;
    markDirty(chunk, it->kind);
    if (applyHarvest(chunk, *it, state)) {
        markDirty(chunk, it->kind);
    } else {
        chunk.props.erase(it);
    }
    rebuildColliders(chunk);
    return true;
}

int World::regrow(double nowHours, Vec3 focus, float keepClear) {
    if (nowHours < nextRegrow_) return 0;
    int back = 0;
    nextRegrow_ = 1e300;
    for (auto entry = harvested_.begin(); entry != harvested_.end();) {
        const std::uint64_t id = entry->first;
        if (entry->second.regrowAt > nowHours) {
            nextRegrow_ = std::min(nextRegrow_, entry->second.regrowAt);
            ++entry;
            continue;
        }
        const auto found = chunks_.find(key(propIdChunk(id)));
        if (found != chunks_.end()) {
            Chunk& chunk = found->second;
            const auto original = std::find_if(chunk.dormant.begin(), chunk.dormant.end(),
                                               [&](const PropInstance& p) { return p.id == id; });
            if (original != chunk.dormant.end()) {
                const float dx = original->position.x - focus.x, dz = original->position.z - focus.z;
                if (dx * dx + dz * dz < keepClear * keepClear) {  // the player is right there: wait
                    nextRegrow_ = std::min(nextRegrow_, nowHours + 0.05);
                    ++entry;
                    continue;
                }
                const auto standIn = std::find_if(chunk.props.begin(), chunk.props.end(),
                                                  [&](const PropInstance& p) { return p.id == id; });
                if (standIn != chunk.props.end()) {
                    markDirty(chunk, standIn->kind);
                    *standIn = *original;
                } else {
                    chunk.props.push_back(*original);
                }
                markDirty(chunk, original->kind);
                chunk.dormant.erase(original);
                rebuildColliders(chunk);
            }
        }
        entry = harvested_.erase(entry);
        ++back;
    }
    return back;
}

void World::buildPropMesh(Chunk& chunk) {
    chunk.propsDirty = false;
    if (!gpu_ || !models_ || !models_->built()) return;
    engine::MeshData mesh;
    appendProps(chunk.props, *models_, false, mesh);
    for (const BuildingRef& ref : chunk.buildings) appendBuilding(ref.building(), models_->buildingLook(), mesh);
    uploadWithBounds(chunk.propMesh, mesh, chunk.propMin, chunk.propMax);
    engine::MeshData shadows;
    appendPropShadows(chunk.props, *models_, *chunk.ground, shadows);
    uploadWithBounds(chunk.shadowMesh, shadows, chunk.shadowMin, chunk.shadowMax);
}

void World::buildDetailMesh(Chunk& chunk) {
    chunk.detailBuilt = true;
    chunk.detailDirty = false;
    if (!gpu_ || !models_ || !models_->built()) return;
    const std::uint64_t start = engine::nowNs();
    engine::MeshData mesh;
    appendProps(chunk.props, *models_, true, mesh);
    uploadWithBounds(chunk.detailMesh, mesh, chunk.detailMin, chunk.detailMax);
    detailNs_ += static_cast<double>(engine::nowNs() - start);
    ++detailed_;
}

bool World::wantsDetail(const Chunk& chunk, Vec3 focus, float margin) const {
    return distanceToChunk(chunk.coord, focus.x, focus.z) < kDetailDistance + kFocusSlack + margin;
}

void World::unloadFar(ChunkCoord center) {
    const int keep = viewRadius_ + 1;
    std::erase_if(chunks_, [&](const auto& entry) {
        const ChunkCoord c = entry.second.coord;
        const int dx = c.x - center.x, dz = c.z - center.z;
        return dx * dx + dz * dz > keep * keep;
    });
}

void World::update(Vec3 focus, std::uint64_t budgetNs) {
    const ChunkCoord center = chunkAt(focus.x, focus.z);
    unloadFar(center);

    // Removals show up right away; they rebuild one chunk at a time, so they're cheap.
    for (auto& [k, chunk] : chunks_) {
        if (chunk.propsDirty) buildPropMesh(chunk);
        if (chunk.detailDirty && chunk.detailBuilt) buildDetailMesh(chunk);
        if (chunk.detailBuilt && !wantsDetail(chunk, focus, kDetailKeepMargin)) {
            chunk.detailMesh.destroy();
            chunk.detailBuilt = false;
        }
    }

    // Nearest first: missing chunks, and detail meshes for chunks that came close. At
    // least one job per frame, then stop when over budget.
    const std::uint64_t start = engine::nowNs();
    for (const ChunkCoord coord : chunksInRange(center, viewRadius_)) {
        bool worked = false;
        auto found = chunks_.find(key(coord));
        if (found == chunks_.end()) {
            load(coord);
            found = chunks_.find(key(coord));
            worked = true;
        }
        Chunk& chunk = found->second;
        if (!chunk.detailBuilt && wantsDetail(chunk, focus, 0.0f)) {
            buildDetailMesh(chunk);
            worked = true;
        }
        if (worked && engine::nowNs() - start > budgetNs) break;
    }
}

void World::preload(Vec3 focus) {
    const ChunkCoord center = chunkAt(focus.x, focus.z);
    unloadFar(center);
    for (const ChunkCoord coord : chunksInRange(center, viewRadius_)) {
        if (!chunks_.contains(key(coord))) load(coord);
        Chunk& chunk = chunks_[key(coord)];
        if (!chunk.detailBuilt && wantsDetail(chunk, focus, 0.0f)) buildDetailMesh(chunk);
    }
}

void World::drawTerrain(const engine::Frustum& frustum) {
    drawnChunks_ = 0;
    for (const auto& [k, chunk] : chunks_) {
        if (frustum.intersectsBox(chunk.boundsMin, chunk.boundsMax)) {
            chunk.terrain.draw();
            ++drawnChunks_;
        }
    }
}

void World::drawGroundPaint(const engine::Frustum& frustum) {
    for (const auto& [k, chunk] : chunks_) {
        if (!chunk.paintMesh.empty() && frustum.intersectsBox(chunk.paintMin, chunk.paintMax)) chunk.paintMesh.draw();
    }
}

void World::drawShadows(const engine::Frustum& frustum) {
    for (const auto& [k, chunk] : chunks_) {
        if (!chunk.shadowMesh.empty() && frustum.intersectsBox(chunk.shadowMin, chunk.shadowMax)) {
            chunk.shadowMesh.draw();
        }
    }
}

void World::drawProps(const engine::Frustum& frustum) {
    for (const auto& [k, chunk] : chunks_) {
        if (!chunk.propMesh.empty() && frustum.intersectsBox(chunk.propMin, chunk.propMax)) {
            chunk.propMesh.draw();
        }
    }
}

void World::drawDetails(const engine::Frustum& frustum, Vec3 eye) {
    drawnDetailChunks_ = 0;
    for (const auto& [k, chunk] : chunks_) {
        if (chunk.detailMesh.empty() || distanceToChunk(chunk.coord, eye.x, eye.z) > kDetailDistance) continue;
        if (frustum.intersectsBox(chunk.detailMin, chunk.detailMax)) {
            chunk.detailMesh.draw();
            ++drawnDetailChunks_;
        }
    }
}

template <typename Fn>
void World::forChunksNear(float x, float z, float radius, Fn fn) const {
    const ChunkCoord lo = chunkAt(x - radius, z - radius);
    const ChunkCoord hi = chunkAt(x + radius, z + radius);
    for (int cz = lo.z; cz <= hi.z; ++cz) {
        for (int cx = lo.x; cx <= hi.x; ++cx) {
            const auto found = chunks_.find(key({cx, cz}));
            if (found != chunks_.end()) fn(found->second);
        }
    }
}

void World::collidersNear(float x, float z, float radius, std::vector<Collider>& out) const {
    forChunksNear(x, z, radius + kMaxColliderReach, [&](const Chunk& chunk) {
        for (const Collider& c : chunk.colliders) {
            const float reach = c.shape == Collider::Shape::Circle ? c.radius : engine::length(c.halfExtents);
            const float dx = c.center.x - x, dz = c.center.y - z;
            if (dx * dx + dz * dz <= (radius + reach) * (radius + reach)) out.push_back(c);
        }
    });
}

SurfacePoint World::surfaceAt(float x, float z) const {
    const auto found = chunks_.find(key(chunkAt(x, z)));
    if (found == chunks_.end() || !found->second.ground) return terrainSurface(seed_, x, z);
    const ChunkGround::Sample s = found->second.ground->sample(x, z);
    return {s.height, s.normal};
}

Ground World::groundAt(float x, float z) const {
    const auto found = chunks_.find(key(chunkAt(x, z)));
    if (found == chunks_.end() || !found->second.ground) return Ground::Grass;
    return found->second.ground->sample(x, z).ground;
}

void World::propsNear(Vec3 point, float radius, PropKind kind, std::vector<PropInstance>& out) const {
    forChunksNear(point.x, point.z, radius, [&](const Chunk& chunk) {
        for (const PropInstance& prop : chunk.props) {
            if (prop.kind != kind) continue;
            const float dx = prop.position.x - point.x, dz = prop.position.z - point.z;
            if (dx * dx + dz * dz <= radius * radius) out.push_back(prop);
        }
    });
}

void World::propsNear(Vec3 point, float radius, const PropKindSet& kinds, std::vector<PropInstance>& out) const {
    forChunksNear(point.x, point.z, radius, [&](const Chunk& chunk) {
        for (const PropInstance& prop : chunk.props) {
            if (!kinds.test(static_cast<std::size_t>(prop.kind))) continue;
            const float dx = prop.position.x - point.x, dz = prop.position.z - point.z;
            if (dx * dx + dz * dz <= radius * radius) out.push_back(prop);
        }
    });
}

void World::pickablesNear(Vec3 point, float radius, std::vector<Pickable>& out) const {
    forChunksNear(point.x, point.z, radius, [&](const Chunk& chunk) {
        for (const PropInstance& prop : chunk.props) {
            const std::string_view item = propInfo(prop.kind).item;
            if (!item.empty() && engine::length(prop.position - point) <= radius) {
                out.push_back(Pickable{prop.id, prop.kind, item, prop.position});
            }
        }
    });
}

std::optional<Pickable> World::nearestPickable(Vec3 point, float radius) const {
    std::optional<Pickable> best;
    float bestDistance = radius;
    forChunksNear(point.x, point.z, radius, [&](const Chunk& chunk) {
        for (const PropInstance& prop : chunk.props) {
            const std::string_view item = propInfo(prop.kind).item;
            if (item.empty()) continue;
            const float d = engine::length(prop.position - point);
            if (d <= bestDistance) {
                bestDistance = d;
                best = Pickable{prop.id, prop.kind, item, prop.position};
            }
        }
    });
    return best;
}

const PropInstance* World::findProp(std::uint64_t id) const {
    const auto found = chunks_.find(key(propIdChunk(id)));
    if (found == chunks_.end()) return nullptr;
    for (const PropInstance& prop : found->second.props) {
        if (prop.id == id) return &prop;
    }
    return nullptr;
}

std::uint64_t World::placeProp(PropInstance prop) {
    const ChunkCoord coord = chunkAt(prop.position.x, prop.position.z);
    std::uint64_t id = 0;
    for (std::uint32_t slot = 0; slot + 1 < kLayerSlotsPerChunk && !id; ++slot) {
        const std::uint64_t candidate = makePropId(coord, kPlacedLayer * kLayerSlotsPerChunk + slot);
        if (!placed_.contains(candidate)) id = candidate;
    }
    if (!id) return 0;
    prop.id = id;
    placed_.emplace(id, prop);
    const auto found = chunks_.find(key(coord));
    if (found != chunks_.end()) {
        Chunk& chunk = found->second;
        chunk.props.push_back(prop);
        markDirty(chunk, prop.kind);
        rebuildColliders(chunk);
    }
    return id;
}

bool World::takePlacedProp(std::uint64_t id) {
    if (placed_.erase(id) == 0) return false;
    const auto found = chunks_.find(key(propIdChunk(id)));
    if (found == chunks_.end()) return true;
    Chunk& chunk = found->second;
    const auto it = std::find_if(chunk.props.begin(), chunk.props.end(), [&](const PropInstance& p) { return p.id == id; });
    if (it == chunk.props.end()) return true;
    markDirty(chunk, it->kind);
    chunk.props.erase(it);
    rebuildColliders(chunk);
    return true;
}

bool World::removeProp(std::uint64_t id) {
    if (!removed_.insert(id).second) return false;
    const auto found = chunks_.find(key(propIdChunk(id)));
    if (found == chunks_.end()) return true;  // not loaded: generation will skip it
    Chunk& chunk = found->second;
    const auto it = std::find_if(chunk.props.begin(), chunk.props.end(),
                                 [&](const PropInstance& p) { return p.id == id; });
    if (it == chunk.props.end()) return true;
    const bool detail = propInfo(it->kind).detail;
    chunk.props.erase(it);
    rebuildColliders(chunk);
    if (detail) {
        chunk.detailDirty = true;
    } else {
        chunk.propsDirty = true;
    }
    return true;
}

}  // namespace rpg
