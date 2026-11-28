#include "game/rpg_app.h"

#include "engine/gfx/gl.h"
#include "engine/platform/input.h"
#include "game/palette.h"

namespace rpg {

void RpgApp::tick(engine::AppContext& ctx) {
    if (ctx.input.pressed(engine::Key::Escape)) {
        ctx.quitRequested = true;
    }
}

void RpgApp::render(engine::AppContext&, float) {
    const engine::Rgb8 sky = color(Pal::Sky);
    gl::ClearColor(sky.r / 255.0f, sky.g / 255.0f, sky.b / 255.0f, 1.0f);
    gl::Clear(gl::COLOR_BUFFER_BIT | gl::DEPTH_BUFFER_BIT);
}

}  // namespace rpg
