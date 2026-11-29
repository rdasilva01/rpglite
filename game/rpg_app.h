#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "engine/app/app.h"
#include "engine/gfx/fx.h"
#include "engine/gfx/mesh.h"
#include "engine/gfx/particles.h"
#include "engine/ui/ui_renderer.h"
#include "game/character/appearance.h"
#include "game/character/character_anim.h"
#include "game/character/character_db.h"
#include "game/character/character_renderer.h"
#include "game/character/lineup.h"
#include "game/combat/combat.h"
#include "game/combat/combat_view.h"
#include "game/combat/weapons.h"
#include "game/creatures/bestiary.h"
#include "game/creatures/creature_view.h"
#include "game/creatures/creatures.h"
#include "game/env/ambient_life.h"
#include "game/env/time_of_day.h"
#include "game/env/weather.h"
#include "game/gallery.h"
#include "game/gathering/gathering.h"
#include "game/gathering/gathering_view.h"
#include "game/gathering/resources.h"
#include "game/items/inventory.h"
#include "game/items/items.h"
#include "game/lighting.h"
#include "game/materials.h"
#include "game/npc/dialogue.h"
#include "game/npc/villager_view.h"
#include "game/npc/villagers.h"
#include "game/play/interaction.h"
#include "game/player/follow_camera.h"
#include "game/player/player.h"
#include "game/player/player_controller.h"
#include "game/render/world_renderer.h"
#include "game/skills/skills.h"
#include "game/ui/floating_text.h"
#include "game/ui/hud.h"
#include "game/ui/inventory_screen.h"
#include "game/ui/skills_screen.h"
#include "game/world/chests.h"
#include "game/world/fly_camera.h"
#include "game/world/ground_items.h"
#include "game/world/world.h"

