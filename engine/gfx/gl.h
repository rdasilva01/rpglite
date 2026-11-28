#pragma once

// Minimal hand-written OpenGL 3.3 core loader.
//
// Only the functions listed in RPGLITE_GL_FUNCTIONS exist. To use another GL function,
// add one line to that list. Functions and constants live in namespace gl without the
// "gl"/"GL_" prefix: glClear(GL_COLOR_BUFFER_BIT) is written gl::Clear(gl::COLOR_BUFFER_BIT).
// Never include <GL/gl.h> or SDL_opengl.h alongside this header. Avoid constant names
// that windows.h defines as macros (TRUE, FALSE, NO_ERROR, DELETE).

#include <cstddef>

using GLenum = unsigned int;
using GLuint = unsigned int;
using GLint = int;
using GLsizei = int;
using GLfloat = float;
using GLbitfield = unsigned int;
using GLboolean = unsigned char;
using GLchar = char;
using GLubyte = unsigned char;
using GLsizeiptr = std::ptrdiff_t;
using GLintptr = std::ptrdiff_t;

#if defined(_WIN32)
#define RPGLITE_GLAPI __stdcall
#else
#define RPGLITE_GLAPI
#endif

// X(return type, name without "gl" prefix, parameter list)
#define RPGLITE_GL_FUNCTIONS(X)                                            \
    X(void, Viewport, (GLint x, GLint y, GLsizei width, GLsizei height))   \
    X(void, ClearColor, (GLfloat r, GLfloat g, GLfloat b, GLfloat a))      \
    X(void, Clear, (GLbitfield mask))                                      \
    X(const GLubyte*, GetString, (GLenum name))                            \
    X(GLenum, GetError, (void))

namespace gl {

using ProcAddress = void (*)();
using GetProcAddressFn = ProcAddress (*)(const char* name);

#define RPGLITE_GL_DECLARE(ret, name, params)        \
    using PFN_##name = ret(RPGLITE_GLAPI*) params;   \
    extern PFN_##name name;
RPGLITE_GL_FUNCTIONS(RPGLITE_GL_DECLARE)
#undef RPGLITE_GL_DECLARE

// Looks up every listed function for the current context. Returns false, after
// logging each missing name, if any function couldn't be found.
bool load(GetProcAddressFn getProc);

inline constexpr GLbitfield DEPTH_BUFFER_BIT = 0x00000100;
inline constexpr GLbitfield COLOR_BUFFER_BIT = 0x00004000;

inline constexpr GLenum VENDOR = 0x1F00;
inline constexpr GLenum RENDERER = 0x1F01;
inline constexpr GLenum VERSION = 0x1F02;
inline constexpr GLenum SHADING_LANGUAGE_VERSION = 0x8B8C;

}  // namespace gl
