#include "engine/platform/screenshot.h"

#include <SDL3/SDL.h>

#include <cstring>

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

Image readFrame(int width, int height) {
    Image image;
    if (width <= 0 || height <= 0) return image;
    image.width = width;
    image.height = height;
    image.pixels.resize(static_cast<std::size_t>(width * height));
    gl::PixelStorei(gl::PACK_ALIGNMENT, 1);
    gl::ReadPixels(0, 0, width, height, gl::RGBA, gl::UNSIGNED_BYTE, image.pixels.data());
    // GL's rows run bottom to top.
    std::vector<Rgba8> row(static_cast<std::size_t>(width));
    for (int y = 0; y < height / 2; ++y) {
        Rgba8* a = image.pixels.data() + static_cast<std::size_t>(y * width);
        Rgba8* b = image.pixels.data() + static_cast<std::size_t>((height - 1 - y) * width);
        std::memcpy(row.data(), a, row.size() * sizeof(Rgba8));
        std::memcpy(a, b, row.size() * sizeof(Rgba8));
        std::memcpy(b, row.data(), row.size() * sizeof(Rgba8));
    }
    for (Rgba8& p : image.pixels) p.a = 255;
    return image;
}

bool savePng(const std::string& path, const Image& image) {
    if (image.empty()) return false;
    SDL_Surface* surface = SDL_CreateSurfaceFrom(image.width, image.height, SDL_PIXELFORMAT_RGBA32,
                                                 const_cast<Rgba8*>(image.pixels.data()), image.width * 4);
    if (!surface) return false;
    const bool ok = SDL_SavePNG(surface, path.c_str());
    if (!ok) logError("cannot save %s: %s", path.c_str(), SDL_GetError());
    SDL_DestroySurface(surface);
    return ok;
}

Image loadPng(const std::string& path) {
    Image image;
    SDL_Surface* loaded = SDL_LoadPNG(path.c_str());
    if (!loaded) return image;
    SDL_Surface* rgba = SDL_ConvertSurface(loaded, SDL_PIXELFORMAT_RGBA32);
    SDL_DestroySurface(loaded);
    if (!rgba) return image;
    image.width = rgba->w;
    image.height = rgba->h;
    image.pixels.resize(static_cast<std::size_t>(rgba->w * rgba->h));
    const auto* src = static_cast<const unsigned char*>(rgba->pixels);
    for (int y = 0; y < rgba->h; ++y) {
        std::memcpy(image.pixels.data() + static_cast<std::size_t>(y * rgba->w), src + y * rgba->pitch,
                    static_cast<std::size_t>(rgba->w) * 4);
    }
    SDL_DestroySurface(rgba);
    return image;
}

}  // namespace engine