namespace rpg {

enum class View {
    World,      // the streamed terrain with the player (F3: free-fly debug camera)
    Showcase,   // every material on a cube, with an orbiting camera
    Materials,  // 2D gallery of the materials
    Patterns,   // 2D gallery: every pattern on every palette
    Characters, // every race, class and villager role, idling in a lineup
    Creatures,  // every creature species and color, idling in a lineup (the bestiary)
};

// A UI state to start in (--ui), mostly for screenshots. Released: the mouse starts
// released, which shows the controls.
enum class StartWindow { None, Inventory, Chest, Skills, Released };

struct RpgOptions {
    bool linearLighting = true;
    View view = View::World;
    std::uint32_t seed = 1337;
    FollowCamera camera;  // starting follow-camera yaw, pitch and distance
    std::optional<engine::Vec2> spawn;  // starting player (x, z); default: findSpawn
    StartWindow window = StartWindow::None;  // --ui inventory|chest|released (chest: the starter chest)
    std::string spawnNear;  // --spawn-near <item>: start facing the nearest pickable prop (or berry bush) giving this item
    bool dropAll = false;   // --drop-all: one of every item lying on the ground in front of the player
    bool giveAll = false;   // --give-all: a stack of every item in the inventory
    // --spawn-at hut|village|town: start at the nearest one, looking in (the --camera yaw
    // turns the view from there).
    std::optional<SettlementKind> spawnAt;
    // The player's look: --race, --class, --hair (a style), --hair-color (a material).
    // Empty: human adventurer, and the race's first hair style and color.
    std::string race;
    std::string playerClass;
    std::string hairStyle;
    std::string hairColor;
    // --talk <role|stall|any>: start talking to the nearest villager of that role (the player
    // stands in front of them). Empty: don't.
    std::string talk;
    // --spawn-near-creature <species>: start a little way from the nearest group of that
    // species (data/creatures.txt), facing it, standing still so it doesn't notice yet.
    std::string spawnNearCreature;
    // --hit-nearest N: a second in, deal N damage to the creature nearest the player (to
    // see deaths, loot and fights). 0: don't.
    float hitNearest = 0.0f;
    // Combat screenshots. --hand <item>: that item in the hand slot. --attack
    // <class>:<step>[:<t>]: hold that class's weapon (or bare hands: unarmed; the roll:
    // dodge) and show its step-th attack (1 = the first) frozen at normalized time t, or
    // replayed over and over without t. --aim: aim the bow. --vitals h,s,m: start with that
    // much health, stamina and mana. --defeat: fall defeated a moment in.
    std::string hand;
    std::string attack;
    bool aim = false;
    std::string vitals;
    bool defeat = false;
    // --autofight: attack whatever creature comes close (screenshots of fights).
    bool autofight = false;
    // --freeze-after <seconds>: the world stops after this much simulated time (the frame
    // keeps rendering): screenshots of a precise moment. 0: never.
    float freezeAfter = 0.0f;
    // --crowd <species>,<count>: that many more of a species around the player, in groups of
    // five (stress tests and busy screenshots). Empty: none.
    std::string crowdSpecies;
    int crowdCount = 0;
    // --time <hours>: the hour the game starts at (default mid-morning). --day-minutes <m>:
    // real minutes per game day. --weather rain|clear: force the weather (default: the
    // seed's schedule).
    double startHour = kStartHour;
    double dayMinutes = kDefaultDayMinutes;
    WeatherMode weather = WeatherMode::Auto;
    // Gathering and skills. --skills id=level,...: start with those levels (4.9: 90% into
    // level 4, so the next XP levels it up). --spawn-near-ore
    // <tier 1-5|ore item|resource>: start a few steps from the nearest deposit of it, facing
    // it. --autoharvest: walk to the nearest thing the tool in hand can gather and work it
    // until it's gathered.
    std::string skills;
    std::string spawnNearOre;
    bool autoharvest = false;
};

class RpgApp final : public engine::App {
public:
    explicit RpgApp(RpgOptions options)
        : follow_(options.camera),
          view_(options.view),
          linearLighting_(options.linearLighting),
          seed_(options.seed),
          spawn_(options.spawn),
          startWindow_(options.window),
          spawnNear_(options.spawnNear),
          dropAll_(options.dropAll),
          giveAll_(options.giveAll),
          spawnAt_(options.spawnAt),
          raceOption_(options.race),
          classOption_(options.playerClass),
          hairOption_(options.hairStyle),
          hairColorOption_(options.hairColor),
          talkAtStart_(!options.talk.empty()),
          talkRole_(options.talk),
          spawnNearCreature_(options.spawnNearCreature),
          hitNearest_(options.hitNearest),
          handOption_(options.hand),
          attackOption_(options.attack),
          aimOption_(options.aim),
          vitalsOption_(options.vitals),
          defeatOption_(options.defeat),
          autofight_(options.autofight),
          freezeAfterTicks_(static_cast<int>(options.freezeAfter * 60.0f + 0.5f)),
          crowdSpecies_(options.crowdSpecies),
          crowdCount_(options.crowdCount),
          skillsOption_(options.skills),
          spawnNearOre_(options.spawnNearOre),
          autoharvest_(options.autoharvest),
          clock_(options.startHour, options.dayMinutes),
          prevClockHours_(clock_.totalHours()),
          weather_(options.weather) {}

    bool init(engine::AppContext& ctx) override;
    void tick(engine::AppContext& ctx) override;
    void render(engine::AppContext& ctx, float alpha) override;
    void shutdown(engine::AppContext& ctx) override;

