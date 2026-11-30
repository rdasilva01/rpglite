#include "engine/platform/window.h"

#include <SDL3/SDL.h>
#define SDL_MAIN_HANDLED  // only declare SDL_SetMainReady; don't replace main()
#include <SDL3/SDL_main.h>

#include "engine/core/log.h"
#include "engine/gfx/gl.h"

namespace engine {
namespace {

gl::ProcAddress loadGlProc(const char* name) {
    return reinterpret_cast<gl::ProcAddress>(SDL_GL_GetProcAddress(name));
}

}  // namespace

Window::~Window() {
    destroy();
}

bool Window::create(const WindowDesc& desc) {
    // The game uses a plain main() and never includes SDL_main.h.
    SDL_SetMainReady();
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        logError("SDL_Init failed: %s", SDL_GetError());
        return false;
    }
    sdlStarted_ = true;

    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
#ifndef NDEBUG
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_DEBUG_FLAG);
#endif

    SDL_WindowFlags flags = SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;
    background_ = desc.background;
    if (background_) {  // scripted runs: out of the user's way (no focus, no taskbar button, off screen)
        SDL_SetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN, "0");
        flags |= SDL_WINDOW_NOT_FOCUSABLE | SDL_WINDOW_UTILITY | SDL_WINDOW_HIDDEN;
    }
    window_ = SDL_CreateWindow(desc.title, desc.width, desc.height, flags);
    if (window_ && background_) {
        // Shown far off the desktop: it still renders and reads back (the compositor keeps a
        // surface per window), but never covers what the user is doing.
        SDL_SetWindowPosition(window_, -32000, -32000);
        SDL_ShowWindow(window_);
    }
    if (!window_) {
        logError("SDL_CreateWindow failed: %s", SDL_GetError());
        destroy();
        return false;
    }

    context_ = SDL_GL_CreateContext(window_);  // also makes it current
    if (!context_) {
        logError("OpenGL 3.3 core context creation failed: %s", SDL_GetError());
        destroy();
        return false;
    }

    if (!gl::load(&loadGlProc)) {
        destroy();
        return false;
    }
#ifndef NDEBUG
    if (!gl::enableDebugOutput()) {
        logInfo("GL debug output not available");
    }
#endif

    if (!SDL_GL_SetSwapInterval(desc.vsync ? 1 : 0)) {
        logInfo("could not set vsync=%d: %s", desc.vsync ? 1 : 0, SDL_GetError());
    }

    SDL_GetWindowSizeInPixels(window_, &pixelWidth_, &pixelHeight_);
    logInfo("OpenGL %s | %s", reinterpret_cast<const char*>(gl::GetString(gl::VERSION)),
            reinterpret_cast<const char*>(gl::GetString(gl::RENDERER)));
    return true;
}

void Window::destroy() {
    if (cursor_) {
        SDL_DestroyCursor(cursor_);
        cursor_ = nullptr;
    }
    if (context_) {
        SDL_GL_DestroyContext(context_);
        context_ = nullptr;
    }
    if (window_) {
        SDL_DestroyWindow(window_);
        window_ = nullptr;
    }
    if (sdlStarted_) {
        SDL_Quit();
        sdlStarted_ = false;
    }
}

void Window::handleEvent(const SDL_Event& event) {
    switch (event.type) {
        case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
            pixelWidth_ = event.window.data1;
            pixelHeight_ = event.window.data2;
            break;
        case SDL_EVENT_WINDOW_MINIMIZED:
            minimized_ = true;
            break;
        case SDL_EVENT_WINDOW_RESTORED:
        case SDL_EVENT_WINDOW_MAXIMIZED:
        case SDL_EVENT_WINDOW_SHOWN:
            minimized_ = false;
            break;
        default:
            break;
    }
}

void Window::swapBuffers() {
    SDL_GL_SwapWindow(window_);
}

float Window::pixelDensity() const {
    const float density = window_ ? SDL_GetWindowPixelDensity(window_) : 0.0f;
    return density > 0.0f ? density : 1.0f;
}

void Window::setTitle(const char* title) {
    SDL_SetWindowTitle(window_, title);
}

void Window::setRelativeMouseMode(bool enabled) {
    if (background_) return;  // never grabs the user's mouse
    SDL_SetWindowRelativeMouseMode(window_, enabled);
}

void Window::warpMouse(float x, float y) {
    if (background_) {  // the run's virtual mouse moves; the real one stays where the user left it
        warpPending_ = true;
        warpX_ = x;
        warpY_ = y;
        return;
    }
    SDL_WarpMouseInWindow(window_, x, y);
}

void Window::setFullscreen(bool fullscreen) {
    if (window_ && fullscreen != this->fullscreen() && !SDL_SetWindowFullscreen(window_, fullscreen)) {
        logError("fullscreen %d failed: %s", fullscreen ? 1 : 0, SDL_GetError());
    }
}

bool Window::fullscreen() const {
    return window_ && (SDL_GetWindowFlags(window_) & SDL_WINDOW_FULLSCREEN) != 0;
}

void Window::setVsync(bool vsync) {
    if (!SDL_GL_SetSwapInterval(vsync ? 1 : 0)) logInfo("could not set vsync=%d: %s", vsync ? 1 : 0, SDL_GetError());
}

void Window::startTextInput() {
    if (window_ && !SDL_TextInputActive(window_)) SDL_StartTextInput(window_);
}

void Window::stopTextInput() {
    if (window_ && SDL_TextInputActive(window_)) SDL_StopTextInput(window_);
}

bool Window::takeVirtualWarp(float& x, float& y) {
    if (!warpPending_) return false;
    warpPending_ = false;
    x = warpX_;
    y = warpY_;
    return true;
}

bool Window::setCursorImage(const unsigned char* rgba, int width, int height, int hotX, int hotY) {
    SDL_Surface* surface =
        SDL_CreateSurfaceFrom(width, height, SDL_PIXELFORMAT_RGBA32, const_cast<unsigned char*>(rgba), width * 4);
    if (!surface) {
        logError("cursor surface failed: %s", SDL_GetError());
        return false;
    }
    SDL_Cursor* cursor = SDL_CreateColorCursor(surface, hotX, hotY);  // copies the pixels
    SDL_DestroySurface(surface);
    if (!cursor) {
        logError("cursor failed: %s", SDL_GetError());
        return false;
    }
    SDL_SetCursor(cursor);
    if (cursor_) SDL_DestroyCursor(cursor_);
    cursor_ = cursor;
    return true;
}

}  // namespace engine
