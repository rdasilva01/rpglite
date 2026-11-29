#include "engine/app/app.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cstdio>
#include <string>

#include "engine/core/fixed_timestep.h"
#include "engine/core/log.h"
#include "engine/gfx/gl.h"
#include "engine/platform/input.h"
#include "engine/platform/screenshot.h"
#include "engine/platform/time.h"
#include "engine/platform/window.h"

namespace engine {
namespace {

constexpr std::uint64_t kStatsIntervalNs = 500'000'000;

// Average and worst frame time, recomputed twice a second.
struct FrameStats {
    std::uint64_t windowStartNs = 0;
    std::uint64_t frames = 0;
    std::uint64_t worstNs = 0;
    std::string text;

    // Returns true when `text` changed.
    bool add(std::uint64_t frameNs, std::uint64_t nowNs) {
        ++frames;
        worstNs = std::max(worstNs, frameNs);
        const std::uint64_t elapsed = nowNs - windowStartNs;
        if (elapsed < kStatsIntervalNs) {
            return false;
        }
        const double avgMs = static_cast<double>(elapsed) / static_cast<double>(frames) * 1e-6;
        char buffer[96];
        std::snprintf(buffer, sizeof(buffer), "%.2f ms avg  %.2f ms worst  %.0f fps", avgMs,
                      static_cast<double>(worstNs) * 1e-6, 1000.0 / avgMs);
        text = buffer;
        windowStartNs = nowNs;
        frames = 0;
        worstNs = 0;
        return true;
    }
};

// Title is "<base>  |  <app status>  |  <frame stats>", set only when something changed.
class TitleBar {
public:
    void update(Window& window, const char* base, const std::string& status, const std::string& stats,
                bool statsChanged) {
        if (!statsChanged && status == lastStatus_) {
            return;
        }
        lastStatus_ = status;
        std::string title = base;
        if (!status.empty()) title += "  |  " + status;
        if (!stats.empty()) title += "  |  " + stats;
        window.setTitle(title.c_str());
    }

private:
    std::string lastStatus_;
};

}  // namespace

int run(const AppConfig& config, App& app) {
    Window window;
    if (!window.create({config.title, config.width, config.height, config.vsync, config.background})) {
        return 1;
    }

    Input input;
    FixedTimestep timestep(tickNsForRate(config.ticksPerSecond));
    AppContext ctx{window, input, timestep.tickSeconds(), false, {}};
    if (!app.init(ctx)) {
        logError("app init failed");
        return 1;
    }

    FrameStats stats;
    TitleBar titleBar;
    std::uint64_t frameIndex = 0;
    std::uint64_t lastNs = nowNs();
    const std::uint64_t startNs = lastNs;
    stats.windowStartNs = lastNs;

    while (!ctx.quitRequested) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            window.handleEvent(event);
            // A background (scripted) run ignores the real mouse passing over its window.
            const bool realMouse = event.type == SDL_EVENT_MOUSE_MOTION || event.type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
                                   event.type == SDL_EVENT_MOUSE_BUTTON_UP || event.type == SDL_EVENT_MOUSE_WHEEL;
            if (!(config.background && realMouse)) input.handleEvent(event);
        }
        float warpX = 0.0f, warpY = 0.0f;
        if (window.takeVirtualWarp(warpX, warpY)) input.setMousePosition(warpX, warpY);
        if (input.quitRequested()) {
            ctx.quitRequested = true;  // the window was closed: shutdown() sees a quit
            break;
        }

        const std::uint64_t now = nowNs();
        const std::uint64_t frameNs = config.fixedFrameNs ? config.fixedFrameNs : now - lastNs;
        lastNs = now;

        const int ticks = timestep.advance(frameNs);
        for (int i = 0; i < ticks && !ctx.quitRequested; ++i) {
            app.tick(ctx);
            input.endTick();
        }

        ++frameIndex;
        const bool lastFrame = config.quitAfterFrames > 0 && frameIndex >= config.quitAfterFrames;

        if (window.minimized()) {
            SDL_Delay(10);  // no vsync while minimized, so don't spin
        } else {
            gl::Viewport(0, 0, window.pixelWidth(), window.pixelHeight());
            app.render(ctx, timestep.alpha());
            if (lastFrame && config.screenshotPath) {
                saveScreenshot(window.pixelWidth(), window.pixelHeight(), config.screenshotPath);
            }
            if (config.recordDir && frameIndex > config.recordFromFrame) {
                char path[1024];
                std::snprintf(path, sizeof(path), "%s/frame_%05llu.png", config.recordDir,
                              static_cast<unsigned long long>(frameIndex - config.recordFromFrame - 1));
                saveScreenshot(window.pixelWidth(), window.pixelHeight(), path);
            }
            window.swapBuffers();
        }

        const bool statsChanged = stats.add(frameNs, now);
        titleBar.update(window, config.title, ctx.status, stats.text, statsChanged);
        if (lastFrame) {
            break;
        }
    }

    app.shutdown(ctx);
    const double runMs = static_cast<double>(nowNs() - startNs) * 1e-6;
    logInfo("exit after %llu frames, %llu ticks, %.2f ms per frame on average",
            static_cast<unsigned long long>(frameIndex), static_cast<unsigned long long>(timestep.totalTicks()),
            frameIndex ? runMs / static_cast<double>(frameIndex) : 0.0);
    return 0;
}

}  // namespace engine
