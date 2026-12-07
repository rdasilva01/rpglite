#pragma once

#include <cstddef>
#include <cstdint>
#include <future>
#include <memory>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

#include "engine/anim/rig.h"
#include "engine/math/frustum.h"
#include "game/character/character_renderer.h"
#include "game/creatures/creatures.h"
#include "game/materials.h"

namespace rpg {

// A creature model on the GPU, at size 1: shared by every individual whose meshGenome is
// the same (their sizes, stats and tempers may differ).
struct CreatureModel {
    CharacterModel model;
    CreatureShape shape;
    int vertices = 0;
    std::uint64_t lastUsed = 0;  // the frame something last wanted it (CreatureModels::frame)
};

// Builds and keeps creature models, keyed by mesh genome. A body's skin takes a while to
// mesh (see buildCreature), so the world's models are built on worker threads: request()
// starts one, poll() uploads the ones that finished (GL: the main thread).
class CreatureModels {
public:
    // The model of a mesh genome (meshGenome(genome)), or null if it isn't built yet.
    // Finding it marks it used this frame.
    CreatureModel* find(const Genome& mesh);
    // Builds it now if it's missing.
    CreatureModel& get(const CreatureDb& db, const Genome& mesh, const MaterialLookup& layerOf);
    // Builds the missing ones of these now, on every core at once (a page of the Creatures view).
    void getAll(const CreatureDb& db, std::span<const Genome> meshes, const MaterialLookup& layerOf);
    // Starts building a model on a worker, unless it's built or under way already. False
    // when every worker is busy: ask again later. The worker reads copies of the data
    // (made at the first request after a clear), so a reload can't change it under it.
    bool request(const CreatureDb& db, const Genome& mesh, const MaterialLookup& layerOf);
    // Uploads the models whose builds finished; how many. Builds started before the last
    // clear() are thrown away.
    int poll();
    int building() const { return static_cast<int>(jobs_.size()); }
    // Waits for the builds under way and uploads them (tests, and runs that must not depend on timing).
    void finish();
    // Forgets every model (materials or creatures reloaded).
    void clear();
    int size() const { return static_cast<int>(models_.size()); }
    std::size_t vertices() const { return vertices_; }  // of every model kept
    int builtEver() const { return built_; }

    // Starts a frame: models nothing asked for in the last `keepFrames` frames are dropped.
    void beginFrame(std::uint64_t keepFrames);

private:
    // What the workers read.
    struct Data {
        CreatureDb db;
        std::unordered_map<std::string, int> layers;  // the coat materials'
    };
    struct Job {
        Genome mesh;
        std::future<CreatureBuild> build;
        std::uint64_t generation = 0;
    };
    CreatureModel& adopt(const Genome& mesh, CreatureBuild&& built);

    std::unordered_map<Genome, std::unique_ptr<CreatureModel>, GenomeHash> models_;
    std::vector<Job> jobs_;
    std::shared_ptr<const Data> data_;
    std::uint64_t generation_ = 0;
    std::size_t vertices_ = 0;
    std::uint64_t frame_ = 0;
    int built_ = 0;
};

// The creatures on screen: their models (built lazily off the main thread, nearest first)
// and the per-frame draw list.
class CreatureView {
public:
    static constexpr float kDrawDistance = 90.0f;
    // A model no creature around has used for this many frames is dropped (individuals
    // differ, so models come and go with the creatures).
    static constexpr std::uint64_t kKeepFrames = 600;

    // Uploads the models that finished building and starts the missing ones, nearest first,
    // as workers come free. A creature shows once its model is there.
    void sync(const Creatures& creatures, const CreatureDb& db, const MaterialLookup& layerOf, engine::Vec3 eye);
    // Waits until every creature in range has its model (scripted runs that look at once).
    void finish(const Creatures& creatures, const CreatureDb& db, const MaterialLookup& layerOf, engine::Vec3 eye);
    // Forget every model (materials or creatures reloaded).
    void clear() { models_.clear(); }

    // Appends the creatures within kDrawDistance and the frustum, posed between the last
    // two ticks. Dead ones sink into the ground at the end.
    void collect(const Creatures& creatures, float alpha, const engine::Frustum& frustum, engine::Vec3 eye,
                 const GroundFn& ground, std::vector<CharacterInstance>& out);

    int drawn() const { return drawn_; }
    int built() const { return models_.size(); }           // models kept now
    int builtEver() const { return models_.builtEver(); }  // models built since the start
    std::size_t vertices() const { return models_.vertices(); }

private:
    CreatureModels models_;
    std::vector<std::pair<float, const Creature*>> missing_;  // scratch: who waits for a model, by distance
    engine::Pose pose_;
    BoneMatrices transforms_;
    int drawn_ = 0;
};

}  // namespace rpg
