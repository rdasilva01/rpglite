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
#include "game/crafting/station_view.h"
#include "game/crafting/workshop.h"
#include "game/equipment/equipment.h"
#include "game/creatures/bestiary.h"
#include "game/creatures/creature_aura.h"
#include "game/creatures/creature_view.h"
#include "game/creatures/creatures.h"
#include "game/env/ambient_life.h"
#include "game/env/time_of_day.h"
#include "game/env/weather.h"
#include "game/forging/forging.h"
#include "game/gallery.h"
#include "game/gathering/gathering.h"
#include "game/gathering/gathering_view.h"
#include "game/gathering/resources.h"
#include "game/guide/journal.h"
#include "game/items/inventory.h"
#include "game/items/items.h"
#include "game/lighting.h"
#include "game/materials.h"
#include "game/menu/menu.h"
#include "game/menu/settings.h"
#include "game/npc/dialogue.h"
#include "game/npc/villager_view.h"
#include "game/npc/villagers.h"
#include "game/play/eating.h"
#include "game/play/interaction.h"
#include "game/player/follow_camera.h"
#include "game/player/player.h"
#include "game/player/player_controller.h"
#include "game/render/world_renderer.h"
#include "game/save/game_saves.h"
#include "game/save/save_game.h"
#include "game/skills/skills.h"
#include "game/start_options.h"
#include "game/trade/trading.h"
#include "game/ui/floating_text.h"
#include "game/ui/forge_screen.h"
#include "game/ui/hud.h"
#include "game/ui/inventory_screen.h"
#include "game/ui/skills_screen.h"
#include "game/world/chests.h"
#include "game/world/fly_camera.h"
#include "game/world/ground_items.h"
#include "game/world/world.h"

namespace rpg {

class RpgApp final : public engine::App {
public:
    explicit RpgApp(RpgOptions options)
        : follow_(options.camera),
          view_(options.view),
          linearLighting_(options.linearLighting),
          seed_(options.seed),
          freezeAfterTicks_(static_cast<int>(options.freezeAfter * 60.0f + 0.5f)),
          clock_(options.startHour, options.dayMinutes),
          prevClockHours_(clock_.totalHours()),
          weather_(options.weather),
          options_(std::move(options)) {}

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
    void giveStack(const ItemStack& stack);  // ...of any quality and shape (forged pieces)
    // Puts a stack in the world (loot drops, thrown items). It flies with `velocity`,
    // bounces and settles on the ground. Returns its id.
    std::uint32_t spawnGroundItem(std::string_view item, int count, engine::Vec3 position, engine::Vec3 velocity,
                                  int quality = 0);
    std::uint32_t spawnGroundItem(const ItemStack& stack, engine::Vec3 position, engine::Vec3 velocity);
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
    // Crafting: recipes (data/recipes.txt), stations in the world, placing them, crafting.
    Workshop& workshop() { return workshop_; }
    const RecipeDb& recipes() const { return workshop_.recipes(); }
    // Trading: shops (data/shops.txt), item values, the wallet, who trades, the open trade.
    Trading& trading() { return trading_; }
    // Forging: the minigame at the anvil (data/forging.txt), the techniques known, books.
    Forging& forging() { return forging_; }
    // Words floating up from a point in the world ("Needs Mining 12").
    FloatingTexts& floatingTexts() { return floating_; }
    // The settlement the player is in (null outside), as the welcome toast saw it.
    const SettlementPtr& currentSettlement() const { return currentSettlement_; }
    // True while the player controls the character: the mouse is captured and no window
    // is open. Read gameplay mouse buttons (attacks) only then: the click that captures
    // the mouse again happens while this is false.
    bool playing() const { return cursorCaptured_ && !windowOpen(); }
    // A window is open (inventory, chest, crafting, trade, skills, forging): the cursor is
    // free, camera and player stop.
    bool windowOpen() const {
        return screen_.isOpen() || skillsScreen_.isOpen() || forgeScreen_.isOpen() || journal_.open();
    }
    // The Guide and the character editor (game/guide/journal.cpp): the pause menu's Guide and
    // Character buttons open them, and so do their bindable keys (Action::Guide, Character);
    // either pauses the world while open, and closing one opened from the pause menu goes
    // back to it. The Guide opens on `entry` if given. guideUnread: something unlocked isn't
    // read yet (the Guide button's dot). noteGuide: an event for the Guide's unlocks
    // (game/guide/guide.h).
    void openGuide(std::string_view entry = {});
    void openCharacterEditor();
    bool guideUnread() const;
    void noteGuide(const GuideEvent& event, bool quiet = false);
    // Equipment (game/equipment): what the player wears (the model follows it each tick),
    // and what it all gives: defense against every blow, more health, more damage.
    PlayerEquipment& equipment() { return equipment_; }
    EquipStats equipmentStats() const;

