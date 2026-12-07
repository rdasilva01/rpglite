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
constexpr float kAimDistance = 2.3f;     // the camera comes in over the shoulder while aiming
constexpr float kAimShoulder = 0.75f;    // ...this far to the right of the head
constexpr float kShakeAmplitude = 0.14f;  // meters of camera shake at full trauma
constexpr float kAlarmRadius = 14.0f;    // villagers this close to a fight take shelter
constexpr float kAuraRange = 45.0f;      // elemental creatures this close shed their particles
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
constexpr const char* kRecipesPath = RPGLITE_ASSET_DIR "/data/recipes.txt";
constexpr const char* kShopsPath = RPGLITE_ASSET_DIR "/data/shops.txt";
constexpr const char* kForgingPath = RPGLITE_ASSET_DIR "/data/forging.txt";
constexpr float kHoldSeconds = 0.5f;  // holding E this long on a placed station picks it up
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
    loadSettings(ctx);  // settings.txt: the controls, the camera, the UI scale... (game/menu)
    if (!loadShaders() || !loadMaterials() || !loadItems() || (!loadCharacters() && characters_.db().empty())) {
        return false;
    }
    loadDialogue();
    loadCreatures();
    applyCreaturesPage();
    loadWeapons();
    combat_.setWeapons(&weapons_.db());
    loadSkills();
    loadResources();
    gathering_.setData(&resources_.db());
    loadRecipes();
    loadShops();
    loadForging();
    loadGuide();
    buildShowcase();
    renderer_.setSeed(seed_);
    updateRenderLayers();
    sky_ = skyAt(clock_.hour(), rainAt(seed_, clock_.totalHours(), weather_), clock_.day());
    villagers_.setHour(clock_.hour());

    applyPlayerLook();  // race, class and hair from the command line
    buildPlayerModel();

    const MaterialLookup layerOf = [&](std::string_view name) { return materials_.layerOf(name); };
    propModels_.build(layerOf);
    chestModel_.build(layerOf);
    groundModels_.build(items_.db(), propModels_);
    stationGhosts_.build(propModels_);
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
    // This world's save (game/save), else a new game. The start options apply on top; those
    // that move the player also set the camera and the respawn point.
    const bool loaded = startSaves();
    const bool moved = options_.spawn || options_.spawnAt || !options_.spawnNear.empty() ||
                       !options_.spawnNearCreature.empty() || !options_.spawnNearOre.empty() || !options_.talk.empty() ||
                       !options_.trade.empty();
    const std::optional<engine::Vec2>& spawn = options_.spawn;
    if (!loaded || spawn) {
        player_.place(spawn ? Vec3{spawn->x, ground_(spawn->x, spawn->y), spawn->y} : findSpawn(ground_), 0.0f);
        spawnPoint_ = player_.body().position;
    }
    if (loaded) applyOptionsOverSave(moved);
    if (options_.spawnAt) spawnAtSettlement();
    if (!options_.spawnNearCreature.empty()) spawnNearCreature();
    if (!options_.spawnNearOre.empty()) spawnNearOre();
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
    if (options_.crowdCount > 0) spawnCrowd();

    registerInteractions();
    if (const LootTable* kit = items_.loot().find("player_start"); kit && newGame_) {  // the starting kit: new games only
        for (const ItemStack& stack : rollLoot(*kit, seed_)) inventory_.add(items_.db(), stack.item, stack.count);
    }
    applyStartOptions(ctx);
    applyEquipOptions();  // --equip
    if (!options_.talk.empty()) talkAtStart();
    if (!options_.trade.empty()) tradeAtStart(ctx);
    applyCombatOptions();
    applySkillOptions();
    applyCraftingOptions(ctx);
    applyForgeOptions(ctx);  // after --place and --skills
    applyTradeOptions(ctx);  // after --give and --coins
    applyMenuOptions(ctx);   // --ui pause|options|save|load
    player_.place(player_.body().position, player_.body().facing);
    if (!loaded || moved) {  // a loaded game keeps its respawn point
        if (options_.spawnNearCreature.empty() && !options_.spawnAt) spawnPoint_ = player_.body().position;
        spawnFacing_ = player_.body().facing;
    }
    prevFollow_ = follow_;

    engine::logInfo("world seed %u | F1: next view | "
                    "F5: reload shaders + data | F2: lighting | F3: free camera | "
                    "F4 (hold): fast-forward time | Esc: pause menu (options, controls, save, load) | F10: quit | %s",
                    seed_, controlsSummary(bindings()).c_str());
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
    for (const char* name : {"sword", "axe", "spear", "dagger", "hammer", "bow", "staff", "pickaxe", "unarmed", "dodge", "eat"}) {
        if (!weapons_.db().moveset(name)) engine::logError("%s: no moveset '%s'", kWeaponsPath, name);
    }
    return true;
}

bool RpgApp::loadSkills() {
    return skills_.load(kSkillsPath, items_.db());  // on errors the previous data stays
}

bool RpgApp::loadRecipes() {
    return workshop_.load(kRecipesPath, items_.db(), skills_.db());  // on errors the previous recipes stay
}

bool RpgApp::loadShops() {
    return trading_.load(kShopsPath, items_.db(), workshop_.recipes());  // on errors the previous shops stay
}

bool RpgApp::loadForging() {
    return forging_.load(kForgingPath, items_.db());  // on errors the previous data stays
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
    player_.build(characters_.db(), wornAppearance(), layerOf);  // dressed in what's worn (game/equipment)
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
    renderer_.setLayers(materials_.layerOf("water"),
                        {materials_.layerOf("glass"), materials_.layerOf("lantern"), materials_.layerOf("embers"), -1});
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
    stationGhosts_.build(propModels_);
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
    tickInputScript(ctx);  // --keys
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
        if (menuOpen()) closeMenu();
        view_ = nextView(view_);
    }
    // The pause menu: the world holds still. The Guide or the character editor opened from it
    // runs instead (tickJournal, below); closing it goes back to the menu.
    if (view_ == View::World && menuOpen() && !journal_.open()) {
        startJournal();  // a game started in the menu (--ui pause): the Guide's first look, quietly
        if (!journal_.watch.synced) watchGuide();
        tickMenu(ctx);
        syncCursor(ctx);
        return;
    }

    player_.beginTick();
    prevFollow_ = follow_;
    if (view_ == View::World && tickJournal(ctx)) return;  // the Guide or the character editor: the world pauses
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
        tickBestiary(ctx);
    }
    syncCursor(ctx);
}

