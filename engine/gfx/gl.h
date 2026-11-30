#pragma once

// Minimal hand-written OpenGL 3.3 core loader.
//
// Only the functions listed in RPGLITE_GL_FUNCTIONS (required) and
// RPGLITE_GL_OPTIONAL_FUNCTIONS (may be null) exist. To use another GL function, add one
// line to a list. Functions and constants live in namespace gl without the "gl"/"GL_"
// prefix: glClear(GL_COLOR_BUFFER_BIT) is written gl::Clear(gl::COLOR_BUFFER_BIT).
// Never include <GL/gl.h> or SDL_opengl.h alongside this header. Avoid constant names
// that windows.h defines as macros (TRUE, FALSE, NO_ERROR, DELETE); pass 0/1 for GLboolean.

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

using GLDEBUGPROC = void(RPGLITE_GLAPI*)(GLenum source, GLenum type, GLuint id, GLenum severity, GLsizei length,
                                         const GLchar* message, const void* userParam);

// X(return type, name without "gl" prefix, parameter list)
#define RPGLITE_GL_FUNCTIONS(X)                                                                         \
    /* state */                                                                                         \
    X(void, Viewport, (GLint x, GLint y, GLsizei width, GLsizei height))                                \
    X(void, ClearColor, (GLfloat r, GLfloat g, GLfloat b, GLfloat a))                                   \
    X(void, Clear, (GLbitfield mask))                                                                   \
    X(void, Enable, (GLenum cap))                                                                       \
    X(void, Disable, (GLenum cap))                                                                      \
    X(void, CullFace, (GLenum mode))                                                                    \
    X(void, DepthFunc, (GLenum func))                                                                   \
    X(void, DepthMask, (GLboolean flag))                                                                \
    X(void, PolygonOffset, (GLfloat factor, GLfloat units))                                             \
    X(void, BlendFunc, (GLenum sfactor, GLenum dfactor))                                                \
    X(const GLubyte*, GetString, (GLenum name))                                                         \
    X(GLenum, GetError, (void))                                                                         \
    X(void, PixelStorei, (GLenum pname, GLint param))                                                   \
    X(void, ReadPixels, (GLint x, GLint y, GLsizei width, GLsizei height, GLenum format, GLenum type,   \
                         void* pixels))                                                                 \
    /* shaders */                                                                                       \
    X(GLuint, CreateShader, (GLenum type))                                                              \
    X(void, ShaderSource, (GLuint shader, GLsizei count, const GLchar* const* string, const GLint* length)) \
    X(void, CompileShader, (GLuint shader))                                                             \
    X(void, GetShaderiv, (GLuint shader, GLenum pname, GLint* params))                                  \
    X(void, GetShaderInfoLog, (GLuint shader, GLsizei bufSize, GLsizei* length, GLchar* infoLog))       \
    X(void, DeleteShader, (GLuint shader))                                                              \
    X(GLuint, CreateProgram, (void))                                                                    \
    X(void, AttachShader, (GLuint program, GLuint shader))                                              \
    X(void, LinkProgram, (GLuint program))                                                              \
    X(void, GetProgramiv, (GLuint program, GLenum pname, GLint* params))                                \
    X(void, GetProgramInfoLog, (GLuint program, GLsizei bufSize, GLsizei* length, GLchar* infoLog))     \
    X(void, DeleteProgram, (GLuint program))                                                            \
    X(void, UseProgram, (GLuint program))                                                               \
    X(GLint, GetUniformLocation, (GLuint program, const GLchar* name))                                  \
    X(void, Uniform1i, (GLint location, GLint v0))                                                      \
    X(void, Uniform1f, (GLint location, GLfloat v0))                                                    \
    X(void, Uniform2f, (GLint location, GLfloat v0, GLfloat v1))                                        \
    X(void, Uniform3f, (GLint location, GLfloat v0, GLfloat v1, GLfloat v2))                            \
    X(void, Uniform4f, (GLint location, GLfloat v0, GLfloat v1, GLfloat v2, GLfloat v3))                \
    X(void, Uniform4fv, (GLint location, GLsizei count, const GLfloat* value))                          \
    X(void, UniformMatrix4fv, (GLint location, GLsizei count, GLboolean transpose, const GLfloat* value)) \
    /* buffers and vertex arrays */                                                                     \
    X(void, GenVertexArrays, (GLsizei n, GLuint* arrays))                                               \
    X(void, DeleteVertexArrays, (GLsizei n, const GLuint* arrays))                                      \
    X(void, BindVertexArray, (GLuint array))                                                            \
    X(void, GenBuffers, (GLsizei n, GLuint* buffers))                                                   \
    X(void, DeleteBuffers, (GLsizei n, const GLuint* buffers))                                          \
    X(void, BindBuffer, (GLenum target, GLuint buffer))                                                 \
    X(void, BufferData, (GLenum target, GLsizeiptr size, const void* data, GLenum usage))               \
    X(void, EnableVertexAttribArray, (GLuint index))                                                    \
    X(void, VertexAttribPointer, (GLuint index, GLint size, GLenum type, GLboolean normalized,          \
                                  GLsizei stride, const void* pointer))                                 \
    X(void, DrawElements, (GLenum mode, GLsizei count, GLenum type, const void* indices))               \
    /* textures */                                                                                      \
    X(void, GenTextures, (GLsizei n, GLuint* textures))                                                 \
    X(void, DeleteTextures, (GLsizei n, const GLuint* textures))                                        \
    X(void, BindTexture, (GLenum target, GLuint texture))                                               \
    X(void, ActiveTexture, (GLenum texture))                                                            \
    X(void, TexParameteri, (GLenum target, GLenum pname, GLint param))                                  \
    X(void, GenerateMipmap, (GLenum target))                                                            \
    X(void, TexImage3D, (GLenum target, GLint level, GLint internalformat, GLsizei width, GLsizei height, \
                         GLsizei depth, GLint border, GLenum format, GLenum type, const void* pixels))

