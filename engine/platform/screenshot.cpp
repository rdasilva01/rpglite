#include "engine/platform/screenshot.h"

#include <SDL3/SDL.h>

#include "engine/core/log.h"
#include "engine/gfx/gl.h"

namespace engine {

bool saveScreenshot(int width, int height, const char* path) {
    SDL_Surface* surface = SDL_CreateSurface(width, height, SDL_PIXELFORMAT_RGBA32);
    if (!surface) {
        logError("screenshot: %s", SDL_GetError());
        return false;
    }
    gl::PixelStorei(gl::PACK_ALIGNMENT, 1);
    // Read row by row: surface rows may be padded, and GL's rows run bottom to top.
    auto* pixels = static_cast<unsigned char*>(surface->pixels);
    for (int y = 0; y < height; ++y) {
        gl::ReadPixels(0, height - 1 - y, width, 1, gl::RGBA, gl::UNSIGNED_BYTE, pixels + y * surface->pitch);
    }
    const bool ok = SDL_SavePNG(surface, path);
    if (ok) {
        logInfo("screenshot saved to %s", path);
    } else {
        logError("screenshot: %s", SDL_GetError());
    }
    SDL_DestroySurface(surface);
    return ok;
}

}  // namespace engine
