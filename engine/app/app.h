#pragma once

#include <cstdint>
#include <string>

namespace engine {

class Window;
class Input;

struct AppConfig {
    const char* title = "rpglite";
    int width = 1280;
    int height = 720;
    bool vsync = true;
    unsigned ticksPerSecond = 60;
    std::uint64_t quitAfterFrames = 0;      // >0: exit after this many frames (smoke runs)
    bool background = false;  // scripted runs: the window never takes the focus or the real mouse (WindowDesc)
    const char* screenshotPath = nullptr;  // with quitAfterFrames: save the last frame as PNG here
    // Recording: every frame advances the simulation by exactly fixedFrameNs (not real time), and
    // frames after recordFromFrame are saved as recordDir/frame_00000.png, 00001... (videos).
    std::uint64_t fixedFrameNs = 0;
    const char* recordDir = nullptr;
    std::uint64_t recordFromFrame = 0;
};

struct AppContext {
    Window& window;
    Input& input;
    double tickSeconds;          // length of one simulation tick
    // The app sets this to exit at the end of the frame; closing the window sets it too. So
    // in shutdown() it says whether the user quit (false: the run ended by itself, after
    // --quit-after frames).
    bool quitRequested = false;
    std::string status;          // shown in the window title next to the frame stats
};

// The game implements this, and engine::run drives it.
class App {
public:
    virtual ~App() = default;
    virtual bool init(AppContext&) { return true; }
    // One fixed simulation step. All gameplay goes here. Use ctx.tickSeconds as the step
    // length; never use real frame time.
    virtual void tick(AppContext& ctx) = 0;
    // Called once per frame. alpha (0..1) is how far to blend from the previous tick's
    // state to the current one.
    virtual void render(AppContext& ctx, float alpha) = 0;
    virtual void shutdown(AppContext&) {}
};

// Owns the window, input and main loop. Returns the process exit code.
int run(const AppConfig& config, App& app);

}  // namespace engine
