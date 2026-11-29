#include "engine/app/app.h"
#include "game/rpg_app.h"
#include "game/start_options.h"

int main(int argc, char** argv) {
    engine::AppConfig config;
    config.title = "rpglite";
    config.width = 1600;
    config.height = 900;
    rpg::RpgOptions options;
    if (!rpg::parseStartOptions(argc, argv, config, options)) return 2;

    rpg::RpgApp app(options);
    return engine::run(config, app);
}
