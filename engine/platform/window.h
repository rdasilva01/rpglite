#pragma once

struct SDL_Window;
struct SDL_GLContextState;
struct SDL_Cursor;
union SDL_Event;

namespace engine {

struct WindowDesc {
    const char* title = "rpglite";
    int width = 1280;
    int height = 720;
    bool vsync = true;
    // A window for scripted runs (screenshots, tests): it never takes the keyboard focus or
    // the real mouse. It opens without activating, ignores the real mouse (Input keeps the
    // position the run sets), and mouse warps and relative mode only move that virtual mouse.
    bool background = false;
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
    // Moves the cursor to (x, y) in window points (Input::mouseX/Y units). A background
    // window only records it for takeVirtualWarp.
    void warpMouse(float x, float y);
    bool background() const { return background_; }
    // A background window's last warp, once (engine::run hands it to Input).
    bool takeVirtualWarp(float& x, float& y);
    // Fullscreen (borderless, at the desktop's resolution) or back to the window.
    void setFullscreen(bool fullscreen);
    bool fullscreen() const;
    // Waits for the display's refresh between frames (true) or not.
    void setVsync(bool vsync);
    // Typed text (Input::text) is reported while text input is on: a text field has focus.
    void startTextInput();
    void stopTextInput();
    // Replaces the system mouse cursor with an image: `rgba` holds width x height pixels, 4
    // bytes each (row 0 at the top), the hot spot at (hotX, hotY). Returns false (and keeps
    // the current cursor) if the system refuses it.
    bool setCursorImage(const unsigned char* rgba, int width, int height, int hotX, int hotY);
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
    SDL_Cursor* cursor_ = nullptr;
    int pixelWidth_ = 0;
    int pixelHeight_ = 0;
    bool minimized_ = false;
    bool sdlStarted_ = false;
    bool background_ = false;
    bool warpPending_ = false;
    float warpX_ = 0.0f, warpY_ = 0.0f;
};

}  // namespace engine
