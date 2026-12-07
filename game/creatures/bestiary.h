#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "engine/gfx/fx.h"
#include "engine/gfx/mesh.h"
#include "engine/gfx/particles.h"
#include "engine/math/mat4.h"
#include "engine/ui/ui_batch.h"
#include "game/creatures/creature_view.h"
#include "game/ui/ui_style.h"

namespace rpg {

// What the Creatures view shows.
struct BestiaryPage {
    enum class Kind : std::uint8_t {
        Families,  // every family, a few individuals each, every one from another region's strain
        Elements,  // one family in every element: the base ones, the hybrids, then the rest and the aspects
        Strains,   // one family, a row of individuals per region
        Rare,      // rare finds: individuals with a `rare` part or an element their land doesn't give
        Genomes,   // the genomes asked for (--genome)
        World,     // a world's own animals (world_animals.h): a row for each band of distance from its spawn
        Great,     // a family's great forms (greatGenome): its typical creature beside great ones, and the steps between
        Count
    };
    Kind kind = Kind::Families;
    std::string family;  // Elements, Strains and Great: whose (empty: the first family that makes a good show; Great: the drake)
    std::uint32_t greatSeed = 1;  // Great: the first great form's seed (the next ones': the seeds after it)
    int rows = 0;        // Strains: how many regions (0: three)
    std::vector<Genome> genomes;  // Genomes: which
    std::vector<std::string> notes;  // Genomes: a line under each one's name (none, or an empty one: its element)
    std::optional<std::uint32_t> worldSeed;  // World: whose (none: the game's world)
    int band = 0;        // World: 0: every band, a row each, names only; n: the n-th band alone, close, with what each is
    int perRow = 0;      // Genomes: how many stand in a row (0: up to eight)
    float turn = 0.0f;   // how far the lineup starts turned from its three-quarter view, radians
    float pitch = 0.45f; // how far down the camera looks, radians (a little: a view from the side)
    // Moving: every creature goes on the spot, each at the speed that is this much of a
    // run for its own legs (0 an easy walk .. 1 flat out; below 0: they idle), or all at
    // `speed` meters a second where that's set. The lawn runs under the first one.
    float run = -1.0f;
    float speed = 0.0f;
    bool moving() const { return run >= 0.0f || speed > 0.0f; }
    // Held: every creature keeps this much (0..1) of one moment instead of idling freely:
    // wary, gathering to strike, striking, hit, dead, or (a winding body) turning.
    enum class Hold : std::uint8_t { None, Alert, Windup, Strike, Hurt, Dead, Bend, Roar };
    Hold hold = Hold::None;
    float held = 1.0f;
    // A close-up: the camera frames this many meters (top to bottom) round the first
    // creature's head (`zoomBody`: round all of it) instead of the whole page (0: the page).
    float zoom = 0.0f;
    bool zoomBody = false;
};
std::string_view bestiaryPageName(BestiaryPage::Kind kind);

// The Creatures view: generated individuals idling in rows on a lawn, lit like the world
// and outlined, each with its name below, their elements' particles drifting off them. They
// graze and look around now and then; Space turns them all around. Everything shown is a
// pure function of (seed, page, data).
class Bestiary {
public:
    void build(const CreatureDb& db, const MaterialLookup& layerOf, std::uint32_t seed, const BestiaryPage& page);
    void tick(float dt, bool toggleTurn);

    // The camera that frames every row: orthographic, looking down a little.
    engine::Mat4 viewProj(float aspect) const;
    engine::Vec3 eye() const;
    const engine::Mesh& ground() const { return ground_; }
    // Where the lawn is drawn: it runs back under creatures that move on the spot.
    engine::Vec3 groundOffset(float alpha) const;
    void collect(float alpha, std::vector<CharacterInstance>& out);
    // The elements' particles, facing the view's camera.
    void appendEffects(engine::FxBatch& batch, float alpha) const;
    void drawLabels(engine::UiBatch& batch, const ui::Canvas& canvas, const engine::Mat4& viewProj) const;

    const std::string& title() const { return title_; }
    // The family the page shows (Elements, Strains), as an index into the db.
    int family() const { return family_; }
    // The genomes on the page as words, in order (logged, so any can be asked for again).
    const std::vector<std::string>& words() const { return words_; }
    int models() const { return models_.size(); }
    std::size_t vertices() const { return models_.vertices(); }

private:
    struct Entry {
        CreatureModel* model = nullptr;
        Genome genome;
        float scale = 1.0f;
        std::uint64_t id = 0;
        std::string label;
        std::string sublabel;  // under the label: its element, what makes it a find
        engine::Vec3 position;
        float timeOffset = 0.0f;
        float phase = 0.0f, prevPhase = 0.0f;  // its gait's cycle, when the page moves
    };
    struct Row {
        std::string title;
        float z = 0.0f;
        float left = 0.0f, right = 0.0f;
    };

    const CreatureDb* db_ = nullptr;
    CreatureModels models_;
    std::vector<Entry> entries_;
    std::vector<Row> rows_;
    std::vector<std::string> words_;
    std::string title_;
    int family_ = -1;
    engine::Mesh ground_;
    engine::Pose pose_;
    BoneMatrices transforms_;
    engine::ParticleSystem particles_{1024};
    std::uint64_t ticks_ = 0;
    float width_ = 10.0f;
    float tallest_ = 1.0f;  // the tallest creature shown, everything on it counted, meters
    float rowDepth_ = 3.9f;  // meters between this page's rows (more behind a row with someone tall)
    float depth_ = 0.0f;     // from its first row to its last, meters
    bool close_ = false;    // a page of a few chosen creatures: framed tightly, without row titles
    float titleRoom_ = 0.0f;  // meters left of the rows for their titles (none on a page without any)
    bool banner_ = false;     // the first row's title is written in the screen's corner instead (a band's page)
    engine::Vec3 target() const;
    float time_ = 0.0f, prevTime_ = 0.0f;
    float turn_ = 0.0f, prevTurn_ = 0.0f;
    float pitch_ = 0.45f;  // the camera looks down this much
    bool turning_ = false;
    float run_ = -1.0f, speed_ = 0.0f;  // the page's moving (BestiaryPage)
    BestiaryPage::Hold hold_ = BestiaryPage::Hold::None;  // ...and what it holds
    float held_ = 1.0f;
    float zoom_ = 0.0f;  // the page's close-up (BestiaryPage::zoom)
    bool zoomBody_ = false;
    engine::Vec3 travel_, prevTravel_;  // how far the lawn has run
    float speedOf(const Entry& e) const;
};

}  // namespace rpg
