#include "game/rpg_app.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string_view>
#include <vector>

#include "engine/core/file.h"
#include "engine/core/log.h"
#include "engine/gfx/gl.h"
#include "engine/math/frustum.h"
#include "engine/math/hash.h"
#include "engine/math/mat4.h"
#include "engine/math/scalar.h"
#include "engine/platform/input.h"
#include "engine/platform/time.h"
#include "engine/platform/window.h"
#include "game/character/character_builder.h"
#include "game/palette.h"
#include "game/skills/level_up.h"
#include "game/ui/ui_style.h"

namespace rpg {
namespace {

using engine::Mat4;
using engine::Vec3;

constexpr float kOrbitRadiansPerSecond = 0.15f;
constexpr std::uint64_t kChunkBudgetNs = 4'000'000;  // terrain generation per frame
constexpr float kFovY = engine::radians(60.0f);
constexpr float kCameraTargetFraction = 0.62f;  // the camera looks at the player's head: this much of its height
constexpr float kOutlineWidth = 0.018f;          // character ink line, meters (0 turns it off)
constexpr std::uint64_t kVillagerModelBudgetNs = 2'000'000;  // villager meshes built per frame
constexpr std::uint64_t kCreatureModelBudgetNs = 2'000'000;  // creature meshes built per frame
constexpr float kAimDistance = 2.3f;     // the camera comes in over the shoulder while aiming
constexpr float kAimShoulder = 0.75f;    // ...this far to the right of the head
constexpr float kShakeAmplitude = 0.14f;  // meters of camera shake at full trauma
constexpr float kAlarmRadius = 14.0f;    // villagers this close to a fight take shelter
constexpr double kWindCycle = 60.0;  // uTime wraps here; lit.vert's sway frequencies fit it exactly
constexpr float kFastForward = 90.0f;  // F4 held: the clock runs this many times faster
constexpr float kPusherRange = 24.0f;  // villagers and creatures this close to the camera bend grass
constexpr float kItemDrawDistance = 45.0f;    // ground items aren't drawn farther away
constexpr float kChestDrawDistance = 110.0f;
constexpr float kChestWindowRange = 3.5f;     // walking farther from an open chest closes it
constexpr float kThrowSpeed = 3.2f;           // dropped items: forward and up speeds
constexpr float kThrowLift = 3.0f;
constexpr const char* kMaterialsPath = RPGLITE_ASSET_DIR "/data/materials.txt";
constexpr const char* kItemsPath = RPGLITE_ASSET_DIR "/data/items.txt";
constexpr const char* kLootPath = RPGLITE_ASSET_DIR "/data/loot.txt";
constexpr const char* kCharactersPath = RPGLITE_ASSET_DIR "/data/characters.txt";
constexpr const char* kDialoguePath = RPGLITE_ASSET_DIR "/data/dialogue.txt";
constexpr const char* kCreaturesPath = RPGLITE_ASSET_DIR "/data/creatures.txt";
constexpr const char* kWeaponsPath = RPGLITE_ASSET_DIR "/data/weapons.txt";
constexpr const char* kSkillsPath = RPGLITE_ASSET_DIR "/data/skills.txt";
constexpr const char* kResourcesPath = RPGLITE_ASSET_DIR "/data/resources.txt";
constexpr float kRegrowKeepClear = 24.0f;  // harvested things don't grow back this close to the player
constexpr float kGatherTextDistance = 30.0f;
#define RPGLITE_SHADER(name) RPGLITE_ASSET_DIR "/shaders/" name

const char* viewName(View view) {
    switch (view) {
        case View::World: return "World";
        case View::Showcase: return "Showcase";
        case View::Materials: return "Materials";
        case View::Patterns: return "Patterns";
        case View::Characters: return "Characters";
        case View::Creatures: return "Creatures";
    }
    return "";
}

View nextView(View view) {
    switch (view) {
        case View::World: return View::Showcase;
        case View::Showcase: return View::Materials;
        case View::Materials: return View::Patterns;
        case View::Patterns: return View::Characters;
        case View::Characters: return View::Creatures;
        case View::Creatures: return View::World;
    }
    return View::World;
}

Vec3 forwardOf(float yaw) {
    return {-std::sin(yaw), 0.0f, -std::cos(yaw)};
}

Vec3 paletteVec(Pal entry) {
    return engine::toVec3(color(entry));
}

void clearTo(Pal entry) {
    const Vec3 c = paletteVec(entry);
    gl::ClearColor(c.x, c.y, c.z, 1.0f);
    gl::Clear(gl::COLOR_BUFFER_BIT | gl::DEPTH_BUFFER_BIT);
}

}  // namespace

bool RpgApp::init(engine::AppContext& ctx) {
    if (!loadShaders() || !loadMaterials() || !loadItems() || (!loadCharacters() && characters_.db().empty())) {
        return false;
    }
    loadDialogue();
    loadCreatures();
    loadWeapons();
    combat_.setWeapons(&weapons_.db());
    loadSkills();
    loadResources();
    gathering_.setData(&resources_.db());
    buildShowcase();
    renderer_.setSeed(seed_);
    updateRenderLayers();
    sky_ = skyAt(clock_.hour(), rainAt(seed_, clock_.totalHours(), weather_), clock_.day());
    villagers_.setHour(clock_.hour());

    // The player's look: race, class and hair from the command line.
    const CharacterDb& db = characters_.db();
    std::string race = raceOption_.empty() ? std::string("human") : raceOption_;
    if (!db.race(race)) {
        engine::logError("--race: no race '%s' in data/characters.txt", race.c_str());
        race = db.races().front().id;
    }
    std::string outfit = classOption_.empty() ? std::string("adventurer") : classOption_;
    if (!db.outfit(outfit)) {
        engine::logError("--class: no class '%s' in data/characters.txt", outfit.c_str());
        outfit = db.classes().empty() ? db.outfits().front().id : db.classes().front()->id;
    }
    playerAppearance_ = defaultAppearance(db, race, outfit);
    if (!hairOption_.empty()) {
        if (db.hairStyle(hairOption_)) {
            playerAppearance_.hairStyle = hairOption_;
        } else {
            engine::logError("--hair: no hair style '%s' in data/characters.txt", hairOption_.c_str());
        }
    }
    if (!hairColorOption_.empty()) playerAppearance_.hairColor = hairColorOption_;
    buildPlayerModel();

    const MaterialLookup layerOf = [&](std::string_view name) { return materials_.layerOf(name); };
    propModels_.build(layerOf);
    chestModel_.build(layerOf);
    groundModels_.build(items_.db(), propModels_);
    // Rare treasure chests and the settlements' chests, placed as their chunks generate.
    world_.addChunkListener([this](const ChunkGround& ground, std::span<const PropInstance> props) {
        if (const std::optional<ChestPlacement> chest = treasureChestFor(ground, props)) chests_.place(*chest);
        for (const ChestPlacement& chest : settlementChestsFor(ground)) chests_.place(chest);
    });
    world_.reset(seed_, terrainLayers(), &propModels_);

    // The player stands on the rendered ground mesh, not the smooth heightfield.
    ground_ = [this](float x, float z) { return world_.surfaceHeight(x, z); };
    surface_ = [this](float x, float z) { return world_.surfaceAt(x, z); };
    worldColliders_ = [this](float x, float z, float radius, std::vector<Collider>& out) {
        world_.collidersNear(x, z, radius, out);
        chests_.collidersNear(x, z, radius, out);
    };
    colliders_ = [this](float x, float z, float radius, std::vector<Collider>& out) {
        worldColliders_(x, z, radius, out);
        villagers_.collidersNear(x, z, radius, out);
        creatures_.collidersNear(x, z, radius, out);
    };
    // Creatures drop their loot into the world.
    creatures_.setLoot(&items_.loot(), [this](std::string_view item, int count, Vec3 position, Vec3 velocity) {
        spawnGroundItem(item, count, position, velocity);
    });
    player_.place(spawn_ ? Vec3{spawn_->x, ground_(spawn_->x, spawn_->y), spawn_->y} : findSpawn(ground_), 0.0f);
    spawnPoint_ = player_.body().position;
    if (spawnAt_) spawnAtSettlement();
    if (!spawnNearCreature_.empty()) spawnNearCreature();
    if (!spawnNearOre_.empty()) spawnNearOre();
    // Never start inside a building: step out of its door.
    if (const SettlementPtr s = settlementAt(seed_, player_.body().position.x, player_.body().position.z)) {
        for (const Building& b : s->buildings) {
            if (b.contains({player_.body().position.x, player_.body().position.z}, 0.5f)) {
                const engine::Vec2 p = b.doorFront(1.6f);
                player_.body().position = {p.x, ground_(p.x, p.y), p.y};
                break;
            }
        }
    }
    world_.preload(player_.body().position);
    updateSettlement();
    villagers_.update(seed_, player_.body().position, characters_.db(), ground_);
    creatures_.update(seed_, player_.body().position, creatureData_.db(), ground_);
    if (crowdCount_ > 0) spawnCrowd();

    registerInteractions();
    if (const LootTable* kit = items_.loot().find("player_start")) {
        for (const ItemStack& stack : rollLoot(*kit, seed_)) inventory_.add(items_.db(), stack.item, stack.count);
    }
    applyStartOptions(ctx);
    if (talkAtStart_) talkAtStart();
    applyCombatOptions();
    applySkillOptions();
    player_.place(player_.body().position, player_.body().facing);
    if (spawnNearCreature_.empty() && !spawnAt_) spawnPoint_ = player_.body().position;
    spawnFacing_ = player_.body().facing;
    prevFollow_ = follow_;

    engine::logInfo("world seed %u | F1: next view | F5: reload shaders + data | F2: lighting | F3: free camera | "
                    "F4 (hold): fast-forward time | LMB/RMB: attack, C/Alt: dodge | K: skills | Esc: release mouse | F10: quit", seed_);
    return true;
}

bool RpgApp::loadItems() {
    if (!items_.load(kItemsPath, kLootPath)) {
        return items_.db().size() > 0;  // keep going on the previous items
    }
    return true;
}

bool RpgApp::loadCharacters() {
    if (!characters_.load(kCharactersPath)) return false;  // the previous data stays
    // Every material the characters use should exist.
    for (const std::string& name : characters_.db().materials()) {
        if (materials_.layerOf(name) < 0) {
            engine::logError("%s: material '%s' isn't in data/materials.txt (drawn in a flat color)", kCharactersPath,
                             name.c_str());
        }
    }
    return true;
}

bool RpgApp::loadDialogue() {
    const std::optional<std::string> text = engine::readTextFile(kDialoguePath);
    if (!text) return false;
    DialogueDb db;
    std::vector<std::string> errors;
    if (!DialogueDb::parse(*text, db, errors)) {
        for (const std::string& e : errors) engine::logError("%s %s", kDialoguePath, e.c_str());
        engine::logError("dialogue not reloaded: fix the errors above and press F5");
        return false;
    }
    dialogue_ = std::move(db);
    return true;
}

bool RpgApp::loadCreatures() {
    if (!creatureData_.load(kCreaturesPath)) return false;  // the previous data stays
    const CreatureDb& db = creatureData_.db();
    for (const std::string& name : db.materials()) {
        if (materials_.layerOf(name) < 0) {
            engine::logError("%s: material '%s' isn't in data/materials.txt (drawn in a flat color)", kCreaturesPath,
                             name.c_str());
        }
    }
    for (const CreatureDef& def : db.species()) {
        if (!def.loot.empty() && !items_.loot().find(def.loot)) {
            engine::logError("%s: creature '%s' drops loot table '%s', which isn't in data/loot.txt", kCreaturesPath,
                             def.id.c_str(), def.loot.c_str());
        }
    }
    return true;
}

bool RpgApp::loadWeapons() {
    if (!weapons_.load(kWeaponsPath)) return false;  // the previous data stays
    for (const ProjectileDef& p : weapons_.db().projectiles()) {
        if (!p.ammo.empty() && !items_.db().find(p.ammo)) {
            engine::logError("%s: projectile '%s' uses ammo '%s', which isn't in data/items.txt", kWeaponsPath,
                             p.name.c_str(), p.ammo.c_str());
        }
    }
    for (const char* name : {"sword", "axe", "spear", "dagger", "hammer", "bow", "staff", "pickaxe", "unarmed", "dodge"}) {
        if (!weapons_.db().moveset(name)) engine::logError("%s: no moveset '%s'", kWeaponsPath, name);
    }
    return true;
}

bool RpgApp::loadSkills() {
    return skills_.load(kSkillsPath, items_.db());  // on errors the previous data stays
}

bool RpgApp::loadResources() {
    if (!resources_.load(kResourcesPath, items_.db(), items_.loot(), skills_.db())) return false;  // the previous data stays
    for (const ResourceDef& r : resources_.db().resources()) {
        if (!r.byHand() && r.chips.empty()) {
            engine::logInfo("%s: resource '%s' has no 'chips' colors (hits knock off stone grey)", kResourcesPath, r.id.c_str());
        }
    }
    return true;
}

void RpgApp::buildPlayerModel() {
    const MaterialLookup layerOf = [&](std::string_view name) { return materials_.layerOf(name); };
    player_.build(characters_.db(), playerAppearance_, layerOf);
}

void RpgApp::setPlayerAppearance(Appearance appearance) {
    playerAppearance_ = std::move(appearance);
    buildPlayerModel();
}

bool RpgApp::loadShaders() {
    const bool ok = renderer_.load(RPGLITE_ASSET_DIR "/shaders");
    if (!ui_.load(RPGLITE_SHADER("ui.vert"), RPGLITE_SHADER("ui.frag"))) {
        return false;
    }
    return ok;
}

// The renderer keeps material layers (the water's, the ones that glow at night): they can
// move when materials reload.
void RpgApp::updateRenderLayers() {
    renderer_.setTextures(&materials_.textures());
    renderer_.setLayers(materials_.layerOf("water"), {materials_.layerOf("glass"), materials_.layerOf("lantern"), -1, -1});
}

bool RpgApp::loadMaterials() {
    if (!materials_.load(kMaterialsPath)) {
        return materials_.textures().layers() > 0;  // keep going on the previous materials
    }
    galleryDirty_ = true;
    return true;
}

TerrainLayers RpgApp::terrainLayers() const {
    TerrainLayers layers;
    layers.grass = materials_.layerOf("grass");
    layers.dirt = materials_.layerOf("dirt");
    layers.sand = materials_.layerOf("sand");
    layers.rock = materials_.layerOf("rock");
    layers.snow = materials_.layerOf("snow");
    layers.water = materials_.layerOf("water");
    layers.path = materials_.layerOf("path");
    layers.cobble = materials_.layerOf("paving");
    layers.soil = materials_.layerOf("soil");
    return layers;
}

// Material layers can move on reload, so everything that stores them is rebuilt.
void RpgApp::rebuildAfterMaterialsChange() {
    galleryDirty_ = true;
    updateRenderLayers();
    buildShowcase();
    buildPlayerModel();
    villagerView_.clear();
    lineupDirty_ = true;
    creatureView_.clear();
    bestiaryDirty_ = true;
    combatView_.clear();
    gatheringView_.clear();
    const MaterialLookup layerOf = [&](std::string_view name) { return materials_.layerOf(name); };
    propModels_.build(layerOf);
    chestModel_.build(layerOf);
    groundModels_.build(items_.db(), propModels_);
    world_.reset(seed_, terrainLayers(), &propModels_);
    world_.preload(player_.body().position);
}

// Every material on a cube, in a ring around a small cobble platform.
void RpgApp::buildShowcase() {
    const auto surfaceFor = [&](const char* name, Pal fallback) {
        const int layer = materials_.layerOf(name);
        return layer >= 0 ? engine::texturedSurface(layer) : engine::flatSurface(engine::toRgba8(color(fallback)));
    };

    engine::MeshData mesh;
    mesh.addQuad({-15, 0, 15}, {15, 0, 15}, {15, 0, -15}, {-15, 0, -15}, surfaceFor("grass", Pal::Grass));
    mesh.addBox({0, 0.05f, 0}, {1.5f, 0.05f, 1.5f}, surfaceFor("cobble", Pal::Stone));
    mesh.addBox({0, 0.6f, 0}, {0.5f, 0.5f, 0.5f}, surfaceFor("crate", Pal::Bark));

    const auto& recipes = materials_.library().materials;
    const auto count = static_cast<float>(recipes.size());
    const float radius = std::max(3.5f, count * 1.7f / engine::kTwoPi);
    for (std::size_t i = 0; i < recipes.size(); ++i) {
        const float angle = engine::kTwoPi * static_cast<float>(i) / count;
        const Vec3 center{radius * std::cos(angle), 0.5f, radius * std::sin(angle)};
        mesh.addBox(center, {0.5f, 0.5f, 0.5f}, engine::texturedSurface(static_cast<int>(i)));
    }
    showcase_.upload(mesh);
}

void RpgApp::tick(engine::AppContext& ctx) {
    const engine::Input& input = ctx.input;
    if (input.pressed(engine::Key::F10)) {
        ctx.quitRequested = true;
    }
    if (input.pressed(engine::Key::F5)) {
        reloadRequested_ = true;
    }
    if (input.pressed(engine::Key::F2)) {
        linearLighting_ = !linearLighting_;
        engine::logInfo("lighting: %s", linearLighting_ ? "linear" : "sRGB/gamma");
    }
    if (input.pressed(engine::Key::F1)) {
        if (windowOpen()) closeWindow();
        view_ = nextView(view_);
    }

    player_.beginTick();
    prevFollow_ = follow_;
    if (freezeAfterTicks_ > 0 && worldTicks_ >= freezeAfterTicks_ && view_ == View::World) {
        prevTime_ = time_;  // --freeze-after: the world holds still
        prevClockHours_ = clock_.totalHours();
        syncCursor(ctx);
        return;
    }
    prevFlyCamera_ = flyCamera_;
    prevOrbitAngle_ = orbitAngle_;
    prevTime_ = time_;
    time_ += ctx.tickSeconds;
    if (time_ >= kWindCycle) {  // wrap both so the blend stays continuous
        time_ -= kWindCycle;
        prevTime_ -= kWindCycle;
    }
    if (view_ == View::World) {
        tickWorld(ctx);
    } else if (view_ == View::Showcase) {
        if (input.pressed(engine::Key::Space)) orbitPaused_ = !orbitPaused_;
        if (!orbitPaused_) orbitAngle_ += kOrbitRadiansPerSecond * static_cast<float>(ctx.tickSeconds);
        if (orbitAngle_ > engine::kTwoPi) {  // wrap both so the blend stays continuous
            orbitAngle_ -= engine::kTwoPi;
            prevOrbitAngle_ -= engine::kTwoPi;
        }
    } else if (view_ == View::Characters) {
        lineup_.tick(static_cast<float>(ctx.tickSeconds), input.pressed(engine::Key::Space));
    } else if (view_ == View::Creatures) {
        bestiary_.tick(static_cast<float>(ctx.tickSeconds), input.pressed(engine::Key::Space));
    }
    syncCursor(ctx);
}

void RpgApp::syncCursor(engine::AppContext& ctx) {
    const bool capture = view_ == View::World && cursorWanted_ && !windowOpen();
    if (capture != cursorCaptured_) {
        ctx.window.setRelativeMouseMode(capture);
        cursorCaptured_ = capture;
    }
}

void RpgApp::tickWorld(engine::AppContext& ctx) {
    using engine::Key;
    const engine::Input& input = ctx.input;
    const auto dt = static_cast<float>(ctx.tickSeconds);

    ++worldTicks_;
    tickWindowsAndActions(ctx);
    const bool look = cursorCaptured_ && !windowOpen();

    if (input.pressed(Key::F3)) {
        freeCamera_ = !freeCamera_;
        if (freeCamera_) {  // start the fly camera where the follow camera is
            const float targetHeight = player_.height() * kCameraTargetFraction;
            flyCamera_.position = follow_.eye(player_.body().position + Vec3{0.0f, targetHeight, 0.0f}, ground_, colliders_);
            flyCamera_.yaw = follow_.yaw;
            flyCamera_.pitch = follow_.pitch;
            prevFlyCamera_ = flyCamera_;
        }
    }

    if (freeCamera_) {
        if (!windowOpen()) {
            flyCamera_.tick(input, dt, look, [&](float x, float z) { return std::max(ground_(x, z), kSeaLevel); });
        }
    } else {
        follow_.applyInput(input, look, !windowOpen());
    }
    tickPlayer(ctx, dt, look);  // still falls and settles in free-camera mode
    updateSettlement();

    // The clock (F4 held: fast-forward), the sky it makes, and the weather.
    timeSpeed_ = input.down(Key::F4) ? kFastForward : 1.0f;
    tickEnvironment(dt);

    // Villagers come and go around the player, then live a tick.
    const std::uint64_t villagersStart = engine::nowNs();
    villagers_.update(seed_, player_.body().position, characters_.db(), ground_);
    villagers_.tick(dt, player_.body().position, ground_, worldColliders_);
    villagerTickNs_ += static_cast<double>(engine::nowNs() - villagersStart);
    ++villagerTicks_;
    tickCreatures(ctx, dt);

    groundItems_.tick(dt, surface_, colliders_, [&](std::string_view item) { return items_.db().maxStack(item); });
    chests_.tick(dt);
    // Felled trees and mined rocks grow back when their time comes (not under the player's nose).
    world_.regrow(clock_.totalHours(), player_.body().position, kRegrowKeepClear);
    floating_.tick(dt);
    // Butterflies, fireflies, leaves, smoke, birds, rain... around the player.
    const std::uint64_t ambientStart = engine::nowNs();
    AmbientInputs ambient;
    ambient.seed = seed_;
    ambient.sky = &sky_;
    ambient.player = player_.body().position;
    ambient.playerVelocity = player_.body().velocity;
    ambient.playerOnGround = player_.body().onGround;
    ambient.playerWalkPhase = player_.body().walkPhase;
    ambient.playerSpeed = player_.speed();
    ambient.sprintSpeed = PlayerTuning{}.walkSpeed + 0.5f;
    ambient.eye = followView(follow_, player_.body().position, 0.0f, 0.0f, 0.0).eye;
    if (freeCamera_) ambient.eye = flyCamera_.position;
    ambient.world = &world_;
    ambient_.tick(dt, ambient, particles_);
    ambientTickNs_ += static_cast<double>(engine::nowNs() - ambientStart);
    const std::uint64_t particlesStart = engine::nowNs();
    particles_.tick(dt);
    particleTickNs_ += static_cast<double>(engine::nowNs() - particlesStart);
    hud_.tick(dt, inventory_);
    if (windowOpen() || !player_.alive()) {
        interactions_.clear();
    } else {
        interactions_.update(player_.body().position, player_.body().facing);
    }
    // Walking away from an open chest (or it vanishing) closes its window.
    if (screen_.mode() == InventoryScreen::Mode::Chest) {
        const Chest* chest = chests_.find(screen_.chestId());
        if (!chest || engine::length(chest->placement.position - player_.body().position) > kChestWindowRange) {
            closeWindow();
        }
    }
}

void RpgApp::render(engine::AppContext& ctx, float alpha) {
    if (reloadRequested_) {
        reloadRequested_ = false;
        const bool shadersOk = loadShaders();
        const bool materialsOk = materials_.load(kMaterialsPath);
        const bool itemsOk = items_.load(kItemsPath, kLootPath);
        const bool charactersOk = loadCharacters();
        const bool dialogueOk = loadDialogue();
        const bool creaturesOk = loadCreatures();
        const bool weaponsOk = loadWeapons();
        if (weaponsOk) combat_.setWeapons(&weapons_.db());
        const bool skillsOk = loadSkills();
        const bool resourcesOk = loadResources();
        if (resourcesOk) gathering_.setData(&resources_.db());
        if (materialsOk) {
            rebuildAfterMaterialsChange();
        } else if (itemsOk) {
            groundModels_.build(items_.db(), propModels_);
            combatView_.clear();
        }
        if (charactersOk) {  // residents were made from the old data: they come back with the new
            buildPlayerModel();
            villagers_.reset();
            villagerView_.clear();
            lineupDirty_ = true;
        }
        if (creaturesOk) {  // the same for creatures
            creatures_.reset();
            creatureView_.clear();
            bestiaryDirty_ = true;
        }
        engine::logInfo("reload: shaders %s, materials %s, items %s, characters %s, dialogue %s, creatures %s, weapons %s, "
                        "skills %s, resources %s",
                        shadersOk ? "ok" : "FAILED", materialsOk ? "ok" : "FAILED", itemsOk ? "ok" : "FAILED",
                        charactersOk ? "ok" : "FAILED", dialogueOk ? "ok" : "FAILED", creaturesOk ? "ok" : "FAILED",
                        weaponsOk ? "ok" : "FAILED", skillsOk ? "ok" : "FAILED", resourcesOk ? "ok" : "FAILED");
    }

    switch (view_) {
        case View::World: renderWorld(ctx, alpha); break;
        case View::Showcase: renderShowcase(ctx, alpha); break;
        case View::Materials:
        case View::Patterns: renderGallery(ctx); break;
        case View::Characters: renderCharacters(ctx, alpha); break;
        case View::Creatures: renderCreatures(ctx, alpha); break;
    }
}

float RpgApp::aspect(const engine::AppContext& ctx) const {
    const int width = ctx.window.pixelWidth();
    const int height = ctx.window.pixelHeight();
    return height > 0 ? static_cast<float>(width) / static_cast<float>(height) : 1.0f;
}

RpgApp::CameraView RpgApp::followView(const FollowCamera& camera, Vec3 playerPosition, float aim, float shake,
                                      double time) const {
    FollowCamera cam = camera;
    cam.distance = engine::lerp(cam.distance, std::min(cam.distance, kAimDistance), aim);
    const Vec3 right{std::cos(cam.yaw), 0.0f, -std::sin(cam.yaw)};
    Vec3 target = playerPosition + Vec3{0.0f, player_.height() * kCameraTargetFraction + 0.08f * aim, 0.0f} +
                  right * (kAimShoulder * aim);
    Vec3 eye = cam.eye(target, ground_, colliders_);
    if (shake > 0.0f) {  // trauma squared: small knocks barely move it, big ones rattle
        const auto t = static_cast<float>(time);
        const float amount = shake * shake * kShakeAmplitude;
        const Vec3 offset{std::sin(t * 47.0f) + 0.5f * std::sin(t * 89.0f), std::sin(t * 53.0f + 1.0f),
                          std::sin(t * 41.0f + 2.0f)};
        eye += offset * amount;
        target += offset * (amount * 0.4f);
    }
    CameraView v;
    v.eye = eye;
    v.target = target;
    v.forward = engine::length(target - eye) > 1e-4f ? engine::normalize(target - eye) : forwardOf(cam.yaw);
    v.view = engine::lookAt(eye, target, {0.0f, 1.0f, 0.0f});
    return v;
}

void RpgApp::tickEnvironment(float dt) {
    prevClockHours_ = clock_.totalHours();
    clock_.tick(dt, timeSpeed_);
    sky_ = skyAt(clock_.hour(), rainAt(seed_, clock_.totalHours(), weather_), clock_.day());
    villagers_.setHour(clock_.hour());
}

// Up to kMaxPushers things bending the grass: the player, then the villagers and creatures
// nearest to it.
void RpgApp::collectPushers(const PlayerState& player, std::array<engine::Vec4, WorldRenderer::kMaxPushers>& out) const {
    out = {};
    out[0] = {player.position.x, player.position.y, player.position.z, 0.9f};
    std::array<std::pair<float, engine::Vec4>, 64> near{};
    std::size_t n = 0;
    const auto consider = [&](Vec3 p, float reach) {
        const float d = engine::length(p - player.position);
        if (d < 0.3f || d > kPusherRange || n >= near.size()) return;
        near[n++] = {d, engine::Vec4{p.x, p.y, p.z, reach}};
    };
    for (const auto& v : villagers_.all()) {
        if (!v->indoors) consider(v->body.position, 0.8f);
    }
    for (const auto& c : creatures_.all()) {
        if (c->alive()) consider(c->body.position, c->radius + 0.5f);
    }
    std::sort(near.begin(), near.begin() + static_cast<std::ptrdiff_t>(n),
              [](const auto& a, const auto& b) { return a.first < b.first; });
    for (std::size_t i = 0; i < n && i + 1 < out.size(); ++i) out[i + 1] = near[i].second;
}

void RpgApp::renderWorld(engine::AppContext& ctx, float alpha) {
    const PlayerState player = blendPlayer(player_.previous(), player_.body(), alpha);
    const double now = prevTime_ + (time_ - prevTime_) * static_cast<double>(alpha);
    Vec3 eye;
    Mat4 view;
    std::optional<Vec3> focus;
    if (freeCamera_) {
        const FlyCamera fly = FlyCamera::blend(prevFlyCamera_, flyCamera_, alpha);
        eye = fly.position;
        view = fly.view();
    } else {
        const CameraView cam = followView(FollowCamera::blend(prevFollow_, follow_, alpha), player.position,
                                          combat_.aim(alpha), combat_.shake(), now);
        eye = cam.eye;
        view = cam.view;
        focus = cam.target;
    }
    world_.update(freeCamera_ ? eye : player.position, kChunkBudgetNs);

    // The sky between the last two ticks.
    const double hours = prevClockHours_ + (clock_.totalHours() - prevClockHours_) * static_cast<double>(alpha);
    const float rain = rainAt(seed_, hours, weather_);
    const SkyState sky = skyAt(hourOfDay(hours), rain, static_cast<std::int64_t>(std::floor(hours / kHoursPerDay)));

    WorldRenderer::Frame frame;
    frame.view = view;
    frame.fovY = kFovY;
    frame.aspect = aspect(ctx);
    const float viewDistance = world_.viewDistance();
    frame.farPlane = viewDistance + kChunkSize;
    frame.eye = eye;
    frame.focus = focus;
    frame.pixelWidth = ctx.window.pixelWidth();
    frame.pixelHeight = ctx.window.pixelHeight();
    frame.time = static_cast<float>(now);
    frame.seconds = hours / clock_.hoursPerSecond();
    frame.sky = &sky;
    frame.lighting = lightingFor(sky, linearLighting_);
    // Fully fogged before chunks pop in; rain pulls the haze closer.
    frame.lighting.fogStart = viewDistance * 0.6f * (1.0f - 0.45f * rain);
    frame.lighting.fogEnd = viewDistance * 0.95f * (1.0f - 0.2f * rain);
    ambient_.lightLamps(frame.lighting, sky.night, eye);
    collectPushers(player, frame.pushers);

    const std::uint64_t skyStart = engine::nowNs();
    renderer_.begin(frame);
    skyDrawNs_ += static_cast<double>(engine::nowNs() - skyStart);
    renderer_.drawWorld(world_, frame);
    renderer_.drawLit(frame, [&](GLint model) {
        groundModels_.draw(model, groundItems_, alpha, eye, kItemDrawDistance);
        chestModel_.draw(model, chests_, alpha, eye, kChestDrawDistance);
        gatheringView_.drawFalling(model, gathering_, propModels_, alpha);
    });
    const MaterialLookup layerOf = [&](std::string_view name) { return materials_.layerOf(name); };
    const ItemDef* hand = handItem();

    // Characters: the player and the villagers in view, bodies, ink outlines, then blob shadows.
    villagerView_.sync(villagers_, characters_.db(), layerOf, eye, kVillagerModelBudgetNs);
    creatureView_.sync(creatures_, creatureData_.db(), layerOf, eye, kCreatureModelBudgetNs);
    const std::uint64_t charactersStart = engine::nowNs();
    drawList_.clear();
    player_.collect(alpha, combat_.poseLayers(alpha), ground_, drawList_);
    combatView_.collect(hand, player_, layerOf, drawList_);
    villagerView_.collect(villagers_, alpha, frame.frustum, eye, ground_, drawList_);
    const std::uint64_t creaturesStart = engine::nowNs();
    creatureView_.collect(creatures_, alpha, frame.frustum, eye, ground_, drawList_);
    creatureDrawNs_ += static_cast<double>(engine::nowNs() - creaturesStart);
    creaturesDrawn_ += static_cast<double>(creatureView_.drawn());
    renderer_.drawCharacters(drawList_, frame, kOutlineWidth);
    characterDrawNs_ += static_cast<double>(engine::nowNs() - charactersStart);
    charactersDrawn_ += static_cast<double>(drawList_.size());
    ++characterFrames_;

    // Arrows (lit meshes), then the blended effects: particles, trails, the bow string, bolts,
    // and the ambient life (butterflies, birds, lamp halos, rain).
    renderer_.drawLit(frame, [&](GLint model) { combatView_.drawArrows(model, combat_, player_, hand, layerOf, alpha, eye); });
    const std::uint64_t fxStart = engine::nowNs();
    fx_.clear();
    particles_.append(fx_, frame.camRight, frame.camUp, alpha);
    combatView_.appendEffects(fx_, combat_, player_, hand, alpha, frame.camRight, frame.camUp, eye);
    const std::uint64_t ambientStart = engine::nowNs();
    ambient_.append(fx_, {eye, frame.camRight, frame.camUp, &sky, alpha});
    ambientDrawNs_ += static_cast<double>(engine::nowNs() - ambientStart);
    fxBuildNs_ += static_cast<double>(engine::nowNs() - fxStart);
    particlesAlive_ += static_cast<double>(particles_.size());
    renderer_.drawEffects(fx_, frame);

    renderUi(ctx, frame.viewProj, alpha);

    char place[96] = "wilds";
    if (currentSettlement_) {
        std::snprintf(place, sizeof(place), "%s (%s)", currentSettlement_->name.c_str(),
                      std::string(settlementKindName(currentSettlement_->kind)).c_str());
    }
    const int minutes = static_cast<int>(sky.hour * 60.0f);
    char status[600];
    std::snprintf(status, sizeof(status),
                  "World  day %d %02d:%02d%s%s  player %.0f %.0f %.0f  %s  |  chunks %d drawn / %d loaded, %.2f ms each, "
                  "detail %d / %.2f ms  |  villagers %d drawn / %d  |  creatures %d drawn / %d  |  hp %.0f  |  fx %d  |  "
                  "ui %d draws  |  %s",
                  static_cast<int>(std::floor(hours / kHoursPerDay)) + 1, minutes / 60, minutes % 60,
                  rain > 0.05f ? " rain" : "", timeSpeed_ > 1.0f ? " >>" : "", static_cast<double>(player.position.x),
                  static_cast<double>(player.position.y), static_cast<double>(player.position.z), place,
                  world_.drawnChunks(), static_cast<int>(world_.loadedChunks()), world_.averageGenerateMs(),
                  world_.drawnDetailChunks(), world_.averageDetailMs(), villagerView_.drawn(),
                  static_cast<int>(villagers_.size()), creatureView_.drawn(), creatures_.alive(),
                  static_cast<double>(player_.vitals().health), static_cast<int>(particles_.size()), ui_.lastDrawCalls(),
                  freeCamera_ ? "FREE CAMERA: mouse look, WASD, Space/Ctrl, Shift, F3 back"
                              : "WASD move, Shift sprint, Space jump, LMB attack, RMB guard/aim/skill, C/Alt dodge, "
                                "mouse look, wheel zoom, E interact, Q drop, Tab/I inventory, K skills, 1-8 hotbar, "
                                "Esc mouse, F1 views, F3 free camera, F4 fast-forward time, F10 quit");
    ctx.status = status;
}

void RpgApp::renderUi(engine::AppContext& ctx, const Mat4& viewProj, float alpha) {
    const int width = ctx.window.pixelWidth(), height = ctx.window.pixelHeight();
    ui_.begin();
    engine::UiBatch& batch = ui_.batch();
    const ui::Canvas canvas = ui::Canvas::forWindow(width, height);
    Hud::View view{items_, inventory_, interactions_.target(), viewProj};
    view.showHotbar = !windowOpen() && player_.life().darkness() < 0.5f;
    view.showPrompt = !windowOpen() && !freeCamera_ && player_.alive();
    // The speech bubble replaces the prompt over someone who's talking.
    if (const std::optional<Interactable>& target = interactions_.target(); target && target->source == villagerSource_) {
        const Villager* v = villagers_.find(target->id);
        if (v && v->talking()) view.showPrompt = false;
    }
    view.cursorReleased = !cursorWanted_ && !windowOpen();
    if (screen_.isOpen()) {
        const InventoryScreen::Context context = screenContext(ctx);
        view.toastBottom = screen_.top(context) - canvas.px(4.0f);
        hud_.draw(batch, canvas, view);
        screen_.draw(batch, context);
    } else if (skillsScreen_.isOpen()) {
        hud_.draw(batch, canvas, view);
        const float density = ctx.window.pixelDensity();
        skillsScreen_.draw(batch, canvas, items_, skills_.db(), playerSkills_,
                           {ctx.input.mouseX() * density, ctx.input.mouseY() * density});
    } else {
        if (!freeCamera_) {
            const bool prompt = view.showPrompt && interactions_.target().has_value();
            gatheringView_.drawUi(batch, canvas, viewProj, gathering_, player_.body().position, kGatherTextDistance,
                                  prompt);
        }
        combatView_.drawUi(batch, canvas, viewProj, combat_, player_, creatures_, alpha);
        floating_.draw(batch, canvas, viewProj);
        hud_.draw(batch, canvas, view);
    }
    if (!windowOpen() && !freeCamera_) villagerView_.drawBubbles(villagers_, alpha, batch, canvas, viewProj);
    ui_.render(width, height);
}

// --- gameplay ---------------------------------------------------------------------------

InventoryScreen::Context RpgApp::screenContext(engine::AppContext& ctx) {
    Chest* chest = screen_.mode() == InventoryScreen::Mode::Chest ? chests_.find(screen_.chestId()) : nullptr;
    const float density = ctx.window.pixelDensity();
    return {inventory_, chest ? &chest->contents : nullptr, items_,
            ui::Canvas::forWindow(ctx.window.pixelWidth(), ctx.window.pixelHeight()),
            {ctx.input.mouseX() * density, ctx.input.mouseY() * density}};
}

// Windows, hotbar keys, E and Q, and getting the mouse back after Esc. Runs before
// movement in every World-view tick.
void RpgApp::tickWindowsAndActions(engine::AppContext& ctx) {
    using engine::Key;
    const engine::Input& input = ctx.input;

    if (input.pressed(Key::Escape)) {
        if (windowOpen()) {
            closeWindow();
        } else {
            cursorWanted_ = false;
        }
    } else if (!cursorWanted_ && !windowOpen() && input.mousePressed(engine::MouseButton::Left)) {
        cursorWanted_ = true;  // this click only takes the mouse back
    }

    if (input.pressed(Key::Tab) || input.pressed(Key::I)) {
        if (windowOpen()) {
            closeWindow();
        } else {
            openInventory(ctx);
        }
    }
    if (input.pressed(Key::K)) {  // the Skills window (from the inventory: switches to it)
        if (skillsScreen_.isOpen()) {
            closeWindow();
        } else {
            if (screen_.isOpen()) closeWindow();
            openSkills(ctx);
        }
    }
    for (int i = 0; i < PlayerInventory::kHotbarSlots; ++i) {
        if (input.pressed(static_cast<Key>(static_cast<int>(Key::Num1) + i))) inventory_.selected = i;
    }
    if (input.pressed(Key::E)) {
        if (screen_.mode() == InventoryScreen::Mode::Chest) {
            closeWindow();
        } else if (!windowOpen() && !freeCamera_ && player_.controllable()) {
            interactions_.interact();
            if (pendingChest_) {  // the chest source asked to open its window
                openChest(ctx, pendingChest_);
                pendingChest_ = 0;
            }
        }
    }
    if (input.pressed(Key::Q) && !windowOpen()) {  // Q drops one, Ctrl+Q the whole stack
        ItemStack& hand = inventory_.selectedStack();
        if (!hand.empty()) {
            const int count = input.ctrlDown() ? hand.count : 1;
            dropInFront({hand.item, count});
            hand.count -= count;
            if (hand.count <= 0) hand.clear();
        }
    }
    if (screen_.isOpen()) {
        std::vector<ItemStack> drops;
        InventoryScreen::Context context = screenContext(ctx);
        screen_.handleInput(input, context, drops);
        for (const ItemStack& stack : drops) dropInFront(stack);
    }
}

void RpgApp::openInventory(engine::AppContext& ctx) {
    screen_.openInventory();
    syncCursor(ctx);
    // The pointer starts on the item in hand.
    const engine::UiRect slot = ui::hotbarSlot(ui::Canvas::forWindow(ctx.window.pixelWidth(), ctx.window.pixelHeight()),
                                               inventory_.selected);
    const float density = ctx.window.pixelDensity();
    const float x = (slot.x + 0.5f * slot.w) / density, y = (slot.y + 0.5f * slot.h) / density;
    ctx.window.warpMouse(x, y);
    ctx.input.setMousePosition(x, y);
}

void RpgApp::openChest(engine::AppContext& ctx, std::uint64_t id) {
    Chest* chest = chests_.find(id);
    if (!chest) return;
    const Container& contents = chests_.contents(*chest, items_.db(), items_.loot(), seed_);
    screen_.openChest(id, chest->placement.name);
    chests_.setOpen(id, true);
    syncCursor(ctx);
    // The pointer starts on the chest's first item (or its first slot).
    const InventoryScreen::Context context = screenContext(ctx);
    const InventoryScreen::Layout layout =
        InventoryScreen::layout(InventoryScreen::Mode::Chest, context.canvas, contents.size(), chest->placement.name);
    const InventoryScreen::SlotView* target = nullptr;
    for (const InventoryScreen::SlotView& view : layout.slots) {
        if (view.group != InventoryScreen::Group::Chest) continue;
        if (!target) target = &view;
        if (!contents[view.index].empty()) {
            target = &view;
            break;
        }
    }
    if (target) {
        const float density = ctx.window.pixelDensity();
        const float x = (target->rect.x + 0.5f * target->rect.w) / density;
        const float y = (target->rect.y + 0.5f * target->rect.h) / density;
        ctx.window.warpMouse(x, y);
        ctx.input.setMousePosition(x, y);
    }
}

void RpgApp::openSkills(engine::AppContext& ctx) {
    skillsScreen_.open();
    syncCursor(ctx);
}

void RpgApp::closeWindow() {
    skillsScreen_.close();
    if (screen_.mode() == InventoryScreen::Mode::Chest) chests_.setOpen(screen_.chestId(), false);
    std::vector<ItemStack> drops;
    screen_.close(inventory_, items_, drops);
    for (const ItemStack& stack : drops) dropInFront(stack);
}

void RpgApp::dropInFront(const ItemStack& stack) {
    if (stack.empty()) return;
    const Vec3 forward = forwardOf(player_.body().facing);
    const Vec3 hand = player_.body().position + Vec3{0.0f, 1.0f, 0.0f} + forward * 0.3f;
    spawnGroundItem(stack.item, stack.count, hand, forward * kThrowSpeed + Vec3{0.0f, kThrowLift, 0.0f});
}

std::uint32_t RpgApp::spawnGroundItem(std::string_view item, int count, Vec3 position, Vec3 velocity) {
    return groundItems_.spawn(item, count, position, velocity);
}

void RpgApp::giveItems(std::string_view item, int count) {
    const int left = inventory_.add(items_.db(), item, count);
    if (count > left) hud_.itemToast(item, count - left, items_.db());
    if (left > 0) {
        spawnGroundItem(item, left, player_.body().position + Vec3{0.0f, 0.5f, 0.0f}, {});
        hud_.toast("Inventory full", {}, Pal::Rose);
    }
}

void RpgApp::registerInteractions() {
    // Pickable props: sticks, stones, flowers, mushrooms.
    // Pickable props (sticks, stones, flowers, mushrooms) and other things picked by hand
    // (berry bushes): data/resources.txt says what they give and train.
    interactions_.add({"props",
                       [this](Vec3 center, float radius, std::vector<Interactable>& out) {
                           pickables_.clear();
                           world_.pickablesNear(center, radius, pickables_);
                           for (const Pickable& p : pickables_) {
                               Interactable it;
                               it.id = p.id;
                               it.position = p.position;
                               it.promptHeight = 0.35f;
                               it.verb = "Pick up";
                               it.name = std::string(items_.db().name(p.item));
                               it.icon = std::string(p.item);
                               out.push_back(std::move(it));
                           }
                           handProps_.clear();
                           world_.propsNear(center, radius, resources_.db().handKinds(), handProps_);
                           for (const PropInstance& prop : handProps_) {
                               const ResourceDef* def = resources_.db().find(prop.kind, prop.variant);
                               if (!propInfo(prop.kind).item.empty() || !def || !def->byHand()) continue;
                               if (world_.isHarvested(prop.id) || engine::length(prop.position - center) > radius) continue;
                               Interactable it;
                               it.id = prop.id;
                               it.position = prop.position;
                               it.promptHeight = def->top * prop.scale;
                               it.verb = "Pick";
                               it.name = def->name;
                               if (const LootTable* loot = items_.loot().find(def->loot); loot && !loot->always.empty()) {
                                   it.icon = loot->always.front().item;
                                   it.name = std::string(items_.db().name(it.icon));
                               }
                               out.push_back(std::move(it));
                           }
                       },
                       [this](const Interactable& target) {
                           GatherEvents events;
                           const auto fits = [this](const std::vector<ItemStack>& give) {
                               for (const ItemStack& stack : give) {
                                   if (inventory_.slots.room(items_.db(), stack.item) < stack.count) return false;
                               }
                               return true;
                           };
                           if (gathering_.pick(target.id, gatherWorld(), fits, events) == Gathering::Pick::Full) {
                               hud_.toast("Inventory full", {}, Pal::Rose);
                           }
                           applyGatherEvents(events);
                       }});
    // Items lying on the ground.
    interactions_.add({"ground items",
                       [this](Vec3 center, float radius, std::vector<Interactable>& out) {
                           std::vector<const GroundItem*> near;
                           groundItems_.near(center, radius, near);
                           for (const GroundItem* g : near) {
                               Interactable it;
                               it.id = g->id;
                               it.position = g->position;
                               it.promptHeight = 0.4f;
                               it.verb = "Pick up";
                               it.name = std::string(items_.db().name(g->stack.item));
                               it.icon = g->stack.item;
                               it.count = g->stack.count;
                               out.push_back(std::move(it));
                           }
                       },
                       [this](const Interactable& target) {
                           GroundItem* g = groundItems_.find(static_cast<std::uint32_t>(target.id));
                           if (!g) return;
                           const ItemStack stack = g->stack;
                           const int taken = stack.count - inventory_.add(items_.db(), stack.item, stack.count);
                           if (taken <= 0) {
                               hud_.toast("Inventory full", {}, Pal::Rose);
                               return;
                           }
                           g->stack.count -= taken;
                           if (g->stack.count <= 0) groundItems_.remove(g->id);
                           hud_.itemToast(stack.item, taken, items_.db());
                       }});
    // Chests.
    interactions_.add({"chests",
                       [this](Vec3 center, float radius, std::vector<Interactable>& out) {
                           std::vector<const Chest*> near;
                           chests_.near(center, radius, near);
                           for (const Chest* chest : near) {
                               Interactable it;
                               it.id = chest->placement.id;
                               it.position = chest->placement.position;
                               it.promptHeight = kChestHeight + 0.3f;
                               it.verb = "Open";
                               it.name = chest->placement.name;
                               out.push_back(std::move(it));
                           }
                       },
                       [this](const Interactable& target) { pendingChest_ = target.id; }});
    // Villagers: talk to them.
    villagerSource_ = interactions_.add({"villagers",
                                         [this](Vec3 center, float radius, std::vector<Interactable>& out) {
                                             villagers_.gather(center, radius, out);
                                         },
                                         [this](const Interactable& target) {
                                             villagers_.talk(target.id, dialogue_, characters_.db());
                                         }});
}

// --talk <role|stall|any>: the nearest such villager, with the player in front of them, talking.
void RpgApp::talkAtStart() {
    const Villager* best = nullptr;
    float bestDistance = 0.0f;
    for (const auto& v : villagers_.all()) {
        if (v->indoors) continue;  // gone in for the night
        // "stall": a vendor at a market stall; "any": anyone.
        if (talkRole_ == "stall" ? v->resident.stall < 0 : (talkRole_ != "any" && v->resident.role != talkRole_)) continue;
        const float d = engine::length(v->body.position - player_.body().position);
        if (!best || d < bestDistance) {
            best = v.get();
            bestDistance = d;
        }
    }
    if (!best) {
        engine::logError("--talk: no %s villager near the player", talkRole_.c_str());
        return;
    }
    const float yaw = best->body.facing;
    const Vec3 forward{-std::sin(yaw), 0.0f, -std::cos(yaw)};
    const float distance = best->resident.stall >= 0 ? 1.9f : 1.5f;  // vendors: across the counter
    const Vec3 p = best->body.position + forward * distance;
    player_.body().position = {p.x, ground_(p.x, p.z), p.z};
    player_.body().facing = yaw + engine::kPi;  // facing the villager
    world_.preload(player_.body().position);
    // The camera from the side, a little behind the player: the first side where walls
    // don't pull it in and it isn't under a roof.
    const Vec3 target = player_.body().position + Vec3{0.0f, player_.height() * kCameraTargetFraction, 0.0f};
    const SettlementPtr here = settlementAt(seed_, player_.body().position.x, player_.body().position.z, 10.0f);
    for (const float offset : {0.9f, -0.9f, 1.6f, -1.6f, 0.4f, -0.4f, 2.4f, -2.4f, 0.0f}) {
        follow_.yaw = yaw + engine::kPi + offset;
        const Vec3 eye = follow_.eye(target, ground_, colliders_);
        bool clear = engine::length(eye - target) > 0.85f * follow_.distance;
        if (here) {
            for (const Building& b : here->buildings) clear = clear && !b.contains({eye.x, eye.z}, 1.5f);
        }
        if (clear) break;
    }
    villagers_.talk(best->resident.id, dialogue_, characters_.db());
    engine::logInfo("--talk: %s (%s): \"%s\"", best->resident.name.c_str(), best->resident.role.c_str(),
                    best->line.c_str());
}

// The chest next to the spawn point, a few steps ahead of the camera, facing the player.
void RpgApp::placeStarterChest() {
    const Vec3 forward{-std::sin(follow_.yaw), 0.0f, -std::cos(follow_.yaw)};
    const Vec3 right{std::cos(follow_.yaw), 0.0f, -std::sin(follow_.yaw)};
    std::vector<Collider> nearby;
    for (const float side : {0.9f, -0.9f, 1.8f, -1.8f, 0.0f, 2.7f, -2.7f}) {
        for (const float ahead : {2.6f, 3.4f, 2.0f, 4.2f}) {
            const Vec3 p = player_.body().position + forward * ahead + right * side;
            const SurfacePoint s = world_.surfaceAt(p.x, p.z);
            if (s.height < kSeaLevel + 0.3f || s.normal.y < 0.85f) continue;
            nearby.clear();
            world_.collidersNear(p.x, p.z, 1.2f, nearby);
            if (!nearby.empty()) continue;
            ChestPlacement chest;
            chest.id = chestId("starter", 0, 0, 0);
            chest.yaw = std::atan2(-(player_.body().position.x - p.x), -(player_.body().position.z - p.z));
            chest.position = {p.x, chestBaseHeight(surface_, {p.x, p.z}, chest.yaw), p.z};
            chest.lootTable = "starter_chest";
            chests_.place(chest);
            return;
        }
    }
}

void RpgApp::applyStartOptions(engine::AppContext& ctx) {
    if (!spawnNear_.empty()) {  // stand 1.3 m from the nearest prop giving that item, facing it
        pickables_.clear();
        world_.pickablesNear(player_.body().position, 120.0f, pickables_);
        const Pickable* best = nullptr;
        for (const Pickable& p : pickables_) {
            if (p.item == spawnNear_ &&
                (!best || engine::length(p.position - player_.body().position) < engine::length(best->position - player_.body().position))) {
                best = &p;
            }
        }
        // Things picked by hand whose loot gives it (berry bushes: --spawn-near berries).
        std::optional<Pickable> bush;
        if (!best) {
            handProps_.clear();
            world_.propsNear(player_.body().position, 120.0f, resources_.db().handKinds(), handProps_);
            for (const PropInstance& prop : handProps_) {
                const ResourceDef* def = resources_.db().find(prop.kind, prop.variant);
                const LootTable* loot = def ? items_.loot().find(def->loot) : nullptr;
                if (!loot || loot->always.empty() || loot->always.front().item != spawnNear_) continue;
                if (!bush || engine::length(prop.position - player_.body().position) <
                                 engine::length(bush->position - player_.body().position)) {
                    bush = Pickable{prop.id, prop.kind, {}, prop.position};
                }
            }
            if (bush) best = &*bush;
        }
        if (best) {
            Vec3 away = player_.body().position - best->position;
            away.y = 0.0f;
            away = engine::length(away) > 0.01f ? engine::normalize(away) : Vec3{0.0f, 0.0f, 1.0f};
            const Vec3 p = best->position + away * (bush ? 1.6f : 1.3f);
            player_.body().position = {p.x, ground_(p.x, p.z), p.z};
            player_.body().facing = std::atan2(away.x, away.z);  // facing -away
            follow_.yaw = player_.body().facing + 0.8f;            // from the side, so the body doesn't hide it
            world_.preload(player_.body().position);
        } else {
            engine::logError("--spawn-near: no '%s' prop near the spawn", spawnNear_.c_str());
        }
    }
    if (spawnNearCreature_.empty() && spawnNearOre_.empty()) placeStarterChest();  // it would stand in the way there
    if (giveAll_) {  // a stack of every item, for trying them out
        for (const ItemDef& item : items_.db().items()) giveItems(item.id, std::min(item.maxStack, 12));
    }
    if (dropAll_) {  // one of each item (a few of some) in an arc in front of the player
        const auto all = items_.db().items();
        for (std::size_t i = 0; i < all.size(); ++i) {
            const float t = all.size() > 1 ? static_cast<float>(i) / static_cast<float>(all.size() - 1) : 0.5f;
            const float angle = player_.body().facing + (t - 0.5f) * 2.4f;
            const float distance = 1.6f + 0.75f * static_cast<float>(i % 3);
            const Vec3 p = player_.body().position + Vec3{-std::sin(angle), 0.0f, -std::cos(angle)} * distance;
            const int count = all[i].maxStack > 1 ? 1 + static_cast<int>(i % 3) * 2 : 1;
            spawnGroundItem(all[i].id, count, {p.x, ground_(p.x, p.z) + 0.3f, p.z}, {});
        }
        groundItems_.settleAll(static_cast<float>(ctx.tickSeconds), surface_, colliders_);
    }
    if (startWindow_ == StartWindow::Released) {
        cursorWanted_ = false;
    } else if (startWindow_ == StartWindow::Inventory) {
        openInventory(ctx);
    } else if (startWindow_ == StartWindow::Skills) {
        openSkills(ctx);
    } else if (startWindow_ == StartWindow::Chest) {
        const std::uint64_t id = chestId("starter", 0, 0, 0);
        openChest(ctx, id);
        if (Chest* chest = chests_.find(id)) chest->lid = chest->prevLid = 1.0f;  // already open
    }
    interactions_.update(player_.body().position, player_.body().facing);
}

// --spawn-at: the nearest settlement of a kind, standing where its main road comes in
// (villages, towns) or in front of the door (huts), looking at its heart.
void RpgApp::spawnAtSettlement() {
    const SettlementPtr s = nearestSettlement(seed_, player_.body().position.x, player_.body().position.z, *spawnAt_, 6000.0f);
    if (!s) {
        engine::logError("--spawn-at: no %s within 6 km", std::string(settlementKindName(*spawnAt_)).c_str());
        return;
    }
    engine::Vec2 from = s->approach - s->heart;
    from = engine::length(from) > 0.01f ? engine::normalize(from) : engine::Vec2{0.0f, 1.0f};
    const float distance = s->kind == SettlementKind::Town      ? s->heartRadius + 3.0f
                           : s->kind == SettlementKind::Village ? s->heartRadius + 6.0f
                                                                : engine::length(s->approach - s->heart) * 0.75f;
    const engine::Vec2 p = s->heart + from * distance;
    player_.body().position = {p.x, ground_(p.x, p.y), p.y};
    player_.body().facing = std::atan2(from.x, from.y);  // facing -from, toward the heart
    follow_.yaw += player_.body().facing;
    engine::logInfo("--spawn-at: %s (%s) at %.0f, %.0f", s->name.c_str(), std::string(settlementKindName(s->kind)).c_str(),
                    static_cast<double>(p.x), static_cast<double>(p.y));
}

// Tracks the settlement the player is in; entering one shows its name.
void RpgApp::updateSettlement() {
    const engine::Vec2 p{player_.body().position.x, player_.body().position.z};
    if (currentSettlement_ && !currentSettlement_->contains(p, 10.0f)) currentSettlement_.reset();
    if (currentSettlement_) return;
    if (SettlementPtr s = settlementAt(seed_, p.x, p.y)) {
        hud_.toast(s->kind == SettlementKind::Hut ? s->name : "Welcome to " + s->name, {}, Pal::Black);
        lastSettlement_ = s;
        currentSettlement_ = std::move(s);
    }
}

void RpgApp::shutdown(engine::AppContext&) {
    engine::logInfo("world: %d chunks loaded, %.2f ms per chunk (terrain + props), %.2f ms per detail mesh",
                    static_cast<int>(world_.loadedChunks()), world_.averageGenerateMs(), world_.averageDetailMs());
    if (villagerTicks_ > 0 && characterFrames_ > 0) {
        engine::logInfo("characters: %d villagers, %.3f ms per tick; %.1f drawn per frame, %.3f ms per frame to pose and "
                        "draw them; %d models built",
                        static_cast<int>(villagers_.size()), villagerTickNs_ * 1e-6 / villagerTicks_,
                        charactersDrawn_ / characterFrames_, characterDrawNs_ * 1e-6 / characterFrames_,
                        villagerView_.built());
        engine::logInfo("creatures: %.1f alive on average, %.3f ms per tick; %.1f drawn per frame, %.3f ms per frame to "
                        "pose and collect them; %d models built",
                        creaturesActive_ / villagerTicks_, creatureTickNs_ * 1e-6 / villagerTicks_,
                        creaturesDrawn_ / characterFrames_, creatureDrawNs_ * 1e-6 / characterFrames_,
                        creatureView_.built());
        engine::logInfo("combat: %.3f ms per tick (player combat and projectiles); particles: %.1f alive on average, "
                        "%.3f ms per tick to move them, %.3f ms per frame to build the effects batch (one draw)",
                        combatTickNs_ * 1e-6 / villagerTicks_, particlesAlive_ / characterFrames_,
                        particleTickNs_ * 1e-6 / villagerTicks_, fxBuildNs_ * 1e-6 / characterFrames_);
        engine::logInfo("ambience: %.3f ms per tick (butterflies, birds, spawning particles); %.3f ms per frame to draw "
                        "the sky (dome, stars, clouds: %d draws) and %.3f ms to build the ambient effects",
                        ambientTickNs_ * 1e-6 / villagerTicks_, skyDrawNs_ * 1e-6 / characterFrames_,
                        renderer_.skyDrawCalls(), ambientDrawNs_ * 1e-6 / characterFrames_);
        engine::logInfo("gathering: %.3f ms per tick (swings, falls, bars); %d props harvested, waiting to grow back",
                        gatherTickNs_ * 1e-6 / villagerTicks_, static_cast<int>(world_.harvestedProps().size()));
        engine::logInfo("ambience now: %d butterflies, %d fireflies, %d flocks, %d chimneys, %d lamps, %d particles",
                        static_cast<int>(ambient_.butterflies().size()), ambient_.fireflies(),
                        static_cast<int>(ambient_.flocks().size()), static_cast<int>(ambient_.chimneys().size()),
                        static_cast<int>(ambient_.lamps().size()), static_cast<int>(particles_.size()));
    }
}

void RpgApp::renderShowcase(engine::AppContext& ctx, float alpha) {
    ctx.status = "Showcase  (F1: next view, Space: pause orbit)";
    clearTo(Pal::Sky);
    gl::Enable(gl::DEPTH_TEST);
    gl::Enable(gl::CULL_FACE);

    const float orbit = engine::lerp(prevOrbitAngle_, orbitAngle_, alpha);
    const Vec3 eye{9.0f * std::cos(orbit), 4.5f, 9.0f * std::sin(orbit)};
    const Mat4 viewProj = engine::perspective(engine::radians(55.0f), aspect(ctx), 0.1f, 500.0f) *
                          engine::lookAt(eye, {0.0f, 0.4f, 0.0f}, {0.0f, 1.0f, 0.0f});

    renderer_.bindPlainLit(viewProj, defaultLighting(linearLighting_), eye);
    showcase_.draw();
}

void RpgApp::renderCharacters(engine::AppContext& ctx, float alpha) {
    if (lineupDirty_) {
        lineup_.build(characters_.db(), [&](std::string_view name) { return materials_.layerOf(name); });
        lineupDirty_ = false;
    }
    ctx.status = "Characters  (F1: next view, Space: turn them around)";
    clearTo(Pal::Sky);
    gl::Enable(gl::DEPTH_TEST);
    gl::Enable(gl::CULL_FACE);
    const Mat4 viewProj = lineup_.viewProj(aspect(ctx));
    const Vec3 eye = lineup_.eye();
    const LightingSettings lighting = defaultLighting(linearLighting_);

    renderer_.bindPlainLit(viewProj, lighting, eye);
    lineup_.ground().draw();

    drawList_.clear();
    lineup_.collect(alpha, drawList_);
    CharacterRenderer::Frame frame;
    frame.viewProj = viewProj;
    frame.eye = eye;
    frame.lighting = &lighting;
    frame.textures = &materials_.textures();
    frame.outlineWidth = kOutlineWidth;
    renderer_.characters().draw(drawList_, frame);

    const int width = ctx.window.pixelWidth(), height = ctx.window.pixelHeight();
    ui_.begin();
    lineup_.drawLabels(ui_.batch(), ui::Canvas::forWindow(width, height), viewProj);
    ui_.render(width, height);
}

// --- the player and combat -----------------------------------------------------------------

const ItemDef* RpgApp::handItem() const {
    const ItemStack& stack = inventory_.selectedStack();
    return stack.empty() ? nullptr : items_.db().find(stack.item);
}

CombatWorld RpgApp::combatWorld() {
    CombatWorld w;
    w.creatures = &creatures_;
    w.ground = ground_;
    w.colliders = worldColliders_;
    w.particles = &particles_;
    w.countItem = [this](std::string_view item) { return inventory_.count(item); };
    w.takeItem = [this](std::string_view item) { return inventory_.remove(item, 1) == 1; };
    const ItemDef* hand = handItem();
    w.damageScale = playerSkills_.damageScale(skills_.db(), skills_.db().forWeapon(hand ? hand->weapon : WeaponClass::None));
    // With a tool in hand and no creature about, swings turn toward what it gathers.
    w.fallbackTarget = [this](Vec3 from, float yaw, float range, float halfAngle) -> std::optional<Vec3> {
        const ToolStats tool = toolStats(handItem());
        if (tool.kind.empty()) return std::nullopt;
        if (const std::optional<GatherTarget> t = gathering_.targetInFront(world_, from, yaw, range, halfAngle, tool.kind)) {
            return t->prop.position;
        }
        return std::nullopt;
    };
    return w;
}

GatherWorld RpgApp::gatherWorld() {
    GatherWorld w;
    w.world = &world_;
    w.particles = &particles_;
    w.models = &propModels_;
    w.loot = &items_.loot();
    w.skills = &skills_.db();
    w.playerSkills = &playerSkills_;
    w.seed = seed_;
    w.hours = clock_.totalHours();
    return w;
}

// Tool swings against trees, rocks and ore (and the falls and bars), after combat's tick.
void RpgApp::tickGathering(float dt) {
    const std::uint64_t start = engine::nowNs();
    GatherInput in;
    in.position = player_.body().position;
    in.facing = player_.body().facing;
    in.height = player_.height();
    const ActionRunner& runner = combat_.runner();
    if (!runner.dodging() && player_.alive()) {
        in.attack = combat_.attack();
        in.active = runner.phase() == ActionPhase::Active;
    }
    in.swing = runner.swing();
    in.charge = runner.charge();
    in.reach = combat_.stats().reach;
    in.tool = player_.alive() ? toolStats(handItem()) : ToolStats{};
    in.hitCreature = combat_.swingHitCreature();
    gatherEvents_.clear();
    gathering_.tick(dt, in, gatherWorld(), gatherEvents_);
    applyGatherEvents(gatherEvents_);
    gatherTickNs_ += static_cast<double>(engine::nowNs() - start);
}

void RpgApp::applyGatherEvents(const GatherEvents& events) {
    for (const GatherDrop& d : events.drops) spawnGroundItem(d.item, d.count, d.position, d.velocity);
    for (const ItemStack& stack : events.picked) giveItems(stack.item, stack.count);
    for (const GatherXp& xp : events.xp) addSkillXp(xp.skill, xp.xp);
    for (const GatherMessage& m : events.messages) floating_.add(m.position, m.text, m.color);
    if (events.hitstop > 0.0f || events.shake > 0.0f) combat_.impact(events.hitstop, events.shake);
}

void RpgApp::addSkillXp(std::string_view skill, float xp) {
    const SkillGain gain = playerSkills_.addXp(skills_.db(), skill, xp);
    const SkillDef* def = skills_.db().find(skill);
    if (!def || gain.xp <= 0.0f) return;
    hud_.xpToast(skill, def->name, gain.xp, def->icon);
    if (!gain.leveledUp()) return;
    const std::string text = def->name + " " + std::to_string(gain.after) + "!";
    hud_.toast(text, def->icon, Pal::Violet);
    floating_.add(player_.body().position + Vec3{0.0f, player_.height() + 0.45f, 0.0f}, text, Pal::Yellow, true, 2.4f);
    levelUpBurst(particles_, player_.body().position, player_.height(), engine::hashCombine(seed_, ++levelUps_));
    engine::logInfo("level up: %s %d", def->name.c_str(), gain.after);
}

// --autoharvest: walk to the nearest thing the tool in hand can gather, swing at it until
// it's gathered, then stand and watch.
bool RpgApp::autoharvest(PlayerIntent& intent, CombatInput& in) {
    if (autoharvestStart_ < 0) autoharvestStart_ = static_cast<int>(world_.harvestedProps().size());
    if (static_cast<int>(world_.harvestedProps().size()) > autoharvestStart_) return false;
    const ToolStats tool = toolStats(handItem());
    const Vec3 me = player_.body().position;
    // What's in front first (--spawn-near-ore faces a deposit), else the nearest.
    std::optional<GatherTarget> t = gathering_.targetInFront(world_, me, player_.body().facing, 2.0f, 0.8f, tool.kind);
    if (t && checkGate(*t->resource, tool, playerSkills_.level(skills_.db(), t->resource->skill)) != Gate::Ok) t.reset();
    if (!t) {
        t = gathering_.nearestGatherable(world_, me, 40.0f, tool, [this](const std::string& skill) {
            return playerSkills_.level(skills_.db(), skill);
        });
    }
    if (!t) return false;
    const Vec3 to = t->prop.position - me;
    const float d = std::hypot(to.x, to.z);
    if (d < 1e-3f) return false;
    if (t->distance > 0.9f) {
        const Vec3 f = forwardOf(follow_.yaw);
        const Vec3 r{std::cos(follow_.yaw), 0.0f, -std::sin(follow_.yaw)};
        intent.forward = (to.x * f.x + to.z * f.z) / d;
        intent.right = (to.x * r.x + to.z * r.z) / d;
        return true;
    }
    in.move = engine::Vec2{to.x / d, to.z / d};
    in.buttons.primaryPressed = autoharvestTicks_++ % 10 == 0;
    return true;
}

// The player's tick: what the keys and buttons ask for, combat (attacks, dodges, hits,
// projectiles), movement, then health and defeat.
void RpgApp::tickPlayer(engine::AppContext& ctx, float dt, bool look) {
    using engine::Key;
    using engine::MouseButton;
    const engine::Input& input = ctx.input;
    const bool control = !freeCamera_ && !windowOpen();
    PlayerIntent intent;
    if (control) {
        intent.forward = (input.down(Key::W) ? 1.0f : 0.0f) - (input.down(Key::S) ? 1.0f : 0.0f);
        intent.right = (input.down(Key::D) ? 1.0f : 0.0f) - (input.down(Key::A) ? 1.0f : 0.0f);
        intent.sprint = input.down(Key::LShift);
        intent.jump = input.pressed(Key::Space);
    }

    // --autofight: walk up to the nearest creature (screenshots of fights).
    CombatInput harvest;
    const bool harvesting = autoharvest_ && control && player_.controllable() && autoharvest(intent, harvest);
    if (autofight_ && control && player_.controllable()) {
        std::vector<CreatureTarget> around;
        creatures_.near(player_.body().position + Vec3{0.0f, 0.5f, 0.0f}, 25.0f, around);
        if (!around.empty() && around.front().distance > 2.2f) {
            const Vec3 to = around.front().position - player_.body().position;
            const float d = std::hypot(to.x, to.z);
            const Vec3 f = forwardOf(follow_.yaw);
            const Vec3 r{std::cos(follow_.yaw), 0.0f, -std::sin(follow_.yaw)};
            intent.forward = (to.x * f.x + to.z * f.z) / d;
            intent.right = (to.x * r.x + to.z * r.z) / d;
        }
    }

    combat_.equip(handItem());
    CombatInput in;
    if (control && look && playing()) {  // mouse buttons only while the game has the mouse
        in.buttons.primaryPressed = input.mousePressed(MouseButton::Left);
        in.buttons.primaryDown = input.mouseDown(MouseButton::Left);
        in.buttons.secondaryPressed = input.mousePressed(MouseButton::Right);
        in.buttons.secondaryDown = input.mouseDown(MouseButton::Right);
        in.aim = in.buttons.secondaryDown;
    }
    if (control) in.buttons.dodgePressed = input.pressed(Key::C) || input.pressed(Key::LAlt);
    if (harvesting) {  // --autoharvest: face it and click
        in.move = harvest.move;
        in.buttons.primaryPressed = harvest.buttons.primaryPressed;
    }
    if (autofight_ && control && player_.controllable()) {  // --autofight: click at whatever comes close
        const Moveset* set = combat_.moveset();
        const int first = set ? set->first(AttackInput::Primary) : -1;
        const bool ranged = first >= 0 && set->attacks[static_cast<std::size_t>(first)].projectile >= 0;
        std::vector<CreatureTarget> close;
        creatures_.near(player_.body().position + Vec3{0.0f, 0.5f, 0.0f}, ranged ? 18.0f : 2.6f, close);
        if (!close.empty()) {
            const Vec3 to = close.front().position - player_.body().position;
            if (std::hypot(to.x, to.z) > 1e-3f) in.move = engine::normalize(engine::Vec2{to.x, to.z});
            in.buttons.primaryPressed = autofightTicks_++ % 8 == 0;
        }
    }
    const Vec3 forward = forwardOf(follow_.yaw);
    const Vec3 right{std::cos(follow_.yaw), 0.0f, -std::sin(follow_.yaw)};
    const Vec3 wish = forward * intent.forward + right * intent.right;
    if (engine::length(wish) > 1e-3f) in.move = engine::normalize(engine::Vec2{wish.x, wish.z});
    in.cameraYaw = follow_.yaw;
    const CameraView camera = followView(follow_, player_.body().position, combat_.aim(1.0f), 0.0f, 0.0);
    in.eye = camera.eye;
    in.look = camera.forward;

    const std::uint64_t start = engine::nowNs();
    combatEvents_.toasts.clear();
    combatEvents_.alarms.clear();
    const CombatWorld world = combatWorld();
    combat_.tick(dt, in, player_, world, combatEvents_);
    combatTickNs_ += static_cast<double>(engine::nowNs() - start);
    player_.move(intent, follow_.yaw, dt, ground_, colliders_);
    tickGathering(dt);
    // Damage dealt trains the skill of the weapon that dealt it.
    for (const DamageDealt& d : combat_.dealt()) {
        if (const SkillDef* skill = skills_.db().forWeapon(d.weapon)) addSkillXp(skill->id, d.amount * skill->xpPerDamage);
    }
    for (const std::string& text : combatEvents_.toasts) hud_.toast(text, {}, Pal::Rose);
    for (const Vec3& at : combatEvents_.alarms) villagers_.alarm({at.x, at.z}, kAlarmRadius);

    // --defeat: knocked down a moment in (screenshots of the defeat screen).
    if (defeatOption_ && defeatTicks_ > 0 && --defeatTicks_ == 0) hurtPlayer(player_.vitals().health + 1.0f, forwardOf(player_.body().facing), 4.0f);

    switch (player_.tickStatus(dt)) {
        case PlayerLife::Event::Respawn: respawnPlayer(); break;
        case PlayerLife::Event::Revived:
        case PlayerLife::Event::None: break;
    }
    const PlayerVitals& v = player_.vitals();
    hud_.setHealth(v.health, v.maxHealth);
    hud_.setStamina(v.stamina, v.maxStamina, v.exhausted);
    const Moveset* set = combat_.moveset();
    bool manaInUse = false;
    if (set) {
        for (const AttackDef& a : set->attacks) manaInUse = manaInUse || a.mana > 0.0f;
    }
    hud_.setMana(v.mana, v.maxMana, manaInUse);
}

// Back after a defeat: at the last settlement visited (where its road comes in, or a
// hut's door), else where the game started, with everything restored.
void RpgApp::respawnPlayer() {
    Vec3 at = spawnPoint_;
    float facing = spawnFacing_;
    std::string where;
    if (lastSettlement_) {
        const Settlement& s = *lastSettlement_;
        engine::Vec2 p = s.approach;
        engine::Vec2 look = s.heart - s.approach;
        if (s.kind == SettlementKind::Hut && !s.buildings.empty()) {
            p = s.buildings.front().doorFront(1.8f);
            look = s.buildings.front().center - p;
        }
        at = {p.x, ground_(p.x, p.y), p.y};
        facing = engine::length(look) > 0.01f ? std::atan2(-look.x, -look.y) : 0.0f;
        where = s.name;
    } else {
        at.y = ground_(at.x, at.z);
    }
    player_.respawn(at, facing);
    combat_.reset();
    world_.preload(at);
    follow_.yaw = facing;
    follow_.pitch = -0.35f;
    prevFollow_ = follow_;
    hud_.toast(where.empty() ? std::string("You wake up, a little sore") : "You wake up in " + where, {}, Pal::Black);
}

// --hand, --attack, --aim, --vitals: combat states for screenshots.
void RpgApp::applyCombatOptions() {
    if (!handOption_.empty()) {
        if (items_.db().find(handOption_)) {
            inventory_.slots[inventory_.selected] = {handOption_, 1};
        } else {
            engine::logError("--hand: no item '%s' in data/items.txt", handOption_.c_str());
        }
    }
    if (!attackOption_.empty()) {
        // <class>:<step>[:<t>]
        const std::size_t c1 = attackOption_.find(':');
        const std::string cls = attackOption_.substr(0, c1);
        int step = 1;
        float t = -1.0f;
        if (c1 != std::string::npos) {
            const std::string rest = attackOption_.substr(c1 + 1);
            const std::size_t c2 = rest.find(':');
            step = std::max(1, std::atoi(rest.substr(0, c2).c_str()));
            if (c2 != std::string::npos) t = std::strtof(rest.substr(c2 + 1).c_str(), nullptr);
        }
        const bool dodge = cls == "dodge";
        if (!dodge && cls != "unarmed") {  // hold the first item of that class
            for (const ItemDef& item : items_.db().items()) {
                if (weaponClassName(item.weapon) == cls) {
                    inventory_.slots[inventory_.selected] = {item.id, 1};
                    break;
                }
            }
        } else if (cls == "unarmed") {
            inventory_.slots[inventory_.selected].clear();
        }
        combat_.equip(handItem());
        const Moveset* set = dodge ? weapons_.db().dodge() : combat_.moveset();
        if (!set || step > static_cast<int>(set->attacks.size())) {
            engine::logError("--attack: no attack %d for '%s' in data/weapons.txt", step, cls.c_str());
        } else {
            combat_.showAttack(step - 1, dodge, t);
            engine::logInfo("--attack: %s %s%s", cls.c_str(), set->attacks[static_cast<std::size_t>(step - 1)].name.c_str(),
                            t >= 0.0f ? " (frozen)" : " (replayed)");
        }
    }
    if (aimOption_) combat_.forceAim(true);
    if (!vitalsOption_.empty()) {
        float h = 100.0f, st = 100.0f, m = 100.0f;
        std::sscanf(vitalsOption_.c_str(), "%f,%f,%f", &h, &st, &m);
        PlayerVitals& v = player_.vitals();
        v.health = engine::clamp(h, 1.0f, v.maxHealth);
        v.stamina = engine::clamp(st, 0.0f, v.maxStamina);
        v.mana = engine::clamp(m, 0.0f, v.maxMana);
        v.staminaWait = v.manaWait = 1e6f;  // hold them there
        hud_.setHealth(v.maxHealth, v.maxHealth);
        hud_.setHealth(v.health, v.maxHealth);
    }
}

// --- creatures ----------------------------------------------------------------------------

// Creatures come and go around the player, live a tick, and their attacks land.
void RpgApp::tickCreatures(engine::AppContext& ctx, float dt) {
    const std::uint64_t start = engine::nowNs();
    creatures_.update(seed_, player_.body().position, creatureData_.db(), ground_);
    CreaturePlayer who;
    who.position = player_.body().position;
    const float speed = player_.speed();
    who.moving = speed > 0.6f;
    who.sprinting = speed > PlayerTuning{}.walkSpeed + 0.5f;
    who.targetable = player_.alive();
    who.height = player_.height();
    CreatureWorld world;
    world.ground = ground_;
    world.colliders = worldColliders_;
    world.settlementGap = [this](engine::Vec2 p) {
        float gap = 1e9f;
        for (const SettlementPtr& s : settlementsNear(seed_, p.x, p.y, 300.0f)) {
            gap = std::min(gap, engine::length(p - s->center) - s->radius);
        }
        return gap;
    };
    creatureEvents_.clear();
    creatures_.tick(dt, who, world, creatureEvents_);
    creatureTickNs_ += static_cast<double>(engine::nowNs() - start);
    creaturesActive_ += static_cast<double>(creatures_.alive());

    for (const CreatureAttack& attack : creatureEvents_.attacks) {
        hurtPlayer(attack.damage, attack.direction, attack.knockback, attack.creature);
    }
    // Villagers near a creature on the hunt take shelter (checked a few times a second).
    if (creatures_.ticks() % 15 == 0) {
        for (const auto& c : creatures_.all()) {
            if (c->alive() && c->hostile) villagers_.alarm({c->body.position.x, c->body.position.z}, kAlarmRadius);
        }
    }

    // --hit-nearest hits the nearest creature, once, a second in.
    (void)ctx;
    if (hitNearest_ > 0.0f && --hitNearestTicks_ <= 0) {
        std::vector<CreatureTarget> targets;
        creatures_.near(player_.body().position + Vec3{0.0f, 0.5f, 0.0f}, 60.0f, targets);
        if (targets.empty()) {
            engine::logError("--hit-nearest: no creature within 60 m");
        } else {
            CreatureHit hit;
            hit.damage = hitNearest_;
            hit.knockback = 5.0f;
            hit.source = player_.body().position;
            const HitResult r = creatures_.hit(targets.front().id, hit, &creatureEvents_);
            engine::logInfo("--hit-nearest: %s at %.1f m, %s", creatureData_.db().species()[static_cast<std::size_t>(targets.front().species)].name.c_str(),
                            static_cast<double>(targets.front().distance), r.killed ? "killed" : "hurt");
        }
        hitNearest_ = 0.0f;
    }

    hud_.setHealth(player_.vitals().health, player_.vitals().maxHealth);
}

void RpgApp::hurtPlayer(float damage, Vec3 direction, float knockback, std::uint64_t attacker) {
    CreatureAttack attack;
    attack.creature = attacker;
    attack.damage = damage;
    attack.direction = direction;
    attack.knockback = knockback;
    attack.from = player_.body().position - direction;
    combat_.defend(attack, player_, combatWorld());
    hud_.setHealth(player_.vitals().health, player_.vitals().maxHealth);
}

// --spawn-near-creature: a few steps from the nearest group of a species, facing it, just
// outside the distance it notices someone standing still.
void RpgApp::spawnNearCreature() {
    const CreatureDb& db = creatureData_.db();
    const int species = db.indexOf(spawnNearCreature_);
    if (species < 0) {
        engine::logError("--spawn-near-creature: no creature '%s' in data/creatures.txt", spawnNearCreature_.c_str());
        return;
    }
    const engine::Vec2 from{player_.body().position.x, player_.body().position.z};
    const std::optional<SpawnGroup> group = nearestSpawnGroup(seed_, from, db, species, 4000.0f);
    if (!group) {
        engine::logError("--spawn-near-creature: no %s within 4 km", spawnNearCreature_.c_str());
        return;
    }
    const CreatureDef& def = db.species()[static_cast<std::size_t>(species)];
    engine::Vec2 center;
    for (const SpawnMember& m : group->members) center += m.position;
    center = center / static_cast<float>(group->members.size());
    const float distance = engine::clamp(def.alert * 0.65f + 1.5f, 4.5f, 14.0f);
    engine::Vec2 dir = from - center;
    dir = engine::length(dir) > 0.1f ? engine::normalize(dir) : engine::Vec2{0.0f, 1.0f};
    engine::Vec2 spot = center + dir * distance;
    world_.preload({center.x, 0.0f, center.y});
    // Dry, gentle ground with nothing solid (a trunk, a rock) between the player and the
    // group, nor where the camera will be (behind the player, a little to the side so the
    // player doesn't hide them), turning around the group until there's one.
    constexpr float kSideView = 0.6f;
    std::vector<Collider> blocking;
    for (int k = 0; k < 24; ++k) {
        const float a = 0.27f * static_cast<float>((k + 1) / 2) * (k % 2 == 0 ? 1.0f : -1.0f);
        const engine::Vec2 d{std::cos(a) * dir.x - std::sin(a) * dir.y, std::sin(a) * dir.x + std::cos(a) * dir.y};
        const engine::Vec2 p = center + d * distance;
        const SurfacePoint s = terrainSurface(seed_, p.x, p.y);
        if (s.height < kSeaLevel + 0.4f || s.normal.y < 0.8f) continue;
        blocking.clear();
        for (float t = 0.15f; t < 0.85f; t += 0.1f) {
            const engine::Vec2 q = p + (center - p) * t;
            world_.collidersNear(q.x, q.y, 1.2f, blocking);
        }
        const float cameraYaw = std::atan2(d.x, d.y) + kSideView + follow_.yaw;
        const engine::Vec2 eye = p + engine::Vec2{std::sin(cameraYaw), std::cos(cameraYaw)} *
                                         (follow_.distance * std::cos(follow_.pitch));
        world_.collidersNear(eye.x, eye.y, 3.0f, blocking);
        if (k < 23 && !blocking.empty()) continue;
        spot = p;
        break;
    }
    player_.body().position = {spot.x, ground_(spot.x, spot.y), spot.y};
    const engine::Vec2 look = center - spot;
    player_.body().facing = std::atan2(-look.x, -look.y);
    follow_.yaw += player_.body().facing + kSideView;
    engine::logInfo("--spawn-near-creature: %d %s at %.0f, %.0f (%.1f m away)", static_cast<int>(group->members.size()),
                    def.name.c_str(), static_cast<double>(center.x), static_cast<double>(center.y),
                    static_cast<double>(distance));
}

// --spawn-near-ore <tier 1-5 | ore item | resource id>: a few steps from the nearest ore
// deposit of that tier, facing it, with the camera a little to the side.
void RpgApp::spawnNearOre() {
    int tier = 0;
    if (spawnNearOre_.find_first_not_of("0123456789") == std::string::npos) {
        tier = std::atoi(spawnNearOre_.c_str());
    } else {  // a resource (copper_deposit) or the ore its loot gives (copper_ore)
        for (const ResourceDef& r : resources_.db().resources()) {
            const LootTable* loot = items_.loot().find(r.loot);
            const bool gives = loot && std::any_of(loot->always.begin(), loot->always.end(),
                                                   [&](const LootEntry& e) { return e.item == spawnNearOre_; });
            if (r.id != spawnNearOre_ && !gives) continue;
            for (const auto& [kind, variant] : r.props) {
                if (kind == PropKind::OreDeposit && variant >= 0) tier = variant + 1;
            }
        }
    }
    if (tier < 1 || tier > kOreTiers) {
        engine::logError("--spawn-near-ore: '%s' isn't an ore tier (1-%d), an ore or a deposit", spawnNearOre_.c_str(), kOreTiers);
        return;
    }
    // Chunk rings outward from the spawn; chunks too low for the tier are skipped unseen.
    constexpr int kRings = 48;
    constexpr float kMinHeight[kOreTiers] = {3.0f, 8.0f, 24.0f, 34.0f, 46.0f};
    const Vec3 from = player_.body().position;
    const ChunkCoord home = chunkAt(from.x, from.z);
    std::optional<PropInstance> best;
    for (int ring = 0; ring <= kRings && !best; ++ring) {
        for (int dz = -ring; dz <= ring; ++dz) {
            for (int dx = -ring; dx <= ring; ++dx) {
                if (std::max(std::abs(dx), std::abs(dz)) != ring) continue;
                const ChunkCoord c{home.x + dx, home.z + dz};
                const float x0 = static_cast<float>(c.x) * kChunkSize, z0 = static_cast<float>(c.z) * kChunkSize;
                float top = -1e9f;
                for (const engine::Vec2 q : {engine::Vec2{0.5f, 0.5f}, engine::Vec2{0.0f, 0.0f}, engine::Vec2{1.0f, 0.0f},
                                             engine::Vec2{0.0f, 1.0f}, engine::Vec2{1.0f, 1.0f}}) {
                    top = std::max(top, rawTerrainHeight(seed_, x0 + q.x * kChunkSize, z0 + q.y * kChunkSize));
                }
                if (top < kMinHeight[tier - 1] - 10.0f) continue;
                for (const PropInstance& prop : placeProps(seed_, c)) {
                    if (prop.kind != PropKind::OreDeposit || prop.variant != tier - 1) continue;
                    if (!best || engine::length(prop.position - from) < engine::length(best->position - from)) best = prop;
                }
            }
        }
    }
    if (!best) {
        engine::logError("--spawn-near-ore: no tier %d deposit within %.0f km", tier, kRings * kChunkSize / 1000.0f);
        return;
    }
    world_.preload(best->position);
    // Stand a step and a half from its edge on dry, gentle ground with nothing in between,
    // trying the side facing where the player came from first.
    engine::Vec2 dir{from.x - best->position.x, from.z - best->position.z};
    dir = engine::length(dir) > 0.1f ? engine::normalize(dir) : engine::Vec2{0.0f, 1.0f};
    const float distance = 0.62f * best->scale + 1.5f;
    engine::Vec2 spot{best->position.x + dir.x * distance, best->position.z + dir.y * distance};
    std::vector<Collider> nearby;
    for (int k = 0; k < 16; ++k) {
        const float a = 0.39f * static_cast<float>((k + 1) / 2) * (k % 2 == 0 ? 1.0f : -1.0f);
        const engine::Vec2 d{std::cos(a) * dir.x - std::sin(a) * dir.y, std::sin(a) * dir.x + std::cos(a) * dir.y};
        const engine::Vec2 p{best->position.x + d.x * distance, best->position.z + d.y * distance};
        const SurfacePoint ground = world_.surfaceAt(p.x, p.y);
        if (ground.height < kSeaLevel + 0.3f || ground.normal.y < 0.75f) continue;
        nearby.clear();
        world_.collidersNear(p.x, p.y, 0.6f, nearby);
        if (std::any_of(nearby.begin(), nearby.end(), [&](const Collider& c) { return c.propId != best->id; })) continue;
        spot = p;
        break;
    }
    player_.body().position = {spot.x, ground_(spot.x, spot.y), spot.y};
    player_.body().facing = std::atan2(-(best->position.x - spot.x), -(best->position.z - spot.y));
    follow_.yaw += player_.body().facing + 0.8f;  // from the side, so the body doesn't hide it
    engine::logInfo("--spawn-near-ore: tier %d deposit at %.0f, %.0f (%.0f m from the start)", tier,
                    static_cast<double>(best->position.x), static_cast<double>(best->position.z),
                    static_cast<double>(engine::length(best->position - from)));
}

// --skills id=level,...: start with those levels (a fraction: that far into the level).
void RpgApp::applySkillOptions() {
    std::size_t start = 0;
    while (start < skillsOption_.size()) {
        std::size_t end = skillsOption_.find(',', start);
        if (end == std::string::npos) end = skillsOption_.size();
        const std::string item = skillsOption_.substr(start, end - start);
        start = end + 1;
        const std::size_t eq = item.find('=');
        const std::string id = item.substr(0, eq);
        if (eq == std::string::npos || !skills_.db().find(id)) {
            engine::logError("--skills: expected <skill>=<level> with a skill from data/skills.txt, got '%s'", item.c_str());
            continue;
        }
        const float level = std::max(1.0f, std::strtof(item.c_str() + eq + 1, nullptr));  // 4.9: 90% into level 4
        playerSkills_.setLevel(skills_.db(), id, static_cast<int>(level), level - std::floor(level));
    }
}

// --crowd: extra groups of five of a species in rings around the player (they live in a
// spawn cell of their own, far outside the world's, and leave like any group).
void RpgApp::spawnCrowd() {
    const CreatureDb& db = creatureData_.db();
    const int species = db.indexOf(crowdSpecies_);
    if (species < 0) {
        engine::logError("--crowd: no creature '%s' in data/creatures.txt", crowdSpecies_.c_str());
        return;
    }
    constexpr int kCrowdCell = 0x7fffff;
    const engine::Vec2 center{player_.body().position.x, player_.body().position.z};
    const int groups = (crowdCount_ + 4) / 5;
    for (int g = 0; g < groups; ++g) {
        SpawnGroup group;
        group.id = creatureGroupId(kCrowdCell, g / 200, g % 200);
        group.species = species;
        const float a = 2.39996f * static_cast<float>(g);
        group.home = center + engine::Vec2{std::cos(a), std::sin(a)} * (12.0f + 4.0f * std::sqrt(static_cast<float>(g)) * 3.0f);
        group.roam = 15.0f;
        for (int m = 0; m < 5 && g * 5 + m < crowdCount_; ++m) {
            SpawnMember member;
            member.id = creatureId(kCrowdCell, g / 200, g % 200, m);
            member.position = group.home + engine::Vec2{std::cos(1.3f * static_cast<float>(m)), std::sin(1.3f * static_cast<float>(m))} *
                                               (1.8f * std::sqrt(static_cast<float>(m)));
            member.yaw = a + static_cast<float>(m);
            const auto& looks = db.species()[static_cast<std::size_t>(species)].looks;
            member.appearance.look = (g + m) % static_cast<int>(looks.size());
            member.appearance.features = rollFeatures(db.species()[static_cast<std::size_t>(species)],
                                                      static_cast<std::uint32_t>(g * 5 + m));
            group.members.push_back(member);
        }
        creatures_.spawnGroup(group, db, ground_);
    }
    engine::logInfo("--crowd: %d %s", crowdCount_, crowdSpecies_.c_str());
}

void RpgApp::renderCreatures(engine::AppContext& ctx, float alpha) {
    if (bestiaryDirty_) {
        bestiary_.build(creatureData_.db(), [&](std::string_view name) { return materials_.layerOf(name); });
        bestiaryDirty_ = false;
    }
    ctx.status = "Creatures  (F1: next view, Space: turn them around)";
    clearTo(Pal::Sky);
    gl::Enable(gl::DEPTH_TEST);
    gl::Enable(gl::CULL_FACE);
    const Mat4 viewProj = bestiary_.viewProj(aspect(ctx));
    const Vec3 eye = bestiary_.eye();
    const LightingSettings lighting = defaultLighting(linearLighting_);

    renderer_.bindPlainLit(viewProj, lighting, eye);
    bestiary_.ground().draw();

    drawList_.clear();
    bestiary_.collect(alpha, drawList_);
    CharacterRenderer::Frame frame;
    frame.viewProj = viewProj;
    frame.eye = eye;
    frame.lighting = &lighting;
    frame.textures = &materials_.textures();
    frame.outlineWidth = kOutlineWidth;
    renderer_.characters().draw(drawList_, frame);

    const int width = ctx.window.pixelWidth(), height = ctx.window.pixelHeight();
    ui_.begin();
    bestiary_.drawLabels(ui_.batch(), ui::Canvas::forWindow(width, height), viewProj);
    ui_.render(width, height);
}

void RpgApp::renderGallery(engine::AppContext& ctx) {
    const int width = ctx.window.pixelWidth();
    const int height = ctx.window.pixelHeight();
    if (galleryDirty_ || galleryView_ != view_ || galleryWidth_ != width || galleryHeight_ != height) {
        gallery_.build(view_ == View::Materials ? GalleryPage::Materials : GalleryPage::Patterns, materials_, width,
                       height);
        galleryDirty_ = false;
        galleryView_ = view_;
        galleryWidth_ = width;
        galleryHeight_ = height;
    }

    const float density = ctx.window.pixelDensity();
    const std::string* label = gallery_.labelAt(ctx.input.mouseX() * density, ctx.input.mouseY() * density);
    ctx.status = label ? *label : std::string(viewName(view_)) + "  (F1: next view, hover a tile for its recipe)";

    clearTo(Pal::Cream);
    gl::Disable(gl::DEPTH_TEST);
    gl::Disable(gl::CULL_FACE);

    (view_ == View::Materials ? materials_.textures() : materials_.previews()).bind(0);
    renderer_.bindUnlit2D(engine::orthographic(0.0f, static_cast<float>(width), static_cast<float>(height), 0.0f, -1.0f, 1.0f));
    gallery_.draw();
}

}  // namespace rpg
