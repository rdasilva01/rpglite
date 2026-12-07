#include "game/creatures/creature_view.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <thread>

#include "engine/math/scalar.h"
#include "engine/platform/time.h"

namespace rpg {

using engine::Vec3;

CreatureModel* CreatureModels::find(const Genome& mesh) {
    const auto it = models_.find(mesh);
    if (it == models_.end()) return nullptr;
    it->second->lastUsed = frame_;
    return it->second.get();
}

namespace {

// Workers at once: most of the cores, leaving room for the game's own threads.
int workerCount() {
    const unsigned cores = std::thread::hardware_concurrency();
    return static_cast<int>(std::clamp(cores > 2 ? cores - 2 : 1u, 1u, 6u));
}

}  // namespace

CreatureModel& CreatureModels::adopt(const Genome& mesh, CreatureBuild&& built) {
    auto& slot = models_[mesh];
    if (slot) vertices_ -= static_cast<std::size_t>(slot->vertices);
    slot = std::make_unique<CreatureModel>();
    slot->vertices = static_cast<int>(built.mesh.vertices.size());
    vertices_ += built.mesh.vertices.size();
    ++built_;
    CharacterBuild character;
    character.mesh = std::move(built.mesh);
    character.rig = std::move(built.rig);
    character.shape.height = built.shape.height;
    character.shape.radius = built.shape.radius;
    character.shape.boundsMin = built.shape.boundsMin;
    character.shape.boundsMax = built.shape.boundsMax;
    slot->model.upload(character);
    slot->shape = built.shape;
    slot->lastUsed = frame_;
    return *slot;
}

CreatureModel& CreatureModels::get(const CreatureDb& db, const Genome& mesh, const MaterialLookup& layerOf) {
    if (CreatureModel* m = find(mesh)) return *m;
    return adopt(mesh, buildCreature(mesh, db, layerOf));
}

void CreatureModels::getAll(const CreatureDb& db, std::span<const Genome> meshes, const MaterialLookup& layerOf) {
    // The caller waits, so the workers may read its data: nothing changes it meanwhile.
    std::vector<Genome> missing;
    for (const Genome& g : meshes) {
        if (!find(g) && std::find(missing.begin(), missing.end(), g) == missing.end()) missing.push_back(g);
    }
    const std::size_t workers = static_cast<std::size_t>(workerCount()) + 1;
    for (std::size_t at = 0; at < missing.size(); at += workers) {
        const std::size_t end = std::min(at + workers, missing.size());
        std::vector<std::future<CreatureBuild>> builds;
        for (std::size_t i = at + 1; i < end; ++i) {
            builds.push_back(std::async(std::launch::async, [&db, &layerOf, g = missing[i]] { return buildCreature(g, db, layerOf); }));
        }
        adopt(missing[at], buildCreature(missing[at], db, layerOf));
        for (std::size_t i = at + 1; i < end; ++i) adopt(missing[i], builds[i - at - 1].get());
    }
}

bool CreatureModels::request(const CreatureDb& db, const Genome& mesh, const MaterialLookup& layerOf) {
    if (models_.count(mesh)) return true;
    for (const Job& j : jobs_) {
        if (j.generation == generation_ && j.mesh == mesh) return true;
    }
    if (static_cast<int>(jobs_.size()) >= workerCount()) return false;
    if (!data_) {
        auto data = std::make_shared<Data>();
        data->db = db;
        if (layerOf) {
            const auto resolve = [&](std::string_view coat) {
                for (std::size_t c = 0; c < static_cast<std::size_t>(Pal::Count); ++c) {
                    const std::string name = coatMaterial(coat, static_cast<Pal>(c));
                    const int layer = layerOf(name);
                    if (layer >= 0) data->layers.emplace(name, layer);
                }
            };
            for (int coat = 1; coat < kCoats; ++coat) resolve(coatName(static_cast<Coat>(coat)));
            resolve("wool");
        }
        data_ = std::move(data);
    }
    Job job;
    job.mesh = mesh;
    job.generation = generation_;
    job.build = std::async(std::launch::async, [data = data_, mesh] {
        return buildCreature(mesh, data->db, [&](std::string_view name) {
            const auto it = data->layers.find(std::string(name));
            return it == data->layers.end() ? -1 : it->second;
        });
    });
    jobs_.push_back(std::move(job));
    return true;
}

int CreatureModels::poll() {
    int done = 0;
    for (std::size_t i = 0; i < jobs_.size();) {
        if (jobs_[i].build.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
            ++i;
            continue;
        }
        CreatureBuild built = jobs_[i].build.get();
        if (jobs_[i].generation == generation_) adopt(jobs_[i].mesh, std::move(built)), ++done;
        jobs_.erase(jobs_.begin() + static_cast<std::ptrdiff_t>(i));
    }
    return done;
}

void CreatureModels::finish() {
    for (Job& j : jobs_) j.build.wait();
    poll();
}

void CreatureModels::clear() {
    models_.clear();
    vertices_ = 0;
    data_.reset();  // the next request copies the new data
    ++generation_;  // builds under way are of the old data: dropped when they finish
}

void CreatureModels::beginFrame(std::uint64_t keepFrames) {
    ++frame_;
    if (frame_ % 64 != 0) return;  // a sweep now and then is plenty
    for (auto it = models_.begin(); it != models_.end();) {
        if (it->second->lastUsed + keepFrames < frame_) {
            vertices_ -= static_cast<std::size_t>(it->second->vertices);
            it = models_.erase(it);
        } else {
            ++it;
        }
    }
}

void CreatureView::sync(const Creatures& creatures, const CreatureDb& db, const MaterialLookup& layerOf, Vec3 eye) {
    models_.beginFrame(kKeepFrames);
    models_.poll();
    missing_.clear();
    for (const auto& c : creatures.all()) {
        if (models_.find(c->mesh)) continue;  // (and its model stays)
        const float d = engine::length(c->body.position - eye);
        if (d > kDrawDistance + 20.0f) continue;
        missing_.emplace_back(d, c.get());
    }
    if (missing_.empty()) return;
    std::sort(missing_.begin(), missing_.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (const auto& [distance, c] : missing_) {
        if (!models_.request(db, c->mesh, layerOf)) break;  // every worker is busy
    }
}

void CreatureView::finish(const Creatures& creatures, const CreatureDb& db, const MaterialLookup& layerOf, Vec3 eye) {
    for (int round = 0; round < 4096; ++round) {
        sync(creatures, db, layerOf, eye);
        if (missing_.empty()) return;
        models_.finish();
    }
}

void CreatureView::collect(const Creatures& creatures, float alpha, const engine::Frustum& frustum, Vec3 eye,
                           const GroundFn& ground, std::vector<CharacterInstance>& out) {
    drawn_ = 0;
    for (const auto& ptr : creatures.all()) {
        const Creature& c = *ptr;
        const PlayerState body = blendPlayer(c.prevBody, c.body, alpha);
        if (engine::length(body.position - eye) > kDrawDistance) continue;
        const CreatureModel* m = models_.find(c.mesh);
        if (!m || m->model.empty()) continue;
        const float s = c.scale;
        const CreatureShape& shape = m->shape;
        const Vec3 p = body.position;
        // (Wings that spread reach past the rest pose.)
        const float r = std::max({-shape.boundsMin.x, shape.boundsMax.x, -shape.boundsMin.z, shape.boundsMax.z, shape.wingSpan}) * s;
        if (!frustum.intersectsBox(p + Vec3{-r, shape.boundsMin.y * s - 0.5f, -r}, p + Vec3{r, std::max(shape.boundsMax.y, shape.wingSpan) * s, r})) {
            continue;
        }
        // The dead lie still for a while, then sink and shrink away.
        const float fade = c.fade();
        const float sink = engine::clamp((fade - 0.65f) / 0.35f, 0.0f, 1.0f);
        CharacterInstance inst;
        inst.model = &m->model;
        inst.world = creatureWorld(p - Vec3{0.0f, sink * 0.6f * c.height, 0.0f}, body.facing, s * (1.0f - 0.4f * sink));
        const CreatureMotion motion = blendCreatureMotion(c.prevMotion, c.motion, alpha);
        animateCreature(shape, m->model.rig(), motion, pose_);
        poseMatrices(m->model.rig(), pose_, transforms_, inst.skin);
        inst.flash = c.flash;
        inst.inkBack = creatureInkBack(shape, s);
        const bool afloat = ground && ground(p.x, p.z) < p.y - 0.05f && c.motion.swim > 0.5f;
        std::array<CreatureShadow, kMaxCreatureShadows> shadows;
        const int pieces = sink < 0.9f && !afloat ? creatureShadows(shape, m->model.rig(), motion, shadows) : 0;
        const auto shadowOf = [&](const CreatureShadow& shadow) {
            const float size = s * (1.0f - sink);
            const Vec3 under = p + engine::transformDir(engine::rotationY(body.facing), {shadow.aside * s, 0.0f, shadow.center * s});
            return blobShadow({under.x, p.y, under.z}, ground, shadow.halfWidth * size, shadow.halfLength * size, body.facing + shadow.turn);
        };
        if (pieces > 0) inst.shadow = shadowOf(shadows[0]);
        out.push_back(inst);
        // (The rest of a winding body's shadow: instances without a model draw only that.)
        for (int k = 1; k < pieces; ++k) {
            CharacterInstance more;
            more.shadow = shadowOf(shadows[static_cast<std::size_t>(k)]);
            out.push_back(more);
        }
        ++drawn_;
    }
}

}  // namespace rpg