    // --- gameplay API for other systems ---------------------------------------------------
    // Items and loot tables (data/items.txt, data/loot.txt).
    const Items& items() const { return items_; }
    // The player's hotbar + backpack. inventory().selectedStack() is the item in hand.
    PlayerInventory& inventory() { return inventory_; }
    // Gives the player items, with a pickup toast. What doesn't fit drops at their feet.
    void giveItems(std::string_view item, int count);
    // Puts a stack in the world (loot drops, thrown items). It flies with `velocity`,
    // bounces and settles on the ground. Returns its id.
    std::uint32_t spawnGroundItem(std::string_view item, int count, engine::Vec3 position, engine::Vec3 velocity);
    GroundItems& groundItems() { return groundItems_; }
    // Chests: place() them (settlements), find them, read their contents.
    Chests& chests() { return chests_; }
    // Register more interactable kinds (NPCs, doors...) with interactions().add().
    Interactions& interactions() { return interactions_; }
    // Character data (races, classes, roles) and the player's look and model. Change the
    // look with setPlayerAppearance (equipment fills Appearance::equipment).
    const CharacterDb& characters() const { return characters_.db(); }
    const Appearance& playerAppearance() const { return playerAppearance_; }
    void setPlayerAppearance(Appearance appearance);
    // The player: body, model and animation, health/stamina/mana, defeat.
    PlayerController& player() { return player_; }
    const CharacterModel& playerModel() const { return player_.model(); }
    // The player's bone transforms (model space) as last rendered, after every layer. A
    // socket in the world: player().socketWorld(kSocketRightHand).
    const BoneMatrices& playerBoneTransforms() const { return player_.boneTransforms(); }
    engine::Mat4 playerWorld() const { return characterWorld(player_.body().position, player_.body().facing); }
    // Settlement residents near the player.
    Villagers& villagers() { return villagers_; }
    // Animals and monsters near the player (data/creatures.txt): query them (near, inArc,
    // alongSegment) and hit() them. Their attacks reach the player through hurtPlayer.
    Creatures& creatures() { return creatures_; }
    const CreatureDb& creatureData() const { return creatureData_.db(); }
    // The player's health, stamina and mana.
    const PlayerVitals& playerVitals() const { return player_.vitals(); }
    // A blow on the player from `attacker` (a creature id, 0: something else) along
    // `direction` (horizontal), pushing at `knockback` m/s: dodges, guards and parries
    // apply, then damage, flash, stagger. At 0 health the player is defeated.
    void hurtPlayer(float damage, engine::Vec3 direction, float knockback, std::uint64_t attacker = 0);
    // The player's fighting: weapons, attacks, projectiles. Weapon data: weapons().
    PlayerCombat& combat() { return combat_; }
    const WeaponDb& weapons() const { return weapons_.db(); }
    // Effects: emit particles here (they tick with the world and draw in one call).
    engine::ParticleSystem& particles() { return particles_; }
    // Health bar, toasts.
    Hud& hud() { return hud_; }
    // The time of day (simulated in the tick) and the sky it makes, as of the last tick:
    // the hour, daylight and night amounts, rain. Systems that change with the day read these.
    const TimeOfDay& clock() const { return clock_; }
    const SkyState& sky() const { return sky_; }
    // Skills (data/skills.txt) and the player's levels. addSkillXp shows the XP, and a
    // level-up with a toast, words over the player's head and sparkles.
    const SkillDb& skillData() const { return skills_.db(); }
    PlayerSkills& playerSkills() { return playerSkills_; }
    void addSkillXp(std::string_view skill, float xp);
    // Gathering: what can be gathered (data/resources.txt), the work in progress, felled trees.
    const ResourceDb& resources() const { return resources_.db(); }
    Gathering& gathering() { return gathering_; }
    // Words floating up from a point in the world ("Needs Mining 12").
    FloatingTexts& floatingTexts() { return floating_; }
    // The settlement the player is in (null outside), as the welcome toast saw it.
    const SettlementPtr& currentSettlement() const { return currentSettlement_; }
    // True while the player controls the character: the mouse is captured and no window
    // is open. Read gameplay mouse buttons (attacks) only then: the click that captures
    // the mouse again happens while this is false.
    bool playing() const { return cursorCaptured_ && !windowOpen(); }
    // A window is open (inventory, chest, skills): the cursor is free, camera and player stop.
    bool windowOpen() const { return screen_.isOpen() || skillsScreen_.isOpen(); }

private:
    bool loadShaders();
    bool loadMaterials();
    bool loadItems();
    bool loadCharacters();
    bool loadDialogue();
    bool loadCreatures();
    bool loadWeapons();
    bool loadSkills();
    bool loadResources();
    void buildPlayerModel();
    void rebuildAfterMaterialsChange();
    void buildShowcase();
    TerrainLayers terrainLayers() const;

