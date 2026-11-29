#include "engine/platform/paths.h"

#include <SDL3/SDL.h>

#include "engine/core/log.h"

namespace engine {

std::string userDataDir(const char* org, const char* app) {
    char* path = SDL_GetPrefPath(org, app);
    if (!path) {
        logError("no user data directory: %s", SDL_GetError());
        return {};
    }
    std::string dir = path;
    SDL_free(path);
    return dir;
}

}  // namespace engine
