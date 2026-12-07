#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "engine/app/app.h"
#include "engine/math/vec.h"
#include "game/env/time_of_day.h"
#include "game/env/weather.h"
#include "game/items/inventory.h"
#include "game/player/follow_camera.h"
#include "game/world/settlements.h"

namespace rpg {

// --- start options: the command line ----------------------------------------------------------
//
// Everything after the program name (CLAUDE.md lists them): where and how the game starts,
// mostly for screenshots and checks. parseStartOptions reads them; the setup they ask for
// is done by RpgApp's start-option functions (game/start_options.cpp), and the drivers that
// keep acting while the game runs (--autofight, --autoharvest, --hit-nearest, --defeat,
// --eat) live there too.

enum class View {
    World,      // the streamed terrain with the player (F3: free-fly debug camera)
    Showcase,   // every material on a cube, with an orbiting camera
    Materials,  // 2D gallery of the materials
    Patterns,   // 2D gallery: every pattern on every palette
    Characters, // every race, class and villager role, idling in a lineup
    Creatures,  // every creature species and color, idling in a lineup (the bestiary)
};

// A UI state to start in (--ui), mostly for screenshots. Released: the mouse starts
// released, which shows the controls. Crafting: a station's crafting window (or the hand
// crafting of the inventory window).
enum class StartWindow { None, Inventory, Chest, Skills, Crafting, Released, Guide, Character, Pause, Options, SaveSlots, LoadSlots };

struct RpgOptions {
    bool linearLighting = true;
    View view = View::World;
    std::uint32_t seed = 1337;
    FollowCamera camera;  // starting follow-camera yaw, pitch and distance
    std::optional<engine::Vec2> spawn;  // starting player (x, z); default: findSpawn
    StartWindow window = StartWindow::None;  // --ui inventory|chest|skills|crafting[:<station>[:<recipe>]]|released
    bool chestTake = false;  // --ui chest:take: the starter chest's first stack taken out, the chest closed again
    std::string craftingStation;  // --ui crafting:<station> (empty: hand crafting)
    std::string craftingRecipe;   // --ui crafting:<station>:<recipe>: that recipe selected
    // The Guide and the character editor: --ui guide[:<entry>] (that entry selected), --ui
    // character[:cycle|:<race>] (cycle: the race steps on every 1.6 s; a race: that race
    // shown). --guide-unlock <entry>,...|all: those entries unlocked (unread) at start.
    std::string guideEntry;
    std::string characterUi;
    std::string guideUnlock;
    std::string spawnNear;  // --spawn-near <item>: start facing the nearest pickable prop (or berry bush) giving this item
    bool dropAll = false;   // --drop-all: one of every item lying on the ground in front of the player
    bool giveAll = false;   // --give-all: a stack of every item in the inventory
    std::string give;       // --give <item>[:<count>],...: these in the inventory
    std::string drop;       // --drop <item>[:<count>],...: these on the ground in front, in rows of eight
    // --spawn-at hut|village|town|smithy: start at the nearest one, looking in (the --camera
    // yaw turns the view from there). smithy: a town's furnace and anvil, facing them.
    std::optional<SettlementKind> spawnAt;
    bool spawnAtSmithy = false;
    // --place <station>,...: placed in front of the player at start (fanned out).
    std::string place;
    // The player's look: --race, --class, --hair (a style), --hair-color (a material).
    // Empty: human adventurer, and the race's first hair style and color.
    std::string race;
    std::string playerClass;
    std::string hairStyle;
    std::string hairColor;
    // --talk <role|stall|any>: start talking to the nearest villager of that role (the player
    // stands in front of them). Empty: don't.
    std::string talk;
    // --trade <post|shop|any>: start trading with the nearest such trader: a post (stall,
    // shop, hall, tavern, village, farm, hut), a shop kind from data/shops.txt (smith,
    // general...) or anyone. The player stands in front of them, the trade window open (at
    // night: in front of their stall or door, told they're closed). Empty: don't.
    std::string trade;
    // --coins N: the wallet holds N coins. -1: as it is.
    int coins = -1;
    // --buy / --sell <item>[:5|:all],...: clicks in the trade window open at start, in order
    // (:5 and :all are shift-clicks: up to five, the whole stack). --hover <item> (or
    // stock:<item>): the mouse rests on the player's slot with that item (or the stock's),
    // showing its tooltip.
    std::string buy;
    std::string sell;
    std::string hover;
    // --spawn-near-creature <species>: start a little way from the nearest group of that
    // species (data/creatures.txt), facing it, standing still so it doesn't notice yet.
    // world[:<n>] instead of a species: the nearest group of one of this world's own animals
    // (the n-th of its roster, as the Creatures view's world page lists them; without: any),
    // out to 8 km; the log names it.
    std::string spawnNearCreature;
    // --hit-nearest N: a second in, deal N damage to the creature nearest the player (to
    // see deaths, loot and fights). 0: don't.
    float hitNearest = 0.0f;
    // Combat screenshots. --hand <item>: that item in the hand slot (none: empty). --attack
    // <class>:<step>[:<t>]: hold that class's weapon (or bare hands: unarmed; the roll:
    // dodge) and show its step-th attack (1 = the first) frozen at normalized time t, or
    // replayed over and over without t. --aim: aim the bow. --vitals h,s,m: start with that
    // much health, stamina and mana. --defeat: fall defeated a moment in. --hurt <damage>:
    // a blow from the front a second in and every 2 s after (the hurt face; with --vitals
    // the health is held, so it never runs out).
    std::string hand;
    std::string attack;
    bool aim = false;
    std::string vitals;
    bool defeat = false;
    float hurt = 0.0f;
    // --eat: half a second in, start eating the food in hand (screenshots of the heal).
    bool eat = false;
    // --autofight: attack whatever creature comes close (screenshots of fights).
    bool autofight = false;
    // --move walk|run|stroll|sprint|zigzag|stop|jump[:<yaw>]: moves the player by itself
    // (screenshots of how moving looks): toward <yaw> (radians, world; default the way it
    // starts facing). walk is W's walk, run Shift's run (zigzag, stop and jump run too),
    // stroll a villager's pace, sprint the old sprint (scripts only).
    std::string move;
    // --freeze-after <seconds>: the world stops after this much simulated time (the frame
    // keeps rendering): screenshots of a precise moment. 0: never.
    float freezeAfter = 0.0f;
    // --crowd <family>,<count>: that many more of a family around the player, in groups of
    // five (stress tests and busy screenshots); a genome word instead of a family: every one
    // that genome. Empty: none.
    std::string crowdSpecies;
    int crowdCount = 0;
    // The Creatures view. --creatures-page families|elements[:<family>]|strains[:<family>
    // [:<regions>]]|rare|world[:<seed>[:<band>]]|random[:<seed>[:<count>[:<wild>]]]|
    // chaos[:<seed>[:<count>]]|great[:<family>[:<seed>]] picks its page. world: the animals
    // that world has of its own (this run's seed by default), a row per distance band with
    // their names, or one band alone (1: the nearest) with what each is. random: every
    // family's typical animal strayed by <wild> (0 a little .. 1 a lot, default 0.6: crossed
    // toward another family and its build varied as a whole; up to 2: strange). chaos: fully
    // random creatures, any skeleton and parts. great: a family's great forms (default the
    // drake's, from seed 1) beside its typical creature, and the steps between. --genome
    // <word>,... shows those genomes ("<family>.<genes>" as the view logs them, or a family's
    // id: its typical one; either with "@<gene>=<level>" or "@<gene>~<value>" after it, a
    // gene set by its name, and then ":<element>" and ":<aspect>", "fox:fire:moon"). Both
    // start in the Creatures view.
    std::string creaturesPage;
    std::string genomes;
    // --creatures-turn <degrees>: the Creatures view's lineup starts turned that far from
    // its three-quarter front view (about 47: side-on, 75 and more: from behind, negative:
    // toward the front).
    float creaturesTurn = 0.0f;
    // --creatures-pitch <degrees>: how far down its camera looks (default about 26; 5: from the side).
    float creaturesPitch = 0.0f;
    // --creatures-zoom <meters>[:body]: a close-up, that many meters from top to bottom round
    // the first creature's head (0: the whole page), or with `:body` round all of it.
    float creaturesZoom = 0.0f;
    bool creaturesZoomBody = false;
    // --creatures-move walk|trot|run|<m/s>: the Creatures view's creatures go on the spot,
    // the lawn running under them: each at an easy walk, half a run or flat out for its
    // own legs, or all at that speed. Empty: they idle.
    std::string creaturesMove;
    // --creatures-pose alert|windup|strike|hurt|dead|bend|roar[:<amount>]: they hold that
    // much (0..1, default 1; bend: -1..1, a winding body's turn) of that moment.
    std::string creaturesPose;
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
    // Forging. --forge <item>: the forging window for the anvil recipe making it, at the
    // anvil nearest the player (one placed in front when none is in reach), its inputs
    // given (and Smithing raised to the recipe's level). --forge-script <step>,...: plays
    // the work, a step every --forge-step seconds of simulation: <technique>[:<x>[:<power>]]
    // (a blow at column x, the needle at power; defaults: the bar's middle, the zone's
    // middle), aim:<technique>:<x> (aimed, the needle left swinging), reheat, wait:<s>, an
    // action's id, quench, done (the reveal closed). --learn <id>,...|all: those
    // techniques and tricks known.
    std::string forge;
    std::string forgeScript;
    float forgeStep = 0.45f;
    std::string learn;
    // Which of these the command line set (they then apply over a loaded save).
    bool cameraSet = false;
    bool startHourSet = false;