void RpgApp::syncCursor(engine::AppContext& ctx) {
    const bool capture = view_ == View::World && cursorWanted_ && !windowOpen() && !menuOpen();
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
    tickSaves(ctx);  // F6, F9, autosaves
    tickWindowsAndActions(ctx);
    tickEquipment(dt);  // worn means shown; the gear's max health
    // Coins never stay in the inventory (from a chest, an old save...): into the wallet.
    const std::uint64_t coinsStart = engine::nowNs();
    if (const int coins = inventory_.count(kCoinItem); coins > 0) {
        inventory_.remove(kCoinItem, coins);
        hud_.coinToast(trading_.addCoins(coins));
    }
    tradeTickNs_ += static_cast<double>(engine::nowNs() - coinsStart);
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
        follow_.applyInput(input, look, !windowOpen(), static_cast<float>(settings_.mouseSensitivity) / 100.0f,
                           settings_.invertY);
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
    ambient.sprintSpeed = PlayerTuning{}.walkSpeed - 0.5f;  // running kicks up dust
    ambient.eye = followView(follow_, player_.body().position, 0.0f, 0.0f, 0.0).eye;
    if (freeCamera_) ambient.eye = flyCamera_.position;
    ambient.world = &world_;
    ambient.fires = workshop_.fires();
    ambient_.tick(dt, ambient, particles_);
    workshop_.tick(dt, player_.body().position, sky_.night, world_, particles_);  // campfires burn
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
    // Walking away from an open chest or station (or it vanishing) closes its window.
    if (screen_.mode() == InventoryScreen::Mode::Chest) {
        const Chest* chest = chests_.find(screen_.chestId());
        if (!chest || engine::length(chest->placement.position - player_.body().position) > kChestWindowRange) {
            closeWindow();
        }
    } else if (screen_.mode() == InventoryScreen::Mode::Crafting) {
        const PropInstance* station = world_.findProp(screen_.stationId());
        if (!station || engine::length(station->position - player_.body().position) > Workshop::kUseRange) closeWindow();
    }
    tickTrade(dt);
    tickForge(ctx, dt);
}

void RpgApp::render(engine::AppContext& ctx, float alpha) {
    // The mouse cursor: the palette arrow, one size under the UI's pixel scale (or Options' size).
    const int cursorScale = settings_.cursorSize > 0
                                ? settings_.cursorSize
                                : ui::cursorScale(ui::Canvas::forWindow(ctx.window.pixelWidth(), ctx.window.pixelHeight()));
    if (cursorScale != cursorScale_) {
        const ui::CursorImage cursor = ui::cursorImage(cursorScale);
        ctx.window.setCursorImage(reinterpret_cast<const unsigned char*>(cursor.pixels.data()), cursor.width,
                                  cursor.height, cursor.hotX, cursor.hotY);
        cursorScale_ = cursorScale;
    }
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
        const bool recipesOk = loadRecipes();
        const bool shopsOk = loadShops();  // with the items' values again
        const bool forgingOk = loadForging();
        if (screen_.mode() == InventoryScreen::Mode::Trade && !trading_.isOpen()) closeWindow();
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
                        "skills %s, resources %s, recipes %s, shops %s, forging %s",
                        shadersOk ? "ok" : "FAILED", materialsOk ? "ok" : "FAILED", itemsOk ? "ok" : "FAILED",
                        charactersOk ? "ok" : "FAILED", dialogueOk ? "ok" : "FAILED", creaturesOk ? "ok" : "FAILED",
                        weaponsOk ? "ok" : "FAILED", skillsOk ? "ok" : "FAILED", resourcesOk ? "ok" : "FAILED",
                        recipesOk ? "ok" : "FAILED", shopsOk ? "ok" : "FAILED", forgingOk ? "ok" : "FAILED");
        engine::logInfo("reload: guide %s", loadGuide() ? "ok" : "FAILED");
    }
    if (view_ == View::World && journal_.open()) {  // paused: the world as of its last tick
        journal_.alpha = alpha;
        alpha = 1.0f;
    }

    if (view_ == View::World && menuOpen() && !journal_.open()) {  // the pause menu over the world as it froze
        renderMenu(ctx);
        return;
    }
    lastAlpha_ = alpha;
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
    // A station about to be placed: a see-through preview, mint where it fits, rose where not.
    if (const std::optional<Placement>& preview = workshop_.preview(); preview && !windowOpen() && !freeCamera_) {
        renderer_.drawGhost(frame, preview->ok() ? Pal::Mint : Pal::Rose,
                            [&](GLint model) { stationGhosts_.draw(model, *preview); });
    }
    const MaterialLookup layerOf = [&](std::string_view name) { return materials_.layerOf(name); };
    const ItemDef* hand = handItem();
    const ForgedShape& handShape = inventory_.selectedStack().shape;  // a forged piece: its own model

    // Characters: the player and the villagers in view, bodies, ink outlines, then blob shadows.
    villagerView_.sync(villagers_, characters_.db(), layerOf, eye, kVillagerModelBudgetNs);
    // Creature models are built off the main thread and show when they're done; a scripted
    // run waits for them, so its pictures don't depend on how fast the machine is.
    if (options_.testRun) {
        creatureView_.finish(creatures_, creatureData_.db(), layerOf, eye);
    } else {
        creatureView_.sync(creatures_, creatureData_.db(), layerOf, eye);
    }
    const std::uint64_t charactersStart = engine::nowNs();
    drawList_.clear();
    PlayerPoseLayers layers = combat_.poseLayers(alpha);
    if (const float w = eating_.weight(alpha); w > 0.0f && !combat_.runner().busy()) {  // eating: hand to mouth
        const Moveset* eat = weapons_.db().moveset("eat");
        if (eat && !eat->attacks.empty()) {
            layers.attack = PoseValues::of(eat->attacks.front().pose, eating_.normalized(alpha));
            for (float& weight : layers.attack.weight) weight *= w;
            layers.attackWeight = 1.0f;
        }
    }
    player_.collect(alpha, layers, ground_, drawList_);
    combatView_.collect(hand, handShape, player_, layerOf, drawList_);
    combatView_.collectGround(groundItems_, items_.db(), layerOf, alpha, eye, kItemDrawDistance, drawList_);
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
    renderer_.drawLit(frame, [&](GLint model) {
        combatView_.drawArrows(model, combat_, player_, hand, layerOf, alpha, eye);
        if (eating_.weight(alpha) > 0.0f && !eating_.bitten()) {  // the food in hand until the bite
            const engine::Mat4 grip = player_.socketWorld(kSocketRightHand);
            const Vec3 at = Vec3{grip.at(0, 3), grip.at(1, 3), grip.at(2, 3)} + forwardOf(player.facing) * 0.06f;
            groundModels_.drawHeld(model, eating_.item(), at, player.facing, 0.95f);
        }
    });
    const std::uint64_t fxStart = engine::nowNs();
    fx_.clear();
    particles_.append(fx_, frame.camRight, frame.camUp, alpha);
    combatView_.appendEffects(fx_, combat_, player_, hand, handShape, alpha, frame.camRight, frame.camUp, eye);
    const std::uint64_t ambientStart = engine::nowNs();
    ambient_.append(fx_, {eye, frame.camRight, frame.camUp, &sky, alpha});
    ambientDrawNs_ += static_cast<double>(engine::nowNs() - ambientStart);
    fxBuildNs_ += static_cast<double>(engine::nowNs() - fxStart);
    particlesAlive_ += static_cast<double>(particles_.size());
    renderer_.drawEffects(fx_, frame);

    if (!options_.noHud && !hideWorldUi_) renderUi(ctx, frame.viewProj, alpha);

    char place[96] = "wilds";
    if (currentSettlement_) {
        std::snprintf(place, sizeof(place), "%s (%s)", currentSettlement_->name.c_str(),
                      std::string(settlementKindName(currentSettlement_->kind)).c_str());
    }
    const int minutes = static_cast<int>(sky.hour * 60.0f);
    char status[960];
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
                              : controlsSummary(bindings()).c_str());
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
    view.controls = &controlsHelp_;  // Options: the bindings, and what the HUD shows
    view.showToasts = settings_.toasts;
    view.largePrompt = settings_.largePrompts;
    view.showItemName = settings_.itemNames;
    view.interactKey = "?";
    for (int slot = kBindingSlots - 1; slot >= 0; --slot) {  // the Interact key the prompt shows: its first
        if (const Binding b = bindings().get(Action::Interact, slot); !b.empty()) view.interactKey = bindingName(b);
    }
    view.coins = trading_.coins();
    view.holdProgress = holdTarget_ ? holdTime_ / kHoldSeconds : 0.0f;
    if (!freeCamera_ && player_.alive()) {
        const ComboView combo = combat_.combo();
        view.combo = combo.chain;
        view.comboOpen = combo.open;
        view.finisher = combo.finisher;
        view.finisherAge = combo.finisherAge;
    }
    if (const std::optional<Placement>& preview = workshop_.preview(); preview && !freeCamera_) {
        view.hint = preview->ok() ? bindings().label(Action::Attack) + " place   " + bindings().label(Action::HeavyAttack) + " turn"
                                  : std::string(placeBlockText(preview->block));
        view.hintColor = preview->ok() ? Pal::Cream : Pal::Pink;
    }
    if (journal_.open()) {
        drawJournal(ctx, batch, canvas);  // the Guide or the character editor, over the paused world
    } else if (forgeScreen_.isOpen()) {
        const float density = ctx.window.pixelDensity();
        hud_.draw(batch, canvas, view);  // toasts from the bottom, under the window
        const ForgeWorld w = forgeWorld();
        forgeScreen_.draw(batch, {forging_, items_, canvas, {ctx.input.mouseX() * density, ctx.input.mouseY() * density},
                                  w.furnaceNear, clock_.hour()});
    } else if (screen_.isOpen()) {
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
            gatheringView_.drawUi(batch, canvas.compact(), viewProj, gathering_, player_.body().position, kGatherTextDistance,
                                  prompt);
        }
        combatView_.drawUi(batch, canvas, viewProj, combat_, player_, creatures_, alpha);
        floating_.draw(batch, canvas, viewProj);
        hud_.draw(batch, canvas, view);
    }
    if (!windowOpen() && !freeCamera_) villagerView_.drawBubbles(villagers_, alpha, batch, canvas, viewProj);
    ui_.render(width, height);
    if (journal_.editor.isOpen()) renderEditorPreview(ctx);  // the figure on the editor's stage
}

