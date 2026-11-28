#include <cstdlib>
#include <cstring>

#include "engine/app/app.h"
#include "engine/core/log.h"
#include "game/rpg_app.h"

int main(int argc, char** argv) {
    engine::AppConfig config;
    config.title = "rpglite";

    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--quit-after") == 0 && i + 1 < argc) {
            config.quitAfterFrames = std::strtoull(argv[++i], nullptr, 10);
        } else if (std::strcmp(argv[i], "--no-vsync") == 0) {
            config.vsync = false;
        } else {
            engine::logError("unknown argument: %s", argv[i]);
            return 2;
        }
    }

    rpg::RpgApp app;
    return engine::run(config, app);
}