    // --- the pause menu, options, controls and save slots (game/menu/) ------------------
    // (Its Guide and Character buttons call openGuide and openCharacterEditor, above.)
    // The pause menu (Esc): the World view's simulation stops while it's open.
    void openMenu(GameMenu::Page page = GameMenu::Page::Pause);
    void closeMenu();
    bool menuOpen() const { return menu_.isOpen(); }
    // The player's settings (Options) and the controls: gameplay asks bindings() whether an
    // action is down or pressed, never a key itself.
    const GameSettings& settings() const { return settings_; }
    const Bindings& bindings() const { return settings_.bindings; }

private:
    // Equipment (game/equipment/equipment_app.cpp).
    Appearance wornAppearance();  // playerAppearance_ dressed in what's worn
    void tickEquipment(float dt);
    bool equipOne(const std::string& spec);
    void applyEquipOptions();
    void tickEquipOptions(float dt);
    PlayerEquipment equipment_;
    std::string dressedAs_;                // lookKey of the model as built
    std::vector<std::string> equipQueue_;  // --equip-every: still to put on
    float equipWait_ = 0.0f;

    bool loadShaders();
    bool loadMaterials();
    bool loadItems();
    bool loadCharacters();
    bool loadDialogue();
    bool loadCreatures();
    bool loadWeapons();
    bool loadSkills();
    bool loadResources();
    bool loadRecipes();
    bool loadShops();
    bool loadForging();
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
    void tickCreatures(engine::AppContext& ctx, float dt);
    void tickPlayer(engine::AppContext& ctx, float dt, bool look);
    void tickEating(float dt, bool interrupt);
    // Where a defeat brings the player back, and its name ("" without a settlement).
    struct RespawnSpot {
        engine::Vec3 position;
        float facing = 0.0f;
        std::string where;
    };
    RespawnSpot respawnSpot() const;
    void respawnPlayer();
    CombatWorld combatWorld();
    GatherWorld gatherWorld();
    WorkshopWorld workshopWorld();
    void tickGathering(float dt);
    void applyGatherEvents(const GatherEvents& events);
    const ItemDef* handItem() const;
    // The item in hand as a gathering tool, its power scaled by its quality.
    ToolStats handTool() const;
    void updateSettlement();
    void openInventory(engine::AppContext& ctx);
    void openSkills(engine::AppContext& ctx);
    void openChest(engine::AppContext& ctx, std::uint64_t id);
    void openCrafting(engine::AppContext& ctx, Station station, std::uint64_t stationId);
    // E on a trader: their trade window (with a greeting), or why they're closed.
    void openTrade(engine::AppContext& ctx, std::uint64_t villager);
    TradeWorld tradeWorld();
    // Forging: the bar on an anvil (the recipe's inputs taken), its window, the blows it
    // asks for, books read.
    ForgeWorld forgeWorld();
    bool startForge(engine::AppContext& ctx, const RecipeDef& recipe, std::uint64_t anvil);
    void tickForge(engine::AppContext& ctx, float dt);
    bool furnaceNear(engine::Vec3 at) const;
    void readBook(const ItemDef& book);
    void tickTrade(float dt);
    void closeWindow();
    void dropInFront(const ItemStack& stack);
    void syncCursor(engine::AppContext& ctx);
    InventoryScreen::Context screenContext(engine::AppContext& ctx);