// --- gameplay ---------------------------------------------------------------------------

InventoryScreen::Context RpgApp::screenContext(engine::AppContext& ctx) {
    Chest* chest = screen_.mode() == InventoryScreen::Mode::Chest ? chests_.find(screen_.chestId()) : nullptr;
    const float density = ctx.window.pixelDensity();
    InventoryScreen::Context context{inventory_, chest ? &chest->contents : nullptr, items_,
                                     ui::Canvas::forWindow(ctx.window.pixelWidth(), ctx.window.pixelHeight()),
                                     {ctx.input.mouseX() * density, ctx.input.mouseY() * density}};
    context.recipes = &workshop_.recipes();
    context.skills = &skills_.db();
    context.playerSkills = &playerSkills_;
    context.shift = ctx.input.shiftDown() || options_.holdShift;
    context.forgeable = [this](const RecipeDef& recipe) { return forging_.forgeable(recipe, items_.db()); };
    context.coins = trading_.coins();
    context.coinFlash = trading_.flash();
    context.walletItem = kCoinItem;
    context.values = &trading_.values();
    context.equipment = &equipment_;  // the inventory window's Equipment panel
    context.equipStats = equipmentStats();
    context.shiftHint = settings_.shiftHint;
    if (screen_.mode() == InventoryScreen::Mode::Trade) {
        context.trade = trading_.desk();
        context.traderName = trading_.traderName();
        context.traderLine = trading_.line();
    }
    return context;
}