    // Saving (game/save). --save-dir <dir>: load and save this world there, instead of the
    // user data directory. --new-game: don't load the save (the next save replaces it).
    // --save-on-exit: also save when the run ends by itself (--quit-after). --autosave
    // <seconds>: between autosaves (0: none). --reload-after <seconds>: press F9 once then.
    std::string saveDir;
    bool newGame = false;
    bool saveOnExit = false;
    float autosaveSeconds = 180.0f;
    float reloadAfter = 0.0f;
    bool noHud = false;  // --no-hud: draw the World view without any UI (clean recordings)
    bool holdShift = false;  // --shift: windows act as if Shift were held (tooltip details, for screenshots)
    // Equipment (game/equipment). --equip <item>[@<quality>],...: worn from the start (a
    // "-<slot>" entry takes that slot off); the Characters view's lineup wears them too.
    // --equip-every <seconds>: put them on one at a time instead (videos of the look changing).
    std::string equip;
    float equipEvery = 0.0f;
    // The pause menu (game/menu/). --ui pause|options[:<tab>]|save|load opens it at start
    // (optionsTab: controls, gameplay, video, interface). --keys <step>,...: key presses, a
    // step every --keys-step seconds (videos; RpgApp::tickInputScript). Which options the
    // command line set, so the settings don't override them: --seed (also: a start continues
    // that world's newest save), --autosave, --no-vsync.
    std::string optionsTab;
    std::string keys;
    float keysStep = 0.4f;
    bool seedSet = false;
    bool autosaveSet = false;
    bool noVsync = false;
    // A run for screenshots and checks (--quit-after, --screenshot, --freeze-after, or any
    // option that sets up a scene or drives the player): it neither loads nor writes the
    // user's real save; only --save-dir's.
    bool testRun = false;
};

// The drivers' counters while the game runs.
struct StartTimers {
    int defeatTicks = 30;       // --defeat waits this many ticks
    int hurtTicks = 60;         // --hurt: ticks to the next blow
    int hitNearestTicks = 60;   // --hit-nearest waits this many world ticks
    int eatTicks = 30;          // --eat waits this many
    int autofightTicks = 0;
    int autofightInputs = 0;  // the combo inputs given so far
    int moveTicks = 0;        // --move
    float moveYaw = 0.0f;
    int autoharvestTicks = 0;
    int autoharvestStart = -1;  // props harvested when it began
    bool reloaded = false;      // --reload-after has pressed F9
    std::size_t forgeStep = 0;  // --forge-script: the next step
    float forgeWait = 0.6f;     // ...and the seconds until it
};

// Reads the command line into the engine's config (--quit-after, --screenshot,
// --no-vsync) and the game's options. On a bad argument it logs why and returns false.
bool parseStartOptions(int argc, char** argv, engine::AppConfig& config, RpgOptions& options);
// An item spec on the command line (--hand, --hover, --buy, --equip...): "iron_sword@2" is an
// item id and a quality (no "@": Common), "iron_sword@2#<shape>" a forged piece of that shape
// (encodeShape: the forging log prints it as "forged shape: ..."). One of it.
ItemStack itemWithQuality(std::string_view spec);

}  // namespace rpg