    void tickWorld(engine::AppContext& ctx);
    void tickWindowsAndActions(engine::AppContext& ctx);
    void renderWorld(engine::AppContext& ctx, float alpha);
    void renderUi(engine::AppContext& ctx, const engine::Mat4& viewProj, float alpha);
    void renderShowcase(engine::AppContext& ctx, float alpha);
    void renderGallery(engine::AppContext& ctx);
    void renderCharacters(engine::AppContext& ctx, float alpha);
    void renderCreatures(engine::AppContext& ctx, float alpha);
    float aspect(const engine::AppContext& ctx) const;
    // The follow camera's eye, its target and the view, with aiming and shake.
    struct CameraView {
        engine::Vec3 eye, target, forward;
        engine::Mat4 view;
    };
    CameraView followView(const FollowCamera& camera, engine::Vec3 playerPosition, float aim, float shake,
                          double time) const;

    // Gameplay helpers.
    void registerInteractions();
    void placeStarterChest();
    void applyStartOptions(engine::AppContext& ctx);
    void spawnAtSettlement();
    void talkAtStart();
    void spawnNearCreature();
    void spawnCrowd();
    void tickCreatures(engine::AppContext& ctx, float dt);
    void tickPlayer(engine::AppContext& ctx, float dt, bool look);
    void respawnPlayer();
    void applyCombatOptions();
    CombatWorld combatWorld();
    GatherWorld gatherWorld();
    void tickGathering(float dt);
    void applyGatherEvents(const GatherEvents& events);
    bool autoharvest(PlayerIntent& intent, CombatInput& in);
    void spawnNearOre();
    void applySkillOptions();
    const ItemDef* handItem() const;
    void updateSettlement();
    void openInventory(engine::AppContext& ctx);
    void openSkills(engine::AppContext& ctx);
    void openChest(engine::AppContext& ctx, std::uint64_t id);
    void closeWindow();
    void dropInFront(const ItemStack& stack);
    void syncCursor(engine::AppContext& ctx);
    InventoryScreen::Context screenContext(engine::AppContext& ctx);

    void updateRenderLayers();
    void tickEnvironment(float dt);
    void collectPushers(const PlayerState& player, std::array<engine::Vec4, WorldRenderer::kMaxPushers>& out) const;

    WorldRenderer renderer_;  // the World view's passes and shaders (also used by the other views)
    engine::UiRenderer ui_;

    Materials materials_;
    PropModels propModels_;
    Items items_;
    GroundItemModels groundModels_;
    ChestModel chestModel_;

    World world_;
    GroundFn ground_;            // height of the rendered ground (World::surfaceHeight)
    SurfaceFn surface_;          // the same, with the face normal
    ColliderQuery worldColliders_;  // the world's and the chests' colliders
    ColliderQuery colliders_;       // those and the villagers', for the player

    // Simulation state; prev* is the previous tick, for render interpolation.
    double time_ = 0.0;  // simulated seconds, wrapped (drives the wind sway)
    double prevTime_ = 0.0;
    PlayerController player_;
    engine::Vec3 spawnPoint_;  // where the player comes back after a defeat (or the last settlement)
    float spawnFacing_ = 0.0f;
    FollowCamera follow_;
    FollowCamera prevFollow_;
    FlyCamera flyCamera_;
    FlyCamera prevFlyCamera_;
    bool freeCamera_ = false;  // F3: detach a fly camera from the player

    // Characters: the data, the player's look, model and animation, the draw list.
    Characters characters_;
    DialogueDb dialogue_;
    Appearance playerAppearance_;
    std::vector<CharacterInstance> drawList_;
    Villagers villagers_;
    VillagerView villagerView_;
    CharacterLineup lineup_;
    bool lineupDirty_ = true;
    // Creatures: the data, the population, their models, the bestiary view.
    CreatureData creatureData_;
    Creatures creatures_;
    CreatureView creatureView_;
    CreatureEvents creatureEvents_;
    Bestiary bestiary_;
    bool bestiaryDirty_ = true;
    // Combat: weapon data, the player's fighting, its drawing, and the effects.
    Weapons weapons_;
    PlayerCombat combat_;
    CombatView combatView_;
    CombatEvents combatEvents_;
    engine::ParticleSystem particles_{4096};
    engine::FxBatch fx_;
    double combatTickNs_ = 0.0;
    double fxBuildNs_ = 0.0;
    double particleTickNs_ = 0.0;
    double particlesAlive_ = 0.0;
    double creatureTickNs_ = 0.0;
    double creatureDrawNs_ = 0.0;
    double creaturesDrawn_ = 0.0;
    double creaturesActive_ = 0.0;
    // Timing, for the exit log.
    double villagerTickNs_ = 0.0;
    double characterDrawNs_ = 0.0;
    double charactersDrawn_ = 0.0;
    int villagerTicks_ = 0;
    int characterFrames_ = 0;
    double ambientTickNs_ = 0.0;
    double skyDrawNs_ = 0.0;
    double ambientDrawNs_ = 0.0;

