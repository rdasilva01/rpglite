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
            } else {
                engine::logError("unknown view '%s' (world, showcase, materials, patterns)", view);
                return 2;
            }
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
