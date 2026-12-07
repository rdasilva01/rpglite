#include "game/start_options.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "engine/core/log.h"
#include "engine/math/hash.h"
#include "engine/math/scalar.h"
#include "engine/platform/input.h"
#include "engine/platform/window.h"
#include "game/creatures/creature_genes.h"
#include "game/creatures/world_animals.h"
#include "game/rpg_app.h"
#include "game/ui/ui_style.h"

namespace rpg {
namespace {

using engine::Vec3;

Vec3 forwardOf(float yaw) {
    return {-std::sin(yaw), 0.0f, -std::cos(yaw)};
}

}  // namespace

ItemStack itemWithQuality(std::string_view spec) {
    ItemStack out;
    out.count = 1;
    if (const std::size_t hash = spec.find('#'); hash != std::string_view::npos) {
        out.shape = decodeShape(spec.substr(hash + 1)).value_or(ForgedShape{});
        if (out.shape.empty()) engine::logError("'%s': not a forged shape", std::string(spec.substr(hash + 1)).c_str());
        spec = spec.substr(0, hash);
    }
    const std::size_t at = spec.find('@');
    out.item = std::string(spec.substr(0, at));
    if (at != std::string_view::npos) out.quality = clampQuality(std::atoi(std::string(spec.substr(at + 1)).c_str()));
    return out;
}

namespace {

// Whether a stack is what a spec asks for: its item and quality, and its shape if the spec
// gives one (without: any shape).
bool matchesSpec(const ItemStack& s, const ItemStack& want) {
    return !s.empty() && s.item == want.item && s.quality == want.quality && (want.shape.empty() || s.shape == want.shape);
}

// Options for screenshots and checks: a run with any of them is a test run, which neither
// loads nor writes the user's real save (only a --save-dir one).
constexpr std::string_view kTestOptions[] = {
    "--quit-after", "--screenshot", "--freeze-after", "--camera", "--spawn", "--ui", "--spawn-at",
    "--spawn-near", "--drop-all", "--give-all", "--give", "--drop", "--place", "--race", "--class",
    "--hair", "--hair-color", "--talk", "--spawn-near-creature", "--crowd", "--hit-nearest", "--hand",
    "--attack", "--aim", "--vitals", "--eat", "--autofight", "--defeat", "--time", "--skills",
    "--spawn-near-ore", "--autoharvest", "--reload-after", "--trade", "--coins", "--buy", "--sell", "--hover",
    "--move", "--forge", "--forge-script", "--forge-step", "--learn", "--record", "--shift", "--hurt",
    "--guide-unlock", "--equip", "--equip-every", "--keys", "--keys-step", "--genome", "--creatures-page",
    "--creatures-turn", "--creatures-move", "--creatures-pitch", "--creatures-pose", "--creatures-zoom",
};

}  // namespace

// --- the command line --------------------------------------------------------------------------

bool parseStartOptions(int argc, char** argv, engine::AppConfig& config, RpgOptions& options) {
    bool foreground = false;
    for (int i = 1; i < argc; ++i) {
        const char* arg = argv[i];
        const bool hasValue = i + 1 < argc;
        for (const std::string_view test : kTestOptions) options.testRun = options.testRun || test == arg;
        if (std::strcmp(arg, "--quit-after") == 0 && hasValue) {
            config.quitAfterFrames = std::strtoull(argv[++i], nullptr, 10);
        } else if (std::strcmp(arg, "--screenshot") == 0 && hasValue) {
            config.screenshotPath = argv[++i];
        } else if (std::strcmp(arg, "--no-vsync") == 0) {
            config.vsync = false;
            options.noVsync = true;
        } else if (std::strcmp(arg, "--no-hud") == 0) {
            options.noHud = true;
        } else if (std::strcmp(arg, "--shift") == 0) {
            options.holdShift = true;
        } else if (std::strcmp(arg, "--record") == 0 && hasValue) {
            // --record <dir>,<fps>,<from seconds>,<seconds>: simulate exactly 1/fps per frame and
            // save the frames from <from> for <seconds> as <dir>/frame_00000.png..., then exit
            static std::string recordDir;
            const std::string value = argv[++i];
            double fps = 30.0;
            double from = 2.0;
            double seconds = 2.0;
            const std::size_t comma = value.find(',');
            recordDir = value.substr(0, comma);
            if (comma != std::string::npos &&
                std::sscanf(value.c_str() + comma + 1, "%lf,%lf,%lf", &fps, &from, &seconds) < 1) {
                engine::logError("--record wants <dir>,<fps>,<from>,<seconds>");
                return false;
            }
            fps = std::max(fps, 1.0);
            config.recordDir = recordDir.c_str();
            config.fixedFrameNs = static_cast<std::uint64_t>(1e9 / fps + 0.5);
            config.recordFromFrame = static_cast<std::uint64_t>(from * fps + 0.5);
            config.quitAfterFrames = config.recordFromFrame + static_cast<std::uint64_t>(seconds * fps + 0.5);
            config.vsync = false;
        } else if (std::strcmp(arg, "--window") == 0 && hasValue) {
            // the window's size in pixels, WxH (default 1600x900): --window 1920x1080
            const char* value = argv[++i];
            int w = 0, h = 0;
            if (std::sscanf(value, "%dx%d", &w, &h) != 2 || w < 320 || h < 200) {
                engine::logError("--window expects WIDTHxHEIGHT, got '%s'", value);
                return false;
            }
            config.width = w;
            config.height = h;
        } else if (std::strcmp(arg, "--gamma-lighting") == 0) {
            options.linearLighting = false;
        } else if (std::strcmp(arg, "--view") == 0 && hasValue) {
            const char* view = argv[++i];
            if (std::strcmp(view, "world") == 0) {
                options.view = View::World;
            } else if (std::strcmp(view, "showcase") == 0) {
                options.view = View::Showcase;
            } else if (std::strcmp(view, "materials") == 0) {
                options.view = View::Materials;
            } else if (std::strcmp(view, "patterns") == 0) {
                options.view = View::Patterns;
            } else if (std::strcmp(view, "characters") == 0) {
                options.view = View::Characters;
            } else if (std::strcmp(view, "creatures") == 0) {
                options.view = View::Creatures;
            } else {
                engine::logError("unknown view '%s' (world, showcase, materials, patterns, characters, creatures)", view);
                return false;
            }
        } else if (std::strcmp(arg, "--camera") == 0 && hasValue) {
            // yaw,pitch,distance of the follow camera (radians, radians, meters)
            const char* value = argv[++i];
            float yaw = 0.0f, pitch = 0.0f, distance = 0.0f;
            if (std::sscanf(value, "%f,%f,%f", &yaw, &pitch, &distance) != 3) {
                engine::logError("--camera expects yaw,pitch,distance, got '%s'", value);
                return false;
            }
            options.camera.yaw = yaw;
            options.camera.pitch = pitch;
            options.camera.distance = distance;
            options.cameraSet = true;
        } else if (std::strcmp(arg, "--spawn") == 0 && hasValue) {
            // x,z where the player starts (meters)
            const char* value = argv[++i];
            float x = 0.0f, z = 0.0f;
            if (std::sscanf(value, "%f,%f", &x, &z) != 2) {
                engine::logError("--spawn expects x,z, got '%s'", value);
                return false;
            }
            options.spawn = engine::Vec2{x, z};
        } else if (std::strcmp(arg, "--ui") == 0 && hasValue) {
            // a UI state at start: inventory, chest (the starter chest), skills,
            // crafting[:<station>[:<recipe>]], or released (mouse released, controls shown)
            const std::string_view window = argv[++i];
            if (window == "inventory") {
                options.window = StartWindow::Inventory;
            } else if (window == "chest" || window == "chest:take") {
                options.window = StartWindow::Chest;
                options.chestTake = window == "chest:take";
            } else if (window == "released") {
                options.window = StartWindow::Released;
            } else if (window == "skills") {
                options.window = StartWindow::Skills;
            } else if (window == "pause" || window == "save" || window == "load") {  // the pause menu (game/menu)
                options.window = window == "pause" ? StartWindow::Pause : window == "save" ? StartWindow::SaveSlots
                                                                                            : StartWindow::LoadSlots;
            } else if (window == "options" || window.starts_with("options:")) {
                options.window = StartWindow::Options;
                options.optionsTab = window.size() > 8 ? std::string(window.substr(8)) : "gameplay";
            } else if (window == "crafting" || window.starts_with("crafting:")) {
                options.window = StartWindow::Crafting;
                if (window.size() > 9) {
                    const std::string_view rest = window.substr(9);
                    const std::size_t colon = rest.find(':');
                    options.craftingStation = std::string(rest.substr(0, colon));
                    if (colon != std::string_view::npos) options.craftingRecipe = std::string(rest.substr(colon + 1));
                }
            } else if (window == "guide" || window.starts_with("guide:")) {
                options.window = StartWindow::Guide;
                if (window.size() > 6) options.guideEntry = std::string(window.substr(6));
            } else if (window == "character" || window.starts_with("character:")) {
                options.window = StartWindow::Character;
                if (window.size() > 10) options.characterUi = std::string(window.substr(10));
            } else {
                engine::logError("unknown --ui state '%s' (inventory, chest, chest:take, skills, "
                                 "crafting[:<station>[:<recipe>]], released, guide[:<entry>], "
                                 "character[:cycle|:<race>], pause, options[:<tab>], save, load)",
                                 argv[i]);
                return false;
            }
        } else if (std::strcmp(arg, "--spawn-at") == 0 && hasValue) {
            // the nearest hut, village or town, looking in (smithy: a town's furnace and anvil)
            const char* kind = argv[++i];
            if (std::strcmp(kind, "hut") == 0) {
                options.spawnAt = SettlementKind::Hut;
            } else if (std::strcmp(kind, "village") == 0) {
                options.spawnAt = SettlementKind::Village;
            } else if (std::strcmp(kind, "town") == 0) {
                options.spawnAt = SettlementKind::Town;
            } else if (std::strcmp(kind, "smithy") == 0) {
                options.spawnAt = SettlementKind::Town;
                options.spawnAtSmithy = true;
            } else {
                engine::logError("unknown --spawn-at kind '%s' (hut, village, town, smithy)", kind);
                return false;
            }
        } else if (std::strcmp(arg, "--spawn-near") == 0 && hasValue) {
            options.spawnNear = argv[++i];  // an item id a pickable prop gives: stick, stone, flower, mushroom
        } else if (std::strcmp(arg, "--drop-all") == 0) {
            options.dropAll = true;
        } else if (std::strcmp(arg, "--give-all") == 0) {
            options.giveAll = true;
        } else if (std::strcmp(arg, "--give") == 0 && hasValue) {
            options.give = argv[++i];  // item[:count],...: these in the inventory
        } else if (std::strcmp(arg, "--drop") == 0 && hasValue) {
            options.drop = argv[++i];  // item[:count],...: laid in rows in front of the player
        } else if (std::strcmp(arg, "--place") == 0 && hasValue) {
            options.place = argv[++i];  // a station placed in front of the player
        } else if (std::strcmp(arg, "--race") == 0 && hasValue) {
            options.race = argv[++i];  // a race id from data/characters.txt
        } else if (std::strcmp(arg, "--class") == 0 && hasValue) {
            options.playerClass = argv[++i];  // a class id (or a villager role)
        } else if (std::strcmp(arg, "--hair") == 0 && hasValue) {
            options.hairStyle = argv[++i];  // a hair style id
        } else if (std::strcmp(arg, "--hair-color") == 0 && hasValue) {
            options.hairColor = argv[++i];  // a hair material: hair_brown, hair_pink...
        } else if (std::strcmp(arg, "--talk") == 0 && hasValue) {
            options.talk = argv[++i];  // a villager role, "stall" (a market vendor) or "any": talk to the nearest one at start
        } else if (std::strcmp(arg, "--trade") == 0 && hasValue) {
            options.trade = argv[++i];  // a trader's post, a shop kind or "any": trade with the nearest one at start
        } else if (std::strcmp(arg, "--coins") == 0 && hasValue) {
            options.coins = std::clamp(std::atoi(argv[++i]), 0, kMaxCoins);  // coins in the wallet at start
        } else if (std::strcmp(arg, "--buy") == 0 && hasValue) {
            options.buy = argv[++i];  // item[:5],...: bought in the trade window at start
        } else if (std::strcmp(arg, "--sell") == 0 && hasValue) {
            options.sell = argv[++i];  // item[:all],...: sold in the trade window at start
        } else if (std::strcmp(arg, "--hover") == 0 && hasValue) {
            options.hover = argv[++i];  // item or stock:<item>: the mouse over its slot in the window
        } else if (std::strcmp(arg, "--spawn-near-creature") == 0 && hasValue) {
            options.spawnNearCreature = argv[++i];  // a creature id from data/creatures.txt: start near its nearest group
        } else if (std::strcmp(arg, "--genome") == 0 && hasValue) {
            // <genome word>,...: those creatures, in the Creatures view (a family's id alone: its typical one)
            options.genomes = argv[++i];
            options.view = View::Creatures;
        } else if (std::strcmp(arg, "--creatures-turn") == 0 && hasValue) {
            options.creaturesTurn = static_cast<float>(std::atof(argv[++i]));  // degrees
        } else if (std::strcmp(arg, "--creatures-pitch") == 0 && hasValue) {
            options.creaturesPitch = static_cast<float>(std::atof(argv[++i]));  // degrees
        } else if (std::strcmp(arg, "--creatures-zoom") == 0 && hasValue) {
            options.creaturesZoom = static_cast<float>(std::atof(argv[++i]));  // meters: a close-up of the first one's head
            options.creaturesZoomBody = std::strstr(argv[i], ":body") != nullptr;  // (or of all of it)
            options.view = View::Creatures;
        } else if (std::strcmp(arg, "--creatures-move") == 0 && hasValue) {
            options.creaturesMove = argv[++i];  // walk|trot|run|<m/s>
            options.view = View::Creatures;
        } else if (std::strcmp(arg, "--creatures-pose") == 0 && hasValue) {
            options.creaturesPose = argv[++i];  // alert|windup|strike|hurt|dead|bend|roar[:<amount>]
            options.view = View::Creatures;
        } else if (std::strcmp(arg, "--creatures-page") == 0 && hasValue) {
            // families | elements[:<family>] | strains[:<family>[:<regions>]] | rare | world... | great[:<family>[:<seed>]] |
            // random... | chaos...: the Creatures view's page
            options.creaturesPage = argv[++i];
            options.view = View::Creatures;
        } else if (std::strcmp(arg, "--crowd") == 0 && hasValue) {
            // family,count: that many more of a creature around the player (stress tests); a
            // genome word instead of a family: all of them that one
            const char* value = argv[++i];
            const char* comma = std::strchr(value, ',');
            if (!comma || std::atoi(comma + 1) <= 0) {
                engine::logError("--crowd expects <family or genome>,<count>, got '%s'", value);
                return false;
            }
            options.crowdSpecies.assign(value, static_cast<std::size_t>(comma - value));
            options.crowdCount = std::atoi(comma + 1);
        } else if (std::strcmp(arg, "--hit-nearest") == 0 && hasValue) {
            options.hitNearest = std::strtof(argv[++i], nullptr);  // damage dealt to the nearest creature a second in
        } else if (std::strcmp(arg, "--hand") == 0 && hasValue) {
            options.hand = argv[++i];  // an item id: put it in the hand slot
        } else if (std::strcmp(arg, "--attack") == 0 && hasValue) {
            options.attack = argv[++i];  // <class>:<step>[:<t>]: show an attack, frozen at t or replayed
        } else if (std::strcmp(arg, "--aim") == 0) {
            options.aim = true;  // aim the bow from the start
        } else if (std::strcmp(arg, "--vitals") == 0 && hasValue) {
            options.vitals = argv[++i];  // health,stamina,mana at start
        } else if (std::strcmp(arg, "--eat") == 0) {
            options.eat = true;  // eat the food in hand half a second in
        } else if (std::strcmp(arg, "--freeze-after") == 0 && hasValue) {
            options.freezeAfter = std::strtof(argv[++i], nullptr);  // seconds of simulation, then the world holds still
        } else if (std::strcmp(arg, "--move") == 0 && hasValue) {
            options.move = argv[++i];
        } else if (std::strcmp(arg, "--autofight") == 0) {
            options.autofight = true;  // attack whatever creature comes close
        } else if (std::strcmp(arg, "--hurt") == 0 && hasValue) {
            options.hurt = static_cast<float>(std::atof(argv[++i]));  // a blow a second in and every 2 s
        } else if (std::strcmp(arg, "--defeat") == 0) {
            options.defeat = true;  // fall defeated half a second in
        } else if (std::strcmp(arg, "--time") == 0 && hasValue) {
            options.startHour = std::strtod(argv[++i], nullptr);  // the hour of day the game starts at (0..24)
            options.startHourSet = true;
        } else if (std::strcmp(arg, "--day-minutes") == 0 && hasValue) {
            options.dayMinutes = std::strtod(argv[++i], nullptr);  // real minutes per game day (default 24)
        } else if (std::strcmp(arg, "--weather") == 0 && hasValue) {
            const char* weather = argv[++i];
            if (std::strcmp(weather, "rain") == 0) {
                options.weather = WeatherMode::Rain;
            } else if (std::strcmp(weather, "clear") == 0) {
                options.weather = WeatherMode::Clear;
            } else if (std::strcmp(weather, "auto") == 0) {
                options.weather = WeatherMode::Auto;
            } else {
                engine::logError("unknown --weather '%s' (rain, clear, auto)", weather);
                return false;
            }
        } else if (std::strcmp(arg, "--skills") == 0 && hasValue) {
            options.skills = argv[++i];  // skill=level,...: start with those levels
        } else if (std::strcmp(arg, "--spawn-near-ore") == 0 && hasValue) {
            options.spawnNearOre = argv[++i];  // an ore tier (1-5), an ore item or a deposit: start next to the nearest one
        } else if (std::strcmp(arg, "--forge") == 0 && hasValue) {
            options.forge = argv[++i];  // an item an anvil recipe makes: its forging window at start
        } else if (std::strcmp(arg, "--forge-script") == 0 && hasValue) {
            options.forgeScript = argv[++i];  // steps played in the forging window
        } else if (std::strcmp(arg, "--forge-step") == 0 && hasValue) {
            options.forgeStep = std::max(0.05f, std::strtof(argv[++i], nullptr));  // seconds between script steps
        } else if (std::strcmp(arg, "--learn") == 0 && hasValue) {
            options.learn = argv[++i];  // technique ids (or all): known at start
        } else if (std::strcmp(arg, "--autoharvest") == 0) {
            options.autoharvest = true;  // walk to the nearest thing the tool in hand can gather and work it
        } else if (std::strcmp(arg, "--seed") == 0 && hasValue) {
            options.seed = static_cast<std::uint32_t>(std::strtoul(argv[++i], nullptr, 10));
            options.seedSet = true;
        } else if (std::strcmp(arg, "--save-dir") == 0 && hasValue) {
            options.saveDir = argv[++i];  // load and save the world's save in this directory
        } else if (std::strcmp(arg, "--new-game") == 0) {
            options.newGame = true;  // don't load the save; the next save replaces it
        } else if (std::strcmp(arg, "--save-on-exit") == 0) {
            options.saveOnExit = true;  // save when the run ends by itself too (--quit-after)
        } else if (std::strcmp(arg, "--autosave") == 0 && hasValue) {
            options.autosaveSeconds = std::max(0.0f, std::strtof(argv[++i], nullptr));  // seconds between autosaves, 0: off
            options.autosaveSet = true;
        } else if (std::strcmp(arg, "--reload-after") == 0 && hasValue) {
            options.reloadAfter = std::strtof(argv[++i], nullptr);  // simulated seconds, then F9 (reload the save) once
        } else if (std::strcmp(arg, "--guide-unlock") == 0 && hasValue) {
            options.guideUnlock = argv[++i];  // Guide entries unlocked at start (all: every one)
        } else if (std::strcmp(arg, "--equip") == 0 && hasValue) {
            options.equip = argv[++i];  // <item>[@<quality>],...|-<slot>: worn from the start (game/equipment)
        } else if (std::strcmp(arg, "--equip-every") == 0 && hasValue) {
            options.equipEvery = std::max(0.0f, std::strtof(argv[++i], nullptr));  // ...one every so many seconds instead
        } else if (std::strcmp(arg, "--keys") == 0 && hasValue) {
            options.keys = argv[++i];  // key presses for videos: <key>|wait:<s>|type:<text>|point:<x>:<y>|click,...
        } else if (std::strcmp(arg, "--keys-step") == 0 && hasValue) {
            options.keysStep = std::max(0.02f, std::strtof(argv[++i], nullptr));  // seconds between --keys steps
        } else if (std::strcmp(arg, "--foreground") == 0) {
            foreground = true;  // a scripted run that still takes the focus and the real mouse
        } else {
            engine::logError("unknown argument: %s", arg);
            return false;
        }
    }
    if (config.screenshotPath && config.quitAfterFrames == 0) {
        config.quitAfterFrames = 60;
    }
    if (options.view != View::World) options.testRun = true;
    // Scripted runs (screenshots, recordings, --quit-after...) open in the background: no
    // focus taken, the real mouse never moved or grabbed.
    const bool scripted = config.quitAfterFrames > 0 || config.screenshotPath || config.recordDir || options.testRun;
    config.background = scripted && !foreground;
    return true;
}

// --- the setup they ask for (RpgApp's start-option functions) ----------------------------------

// The player's look: race, class and hair from the command line (what isn't given stays as
// it is: a new game's human adventurer, or a loaded save's look).
bool RpgApp::playerLookOptions() const {
    return !options_.race.empty() || !options_.playerClass.empty() || !options_.hairStyle.empty() ||
           !options_.hairColor.empty();
}

void RpgApp::applyPlayerLook() {
    const CharacterDb& db = characters_.db();
    std::string race = options_.race.empty() ? playerAppearance_.race : options_.race;
    if (!db.race(race)) {
        engine::logError("--race: no race '%s' in data/characters.txt", race.c_str());
        race = db.races().front().id;
    }
    std::string outfit = options_.playerClass.empty() ? playerAppearance_.outfit : options_.playerClass;
    if (!db.outfit(outfit)) {
        engine::logError("--class: no class '%s' in data/characters.txt", outfit.c_str());
        outfit = db.classes().empty() ? db.outfits().front().id : db.classes().front()->id;
    }
    playerAppearance_ = defaultAppearance(db, race, outfit);
    if (!options_.hairStyle.empty()) {
        if (db.hairStyle(options_.hairStyle)) {
            playerAppearance_.hairStyle = options_.hairStyle;
        } else {
            engine::logError("--hair: no hair style '%s' in data/characters.txt", options_.hairStyle.c_str());
        }
    }
    if (!options_.hairColor.empty()) playerAppearance_.hairColor = options_.hairColor;
}

// Stands the player `distance` in front of something at `at` facing `yaw` (a villager, a
// stall's counter, a door), facing it, with the camera from the side, a little behind the
// player: the first side where walls don't pull it in and it isn't under a roof.
void RpgApp::standBefore(engine::Vec2 at, float yaw, float distance) {
    const engine::Vec2 p = at + engine::Vec2{-std::sin(yaw), -std::cos(yaw)} * distance;
    player_.body().position = {p.x, ground_(p.x, p.y), p.y};
    player_.body().facing = yaw + engine::kPi;  // facing it
    world_.preload(player_.body().position);
    const Vec3 target = player_.body().position + Vec3{0.0f, player_.height() * 0.62f, 0.0f};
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
}

// --talk <role|stall|any>: the nearest such villager, with the player in front of them, talking.
void RpgApp::talkAtStart() {
    const std::string& role = options_.talk;
    const Villager* best = nullptr;
    float bestDistance = 0.0f;
    for (const auto& v : villagers_.all()) {
        if (v->indoors) continue;  // gone in for the night
        // "stall": a vendor at a market stall; "any": anyone.
        if (role == "stall" ? v->resident.stall < 0 : (role != "any" && v->resident.role != role)) continue;
        const float d = engine::length(v->body.position - player_.body().position);
        if (!best || d < bestDistance) {
            best = v.get();
            bestDistance = d;
        }
    }
    if (!best) {
        engine::logError("--talk: no %s villager near the player", role.c_str());
        return;
    }
    // Vendors: across the counter.
    standBefore({best->body.position.x, best->body.position.z}, best->body.facing, best->resident.stall >= 0 ? 1.9f : 1.5f);
    // --camera turns the view from right behind the player (0: over the head, at the villager).
    if (options_.cameraSet) follow_.yaw = player_.body().facing + options_.camera.yaw;
    const ShopDef* shop = trading_.shopOf(*best, villagers_, seed_);
    villagers_.talk(best->resident.id, dialogue_, characters_.db(), shop ? std::string_view(shop->goods) : std::string_view());
    engine::logInfo("--talk: %s (%s): \"%s\"", best->resident.name.c_str(), best->resident.role.c_str(),
                    best->line.c_str());
}

// --trade <post|shop|any>: the nearest trader of that post or shop kind (searching the
// settlements out to 4 km when none is about), the player in front of them and their
// trade window open; one gone in for the night: in front of their stall or door, E pressed.
void RpgApp::tradeAtStart(engine::AppContext& ctx) {
    const std::string& want = options_.trade;
    const auto fits = [&](const Trader& t) {
        return want == "any" || t.shop->id == want || (knownPost(want) && postMatches(want, t.post));
    };
    if (want != "any" && !knownPost(want) && !trading_.shops().find(want)) {
        engine::logError("--trade: '%s' is neither a post (stall shop hall tavern village farm hut) nor a shop in "
                         "data/shops.txt", want.c_str());
        return;
    }
    const auto nearest = [&](bool indoors) {
        const Villager* best = nullptr;
        float bestDistance = 0.0f;
        for (const auto& v : villagers_.all()) {
            if (v->indoors != indoors) continue;
            const Trader* t = trading_.traderOf(*v, villagers_, seed_);
            if (!t || !fits(*t)) continue;
            const float d = engine::length(v->body.position - player_.body().position);
            if (!best || d < bestDistance) best = v.get(), bestDistance = d;
        }
        return best;
    };
    if (!nearest(false) && !nearest(true)) {  // none about: the nearest settlement that has one
        std::vector<SettlementPtr> near = settlementsNear(seed_, player_.body().position.x, player_.body().position.z, 4000.0f);
        const engine::Vec2 from{player_.body().position.x, player_.body().position.z};
        std::sort(near.begin(), near.end(), [&](const SettlementPtr& a, const SettlementPtr& b) {
            return engine::length(a->center - from) < engine::length(b->center - from);
        });
        for (const SettlementPtr& s : near) {
            const std::vector<Resident> residents = residentsOf(seed_, *s, characters_.db());
            std::vector<const Resident*> pointers;
            for (const Resident& r : residents) pointers.push_back(&r);
            const std::vector<Trader> traders = tradersOf(seed_, *s, pointers, trading_.shops());
            if (std::none_of(traders.begin(), traders.end(), fits)) continue;
            player_.body().position = {s->approach.x, ground_(s->approach.x, s->approach.y), s->approach.y};
            world_.preload(player_.body().position);
            villagers_.spawn(seed_, s, characters_.db(), ground_);
            break;
        }
    }
    if (const Villager* v = nearest(false)) {
        standBefore({v->body.position.x, v->body.position.z}, v->body.facing, v->resident.stall >= 0 ? 1.9f : 1.5f);
        openTrade(ctx, v->resident.id);
        engine::logInfo("--trade: %s (%s at %s): \"%s\"", v->resident.name.c_str(),
                        trading_.shopOf(*v, villagers_, seed_)->id.c_str(), v->settlement->name.c_str(),
                        trading_.line().c_str());
    } else if (const Villager* closed = nearest(true)) {  // gone in for the night: their stall or door
        const Settlement& s = *closed->settlement;
        const int stall = closed->resident.stall;
        if (stall >= 0 && stall < static_cast<int>(s.stalls.size())) {
            const MarketStall& m = s.stalls[static_cast<std::size_t>(stall)];
            standBefore(m.vendor, m.yaw, 2.2f);
        } else {
            standBefore(closed->door, closed->doorYaw, 1.3f);
        }
        interactions_.update(player_.body().position, player_.body().facing);
        openTrade(ctx, closed->resident.id);  // says they're closed
        engine::logInfo("--trade: %s is closed for the night", closed->resident.name.c_str());
    } else {
        engine::logError("--trade: no %s trader within 4 km", want.c_str());
    }
}

// --sell, then --buy <item>[:all|:5],...: clicks in the trade window, as the player would
// make them (toasts, the trader's reaction). --hover <item|stock:item>: the mouse on its slot.
void RpgApp::applyTradeOptions(engine::AppContext& ctx) {
    if (options_.buy.empty() && options_.sell.empty() && options_.hover.empty()) return;
    const bool trading = screen_.mode() == InventoryScreen::Mode::Trade && trading_.desk();
    if (!trading && (!options_.buy.empty() || !options_.sell.empty() || !screen_.isOpen())) {
        engine::logError("--buy and --sell need a trade window open (--trade); --hover any window (--ui inventory)");
        return;
    }
    const auto each = [](const std::string& list, const auto& fn) {
        for (std::size_t start = 0; start < list.size();) {
            std::size_t end = list.find(',', start);
            if (end == std::string::npos) end = list.size();
            const std::string entry = list.substr(start, end - start);
            start = end + 1;
            const std::size_t colon = entry.find(':');
            fn(entry.substr(0, colon), colon != std::string::npos);  // ":5" / ":all": a shift-click
        }
    };
    // item[@quality]: the first slot holding it.
    const auto slotOf = [&](const ItemStack& want) {
        for (int i = 0; i < inventory_.slots.size(); ++i) {
            if (matchesSpec(inventory_.slots[i], want)) return i;
        }
        return -1;
    };
    each(options_.sell, [&](const std::string& spec, bool many) {
        const ItemStack want = itemWithQuality(spec);
        const int slot = slotOf(want);
        if (slot < 0) {
            engine::logError("--sell: no %s in the inventory", spec.c_str());
            return;
        }
        TradeWorld w = tradeWorld();
        trading_.trade({TradeRequest::Kind::Sell, want.item, slot, many, want.quality}, w);
        engine::logInfo("--sell %s: %d coins; %s says \"%s\"", spec.c_str(), trading_.coins(),
                        trading_.traderName().c_str(), trading_.line().c_str());
    });
    each(options_.buy, [&](const std::string& spec, bool many) {
        const ItemStack want = itemWithQuality(spec);
        TradeWorld w = tradeWorld();
        // Without a shape: the first piece of that item and quality in stock.
        TradeRequest request{TradeRequest::Kind::Buy, want.item, -1, many, want.quality, want.shape};
        if (want.shape.empty() && trading_.desk()) {
            for (const ItemStack& s : trading_.desk()->stock()) {
                if (matchesSpec(s, want)) {
                    request.shape = s.shape;
                    break;
                }
            }
        }
        trading_.trade(request, w);
        engine::logInfo("--buy %s: %d coins left; %s says \"%s\"", spec.c_str(), trading_.coins(),
                        trading_.traderName().c_str(), trading_.line().c_str());
    });
    if (options_.hover.empty()) return;
    const bool stock = options_.hover.starts_with("stock:");
    const ItemStack want = itemWithQuality(stock ? options_.hover.substr(6) : options_.hover);
    const InventoryScreen::Context context = screenContext(ctx);
    const InventoryScreen::Layout layout = screen_.currentLayout(context);
    const std::vector<ItemStack> wares = trading ? trading_.desk()->stock() : std::vector<ItemStack>{};
    for (const InventoryScreen::SlotView& view : layout.slots) {
        bool match = false;
        if (stock && view.group == InventoryScreen::Group::Stock) {
            match = view.index < static_cast<int>(wares.size()) && matchesSpec(wares[static_cast<std::size_t>(view.index)], want);
        } else if (!stock && view.group == InventoryScreen::Group::Equipment) {  // something worn
            const ItemStack& worn = equipment_.slots[view.index];
            match = matchesSpec(worn, want);
        } else if (!stock && view.group != InventoryScreen::Group::Stock) {
            const int slot = view.group == InventoryScreen::Group::Hotbar ? view.index
                                                                          : PlayerInventory::kBackpackBegin + view.index;
            match = matchesSpec(inventory_.slots[slot], want);
        }
        if (!match) continue;
        const float density = ctx.window.pixelDensity();
        const float x = (view.rect.x + 0.5f * view.rect.w) / density, y = (view.rect.y + 0.5f * view.rect.h) / density;
        ctx.window.warpMouse(x, y);
        ctx.input.setMousePosition(x, y);
        return;
    }
    engine::logError("--hover: no %s slot holds %s", stock ? "stock" : "inventory", options_.hover.c_str());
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
            chest.once = true;  // no chunk places it again: saves keep it
            chests_.place(chest);
            return;
        }
    }
}