// Windows, hotbar keys, E and Q, and getting the mouse back after Esc. Runs before
// movement in every World-view tick.
void RpgApp::tickWindowsAndActions(engine::AppContext& ctx) {
    using engine::Key;
    const engine::Input& input = ctx.input;
    const Bindings& keys = bindings();  // the controls (Options); Esc is fixed: close, else pause

    tickFocus(ctx);  // the window lost the focus: the mouse is let go (and the menu opens)
    if (input.pressed(Key::Escape)) {
        if (windowOpen()) {
            closeWindow();
        } else {
            openMenu();
            return;
        }
    } else if (keys.pressed(input, Action::Pause) && !windowOpen()) {
        openMenu();
        return;
    } else if (!cursorWanted_ && !windowOpen() && input.mousePressed(engine::MouseButton::Left)) {
        cursorWanted_ = true;  // this click only takes the mouse back
    }

    if (keys.pressed(input, Action::Inventory) && !forgeScreen_.isOpen()) {  // forging: Esc or Done only
        if (windowOpen()) {
            closeWindow();
        } else {
            openInventory(ctx);
        }
    }
    if (keys.pressed(input, Action::Skills) && !forgeScreen_.isOpen()) {  // the Skills window (from the inventory: switches to it)
        if (skillsScreen_.isOpen()) {
            closeWindow();
        } else {
            if (screen_.isOpen()) closeWindow();
            openSkills(ctx);
        }
    }
    for (int i = 0; i < PlayerInventory::kHotbarSlots; ++i) {
        if (keys.pressed(input, hotbarAction(i))) inventory_.selected = i;
    }
    if (keys.pressed(input, Action::Interact)) {
        if (screen_.mode() == InventoryScreen::Mode::Chest || screen_.mode() == InventoryScreen::Mode::Crafting ||
            screen_.mode() == InventoryScreen::Mode::Trade) {
            closeWindow();
        } else if (!windowOpen() && !freeCamera_ && player_.controllable()) {
            const std::optional<Interactable>& target = interactions_.target();
            if (target && !target->hold.empty()) {  // used on release, or picked up when held
                holdTarget_ = target;
                holdTime_ = 0.0f;
            } else {
                interactions_.interact();
            }
        }
    }
    if (holdTarget_) {
        const std::optional<Interactable>& target = interactions_.target();
        if (!target || target->id != holdTarget_->id || windowOpen() || !player_.controllable()) {
            holdTarget_.reset();
        } else if (keys.down(input, Action::Interact)) {
            holdTime_ += static_cast<float>(ctx.tickSeconds);
            if (holdTime_ >= kHoldSeconds) {  // held: pick it up
                WorkshopWorld w = workshopWorld();
                workshop_.pickUp(holdTarget_->id, w);
                holdTarget_.reset();
            }
        } else {  // let go early: use it
            holdTarget_.reset();
            interactions_.interact();
        }
    }
    if (pendingChest_) {  // the chest source asked to open its window
        openChest(ctx, pendingChest_);
        pendingChest_ = 0;
    }
    if (pendingStation_) {  // a station was used: its crafting window
        if (const PropInstance* prop = world_.findProp(pendingStation_)) {
            if (const std::optional<Station> station = stationOfProp(prop->kind)) openCrafting(ctx, *station, prop->id);
        }
        pendingStation_ = 0;
    }
    if (pendingTrade_) {  // a trader: their trade window (or why not)
        openTrade(ctx, pendingTrade_);
        pendingTrade_ = 0;
    }
    if (keys.pressed(input, Action::Drop) && !windowOpen()) {  // Q drops one, Ctrl+Q the whole stack
        ItemStack& hand = inventory_.selectedStack();
        if (!hand.empty()) {
            ItemStack thrown = hand;  // its quality and shape go with it
            thrown.count = input.ctrlDown() ? hand.count : 1;
            const int count = thrown.count;
            dropInFront(thrown);
            hand.count -= count;
            if (hand.count <= 0) hand.clear();
        }
    }
    if (screen_.isOpen()) {
        std::vector<ItemStack> drops;
        CraftingPanel::Request craft;
        TradeRequest trade;
        InventoryScreen::Context context = screenContext(ctx);
        int wallet = trading_.coins();  // coins clicked in a chest go in here
        context.wallet = &wallet;
        screen_.handleInput(input, context, drops, craft, trade);
        if (wallet != trading_.coins()) hud_.coinToast(trading_.addCoins(wallet - trading_.coins()));
        if (trade.kind != TradeRequest::Kind::None) {
            TradeWorld w = tradeWorld();
            trading_.trade(trade, w);
        }
        for (const ItemStack& stack : drops) dropInFront(stack);
        if (craft.recipe && craft.forge) {  // forging: the bar goes on this anvil
            startForge(ctx, *craft.recipe, screen_.stationId());
        } else if (craft.recipe) {  // at the open station, or (by hand) where the player stands
            PropInstance at;
            at.position = player_.body().position;
            at.yaw = player_.body().facing;
            if (const PropInstance* station = world_.findProp(screen_.stationId())) at = *station;
            WorkshopWorld w = workshopWorld();
            workshop_.craft(craft, at, w);
        }
    }
}