    // Saving and loading: the game to and from a SaveGame (game/save/game_state.cpp), and the
    // save slots (game/menu/menu_saves.cpp): quick save and load, autosaves, saving on quit.
    bool startSaves();  // init: where saves go, then the save to continue loaded (true) or a new game
    void applyOptionsOverSave(bool moved);  // --time, --camera and the look options over a loaded save
    void captureGame(SaveGame& out) const;
    void restoreGame(const SaveGame& game);
    // A snapshot now into a slot (with a thumbnail and a name: where the player is if empty),
    // written in the background ("Saved" when it's done).
    void saveGame(engine::AppContext& ctx, SlotRef slot, std::string name = {});
    void reloadGame();  // quick load: the quicksave (else this world's newest save)
    void tickSaves(engine::AppContext& ctx);
    void saveOnExit(engine::AppContext& ctx);
    bool loadSlot(SlotRef slot, bool atStart = false);  // whatever its world (switchWorld)
    void newGame(std::uint32_t seed);
    void switchWorld(std::uint32_t seed);  // everything that depends on the seed, emptied for another world
    void pollSaves();
    void refreshSlots();
    std::string autoSaveName() const;
    engine::Image takeThumbnail(engine::AppContext& ctx);  // renders the world (no UI) and reads it back

    // The pause menu, settings and controls (game/menu/menu_app.cpp).
    void loadSettings(engine::AppContext& ctx);
    void saveSettings();
    void applySettings(engine::AppContext& ctx, const GameSettings& before, bool atStart);
    void tickMenu(engine::AppContext& ctx);
    void renderMenu(engine::AppContext& ctx);
    void captureBackdrop(engine::AppContext& ctx);
    void showMenuPage(GameMenu::Page page);
    void applyMenuOptions(engine::AppContext& ctx);  // --ui pause|options[:<tab>]|save|load
    void tickInputScript(engine::AppContext& ctx);   // --keys
    void tickFocus(engine::AppContext& ctx);         // the window lost the focus: pause (Options)

    // The Guide and the character editor (game/guide/journal.cpp).
    bool loadGuide();
    void startJournal();                        // --guide-unlock, --ui character:<race>: once
    bool tickJournal(engine::AppContext& ctx);  // true: one of them is open and the world is paused
    void watchGuide();                          // what changed since the last tick, told to the Guide
    void closeJournal();
    void restoreGuide(const GuideState& state);
    void drawJournal(engine::AppContext& ctx, engine::UiBatch& batch, const ui::Canvas& canvas);
    void renderEditorPreview(engine::AppContext& ctx);

