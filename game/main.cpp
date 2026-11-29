#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "engine/app/app.h"
#include "engine/core/log.h"
#include "game/rpg_app.h"

int main(int argc, char** argv) {
    engine::AppConfig config;
    config.title = "rpglite";
    config.width = 1600;
    config.height = 900;
    rpg::RpgOptions options;

    for (int i = 1; i < argc; ++i) {
        const char* arg = argv[i];
        const bool hasValue = i + 1 < argc;
        if (std::strcmp(arg, "--quit-after") == 0 && hasValue) {
            config.quitAfterFrames = std::strtoull(argv[++i], nullptr, 10);
        } else if (std::strcmp(arg, "--screenshot") == 0 && hasValue) {
            config.screenshotPath = argv[++i];
        } else if (std::strcmp(arg, "--no-vsync") == 0) {
            config.vsync = false;
        } else if (std::strcmp(arg, "--gamma-lighting") == 0) {
            options.linearLighting = false;
        } else if (std::strcmp(arg, "--view") == 0 && hasValue) {
            const char* view = argv[++i];
            if (std::strcmp(view, "world") == 0) {
                options.view = rpg::View::World;
            } else if (std::strcmp(view, "showcase") == 0) {
                options.view = rpg::View::Showcase;
            } else if (std::strcmp(view, "materials") == 0) {
                options.view = rpg::View::Materials;
            } else if (std::strcmp(view, "patterns") == 0) {
                options.view = rpg::View::Patterns;
            } else if (std::strcmp(view, "characters") == 0) {
                options.view = rpg::View::Characters;
            } else if (std::strcmp(view, "creatures") == 0) {
                options.view = rpg::View::Creatures;
            } else {
                engine::logError("unknown view '%s' (world, showcase, materials, patterns, characters, creatures)", view);
                return 2;
            }
        } else if (std::strcmp(arg, "--camera") == 0 && hasValue) {
            // yaw,pitch,distance of the follow camera (radians, radians, meters)
            const char* value = argv[++i];
            float yaw = 0.0f, pitch = 0.0f, distance = 0.0f;
            if (std::sscanf(value, "%f,%f,%f", &yaw, &pitch, &distance) != 3) {
                engine::logError("--camera expects yaw,pitch,distance, got '%s'", value);
                return 2;
            }
            options.camera.yaw = yaw;
            options.camera.pitch = pitch;
            options.camera.distance = distance;
        } else if (std::strcmp(arg, "--spawn") == 0 && hasValue) {
            // x,z where the player starts (meters)
            const char* value = argv[++i];
            float x = 0.0f, z = 0.0f;
            if (std::sscanf(value, "%f,%f", &x, &z) != 2) {
                engine::logError("--spawn expects x,z, got '%s'", value);
                return 2;
            }
            options.spawn = engine::Vec2{x, z};
        } else if (std::strcmp(arg, "--ui") == 0 && hasValue) {
            // a UI state at start: inventory, chest (the starter chest), skills, or released (mouse released, controls shown)
            const char* window = argv[++i];
            if (std::strcmp(window, "inventory") == 0) {
                options.window = rpg::StartWindow::Inventory;
            } else if (std::strcmp(window, "chest") == 0) {
                options.window = rpg::StartWindow::Chest;
            } else if (std::strcmp(window, "released") == 0) {
                options.window = rpg::StartWindow::Released;
            } else if (std::strcmp(window, "skills") == 0) {
                options.window = rpg::StartWindow::Skills;
            } else {
                engine::logError("unknown --ui state '%s' (inventory, chest, skills, released)", window);
                return 2;
            }
        } else if (std::strcmp(arg, "--spawn-at") == 0 && hasValue) {
            // the nearest hut, village or town, looking in
            const char* kind = argv[++i];
            if (std::strcmp(kind, "hut") == 0) {
                options.spawnAt = rpg::SettlementKind::Hut;
            } else if (std::strcmp(kind, "village") == 0) {
                options.spawnAt = rpg::SettlementKind::Village;
            } else if (std::strcmp(kind, "town") == 0) {
                options.spawnAt = rpg::SettlementKind::Town;
            } else {
                engine::logError("unknown --spawn-at kind '%s' (hut, village, town)", kind);
                return 2;
            }
        } else if (std::strcmp(arg, "--spawn-near") == 0 && hasValue) {
            options.spawnNear = argv[++i];  // an item id a pickable prop gives: stick, stone, flower, mushroom
        } else if (std::strcmp(arg, "--drop-all") == 0) {
            options.dropAll = true;
        } else if (std::strcmp(arg, "--give-all") == 0) {
            options.giveAll = true;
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
        } else if (std::strcmp(arg, "--spawn-near-creature") == 0 && hasValue) {
            options.spawnNearCreature = argv[++i];  // a creature id from data/creatures.txt: start near its nearest group
        } else if (std::strcmp(arg, "--crowd") == 0 && hasValue) {
            // species,count: that many more of a creature around the player (stress tests)
            const char* value = argv[++i];
            const char* comma = std::strchr(value, ',');
            if (!comma || std::atoi(comma + 1) <= 0) {
                engine::logError("--crowd expects species,count, got '%s'", value);
                return 2;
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
        } else if (std::strcmp(arg, "--freeze-after") == 0 && hasValue) {
            options.freezeAfter = std::strtof(argv[++i], nullptr);  // seconds of simulation, then the world holds still
        } else if (std::strcmp(arg, "--autofight") == 0) {
            options.autofight = true;  // attack whatever creature comes close
        } else if (std::strcmp(arg, "--defeat") == 0) {
            options.defeat = true;  // fall defeated half a second in
        } else if (std::strcmp(arg, "--time") == 0 && hasValue) {
            options.startHour = std::strtod(argv[++i], nullptr);  // the hour of day the game starts at (0..24)
        } else if (std::strcmp(arg, "--day-minutes") == 0 && hasValue) {
            options.dayMinutes = std::strtod(argv[++i], nullptr);  // real minutes per game day (default 24)
        } else if (std::strcmp(arg, "--weather") == 0 && hasValue) {
            const char* weather = argv[++i];
            if (std::strcmp(weather, "rain") == 0) {
                options.weather = rpg::WeatherMode::Rain;
            } else if (std::strcmp(weather, "clear") == 0) {
                options.weather = rpg::WeatherMode::Clear;
            } else if (std::strcmp(weather, "auto") == 0) {
                options.weather = rpg::WeatherMode::Auto;
            } else {
                engine::logError("unknown --weather '%s' (rain, clear, auto)", weather);
                return 2;
            }
        } else if (std::strcmp(arg, "--skills") == 0 && hasValue) {
            options.skills = argv[++i];  // skill=level,...: start with those levels
        } else if (std::strcmp(arg, "--spawn-near-ore") == 0 && hasValue) {
            options.spawnNearOre = argv[++i];  // an ore tier (1-5), an ore item or a deposit: start next to the nearest one
        } else if (std::strcmp(arg, "--autoharvest") == 0) {
            options.autoharvest = true;  // walk to the nearest thing the tool in hand can gather and work it
        } else if (std::strcmp(arg, "--seed") == 0 && hasValue) {
            options.seed = static_cast<std::uint32_t>(std::strtoul(argv[++i], nullptr, 10));
        } else {
            engine::logError("unknown argument: %s", arg);
            return 2;
        }
    }
    if (config.screenshotPath && config.quitAfterFrames == 0) {
        config.quitAfterFrames = 60;
    }

    rpg::RpgApp app(options);
    return engine::run(config, app);
}
