#include "engine/app/app.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cstdio>

#include "engine/core/fixed_timestep.h"
#include "engine/core/log.h"
#include "engine/gfx/gl.h"
#include "engine/platform/input.h"
#include "engine/platform/time.h"
#include "engine/platform/window.h"

namespace engine {
namespace {

constexpr std::uint64_t kStatsIntervalNs = 500'000'000;

// Average and worst frame time, shown in the window title twice a second.
struct FrameStats {
    std::uint64_t windowStartNs = 0;
    std::uint64_t frames = 0;
    std::uint64_t worstNs = 0;

    void add(std::uint64_t frameNs, std::uint64_t nowNs, Window& window, const char* baseTitle) {
        ++frames;
        worstNs = std::max(worstNs, frameNs);
        const std::uint64_t elapsed = nowNs - windowStartNs;
        if (elapsed < kStatsIntervalNs) {
            return;
        }
        const double avgMs = static_cast<double>(elapsed) / static_cast<double>(frames) * 1e-6;
        char title[160];
        std::snprintf(title, sizeof(title), "%s  |  %.2f ms avg  %.2f ms worst  %.0f fps", baseTitle, avgMs,
                      static_cast<double>(worstNs) * 1e-6, 1000.0 / avgMs);
        window.setTitle(title);
        windowStartNs = nowNs;
        frames = 0;
        worstNs = 0;
    }
};

}  // namespace

int run(const AppConfig& config, App& app) {
    Window window;
    if (!window.create({config.title, config.width, config.height, config.vsync})) {
        return 1;
    }

    Input input;
    FixedTimestep timestep(tickNsForRate(config.ticksPerSecond));
    AppContext ctx{window, input, timestep.tickSeconds()};
    if (!app.init(ctx)) {
        logError("app init failed");
        return 1;
    }

    FrameStats stats;
    std::uint64_t frameIndex = 0;
    std::uint64_t lastNs = nowNs();
    stats.windowStartNs = lastNs;

    while (!ctx.quitRequested) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            window.handleEvent(event);
            input.handleEvent(event);
        }
        if (input.quitRequested()) {
            break;
        }

        const std::uint64_t now = nowNs();
        const std::uint64_t frameNs = now - lastNs;
        lastNs = now;

        const int ticks = timestep.advance(frameNs);
        for (int i = 0; i < ticks && !ctx.quitRequested; ++i) {
            app.tick(ctx);
            input.endTick();
        }

        if (window.minimized()) {
            SDL_Delay(10);  // no vsync while minimized, so don't spin
        } else {
            gl::Viewport(0, 0, window.pixelWidth(), window.pixelHeight());
            app.render(ctx, timestep.alpha());
            window.swapBuffers();
        }

        stats.add(frameNs, now, window, config.title);
        ++frameIndex;
        if (config.quitAfterFrames > 0 && frameIndex >= config.quitAfterFrames) {
            break;
        }
    }

    app.shutdown(ctx);
    logInfo("exit after %llu frames, %llu ticks", static_cast<unsigned long long>(frameIndex),
            static_cast<unsigned long long>(timestep.totalTicks()));
    return 0;
}

}  // namespace engine