    // Start options (game/start_options.cpp): the setup the command line asks for, and the
    // drivers that keep acting while the game runs.
    bool playerLookOptions() const;
    void applyPlayerLook();
    void placeStarterChest();
    void applyStartOptions(engine::AppContext& ctx);
    void spawnAtSettlement();
    void spawnAtSmithy();
    void talkAtStart();
    void tradeAtStart(engine::AppContext& ctx);
    void applyTradeOptions(engine::AppContext& ctx);
    void standBefore(engine::Vec2 at, float yaw, float distance);
    void spawnNearCreature();
    void spawnNearOre();
    void spawnCrowd();
    void applyCombatOptions();
    void applySkillOptions();
    void applyCraftingOptions(engine::AppContext& ctx);
    bool autoharvest(PlayerIntent& intent, CombatInput& in);
    void autofightWalk(PlayerIntent& intent);
    void moveDriver(PlayerIntent& intent);
    void moveDrive();
    void autofightClick(CombatInput& in);
    void tickStartDrivers();
    void applyForgeOptions(engine::AppContext& ctx);
    void tickForgeScript(float dt);
    void tickHitNearest();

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
    StationGhosts stationGhosts_;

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
    BestiaryPage bestiaryPage_;
    bool bestiaryDirty_ = true;
    bool bestiaryLogged_ = false;
    void applyCreaturesPage();  // --creatures-page, --genome
    void tickBestiary(engine::AppContext& ctx);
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
    // Crafting and eating.
    Workshop workshop_;
    Eating eating_;
    std::uint32_t meals_ = 0;          // seeds the crumbs
    std::uint64_t pendingChest_ = 0;   // a chest E was pressed on, opened after the interaction
    std::uint64_t pendingStation_ = 0; // a station E was used on, its crafting window opened after
    std::uint64_t pendingTrade_ = 0;   // a trader E was used on, their trade window opened after
    // Trading: the wallet, the shops, and the trade window's counter.
    Trading trading_;
    // Forging: the minigame at the anvil and its window.
    Forging forging_;
    ForgeScreen forgeScreen_;
    std::uint32_t booksRead_ = 0;  // seeds the reading sparkles
    double tradeTickNs_ = 0.0;  // prompts, the open trade and coins, for the exit log
    std::optional<Interactable> holdTarget_;  // E went down on a target with a hold action
    float holdTime_ = 0.0f;
    bool alwaysRun_ = false;       // Caps Lock: W runs and Shift walks (else W walks, Shift runs)
    bool dodgeSprint_ = false;     // the dodge key (C, Left Alt) held on after a roll: sprinting on stamina
    int cursorScale_ = 0;          // the pixel scale the mouse cursor was made at (0: not yet)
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
    int freezeAfterTicks_ = 0;
    int worldTicks_ = 0;
    int villagerSource_ = -1;  // the villagers' interaction source
    SettlementPtr currentSettlement_;
    SettlementPtr lastSettlement_;  // the last one entered: defeat sends the player back there
    bool reloadRequested_ = false;

    // The time of day, the weather and the life they bring (the constructor starts the
    // clock from the options).
    TimeOfDay clock_;
    double prevClockHours_ = 0.0;  // the previous tick's clock, for render blending
    WeatherMode weather_ = WeatherMode::Auto;
    SkyState sky_;                 // as of the last tick
    AmbientLife ambient_;
    float timeSpeed_ = 1.0f;       // F4 held: the clock runs fast

    // The Guide and the character editor.
    Journal journal_;

    // The command line (start_options.h), and its drivers' counters.
    RpgOptions options_;
    StartTimers timers_;

    // Saving (game/save, game/menu/save_slots.h).
    SlotStore slots_;
    bool newGame_ = true;     // no save was loaded: the starter chest and kit come
    int autosaveTicks_ = 0;   // World-view ticks since the last save
    double captureMs_ = 0.0;  // the last save's snapshot, on the main thread

    // The pause menu, settings, controls and save slots (game/menu/).
    GameMenu menu_;
    GameSettings settings_;
    std::string settingsPath_;           // settings.txt ("": not saved, a test run without --save-dir)
    std::vector<std::string> controlsHelp_;  // the released-mouse screen's lines, from the bindings
    std::optional<SlotRef> currentSlot_;  // the manual slot last loaded or saved (the Save screen starts there)
    double playSeconds_ = 0.0;            // World-view play, kept in saves
    float lastAlpha_ = 1.0f;              // the last frame's render blend (the menu freezes it)
    bool hideWorldUi_ = false;            // renderWorld without the UI (thumbnails, the menu's backdrop)
    struct InputScript {
        std::size_t step = 0;
        float wait = 0.5f;
        int heldKey = -1;      // a key pressed last tick: released now
        bool clickHeld = false;
    } script_;
};

}  // namespace rpg