void RpgApp::applyStartOptions(engine::AppContext& ctx) {
    const std::string& spawnNear = options_.spawnNear;
    if (!spawnNear.empty()) {  // stand 1.3 m from the nearest prop giving that item, facing it
        pickables_.clear();
        world_.pickablesNear(player_.body().position, 120.0f, pickables_);
        const Pickable* best = nullptr;
        for (const Pickable& p : pickables_) {
            if (p.item == spawnNear &&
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
                if (!loot || loot->always.empty() || loot->always.front().item != spawnNear) continue;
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
            engine::logError("--spawn-near: no '%s' prop near the spawn", spawnNear.c_str());
        }
    }
    // The starter chest comes with a new game. It would stand in the way next to creatures,
    // ore and smithies, or under --drop's rows.
    if (newGame_ && options_.spawnNearCreature.empty() && options_.spawnNearOre.empty() && !options_.spawnAtSmithy &&
        options_.drop.empty()) {
        placeStarterChest();
    }
    if (options_.coins >= 0) trading_.addCoins(options_.coins - trading_.coins());  // --give's coins add to it
    if (options_.giveAll) {  // a stack of every item, for trying them out
        for (const ItemDef& item : items_.db().items()) giveItems(item.id, std::min(item.maxStack, 12));
    }
    // --give and --drop item[@quality][:count],...: into the inventory, or in rows of eight
    // on the ground in front of the player.
    const auto stacks = [&](const std::string& list, const char* option) {
        std::vector<ItemStack> out;
        for (std::size_t start = 0; start < list.size();) {
            std::size_t end = list.find(',', start);
            if (end == std::string::npos) end = list.size();
            const std::string entry = list.substr(start, end - start);
            start = end + 1;
            const std::size_t colon = entry.find(':');
            ItemStack stack = itemWithQuality(entry.substr(0, colon));
            stack.count = colon == std::string::npos ? 1 : std::max(1, std::atoi(entry.c_str() + colon + 1));
            if (items_.db().find(stack.item)) {
                out.push_back(std::move(stack));
            } else {
                engine::logError("%s: no item '%s' in data/items.txt", option, stack.item.c_str());
            }
        }
        return out;
    };
    for (const ItemStack& stack : stacks(options_.give, "--give")) giveStack(stack);
    const std::vector<ItemStack> drops = stacks(options_.drop, "--drop");
    const Vec3 ahead = forwardOf(player_.body().facing);
    const Vec3 across{-ahead.z, 0.0f, ahead.x};
    for (std::size_t i = 0; i < drops.size(); ++i) {
        const float row = static_cast<float>(i / 8), col = static_cast<float>(i % 8);
        const Vec3 p = player_.body().position + ahead * (2.5f + 1.0f * row) + across * ((col - 3.5f) * 0.75f);
        spawnGroundItem(drops[i], {p.x, ground_(p.x, p.z) + 0.3f, p.z}, {});
    }
    if (options_.dropAll) {  // one of each item (a few of some) in an arc in front of the player
        const auto all = items_.db().items();
        for (std::size_t i = 0; i < all.size(); ++i) {
            const float t = all.size() > 1 ? static_cast<float>(i) / static_cast<float>(all.size() - 1) : 0.5f;
            const float angle = player_.body().facing + (t - 0.5f) * 2.4f;
            const float distance = 1.6f + 0.75f * static_cast<float>(i % 3);
            const Vec3 p = player_.body().position + Vec3{-std::sin(angle), 0.0f, -std::cos(angle)} * distance;
            const int count = all[i].maxStack > 1 ? 1 + static_cast<int>(i % 3) * 2 : 1;
            spawnGroundItem(all[i].id, count, {p.x, ground_(p.x, p.z) + 0.3f, p.z}, {});
        }
    }
    if (options_.dropAll || !drops.empty()) groundItems_.settleAll(static_cast<float>(ctx.tickSeconds), surface_, colliders_);
    // --place <station>,...: set them down in front of the player, the first straight ahead,
    // the next ones fanned out to the sides.
    int placed = 0;
    for (std::size_t start = 0; start < options_.place.size();) {
        std::size_t end = options_.place.find(',', start);
        if (end == std::string::npos) end = options_.place.size();
        const std::string name = options_.place.substr(start, end - start);
        start = end + 1;
        const std::optional<Station> station = parseStation(name);
        if (!station || *station == Station::Hand) {
            engine::logError("--place: '%s' isn't a station (workbench, campfire, furnace, anvil)", name.c_str());
            continue;
        }
        static constexpr float kFan[] = {0.0f, 0.85f, -0.85f, 1.6f, -1.6f};
        const float side = kFan[placed % 5];
        ++placed;
        Vec3 from = player_.body().position;
        if (side != 0.0f) from += forwardOf(player_.body().facing + side) * 0.9f;  // the side ones a little farther
        WorkshopWorld w = workshopWorld();
        const Placement p = placeStation(*station, from, player_.body().facing + side, 0.0f, surface_, colliders_);
        if (!p.ok() || workshop_.place(p, w) == 0) {
            engine::logError("--place: no room for a %s in front of the player (%s)", name.c_str(),
                             std::string(placeBlockText(p.block)).c_str());
        }
    }
    if (options_.window == StartWindow::Released) {
        cursorWanted_ = false;
    } else if (options_.window == StartWindow::Inventory) {
        openInventory(ctx);
    } else if (options_.window == StartWindow::Skills) {
        openSkills(ctx);
    } else if (options_.window == StartWindow::Guide) {
        openGuide(options_.guideEntry);
    } else if (options_.window == StartWindow::Character) {
        openCharacterEditor();
    } else if (options_.window == StartWindow::Chest) {
        const std::uint64_t id = chestId("starter", 0, 0, 0);
        openChest(ctx, id);
        if (Chest* chest = chests_.find(id)) {
            chest->lid = chest->prevLid = 1.0f;  // already open
            if (options_.chestTake) {  // chest:take: its first stack shift-clicked out, then closed
                for (ItemStack& stack : chest->contents.slots()) {
                    if (stack.empty()) continue;
                    engine::logInfo("--ui chest:take: %d %s", stack.count, stack.item.c_str());
                    quickMove(stack, inventory_.slots, items_.db());
                    break;
                }
                closeWindow();
            }
        }
    }
    interactions_.update(player_.body().position, player_.body().facing);
}

// --ui crafting[:<station>[:<recipe>]]: the crafting window of the nearest such station
// within reach (placing one in front of the player if there's none), or the inventory's
// hand crafting; the recipe selected.
void RpgApp::applyCraftingOptions(engine::AppContext& ctx) {
    if (options_.window != StartWindow::Crafting) return;
    const std::string& name = options_.craftingStation;
    const std::optional<Station> station = name.empty() ? std::optional<Station>(Station::Hand) : parseStation(name);
    if (!station) {
        engine::logError("--ui crafting: '%s' isn't a station (hand, workbench, campfire, furnace, anvil)", name.c_str());
        return;
    }
    if (*station == Station::Hand) {
        openInventory(ctx);
    } else {
        std::vector<PropInstance> near;
        world_.propsNear(player_.body().position, Workshop::kUseRange, stationProp(*station), near);
        std::uint64_t id = 0;
        float best = 1e9f;
        for (const PropInstance& p : near) {
            const float d = engine::length(p.position - player_.body().position);
            if (d < best) best = d, id = p.id;
        }
        if (!id) {
            WorkshopWorld w = workshopWorld();
            id = workshop_.place(placeStation(*station, player_.body().position, player_.body().facing, 0.0f, surface_,
                                              colliders_),
                                 w);
        }
        if (!id) {
            engine::logError("--ui crafting: no %s near the player and no room to place one", name.c_str());
            return;
        }
        openCrafting(ctx, *station, id);
    }
    if (!options_.craftingRecipe.empty()) {
        InventoryScreen::Context context = screenContext(ctx);
        const InventoryScreen::Layout layout =
            InventoryScreen::layout(screen_.mode(), context.canvas, 0, std::string(stationName(*station)));
        const CraftingPanel::Context c{workshop_.recipes(), items_, skills_.db(), playerSkills_, inventory_.slots,
                                       context.canvas, context.mouse, false};
        screen_.crafting().select(options_.craftingRecipe, c, layout.crafting);
        if (screen_.crafting().selected() != options_.craftingRecipe) {
            engine::logError("--ui crafting: no recipe '%s' at the %s", options_.craftingRecipe.c_str(),
                             std::string(stationId(*station)).c_str());
        }
    }
}

// --learn <id>,...|all: techniques and tricks known. --forge <item>: the forging window for
// the anvil recipe that makes it, at the nearest anvil (one placed in front when none is in
// reach), with its inputs given and Smithing at least the recipe's level.
void RpgApp::applyForgeOptions(engine::AppContext& ctx) {
    if (options_.learn == "all") {
        for (const TechniqueDef& t : forging_.db().techniques()) {
            if (t.rank > 0) forging_.learn(t.id);
        }
    } else {
        for (std::size_t start = 0; start < options_.learn.size();) {
            std::size_t end = options_.learn.find(',', start);
            if (end == std::string::npos) end = options_.learn.size();
            const std::string id = options_.learn.substr(start, end - start);
            start = end + 1;
            if (!forging_.db().technique(id)) engine::logError("--learn: no technique '%s' in data/forging.txt", id.c_str());
            forging_.learn(id);
        }
    }
    if (options_.forge.empty()) return;
    const RecipeDef* recipe = nullptr;
    for (const RecipeDef& r : workshop_.recipes().recipes()) {
        if (r.station == Station::Anvil && r.output.item == options_.forge) recipe = &r;
    }
    if (!recipe || !forging_.forgeable(*recipe, items_.db())) {
        engine::logError("--forge: no anvil recipe in data/recipes.txt makes '%s' as a forgeable weapon or tool",
                         options_.forge.c_str());
        return;
    }
    if (!recipe->skill.empty() && playerSkills_.level(skills_.db(), recipe->skill) < recipe->level) {
        playerSkills_.setLevel(skills_.db(), recipe->skill, recipe->level);
    }
    for (const ItemStack& in : recipe->inputs) {  // quietly: no toasts
        const int missing = in.count - inventory_.count(in.item);
        if (missing > 0) inventory_.add(items_.db(), in.item, missing);
    }
    std::vector<PropInstance> near;
    world_.propsNear(player_.body().position, Workshop::kUseRange, PropKind::Anvil, near);
    std::uint64_t anvil = 0;
    float best = 1e9f;
    for (const PropInstance& p : near) {
        const float d = engine::length(p.position - player_.body().position);
        if (d < best) best = d, anvil = p.id;
    }
    if (!anvil) {
        WorkshopWorld w = workshopWorld();
        anvil = workshop_.place(
            placeStation(Station::Anvil, player_.body().position, player_.body().facing, 0.0f, surface_, colliders_), w);
    }
    if (!anvil) {
        engine::logError("--forge: no anvil near the player and no room to place one");
        return;
    }
    if (!startForge(ctx, *recipe, anvil)) engine::logError("--forge: couldn't start forging %s", options_.forge.c_str());
}

// --forge-script: the next step every --forge-step seconds (none while it reheats).
void RpgApp::tickForgeScript(float dt) {
    const ForgeSession* s = forging_.session();
    if (options_.forgeScript.empty() || !s || s->reheating()) return;
    timers_.forgeWait -= dt;
    if (timers_.forgeWait > 0.0f) return;
    std::vector<std::string> steps;
    for (std::size_t start = 0; start < options_.forgeScript.size();) {
        std::size_t end = options_.forgeScript.find(',', start);
        if (end == std::string::npos) end = options_.forgeScript.size();
        steps.push_back(options_.forgeScript.substr(start, end - start));
        start = end + 1;
    }
    if (timers_.forgeStep >= steps.size()) return;
    const std::string step = steps[timers_.forgeStep++];
    timers_.forgeWait = options_.forgeStep;
    std::vector<std::string> parts;
    for (std::size_t start = 0; start <= step.size();) {
        std::size_t end = step.find(':', start);
        if (end == std::string::npos) end = step.size();
        parts.push_back(step.substr(start, end - start));
        start = end + 1;
    }
    ForgeWorld w = forgeWorld();
    const auto number = [&](std::size_t i, float fallback) {
        return i < parts.size() && !parts[i].empty() ? std::strtof(parts[i].c_str(), nullptr) : fallback;
    };
    const auto request = [&](ForgeRequest::Kind kind, std::string technique = {}, float x = 0.0f, float power = -1.0f) {
        forging_.handle({kind, std::move(technique), x, power}, w);
    };
    const std::string& what = parts[0];
    if (what == "wait") {
        timers_.forgeWait = number(1, 1.0f);
    } else if (what == "reheat") {
        request(ForgeRequest::Kind::Reheat);
    } else if (what == "done") {
        closeWindow();
    } else if (what == "hand") {  // after the quench: the piece just made into the hand slot
        if (const std::optional<ForgeOutcome>& made = forging_.outcome()) {
            for (int i = 0; i < inventory_.slots.size(); ++i) {
                if (!inventory_.slots[i].sameKind(made->made)) continue;
                if (i < PlayerInventory::kHotbarSlots) {
                    inventory_.selected = i;
                } else {
                    std::swap(inventory_.slots[i], inventory_.selectedStack());
                }
                break;
            }
        }
    } else if (what == "aim") {  // aim:<technique>:<x>: aimed, the needle left swinging
        request(ForgeRequest::Kind::Select, parts.size() > 1 ? parts[1] : std::string());
        request(ForgeRequest::Kind::Aim, {}, number(2, s->piece().shape.middle()));
    } else if (const TechniqueDef* t = forging_.db().technique(what)) {
        if (t->kind == TechniqueKind::Quench) {
            request(ForgeRequest::Kind::Quench);
        } else if (t->kind == TechniqueKind::Action) {
            request(ForgeRequest::Kind::Act, what);
        } else if (t->kind == TechniqueKind::Strike) {
            request(ForgeRequest::Kind::Select, what);
            request(ForgeRequest::Kind::Aim, {}, number(1, s->piece().shape.middle()));
            request(ForgeRequest::Kind::Strike, {}, 0.0f, std::clamp(number(2, t->ideal), 0.0f, 1.0f));
        }
    } else {
        engine::logError("--forge-script: unknown step '%s'", step.c_str());
    }
}

// --spawn-at: the nearest settlement of a kind, standing where its main road comes in
// (villages, towns) or in front of the door (huts), looking at its heart.
void RpgApp::spawnAtSettlement() {
    const SettlementKind kind = *options_.spawnAt;
    const SettlementPtr s = nearestSettlement(seed_, player_.body().position.x, player_.body().position.z, kind, 6000.0f);
    if (!s) {
        engine::logError("--spawn-at: no %s within 6 km", std::string(settlementKindName(kind)).c_str());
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
    if (options_.spawnAtSmithy) spawnAtSmithy();
}

// --spawn-at smithy: in front of the town's furnace and anvil, facing them, the camera a
// little to the side.
void RpgApp::spawnAtSmithy() {
    const SettlementPtr s = nearestSettlement(seed_, player_.body().position.x, player_.body().position.z,
                                              SettlementKind::Town, 6000.0f);
    if (!s || s->stations.empty()) {
        engine::logError("--spawn-at smithy: the town has no smithy");
        return;
    }
    engine::Vec2 middle;
    for (const SettlementProp& st : s->stations) middle += st.position;
    middle = middle / static_cast<float>(s->stations.size());
    const float yaw = s->stations.front().yaw;
    const engine::Vec2 front{-std::sin(yaw), -std::cos(yaw)};
    const engine::Vec2 p = middle + front * 2.4f;
    player_.body().position = {p.x, ground_(p.x, p.y), p.y};
    player_.body().facing = yaw + engine::kPi;  // facing the stations
    follow_.yaw = options_.camera.yaw + player_.body().facing + 0.5f;  // a little from the side (--camera turns it)
    world_.preload(player_.body().position);
    engine::logInfo("--spawn-at smithy: %s at %.0f, %.0f", s->name.c_str(), static_cast<double>(middle.x),
                    static_cast<double>(middle.y));
}

// --hand, --attack, --aim, --vitals: combat states for screenshots.
void RpgApp::applyCombatOptions() {
    if (!options_.hand.empty()) {
        if (options_.hand == "none") {
            inventory_.slots[inventory_.selected] = {};  // empty hands (screenshots of the body)
        } else if (const ItemStack want = itemWithQuality(options_.hand); items_.db().find(want.item)) {
            inventory_.slots[inventory_.selected] = want;  // item[@quality][#shape]
        } else {
            engine::logError("--hand: no item '%s' in data/items.txt", options_.hand.c_str());
        }
    }
    const std::string& attack = options_.attack;
    if (!attack.empty()) {
        // <class>:<step>[:<t>], the step a chain place (L, LH, LLH...), an attack's name or
        // its number in the moveset (1 = the first)
        const std::size_t c1 = attack.find(':');
        const std::string cls = attack.substr(0, c1);
        std::string which = "1";
        float t = -1.0f;
        if (c1 != std::string::npos) {
            const std::string rest = attack.substr(c1 + 1);
            const std::size_t c2 = rest.find(':');
            which = rest.substr(0, c2);
            if (c2 != std::string::npos) t = std::strtof(rest.substr(c2 + 1).c_str(), nullptr);
        }
        const bool dodge = cls == "dodge";
        const ItemDef* held = handItem();
        if (held && weaponClassName(held->weapon) == cls) {
            // --hand already holds one of that class (a forged piece: --hand iron_sword@1#...): keep it
        } else if (!dodge && cls != "unarmed") {  // hold the first item of that class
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
        int index = -1;
        const bool chain = !which.empty() && which.size() <= kMaxChain &&
                           which.find_first_not_of("LH") == std::string::npos;
        if (set) {
            if (chain) {
                index = set->step(which);
            } else if (which.find_first_not_of("0123456789") == std::string::npos && !which.empty()) {
                index = std::atoi(which.c_str()) - 1;
            } else {
                index = set->find(which);
            }
        }
        if (set && chain && t < 0.0f && index < 0 && set->step(which.substr(0, 1)) >= 0) {
            // Inputs that aren't one chain (HHL for a sword): replayed as given, so the third
            // input starts a new chain.
            combat_.showChain(which);
            engine::logInfo("--attack: %s inputs %s (replayed; not one chain)", cls.c_str(), which.c_str());
        } else if (!set || index < 0 || index >= static_cast<int>(set->attacks.size())) {
            engine::logError("--attack: no attack '%s' for '%s' in data/weapons.txt", which.c_str(), cls.c_str());
        } else {
            const AttackDef& a = set->attacks[static_cast<std::size_t>(index)];
            if (chain && t < 0.0f) {
                combat_.showChain(which);  // the whole chain up to it, over and over
            } else {
                combat_.showAttack(index, dodge, t);
            }
            engine::logInfo("--attack: %s %s%s%s%s", cls.c_str(), a.name.c_str(),
                            a.finisher.empty() ? "" : (" \"" + a.finisher + "\"").c_str(),
                            chain ? (" " + which).c_str() : "", t >= 0.0f ? " (frozen)" : " (replayed)");
        }
    }
    if (options_.aim) combat_.forceAim(true);
    if (!options_.vitals.empty()) {
        float h = 100.0f, st = 100.0f, m = 100.0f;
        std::sscanf(options_.vitals.c_str(), "%f,%f,%f", &h, &st, &m);
        PlayerVitals& v = player_.vitals();
        v.health = engine::clamp(h, 1.0f, v.maxHealth);
        v.stamina = engine::clamp(st, 0.0f, v.maxStamina);
        v.mana = engine::clamp(m, 0.0f, v.maxMana);
        v.staminaWait = v.manaWait = 1e6f;  // hold them there
        hud_.setHealth(v.maxHealth, v.maxHealth);
        hud_.setHealth(v.health, v.maxHealth);
    }
}

// --skills id=level,...: start with those levels (a fraction: that far into the level).
void RpgApp::applySkillOptions() {
    const std::string& skills = options_.skills;
    std::size_t start = 0;
    while (start < skills.size()) {
        std::size_t end = skills.find(',', start);
        if (end == std::string::npos) end = skills.size();
        const std::string item = skills.substr(start, end - start);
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

// --autoharvest: walk to the nearest thing the tool in hand can gather, swing at it until
// it's gathered, then stand and watch.
bool RpgApp::autoharvest(PlayerIntent& intent, CombatInput& in) {
    if (timers_.autoharvestStart < 0) timers_.autoharvestStart = static_cast<int>(world_.harvestedProps().size());
    if (static_cast<int>(world_.harvestedProps().size()) > timers_.autoharvestStart) return false;
    const ToolStats tool = handTool();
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
    in.buttons.primaryPressed = timers_.autoharvestTicks++ % 10 == 0;
    return true;
}

// --autofight: walk up to the nearest creature...
void RpgApp::autofightWalk(PlayerIntent& intent) {
    std::vector<CreatureTarget> around;
    creatures_.near(player_.body().position + Vec3{0.0f, 0.5f, 0.0f}, 25.0f, around);
    if (around.empty() || around.front().distance <= 2.2f) return;
    const Vec3 to = around.front().position - player_.body().position;
    const float d = std::hypot(to.x, to.z);
    const Vec3 f = forwardOf(follow_.yaw);
    const Vec3 r{std::cos(follow_.yaw), 0.0f, -std::sin(follow_.yaw)};
    intent.forward = (to.x * f.x + to.z * f.z) / d;
    intent.right = (to.x * r.x + to.z * r.z) / d;
}

// ...and click at whatever comes close.
void RpgApp::autofightClick(CombatInput& in) {
    const Moveset* set = combat_.moveset();
    const int first = set ? set->first(AttackInput::Primary) : -1;
    const bool ranged = first >= 0 && set->attacks[static_cast<std::size_t>(first)].projectile >= 0 &&
                        !set->hasChains();
    std::vector<CreatureTarget> close;
    creatures_.near(player_.body().position + Vec3{0.0f, 0.5f, 0.0f}, ranged ? 18.0f : 2.6f, close);
    if (close.empty()) return;
    const Vec3 to = close.front().position - player_.body().position;
    if (std::hypot(to.x, to.z) > 1e-3f) in.move = engine::normalize(engine::Vec2{to.x, to.z});
    if (timers_.autofightTicks++ % 8 != 0) return;
    // Clicks through the weapon's combos in turn (LLL, then LLH...), when an input counts.
    const std::vector<std::string> combos = set ? set->combos() : std::vector<std::string>{};
    const ActionPhase phase = combat_.runner().phase();
    if (combos.empty()) {
        in.buttons.primaryPressed = true;
        return;
    }
    if (phase == ActionPhase::Windup || phase == ActionPhase::Charge || combat_.runner().queued() >= 0) return;
    const std::string& combo = combos[(timers_.autofightInputs / kMaxChain) % combos.size()];
    const char input = combo[timers_.autofightInputs % kMaxChain];
    ++timers_.autofightInputs;
    (input == kHeavy ? in.buttons.secondaryPressed : in.buttons.primaryPressed) = true;
}

// --move: walks, runs, sprints, zigzags, stops dead or jumps along by itself, toward a
// fixed world direction whatever the camera does (so a side camera sees the stride).
void RpgApp::moveDriver(PlayerIntent& intent) {
    const std::string& option = options_.move;
    const std::size_t colon = option.find(':');
    const std::string kind = option.substr(0, colon);
    if (timers_.moveTicks == 0) {
        timers_.moveYaw = colon != std::string::npos ? std::strtof(option.c_str() + colon + 1, nullptr)
                                                     : player_.body().facing;
    }
    const float t = static_cast<float>(timers_.moveTicks++) / 60.0f;
    float yaw = timers_.moveYaw;
    float amount = 1.0f;
    if (kind == "zigzag") yaw += std::fmod(t, 1.6f) < 0.8f ? 0.8f : -0.8f;  // banking both ways
    if (kind == "stop" && t >= 1.0f) amount = 0.0f;                      // runs, then stops dead
    if (kind == "jump") intent.jump = timers_.moveTicks % 90 == 30;      // a jump every 1.5 s
    intent.sprint = kind == "sprint";
    intent.walk = kind == "walk";  // the player's walk (W); run: Shift's pace
    const Vec3 dir = forwardOf(yaw) * amount;
    const Vec3 forward = forwardOf(follow_.yaw);
    const Vec3 right{std::cos(follow_.yaw), 0.0f, -std::sin(follow_.yaw)};
    intent.forward = engine::dot(dir, forward);
    intent.right = engine::dot(dir, right);
}

// --move stroll: the drive slowed to a villager's stroll (1.5 m/s, a full walking stride).
void RpgApp::moveDrive() {
    if (options_.move.rfind("stroll", 0) != 0) return;
    PlayerDrive drive = player_.drive();
    drive.speedScale *= 0.3f;
    drive.noSprint = true;
    player_.setDrive(drive);
}

// --defeat and --eat: a moment in, once. --hurt: a blow from the front every 2 s.
void RpgApp::tickStartDrivers() {
    if (options_.hurt > 0.0f && player_.alive() && --timers_.hurtTicks <= 0) {
        timers_.hurtTicks = 120;
        hurtPlayer(options_.hurt, -forwardOf(player_.body().facing), 0.0f);
    }
    if (options_.defeat && timers_.defeatTicks > 0 && --timers_.defeatTicks == 0) {
        hurtPlayer(player_.vitals().health + 1.0f, forwardOf(player_.body().facing), 4.0f);
    }
    if (options_.eat && timers_.eatTicks > 0 && --timers_.eatTicks == 0) {
        const Moveset* eat = weapons_.db().moveset("eat");
        const AttackDef* bite = eat && !eat->attacks.empty() ? &eat->attacks.front() : nullptr;
        const ItemDef* food = handItem();
        if (!food || !eating_.start(*food, inventory_.selected, bite)) {
            engine::logError("--eat: nothing edible in hand (--hand <food>)");
        }
    }
}

// --hit-nearest hits the nearest creature, once, a second in.
void RpgApp::tickHitNearest() {
    if (options_.hitNearest <= 0.0f || --timers_.hitNearestTicks > 0) return;
    std::vector<CreatureTarget> targets;
    creatures_.near(player_.body().position + Vec3{0.0f, 0.5f, 0.0f}, 60.0f, targets);
    if (targets.empty()) {
        engine::logError("--hit-nearest: no creature within 60 m");
    } else {
        CreatureHit hit;
        hit.damage = options_.hitNearest;
        hit.knockback = 5.0f;
        hit.source = player_.body().position;
        const HitResult r = creatures_.hit(targets.front().id, hit, &creatureEvents_);
        engine::logInfo("--hit-nearest: %s at %.1f m, %s",
                        creatureData_.db().species()[static_cast<std::size_t>(targets.front().species)].name.c_str(),
                        static_cast<double>(targets.front().distance), r.killed ? "killed" : "hurt");
    }
    options_.hitNearest = 0.0f;
}

// --spawn-near-creature: a few steps from the nearest group of a species, facing it, just
// outside the distance it notices someone standing still.
void RpgApp::spawnNearCreature() {
    const CreatureDb& db = creatureData_.db();
    const engine::Vec2 from{player_.body().position.x, player_.body().position.z};
    // world[:<n>]: the nearest group of one of this world's own animals (the n-th of its
    // roster, as the Creatures view's world page shows them; without: any).
    const bool ofWorld = options_.spawnNearCreature.rfind("world", 0) == 0;
    int species = ofWorld ? -1 : db.indexOf(options_.spawnNearCreature);
    int animal = kFamilyItself;
    if (ofWorld) {
        const std::size_t colon = options_.spawnNearCreature.find(':');
        animal = colon == std::string::npos ? kAnyWorldAnimal : std::atoi(options_.spawnNearCreature.c_str() + colon + 1);
    } else if (species < 0) {
        engine::logError("--spawn-near-creature: no creature '%s' in data/creatures.txt", options_.spawnNearCreature.c_str());
        return;
    }
    const std::optional<SpawnGroup> group = nearestSpawnGroup(seed_, from, db, species, 8000.0f, animal);
    if (!group) {
        engine::logError("--spawn-near-creature: no %s within 8 km", options_.spawnNearCreature.c_str());
        return;
    }
    species = group->species;
    if (group->animal >= 0) {
        const WorldAnimal& a = worldAnimals(seed_, db).animals[static_cast<std::size_t>(group->animal)];
        engine::logInfo("--spawn-near-creature: %s (animal %d of this world, a %s), %.0f m from the world's spawn", a.name.c_str(), a.index,
                        db.species()[static_cast<std::size_t>(a.family)].id.c_str(),
                        static_cast<double>(engine::length(group->home - worldAnimals(seed_, db).spawn)));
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
    const std::string& want = options_.spawnNearOre;
    int tier = 0;
    if (want.find_first_not_of("0123456789") == std::string::npos) {
        tier = std::atoi(want.c_str());
    } else {  // a resource (copper_deposit) or the ore its loot gives (copper_ore)
        for (const ResourceDef& r : resources_.db().resources()) {
            const LootTable* loot = items_.loot().find(r.loot);
            const bool gives = loot && std::any_of(loot->always.begin(), loot->always.end(),
                                                   [&](const LootEntry& e) { return e.item == want; });
            if (r.id != want && !gives) continue;
            for (const auto& [kind, variant] : r.props) {
                if (kind == PropKind::OreDeposit && variant >= 0) tier = variant + 1;
            }
        }
    }
    if (tier < 1 || tier > kOreTiers) {
        engine::logError("--spawn-near-ore: '%s' isn't an ore tier (1-%d), an ore or a deposit", want.c_str(), kOreTiers);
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

// --creatures-page and --genome: what the Creatures view shows first.
void RpgApp::applyCreaturesPage() {
    const CreatureDb& db = creatureData_.db();
    BestiaryPage page;
    if (!options_.creaturesPage.empty()) {
        // <page>[:<family>[:<rows>]]
        std::vector<std::string> words;
        std::size_t at = 0;
        while (at <= options_.creaturesPage.size()) {
            const std::size_t colon = std::min(options_.creaturesPage.find(':', at), options_.creaturesPage.size());
            words.push_back(options_.creaturesPage.substr(at, colon - at));
            at = colon + 1;
        }
        bool known = false;
        for (int k = 0; k < static_cast<int>(BestiaryPage::Kind::Count); ++k) {
            if (words[0] == bestiaryPageName(static_cast<BestiaryPage::Kind>(k))) {
                page.kind = static_cast<BestiaryPage::Kind>(k);
                known = true;
            }
        }
        if (words[0] == "random" || words[0] == "chaos") {
            // random[:<seed>[:<count>[:<wild>]]]: random creatures close to the families
            // (randomGenome: each a family's typical one crossed toward another of its sort
            // and its build varied, by `wild` 0..1; up to 2: strange), a family each in turn.
            // chaos[:<seed>[:<count>]] (or a wild above 2): fully random ones (chaosGenome: any
            // skeleton, parts and elements; nothing like them lives in the wild).
            const auto seed = static_cast<std::uint32_t>(words.size() > 1 ? std::strtoul(words[1].c_str(), nullptr, 10) : 1u);
            const int count = std::clamp(words.size() > 2 ? std::atoi(words[2].c_str()) : 12, 1, 48);
            const float wild = words[0] == "chaos" ? 3.0f : words.size() > 3 ? std::strtof(words[3].c_str(), nullptr) : kRandomWild;
            if (words[0] == "chaos") page.perRow = 4;  // (they come tall and wide, with their elements written under them)
            const int families = static_cast<int>(db.species().size());
            page.kind = BestiaryPage::Kind::Genomes;
            for (int k = 0; k < count && families > 0; ++k) {
                int other = -1;
                page.genomes.push_back(randomGenome(db, k % families, engine::hashCombine(seed, static_cast<std::uint32_t>(k)), wild, &other));
                page.notes.push_back(other >= 0 ? "x " + db.species()[static_cast<std::size_t>(other)].name : std::string());
            }
            words.resize(1);
            known = true;
        }
        if (words[0] == "world") {
            // world[:<seed>[:<band>]]: that world's own animals (default: --seed's): every
            // band of distance, a row each, or the band-th alone (1: the nearest), close.
            if (words.size() > 1 && !words[1].empty()) page.worldSeed = static_cast<std::uint32_t>(std::strtoul(words[1].c_str(), nullptr, 10));
            if (words.size() > 2) page.band = std::clamp(std::atoi(words[2].c_str()), 0, static_cast<int>(db.world().bands.size()));
            words.resize(1);
        }
        if (words[0] == "great") {
            // great[:<family>[:<seed>]]: the family's typical creature beside its great forms
            // (default: the drake's), and the steps from one to the other.
            if (words.size() > 2) page.greatSeed = static_cast<std::uint32_t>(std::strtoul(words[2].c_str(), nullptr, 10));
            words.resize(std::min<std::size_t>(words.size(), 2));
        }
        if (!known) {
            engine::logError("--creatures-page: no page '%s' (families, elements, strains, rare, world, great, random, chaos)", words[0].c_str());
        }
        if (words.size() > 1 && !words[1].empty()) {
            if (db.indexOf(words[1]) < 0) {
                engine::logError("--creatures-page: no creature '%s' in data/creatures.txt", words[1].c_str());
            } else {
                page.family = words[1];
            }
        }
        if (words.size() > 2) page.rows = std::atoi(words[2].c_str());
    }
    if (!options_.genomes.empty()) {
        page.kind = BestiaryPage::Kind::Genomes;
        std::size_t at = 0;
        while (at <= options_.genomes.size()) {
            const std::size_t comma = std::min(options_.genomes.find(',', at), options_.genomes.size());
            const std::string word = options_.genomes.substr(at, comma - at);
            at = comma + 1;
            if (word.empty()) continue;
            std::string error;
            if (const std::optional<Genome> genome = db.parseGenome(word, &error)) {
                page.genomes.push_back(*genome);
            } else {
                engine::logError("--genome: '%s': %s", word.c_str(), error.c_str());
            }
        }
    }
    page.turn = engine::radians(options_.creaturesTurn);
    page.zoom = std::max(options_.creaturesZoom, 0.0f);
    page.zoomBody = options_.creaturesZoomBody;
    if (options_.creaturesPitch > 0.0f) page.pitch = engine::radians(options_.creaturesPitch);
    if (options_.creaturesMove == "walk") {
        page.run = 0.0f;
    } else if (options_.creaturesMove == "trot") {
        page.run = 0.5f;
    } else if (options_.creaturesMove == "run") {
        page.run = 1.0f;
    } else if (!options_.creaturesMove.empty()) {
        page.speed = static_cast<float>(std::atof(options_.creaturesMove.c_str()));
        if (page.speed <= 0.0f) engine::logError("--creatures-move expects walk, trot, run or a speed in m/s, got '%s'", options_.creaturesMove.c_str());
    }
    if (!options_.creaturesPose.empty()) {
        const std::size_t colon = options_.creaturesPose.find(':');
        const std::string what = options_.creaturesPose.substr(0, colon);
        static constexpr std::pair<const char*, BestiaryPage::Hold> kHolds[] = {
            {"alert", BestiaryPage::Hold::Alert}, {"windup", BestiaryPage::Hold::Windup}, {"strike", BestiaryPage::Hold::Strike},
            {"hurt", BestiaryPage::Hold::Hurt},   {"dead", BestiaryPage::Hold::Dead},     {"bend", BestiaryPage::Hold::Bend},
            {"roar", BestiaryPage::Hold::Roar}};
        for (const auto& [name, hold] : kHolds) {
            if (what == name) page.hold = hold;
        }
        if (page.hold == BestiaryPage::Hold::None) {
            engine::logError("--creatures-pose expects alert, windup, strike, hurt, dead, bend or roar, got '%s'", what.c_str());
        }
        if (colon != std::string::npos) page.held = engine::clamp(static_cast<float>(std::atof(options_.creaturesPose.c_str() + colon + 1)), -1.0f, 1.0f);
    }
    bestiaryPage_ = std::move(page);
    bestiaryDirty_ = true;
}

// --crowd: extra groups of five of a family in rings around the player (they live in a
// spawn cell of their own, far outside the world's, and leave like any group). Each is the
// wild individual its id makes where its group stands (the strain and the land's element
// there), or, for a genome word, that very genome.
void RpgApp::spawnCrowd() {
    const CreatureDb& db = creatureData_.db();
    std::optional<Genome> fixed;
    int species = db.indexOf(options_.crowdSpecies);
    if (species < 0) {
        std::string error;
        fixed = db.parseGenome(options_.crowdSpecies, &error);
        if (!fixed) {
            engine::logError("--crowd: '%s' is neither a creature in data/creatures.txt nor a genome (%s)",
                             options_.crowdSpecies.c_str(), error.c_str());
            return;
        }
        species = db.indexOfKey(fixed->family);
    }
    constexpr int kCrowdCell = 0x7fffff;
    const int crowd = options_.crowdCount;
    const engine::Vec2 center{player_.body().position.x, player_.body().position.z};
    const int groups = (crowd + 4) / 5;
    for (int g = 0; g < groups; ++g) {
        SpawnGroup group;
        group.id = creatureGroupId(kCrowdCell, g / 200, g % 200);
        group.species = species;
        const float a = 2.39996f * static_cast<float>(g);
        group.home = center + engine::Vec2{std::cos(a), std::sin(a)} * (12.0f + 4.0f * std::sqrt(static_cast<float>(g)) * 3.0f);
        group.roam = 15.0f;
        WildSpot spot{strainRegionOf(group.home.x), strainRegionOf(group.home.y), 0};
        spot.element = habitatElement(db, seed_, species, spot.regionX, spot.regionZ,
                                      sampleHabitat(seed_, group.home.x, group.home.y));
        for (int m = 0; m < 5 && g * 5 + m < crowd; ++m) {
            SpawnMember member;
            member.id = creatureId(kCrowdCell, g / 200, g % 200, m);
            member.position = group.home + engine::Vec2{std::cos(1.3f * static_cast<float>(m)), std::sin(1.3f * static_cast<float>(m))} *
                                               (1.8f * std::sqrt(static_cast<float>(m)));
            member.yaw = a + static_cast<float>(m);
            member.genome = fixed ? *fixed : wildGenome(db, species, seed_, member.id, spot);
            group.members.push_back(member);
        }
        creatures_.spawnGroup(group, db, ground_);
    }
    engine::logInfo("--crowd: %d %s", crowd, options_.crowdSpecies.c_str());
}

}  // namespace rpg