void RpgApp::openInventory(engine::AppContext& ctx) {
    screen_.openInventory();
    syncCursor(ctx);
    // The pointer starts on the item in hand (the window's own hotbar row).
    const InventoryScreen::Layout layout =
        InventoryScreen::layout(InventoryScreen::Mode::Inventory, screenContext(ctx).canvas, 0, "Crafting");
    for (const InventoryScreen::SlotView& view : layout.slots) {
        if (view.group != InventoryScreen::Group::Hotbar || view.index != inventory_.selected) continue;
        const float density = ctx.window.pixelDensity();
        const float x = (view.rect.x + 0.5f * view.rect.w) / density, y = (view.rect.y + 0.5f * view.rect.h) / density;
        ctx.window.warpMouse(x, y);
        ctx.input.setMousePosition(x, y);
    }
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

void RpgApp::openCrafting(engine::AppContext& ctx, Station station, std::uint64_t stationId) {
    screen_.openCrafting(station, stationId);
    syncCursor(ctx);
}

void RpgApp::openTrade(engine::AppContext& ctx, std::uint64_t id) {
    const Villager* v = villagers_.find(id);
    const ShopDef* shop = v ? trading_.shopOf(*v, villagers_, seed_) : nullptr;
    if (!shop) return;
    if (const Trading::Closed why = Trading::closed(*v, clock_.hour()); why != Trading::Closed::Open) {
        hud_.toast(Trading::closedText(why, *v), {}, Pal::Rose);
        return;
    }
    const std::string* greeting = villagers_.talk(id, dialogue_, characters_.db(), shop->goods);  // turns to the player
    if (!trading_.open(*v, villagers_, seed_, clock_.totalHours(), items_.db(), greeting ? *greeting : std::string())) return;
    screen_.openTrade(trading_.title());
    syncCursor(ctx);
}

TradeWorld RpgApp::tradeWorld() {
    TradeWorld w;
    w.inventory = &inventory_.slots;
    w.items = &items_.db();
    w.dialogue = &dialogue_;
    w.particles = &particles_;
    w.seed = seed_;
    w.toast = [this](const std::string& text, Pal color) { hud_.toast(text, {}, color); };
    w.itemToast = [this](std::string_view item, int count, int quality) {
        hud_.itemToast(item, count, items_.db(), quality);
    };
    w.coinToast = [this](int coins) { hud_.coinToast(coins); };
    return w;
}

// The trader keeps facing the player while the window is open; it closes when they leave,
// close up for the night, take shelter, or the player walks off.
void RpgApp::tickTrade(float dt) {
    const std::uint64_t start = engine::nowNs();
    const std::optional<std::string> why = trading_.tick(dt, villagers_, player_.body().position, clock_.hour(),
                                                         clock_.totalHours(), seed_, items_.db());
    tradeTickNs_ += static_cast<double>(engine::nowNs() - start);
    if (!why || screen_.mode() != InventoryScreen::Mode::Trade) return;
    closeWindow();
    if (!why->empty()) hud_.toast(*why, {}, Pal::Rose);
}

// --- forging -------------------------------------------------------------------------------

bool RpgApp::furnaceNear(Vec3 at) const {
    std::vector<PropInstance> found;
    world_.propsNear(at, forging_.db().tuning().range, PropKind::Furnace, found);
    return !found.empty();
}

ForgeWorld RpgApp::forgeWorld() {
    ForgeWorld w;
    w.inventory = &inventory_.slots;
    w.items = &items_.db();
    w.skills = &skills_.db();
    w.playerSkills = &playerSkills_;
    w.particles = &particles_;
    w.anvil = player_.body().position;
    if (const PropInstance* anvil = world_.findProp(forging_.anvil())) {
        w.anvil = anvil->position + Vec3{0.0f, 0.86f, 0.0f};
        w.anvilYaw = anvil->yaw;
    }
    w.hour = clock_.hour();
    w.furnaceNear = furnaceNear(w.anvil);
    w.seed = seed_;
    w.give = [this](const ItemStack& stack) { giveStack(stack); };
    w.addXp = [this](std::string_view skill, float xp) { addSkillXp(skill, xp); };
    w.toast = [this](const std::string& text, Pal color) { hud_.toast(text, {}, color); };
    return w;
}

// Forge on the crafting panel: the inputs go into the fire, the crafting window gives way to
// the forging window.
bool RpgApp::startForge(engine::AppContext& ctx, const RecipeDef& recipe, std::uint64_t anvil) {
    const RecipeDef copy = recipe;  // closing the crafting window doesn't touch recipes, but be safe
    ForgeWorld w = forgeWorld();
    if (!forging_.start(copy, anvil, w)) return false;
    if (screen_.isOpen()) {
        std::vector<ItemStack> drops;
        screen_.close(inventory_, items_, drops);
        for (const ItemStack& stack : drops) dropInFront(stack);
    }
    forgeScreen_.open();
    syncCursor(ctx);
    return true;
}

// The forging window's clicks, the heat ticking, the sparks; --forge-script.
void RpgApp::tickForge(engine::AppContext& ctx, float dt) {
    if (!forgeScreen_.isOpen()) return;
    ForgeWorld w = forgeWorld();
    const PropInstance* anvil = world_.findProp(forging_.anvil());
    if (!anvil || !forging_.active() || !player_.alive() ||
        engine::length(anvil->position - player_.body().position) > Workshop::kUseRange + 1.0f) {
        closeWindow();  // the anvil went away (or the player did): what's on it is quenched as it is
        return;
    }
    const float density = ctx.window.pixelDensity();
    const ForgeScreen::Context context{forging_, items_,
                                       ui::Canvas::forWindow(ctx.window.pixelWidth(), ctx.window.pixelHeight()),
                                       {ctx.input.mouseX() * density, ctx.input.mouseY() * density},
                                       w.furnaceNear, clock_.hour()};
    const ForgeRequest request = forgeScreen_.handleInput(ctx.input, context);
    if (request.kind == ForgeRequest::Kind::Close) {
        closeWindow();
        return;
    }
    forging_.handle(request, w);
    forging_.tick(dt, w);
    tickForgeScript(dt);
    forgeScreen_.tick(dt, forging_);
}

// RMB with a book in hand: its technique is learned for good and the book is used up.
void RpgApp::readBook(const ItemDef& book) {
    const TechniqueDef* t = forging_.db().technique(book.teaches);
    const std::string name = t ? t->name : book.teaches;
    switch (forging_.read(book)) {
        case Forging::Read::NotABook: return;
        case Forging::Read::Unknown: hud_.toast("The pages make no sense", {}, Pal::Rose); return;
        case Forging::Read::Known: hud_.toast("You already know " + name, {}, Pal::Umber); return;
        case Forging::Read::Learned: break;
    }
    ItemStack& stack = inventory_.selectedStack();
    if (stack.item == book.id && --stack.count <= 0) stack.clear();
    hud_.toast("Learned: " + name + "!", book.id, Pal::Violet);
    floating_.add(player_.body().position + Vec3{0.0f, player_.height() + 0.45f, 0.0f}, name + "!", Pal::Lavender, true, 2.4f);
    levelUpBurst(particles_, player_.body().position, player_.height(), engine::hashCombine(seed_ ^ 0xb00cu, ++booksRead_));
    engine::logInfo("read %s: learned %s", book.id.c_str(), book.teaches.c_str());
}

void RpgApp::openSkills(engine::AppContext& ctx) {
    skillsScreen_.open();
    syncCursor(ctx);
}

void RpgApp::closeWindow() {
    if (forgeScreen_.isOpen()) {  // a piece still on the anvil is quenched as it is
        ForgeWorld w = forgeWorld();
        forging_.close(w);
        forgeScreen_.close();
    }
    skillsScreen_.close();
    closeJournal();
    trading_.close();
    if (screen_.mode() == InventoryScreen::Mode::Chest) chests_.setOpen(screen_.chestId(), false);
    std::vector<ItemStack> drops;
    screen_.close(inventory_, items_, drops);
    for (const ItemStack& stack : drops) dropInFront(stack);
}

void RpgApp::dropInFront(const ItemStack& stack) {
    if (stack.empty()) return;
    const Vec3 forward = forwardOf(player_.body().facing);
    const Vec3 hand = player_.body().position + Vec3{0.0f, 1.0f, 0.0f} + forward * 0.3f;
    spawnGroundItem(stack, hand, forward * kThrowSpeed + Vec3{0.0f, kThrowLift, 0.0f});
}

std::uint32_t RpgApp::spawnGroundItem(std::string_view item, int count, Vec3 position, Vec3 velocity, int quality) {
    return groundItems_.spawn(item, count, position, velocity, quality);
}

std::uint32_t RpgApp::spawnGroundItem(const ItemStack& stack, Vec3 position, Vec3 velocity) {
    return groundItems_.spawn(stack, position, velocity);
}

void RpgApp::giveItems(std::string_view item, int count) {
    giveStack({std::string(item), count, 0});
}

void RpgApp::giveStack(const ItemStack& stack) {
    if (stack.item == kCoinItem) {  // into the wallet
        hud_.coinToast(trading_.addCoins(stack.count));
        return;
    }
    const int left = inventory_.add(items_.db(), stack);
    if (stack.count > left) hud_.itemToast(stack.item, stack.count - left, items_.db(), stack.quality);
    if (left > 0) {
        ItemStack rest = stack;
        rest.count = left;
        spawnGroundItem(rest, player_.body().position + Vec3{0.0f, 0.5f, 0.0f}, {});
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
                               it.name = items_.db().displayName(g->stack);
                               it.icon = g->stack.item;
                               it.count = g->stack.count;
                               out.push_back(std::move(it));
                           }
                       },
                       [this](const Interactable& target) {
                           GroundItem* g = groundItems_.find(static_cast<std::uint32_t>(target.id));
                           if (!g) return;
                           const ItemStack stack = g->stack;
                           if (stack.item == kCoinItem) {  // coins: into the wallet, always room
                               groundItems_.remove(g->id);
                               hud_.coinToast(trading_.addCoins(stack.count));
                               return;
                           }
                           const int taken = stack.count - inventory_.add(items_.db(), stack);
                           if (taken <= 0) {
                               hud_.toast("Inventory full", {}, Pal::Rose);
                               return;
                           }
                           g->stack.count -= taken;
                           if (g->stack.count <= 0) groundItems_.remove(g->id);
                           hud_.itemToast(stack.item, taken, items_.db(), stack.quality);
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
    // Crafting stations: use them (their crafting window), or hold E to pick up one placed.
    interactions_.add({"stations",
                       [this](Vec3 center, float radius, std::vector<Interactable>& out) {
                           workshop_.gather(world_, center, radius, items_.db(), out);
                       },
                       [this](const Interactable& target) { pendingStation_ = target.id; }});
    // Villagers: talk to them, or trade with the traders (their stalls and doors say when
    // they've closed for the night).
    villagerSource_ = interactions_.add({"villagers",
                                         [this](Vec3 center, float radius, std::vector<Interactable>& out) {
                                             const std::size_t first = out.size();
                                             villagers_.gather(center, radius, out);
                                             const std::uint64_t start = engine::nowNs();
                                             trading_.gather(villagers_, seed_, center, radius, out, first);
                                             tradeTickNs_ += static_cast<double>(engine::nowNs() - start);
                                         },
                                         [this](const Interactable& target) {
                                             const Villager* v = villagers_.find(target.id);
                                             if (v && trading_.shopOf(*v, villagers_, seed_)) {
                                                 pendingTrade_ = target.id;  // opened after the interaction
                                             } else {
                                                 villagers_.talk(target.id, dialogue_, characters_.db());
                                             }
                                         }});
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

void RpgApp::shutdown(engine::AppContext& ctx) {
    saveOnExit(ctx);  // F10 or the window closed (or --save-on-exit)
    engine::logInfo("world: %d chunks loaded, %.2f ms per chunk (terrain + props), %.2f ms per detail mesh",
                    static_cast<int>(world_.loadedChunks()), world_.averageGenerateMs(), world_.averageDetailMs());
    if (villagerTicks_ > 0 && characterFrames_ > 0) {
        engine::logInfo("characters: %d villagers, %.3f ms per tick; %.1f drawn per frame, %.3f ms per frame to pose and "
                        "draw them; %d models built",
                        static_cast<int>(villagers_.size()), villagerTickNs_ * 1e-6 / villagerTicks_,
                        charactersDrawn_ / characterFrames_, characterDrawNs_ * 1e-6 / characterFrames_,
                        villagerView_.built());
        engine::logInfo("creatures: %.1f alive on average, %.3f ms per tick; %.1f drawn per frame, %.3f ms per frame to "
                        "pose and collect them; %d models built (%d kept, %.0f KB of vertices)",
                        creaturesActive_ / villagerTicks_, creatureTickNs_ * 1e-6 / villagerTicks_,
                        creaturesDrawn_ / characterFrames_, creatureDrawNs_ * 1e-6 / characterFrames_,
                        creatureView_.builtEver(), creatureView_.built(),
                        static_cast<double>(creatureView_.vertices() * sizeof(engine::SkinnedVertex)) / 1024.0);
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
        engine::logInfo("trading: %.4f ms per tick (trade prompts, the open trade, coins); %d coins in the wallet",
                        tradeTickNs_ * 1e-6 / villagerTicks_, trading_.coins());
        engine::logInfo("ambience now: %d butterflies, %d fireflies, %d flocks, %d chimneys, %d lamps, %d particles",
                        static_cast<int>(ambient_.butterflies().size()), ambient_.fireflies(),
                        static_cast<int>(ambient_.flocks().size()), static_cast<int>(ambient_.chimneys().size()),
                        static_cast<int>(ambient_.lamps().size()), static_cast<int>(particles_.size()));
    }
    if (journal_.watchTicks > 0) {
        engine::logInfo("guide: %.4f ms per tick watching the game for its unlocks; %d of %d entries found",
                        journal_.watchNs * 1e-6 / journal_.watchTicks, journal_.guide.progress(journal_.data.db()).unlocked,
                        journal_.guide.progress(journal_.data.db()).total);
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
        // With --equip, everyone in the lineup wears it too (armor on every race and class).
        lineup_.build(characters_.db(), [&](std::string_view name) { return materials_.layerOf(name); },
                      [&](Appearance& a) { if (!options_.equip.empty()) dress(a, items_.db(), equipment_); });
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

ToolStats RpgApp::handTool() const {
    ToolStats tool = toolStats(handItem());
    tool.power *= items_.db().quality(inventory_.selectedStack().quality).power;
    return tool;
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
    if (hand) w.damageScale *= items_.db().quality(inventory_.selectedStack().quality).damage;  // a forged piece's quality
    w.damageScale *= 1.0f + equipmentStats().damage;  // rings and amulets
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

WorkshopWorld RpgApp::workshopWorld() {
    WorkshopWorld w;
    w.world = &world_;
    w.inventory = &inventory_.slots;
    w.items = &items_.db();
    w.skills = &skills_.db();
    w.playerSkills = &playerSkills_;
    w.particles = &particles_;
    w.surface = surface_;
    w.colliders = colliders_;
    w.give = [this](std::string_view item, int count) { giveItems(item, count); };
    w.made = [this](const ItemStack& made, int leftover) {
        noteGuide({GuideEventKind::Craft, made.item, std::string(stationId(screen_.station()))});
        if (made.count > leftover) hud_.itemToast(made.item, made.count - leftover, items_.db(), made.quality);
        if (leftover > 0) {
            spawnGroundItem(made.item, leftover, player_.body().position + Vec3{0.0f, 0.5f, 0.0f}, {}, made.quality);
            hud_.toast("Inventory full", {}, Pal::Rose);
        }
    };
    w.addXp = [this](std::string_view skill, float xp) { addSkillXp(skill, xp); };
    w.toast = [this](const std::string& text, Pal color) { hud_.toast(text, {}, color); };
    return w;
}

// The eat in progress: at its bite one of the food goes, and what it restores comes, with
// a number over the player's head and a few crumbs.
void RpgApp::tickEating(float dt, bool interrupt) {
    const ItemStack& hand = inventory_.selectedStack();
    if (eating_.tick(dt, inventory_.selected, hand.item, interrupt) != Eating::Event::Bite) return;
    const ItemDef* food = items_.db().find(eating_.item());
    if (!food || inventory_.selectedStack().item != food->id) return;
    ItemStack& stack = inventory_.selectedStack();
    if (--stack.count <= 0) stack.clear();
    PlayerVitals& v = player_.vitals();
    const float healed = std::min(food->food.heal, v.maxHealth - v.health);
    v.health = std::min(v.maxHealth, v.health + food->food.heal);
    v.stamina = std::min(v.maxStamina, v.stamina + food->food.stamina);
    v.mana = std::min(v.maxMana, v.mana + food->food.mana);
    hud_.setHealth(v.health, v.maxHealth);
    const Vec3 head = player_.body().position + Vec3{0.0f, player_.height() + 0.2f, 0.0f};
    floating_.add(head, "+" + std::to_string(static_cast<int>(std::lround(std::max(healed, 0.0f)))), Pal::Mint, true, 1.4f);
    engine::Particle crumb;
    crumb.position = player_.body().position + Vec3{0.0f, player_.height() * 0.6f, 0.0f} + forwardOf(player_.body().facing) * 0.2f;
    crumb.color = engine::toRgba8(color(Pal::Sand));
    crumb.size = 0.04f;
    crumb.endSize = 0.02f;
    crumb.life = 0.6f;
    crumb.gravity = 8.0f;
    crumb.floor = player_.body().position.y + 0.02f;
    particles_.burst(crumb, 8, forwardOf(player_.body().facing) + Vec3{0.0f, 0.5f, 0.0f}, 0.9f, 0.6f, 1.6f,
                     engine::hashCombine(seed_, ++meals_));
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
    in.tool = player_.alive() ? handTool() : ToolStats{};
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
    for (const GatherDone& g : events.gathered) noteGuide({GuideEventKind::Gather, g.resource, g.skill});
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

// The player's tick: what the keys and buttons ask for, combat (attacks, dodges, hits,
// projectiles), movement, then health and defeat.
void RpgApp::tickPlayer(engine::AppContext& ctx, float dt, bool look) {
    const engine::Input& input = ctx.input;
    const Bindings& keys = bindings();  // the controls (Options)
    const bool control = !freeCamera_ && !windowOpen();
    PlayerIntent intent;
    if (control) {
        intent.forward = (keys.down(input, Action::MoveForward) ? 1.0f : 0.0f) - (keys.down(input, Action::MoveBack) ? 1.0f : 0.0f);
        intent.right = (keys.down(input, Action::MoveRight) ? 1.0f : 0.0f) - (keys.down(input, Action::MoveLeft) ? 1.0f : 0.0f);
        intent.jump = keys.pressed(input, Action::Jump);
        // W walks, Shift runs (no stamina: stamina is for fighting and dodging); Caps Lock
        // toggles "always run", where W runs and Shift walks.
        if (keys.pressed(input, Action::AlwaysRun)) {
            alwaysRun_ = !alwaysRun_;
            const std::string run = keys.label(Action::Run);
            hud_.toast(alwaysRun_ ? "Always run: on (" + run + " walks)" : "Always run: off (" + run + " runs)", {}, Pal::Black);
        }
        intent.walk = paceFor(keys.down(input, Action::Run), alwaysRun_) == Pace::Walk;
        // Holding the dodge key on after a roll sprints, paying stamina (PlayerController).
        const bool dodgeDown = keys.down(input, Action::Dodge);
        if (keys.pressed(input, Action::Dodge)) dodgeSprint_ = true;
        if (!dodgeDown) dodgeSprint_ = false;
        intent.sprint = dodgeSprint_;
    } else {
        dodgeSprint_ = false;
    }

    // --autoharvest and --autofight: walk up to something (screenshots).
    CombatInput harvest;
    const bool harvesting = options_.autoharvest && control && player_.controllable() && autoharvest(intent, harvest);
    if (options_.autofight && control && player_.controllable()) autofightWalk(intent);
    if (!options_.move.empty() && control) moveDriver(intent);

    combat_.equip(handItem());
    CombatInput in;
    if (control && look && playing()) {  // the attacks only while the game has the mouse
        in.buttons.primaryPressed = keys.pressed(input, Action::Attack);
        in.buttons.primaryDown = keys.down(input, Action::Attack);
        in.buttons.secondaryPressed = keys.pressed(input, Action::HeavyAttack);
        in.buttons.secondaryDown = keys.down(input, Action::HeavyAttack);
        in.aim = in.buttons.secondaryDown;
    }
    if (control) {
        in.buttons.dodgePressed = keys.pressed(input, Action::Dodge);
        in.buttons.guardPressed = keys.pressed(input, Action::Guard);
        in.buttons.guardDown = keys.down(input, Action::Guard);
    }
    if (harvesting) {  // --autoharvest: face it and click
        in.move = harvest.move;
        in.buttons.primaryPressed = harvest.buttons.primaryPressed;
    }
    if (options_.autofight && control && player_.controllable()) autofightClick(in);  // click at whatever comes close
    // A station in hand: LMB places it, RMB turns it (no punch). Food: RMB eats it.
    const ItemDef* hand = handItem();
    WorkshopWorld workshop = workshopWorld();
    const bool placing = control && player_.alive() &&
                         workshop_.tickPlacement(hand, inventory_.selected, player_.body().position, player_.body().facing,
                                                 in.buttons.primaryPressed, in.buttons.secondaryPressed, workshop);
    if (placing || workshop_.preview()) {  // the mouse buttons are the placing's (a dodge still works)
        in.buttons.primaryPressed = in.buttons.primaryDown = false;
        in.buttons.secondaryPressed = in.buttons.secondaryDown = false;
        in.aim = false;
    }
    if (hand && !hand->teaches.empty()) {  // a book: RMB reads it
        if (in.buttons.secondaryPressed && player_.controllable()) readBook(*hand);
        in.buttons.secondaryPressed = in.buttons.secondaryDown = false;
    }
    if (hand && hand->food.edible()) {  // RMB is the food's, not a heavy punch
        if (in.buttons.secondaryPressed && !eating_.active() && player_.controllable()) {
            const Moveset* eat = weapons_.db().moveset("eat");
            eating_.start(*hand, inventory_.selected, eat && !eat->attacks.empty() ? &eat->attacks.front() : nullptr);
        }
        in.buttons.secondaryPressed = in.buttons.secondaryDown = false;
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
    // Eating: anything else (a hit, a dodge, an attack, a window) interrupts it; the player
    // walks slowly meanwhile.
    tickEating(dt, combat_.runner().busy() || player_.staggered() || !player_.alive() || windowOpen() || freeCamera_);
    if (eating_.active()) {
        PlayerDrive drive = player_.drive();
        drive.speedScale *= Eating::kWalkScale;
        drive.noSprint = true;
        player_.setDrive(drive);
    }
    if (!options_.move.empty()) moveDrive();  // --move walk
    player_.move(intent, follow_.yaw, dt, ground_, colliders_);
    tickGathering(dt);
    // Damage dealt trains the skill of the weapon that dealt it.
    for (const DamageDealt& d : combat_.dealt()) {
        if (const SkillDef* skill = skills_.db().forWeapon(d.weapon)) addSkillXp(skill->id, d.amount * skill->xpPerDamage);
    }
    for (const std::string& text : combatEvents_.toasts) hud_.toast(text, {}, Pal::Rose);
    for (const Vec3& at : combatEvents_.alarms) villagers_.alarm({at.x, at.z}, kAlarmRadius);

    tickStartDrivers();  // --defeat, --eat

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
// hut's door), else where the game started.
RpgApp::RespawnSpot RpgApp::respawnSpot() const {
    RespawnSpot spot{spawnPoint_, spawnFacing_, {}};
    if (lastSettlement_) {
        const Settlement& s = *lastSettlement_;
        engine::Vec2 p = s.approach;
        engine::Vec2 look = s.heart - s.approach;
        if (s.kind == SettlementKind::Hut && !s.buildings.empty()) {
            p = s.buildings.front().doorFront(1.8f);
            look = s.buildings.front().center - p;
        }
        spot.position = {p.x, ground_(p.x, p.y), p.y};
        spot.facing = engine::length(look) > 0.01f ? std::atan2(-look.x, -look.y) : 0.0f;
        spot.where = s.name;
    } else {
        spot.position.y = ground_(spot.position.x, spot.position.z);
    }
    return spot;
}

// ...with everything restored.
void RpgApp::respawnPlayer() {
    const RespawnSpot spot = respawnSpot();
    player_.respawn(spot.position, spot.facing);
    combat_.reset();
    world_.preload(spot.position);
    follow_.yaw = spot.facing;
    follow_.pitch = -0.35f;
    prevFollow_ = follow_;
    hud_.toast(spot.where.empty() ? std::string("You wake up, a little sore") : "You wake up in " + spot.where, {},
               Pal::Black);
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
    who.sprinting = speed > PlayerTuning{}.walkPace + 0.8f;  // running is noisy; walking isn't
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
    emitCreatureAuras(creatures_, creatureData_.db(), who.position, kAuraRange, dt, particles_);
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

    (void)ctx;
    tickHitNearest();  // --hit-nearest

    hud_.setHealth(player_.vitals().health, player_.vitals().maxHealth);
}

void RpgApp::hurtPlayer(float damage, Vec3 direction, float knockback, std::uint64_t attacker) {
    CreatureAttack attack;
    attack.creature = attacker;
    attack.damage = damageAfterDefense(damage, equipmentStats().defense);  // armor softens every blow
    attack.direction = direction;
    attack.knockback = knockback;
    attack.from = player_.body().position - direction;
    combat_.defend(attack, player_, combatWorld());
    hud_.setHealth(player_.vitals().health, player_.vitals().maxHealth);
}

// The Creatures view's keys: 1-7 pick the page, Left and Right the family of the pages that
// show one, Space turns everyone around.
void RpgApp::tickBestiary(engine::AppContext& ctx) {
    const engine::Input& input = ctx.input;
    constexpr engine::Key kPageKeys[] = {engine::Key::Num1, engine::Key::Num2, engine::Key::Num3, engine::Key::Num4,
                                         engine::Key::Num5, engine::Key::Num6, engine::Key::Num7};
    static_assert(std::size(kPageKeys) == static_cast<std::size_t>(BestiaryPage::Kind::Count));
    for (int k = 0; k < static_cast<int>(BestiaryPage::Kind::Count); ++k) {
        const auto kind = static_cast<BestiaryPage::Kind>(k);
        if (!input.pressed(kPageKeys[k])) continue;
        if (kind == bestiaryPage_.kind) {
            // The world's page again: its next band, close; after the last, all of them.
            if (kind != BestiaryPage::Kind::World) continue;
            const int bands = static_cast<int>(creatureData_.db().world().bands.size());
            bestiaryPage_.band = bestiaryPage_.band >= bands ? 0 : bestiaryPage_.band + 1;
        }
        if (kind == BestiaryPage::Kind::Genomes && bestiaryPage_.genomes.empty()) continue;  // none were asked for
        bestiaryPage_.kind = kind;
        bestiaryDirty_ = true;
    }
    const int step = (input.pressed(engine::Key::Right) ? 1 : 0) - (input.pressed(engine::Key::Left) ? 1 : 0);
    const CreatureDb& db = creatureData_.db();
    if (step != 0 && bestiary_.family() >= 0 && !db.empty()) {
        const int count = static_cast<int>(db.size());
        bestiaryPage_.family = db.species()[static_cast<std::size_t>((bestiary_.family() + step + count) % count)].id;
        bestiaryDirty_ = true;
    }
    bestiary_.tick(static_cast<float>(ctx.tickSeconds), input.pressed(engine::Key::Space));
}

void RpgApp::renderCreatures(engine::AppContext& ctx, float alpha) {
    if (bestiaryDirty_) {
        bestiary_.build(creatureData_.db(), [&](std::string_view name) { return materials_.layerOf(name); }, seed_,
                        bestiaryPage_);
        bestiaryDirty_ = false;
        // Every genome on the page, so any of them can be asked for again (--genome).
        if (!bestiaryLogged_ || bestiaryPage_.kind != BestiaryPage::Kind::Families) {
            engine::logInfo("creatures view, %s: %d individuals, %d models, %d vertices",
                            std::string(bestiaryPageName(bestiaryPage_.kind)).c_str(),
                            static_cast<int>(bestiary_.words().size()), bestiary_.models(),
                            static_cast<int>(bestiary_.vertices()));
            for (const std::string& word : bestiary_.words()) engine::logInfo("  %s", word.c_str());
        }
        bestiaryLogged_ = true;
    }
    ctx.status = "Creatures: " + bestiary_.title() +
                 "  (F1: next view, 1-6: families, elements, strains, rare finds, genomes, this world's animals (6 again: band by band); Left/Right: the family; "
                 "Space: turn them around)";
    clearTo(Pal::Sky);
    gl::Enable(gl::DEPTH_TEST);
    gl::Enable(gl::CULL_FACE);
    const Mat4 viewProj = bestiary_.viewProj(aspect(ctx));
    const Vec3 eye = bestiary_.eye();
    const LightingSettings lighting = defaultLighting(linearLighting_);

    engine::setUniform(renderer_.bindPlainLit(viewProj, lighting, eye), engine::translation(bestiary_.groundOffset(alpha)));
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

    // What drifts off the elemental ones.
    fx_.clear();
    bestiary_.appendEffects(fx_, alpha);
    if (!fx_.empty()) {
        WorldRenderer::Frame effects;
        effects.viewProj = viewProj;
        effects.eye = eye;
        effects.lighting = lighting;
        renderer_.drawEffects(fx_, effects);
    }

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