// Not in core 3.3; null when the driver lacks them.
#define RPGLITE_GL_OPTIONAL_FUNCTIONS(X) \
    X(void, DebugMessageCallback, (GLDEBUGPROC callback, const void* userParam))

namespace gl {

using ProcAddress = void (*)();
using GetProcAddressFn = ProcAddress (*)(const char* name);

#define RPGLITE_GL_DECLARE(ret, name, params)        \
    using PFN_##name = ret(RPGLITE_GLAPI*) params;   \
    extern PFN_##name name;
RPGLITE_GL_FUNCTIONS(RPGLITE_GL_DECLARE)
RPGLITE_GL_OPTIONAL_FUNCTIONS(RPGLITE_GL_DECLARE)
#undef RPGLITE_GL_DECLARE

// Looks up every listed function for the current context. Returns false, after
// logging each missing name, if any required function couldn't be found.
bool load(GetProcAddressFn getProc);

// Routes driver warnings and errors to the log. Needs a debug context and
// DebugMessageCallback; returns false if they aren't available.
bool enableDebugOutput();

// clang-format off
inline constexpr GLbitfield DEPTH_BUFFER_BIT = 0x00000100;
inline constexpr GLbitfield COLOR_BUFFER_BIT = 0x00004000;

inline constexpr GLenum TRIANGLES        = 0x0004;
inline constexpr GLenum LESS             = 0x0201;
inline constexpr GLenum SRC_ALPHA        = 0x0302;
inline constexpr GLenum ONE_MINUS_SRC_ALPHA = 0x0303;
inline constexpr GLenum BLEND            = 0x0BE2;
inline constexpr GLenum LEQUAL           = 0x0203;
inline constexpr GLenum FRONT            = 0x0404;
inline constexpr GLenum BACK             = 0x0405;
inline constexpr GLenum CULL_FACE        = 0x0B44;
inline constexpr GLenum DEPTH_TEST       = 0x0B71;
inline constexpr GLenum POLYGON_OFFSET_FILL = 0x8037;
inline constexpr GLenum UNPACK_ALIGNMENT = 0x0CF5;
inline constexpr GLenum PACK_ALIGNMENT   = 0x0D05;
inline constexpr GLenum NEAREST          = 0x2600;
inline constexpr GLenum LINEAR           = 0x2601;
inline constexpr GLenum LINEAR_MIPMAP_LINEAR = 0x2703;
inline constexpr GLenum TEXTURE_MAG_FILTER = 0x2800;
inline constexpr GLenum TEXTURE_MIN_FILTER = 0x2801;
inline constexpr GLenum TEXTURE_WRAP_S   = 0x2802;
inline constexpr GLenum TEXTURE_WRAP_T   = 0x2803;
inline constexpr GLenum REPEAT           = 0x2901;
inline constexpr GLenum CLAMP_TO_EDGE    = 0x812F;
inline constexpr GLenum RGBA8            = 0x8058;
inline constexpr GLenum TEXTURE0         = 0x84C0;
inline constexpr GLenum TEXTURE_2D_ARRAY = 0x8C1A;
inline constexpr GLenum UNSIGNED_BYTE    = 0x1401;
inline constexpr GLenum UNSIGNED_INT     = 0x1405;
inline constexpr GLenum FLOAT            = 0x1406;
inline constexpr GLenum RGBA             = 0x1908;

inline constexpr GLenum VENDOR                   = 0x1F00;
inline constexpr GLenum RENDERER                 = 0x1F01;
inline constexpr GLenum VERSION                  = 0x1F02;
inline constexpr GLenum SHADING_LANGUAGE_VERSION = 0x8B8C;

inline constexpr GLenum ARRAY_BUFFER         = 0x8892;
inline constexpr GLenum ELEMENT_ARRAY_BUFFER = 0x8893;
inline constexpr GLenum STREAM_DRAW          = 0x88E0;
inline constexpr GLenum STATIC_DRAW          = 0x88E4;

inline constexpr GLenum FRAGMENT_SHADER = 0x8B30;
inline constexpr GLenum VERTEX_SHADER   = 0x8B31;
inline constexpr GLenum COMPILE_STATUS  = 0x8B81;
inline constexpr GLenum LINK_STATUS     = 0x8B82;
inline constexpr GLenum INFO_LOG_LENGTH = 0x8B84;

inline constexpr GLenum DEBUG_OUTPUT_SYNCHRONOUS    = 0x8242;
inline constexpr GLenum DEBUG_TYPE_PERFORMANCE      = 0x8250;
inline constexpr GLenum DEBUG_SEVERITY_NOTIFICATION = 0x826B;
inline constexpr GLenum DEBUG_SEVERITY_HIGH         = 0x9146;
inline constexpr GLenum DEBUG_SEVERITY_MEDIUM       = 0x9147;
inline constexpr GLenum DEBUG_SEVERITY_LOW          = 0x9148;
inline constexpr GLenum DEBUG_OUTPUT                = 0x92E0;
// clang-format on

}  // namespace gl
