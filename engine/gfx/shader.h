#pragma once

#include <optional>
#include <string>

#include "engine/gfx/gl.h"
#include "engine/math/mat4.h"
#include "engine/math/vec.h"

namespace engine {

// A linked vertex + fragment program.
//
// build() and loadFiles() swap in the new program only if it compiles and links;
// otherwise they log the errors and keep the current program. This makes hot reload
// safe: a typo in a shader file never leaves the game without a working shader.
// Uniform locations can change after a rebuild, so look them up again afterwards.
class Shader {
public:
    Shader() = default;
    ~Shader();
    Shader(const Shader&) = delete;
    Shader& operator=(const Shader&) = delete;
    Shader(Shader&& other) noexcept;
    Shader& operator=(Shader&& other) noexcept;

    bool build(const char* vertexSource, const char* fragmentSource, const char* debugName);
    bool loadFiles(const std::string& vertexPath, const std::string& fragmentPath);

    void bind() const;
    GLint uniform(const char* name) const;  // -1 if the uniform isn't active
    bool valid() const { return program_ != 0; }

private:
    void destroy();

    GLuint program_ = 0;
};

// Reads a shader file, replacing each `#include "file"` line (path relative to the
// including file) with that file's contents. GLSL 330 has no includes of its own.
std::optional<std::string> loadShaderSource(const std::string& path, int depth = 0);

inline void setUniform(GLint location, int v) { gl::Uniform1i(location, v); }
inline void setUniform(GLint location, float v) { gl::Uniform1f(location, v); }
inline void setUniform(GLint location, Vec2 v) { gl::Uniform2f(location, v.x, v.y); }
inline void setUniform(GLint location, Vec3 v) { gl::Uniform3f(location, v.x, v.y, v.z); }
inline void setUniform(GLint location, Vec4 v) { gl::Uniform4f(location, v.x, v.y, v.z, v.w); }
// A uniform vec4 array (look it up as "name[0]"): `count` elements from `values`.
inline void setUniformArray(GLint location, const Vec4* values, int count) {
    gl::Uniform4fv(location, count, &values->x);
}
inline void setUniform(GLint location, const Mat4& m) { gl::UniformMatrix4fv(location, 1, 0, m.data()); }

}  // namespace engine
