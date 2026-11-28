#include "engine/platform/time.h"

#include <SDL3/SDL_timer.h>

namespace engine {

std::uint64_t nowNs() {
    return SDL_GetTicksNS();
}

}  // namespace engine
