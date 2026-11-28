#include "engine/gfx/gl.h"

#include "engine/core/log.h"

namespace gl {

#define RPGLITE_GL_DEFINE(ret, name, params) PFN_##name name = nullptr;
RPGLITE_GL_FUNCTIONS(RPGLITE_GL_DEFINE)
#undef RPGLITE_GL_DEFINE

bool load(GetProcAddressFn getProc) {
    int missing = 0;
#define RPGLITE_GL_LOAD(ret, name, params)                              \
    name = reinterpret_cast<PFN_##name>(getProc("gl" #name));           \
    if (!name) {                                                        \
        engine::logError("missing OpenGL function gl%s", #name);        \
        ++missing;                                                      \
    }
    RPGLITE_GL_FUNCTIONS(RPGLITE_GL_LOAD)
#undef RPGLITE_GL_LOAD
    return missing == 0;
}

}  // namespace gl
