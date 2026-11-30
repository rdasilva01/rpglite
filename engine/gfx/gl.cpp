#include "engine/gfx/gl.h"

#include <string>
#include <unordered_set>

#include "engine/core/log.h"

namespace gl {

#define RPGLITE_GL_DEFINE(ret, name, params) PFN_##name name = nullptr;
RPGLITE_GL_FUNCTIONS(RPGLITE_GL_DEFINE)
RPGLITE_GL_OPTIONAL_FUNCTIONS(RPGLITE_GL_DEFINE)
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

    // Optional functions: try the core name, then the ARB extension name.
#define RPGLITE_GL_LOAD_OPTIONAL(ret, name, params)                                  \
    name = reinterpret_cast<PFN_##name>(getProc("gl" #name));                        \
    if (!name) {                                                                     \
        name = reinterpret_cast<PFN_##name>(getProc("gl" #name "ARB"));              \
    }
    RPGLITE_GL_OPTIONAL_FUNCTIONS(RPGLITE_GL_LOAD_OPTIONAL)
#undef RPGLITE_GL_LOAD_OPTIONAL

    return missing == 0;
}

namespace {

void RPGLITE_GLAPI onDebugMessage(GLenum, GLenum type, GLuint id, GLenum severity, GLsizei length,
                                  const GLchar* message, const void*) {
    if (severity == DEBUG_SEVERITY_NOTIFICATION) {
        return;
    }
    const char* level = severity == DEBUG_SEVERITY_HIGH     ? "high"
                        : severity == DEBUG_SEVERITY_MEDIUM ? "medium"
                                                            : "low";
    const std::string text(message, length > 0 ? static_cast<std::size_t>(length) : std::string(message).size());
    if (type == DEBUG_TYPE_PERFORMANCE) {
        // Advice, not a mistake (a frame read back for a screenshot or the menu's backdrop is
        // "synchronized" on purpose): logged as info, once per message id.
        static std::unordered_set<GLuint> seen;
        if (seen.insert(id).second) engine::logInfo("GL performance [%s] #%u: %s", level, id, text.c_str());
        return;
    }
    engine::logError("GL [%s] #%u: %s", level, id, text.c_str());
}

}  // namespace

bool enableDebugOutput() {
    if (!DebugMessageCallback) {
        return false;
    }
    Enable(DEBUG_OUTPUT);
    Enable(DEBUG_OUTPUT_SYNCHRONOUS);  // report on the offending call's stack
    DebugMessageCallback(&onDebugMessage, nullptr);
    return true;
}

}  // namespace gl