    // Gameplay.
    PlayerInventory inventory_;
    GroundItems groundItems_;
    Chests chests_;
    Interactions interactions_;
    Hud hud_;
    InventoryScreen screen_;
    SkillsScreen skillsScreen_;
    FloatingTexts floating_;
    // Skills and gathering.
    Skills skills_;
    PlayerSkills playerSkills_;
    Resources resources_;
    Gathering gathering_;
    GatheringView gatheringView_;
    GatherEvents gatherEvents_;
    std::uint32_t levelUps_ = 0;  // seeds the level-up sparkles
    double gatherTickNs_ = 0.0;
    std::vector<Pickable> pickables_;  // scratch for the props interaction source
    std::vector<PropInstance> handProps_;  // scratch: by-hand resources (berry bushes)
    std::uint64_t pendingChest_ = 0;   // a chest E was pressed on, opened after the interaction
    bool cursorWanted_ = true;     // false after Esc released the mouse, until a click
    bool cursorCaptured_ = false;  // relative mouse mode is on

    engine::Mesh showcase_;
    float orbitAngle_ = 0.6f;
    float prevOrbitAngle_ = 0.6f;
    bool orbitPaused_ = false;

    Gallery gallery_;
    bool galleryDirty_ = true;
    int galleryWidth_ = 0;
    int galleryHeight_ = 0;
    View galleryView_ = View::Materials;

    View view_;
    bool linearLighting_;
    std::uint32_t seed_;
    std::optional<engine::Vec2> spawn_;
    StartWindow startWindow_;
    std::string spawnNear_;
    bool dropAll_;
    bool giveAll_;
    std::optional<SettlementKind> spawnAt_;
    std::string raceOption_;
    std::string classOption_;
    std::string hairOption_;
    std::string hairColorOption_;
    bool talkAtStart_ = false;
    std::string talkRole_;
    std::string spawnNearCreature_;
    float hitNearest_ = 0.0f;
    std::string handOption_;
    std::string attackOption_;
    bool aimOption_ = false;
    std::string vitalsOption_;
    bool defeatOption_ = false;
    int defeatTicks_ = 30;
    bool autofight_ = false;
    int autofightTicks_ = 0;
    int freezeAfterTicks_ = 0;
    int worldTicks_ = 0;
    std::string crowdSpecies_;
    int crowdCount_ = 0;
    std::string skillsOption_;
    std::string spawnNearOre_;
    bool autoharvest_ = false;
    int autoharvestTicks_ = 0;
    int autoharvestStart_ = -1;  // props harvested when it began
    int hitNearestTicks_ = 60;  // --hit-nearest waits this many world ticks
    int villagerSource_ = -1;  // the villagers' interaction source
    SettlementPtr currentSettlement_;
    SettlementPtr lastSettlement_;  // the last one entered: defeat sends the player back there
    bool reloadRequested_ = false;

    // The time of day, the weather and the life they bring (declared last: the constructor
    // starts the clock from the options).
    TimeOfDay clock_;
    double prevClockHours_ = 0.0;  // the previous tick's clock, for render blending
    WeatherMode weather_ = WeatherMode::Auto;
    SkyState sky_;                 // as of the last tick
    AmbientLife ambient_;
    float timeSpeed_ = 1.0f;       // F4 held: the clock runs fast
};

}  // namespace rpg
