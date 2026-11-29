#pragma once

struct SDL_Window;
struct SDL_GLContextState;
union SDL_Event;

namespace engine {

struct WindowDesc {
    const char* title = "rpglite";
    int width = 1280;
    int height = 720;
    bool vsync = true;
};

// The OS window and its OpenGL 3.3 core context, with GL functions loaded.
// There is only one per process, and it also owns SDL startup and shutdown.
class Window {
public:
    Window() = default;
    ~Window();
    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;

    bool create(const WindowDesc& desc);  // logs the reason and returns false on failure
    void destroy();

    void handleEvent(const SDL_Event& event);
    void swapBuffers();
    void setTitle(const char* title);
    // Hides the cursor and keeps reporting mouse motion at the screen edges (mouse look).
    void setRelativeMouseMode(bool enabled);
    // Moves the cursor to (x, y) in window points (Input::mouseX/Y units).
    void warpMouse(float x, float y);
    // Window size in points (pixelWidth / pixelDensity).
    float pointWidth() const { return static_cast<float>(pixelWidth_) / pixelDensity(); }
    float pointHeight() const { return static_cast<float>(pixelHeight_) / pixelDensity(); }

    // Drawable size in pixels. On high-DPI screens this can differ from the requested size.
    int pixelWidth() const { return pixelWidth_; }
    int pixelHeight() const { return pixelHeight_; }
    bool minimized() const { return minimized_; }
    // Drawable pixels per window point (1 at 100% display scale, 1.5 at 150%...).
    float pixelDensity() const;

private:
    SDL_Window* window_ = nullptr;
    SDL_GLContextState* context_ = nullptr;
    int pixelWidth_ = 0;
    int pixelHeight_ = 0;
    bool minimized_ = false;
    bool sdlStarted_ = false;
};

}  // namespace engine
