#include "engine/gfx/shader.h"

#include <optional>
#include <utility>

#include "engine/core/file.h"
#include "engine/core/log.h"

namespace engine {
namespace {

std::string shaderLog(GLuint shader) {
    GLint length = 0;
    gl::GetShaderiv(shader, gl::INFO_LOG_LENGTH, &length);
    std::string text(length > 0 ? static_cast<std::size_t>(length) : 0, '\0');
    if (length > 0) {
        gl::GetShaderInfoLog(shader, length, nullptr, text.data());
    }
    return text;
}

std::string programLog(GLuint program) {
    GLint length = 0;
    gl::GetProgramiv(program, gl::INFO_LOG_LENGTH, &length);
    std::string text(length > 0 ? static_cast<std::size_t>(length) : 0, '\0');
    if (length > 0) {
        gl::GetProgramInfoLog(program, length, nullptr, text.data());
    }
    return text;
}

GLuint compileStage(GLenum stage, const char* source, const char* debugName) {
    const GLuint shader = gl::CreateShader(stage);
    gl::ShaderSource(shader, 1, &source, nullptr);
    gl::CompileShader(shader);
    GLint ok = 0;
    gl::GetShaderiv(shader, gl::COMPILE_STATUS, &ok);
    if (!ok) {
        logError("%s: %s shader failed to compile:\n%s", debugName,
                 stage == gl::VERTEX_SHADER ? "vertex" : "fragment", shaderLog(shader).c_str());
        gl::DeleteShader(shader);
        return 0;
    }
    return shader;
}

}  // namespace

Shader::~Shader() {
    destroy();
}

Shader::Shader(Shader&& other) noexcept : program_(std::exchange(other.program_, 0)) {}

Shader& Shader::operator=(Shader&& other) noexcept {
    if (this != &other) {
        destroy();
        program_ = std::exchange(other.program_, 0);
    }
    return *this;
}

bool Shader::build(const char* vertexSource, const char* fragmentSource, const char* debugName) {
    const GLuint vs = compileStage(gl::VERTEX_SHADER, vertexSource, debugName);
    const GLuint fs = vs ? compileStage(gl::FRAGMENT_SHADER, fragmentSource, debugName) : 0;
    if (!vs || !fs) {
        if (vs) gl::DeleteShader(vs);
        return false;
    }

    const GLuint program = gl::CreateProgram();
    gl::AttachShader(program, vs);
    gl::AttachShader(program, fs);
    gl::LinkProgram(program);
    gl::DeleteShader(vs);  // flagged for deletion; freed with the program
    gl::DeleteShader(fs);

    GLint ok = 0;
    gl::GetProgramiv(program, gl::LINK_STATUS, &ok);
    if (!ok) {
        logError("%s: link failed:\n%s", debugName, programLog(program).c_str());
        gl::DeleteProgram(program);
        return false;
    }

    destroy();
    program_ = program;
    return true;
}

bool Shader::loadFiles(const std::string& vertexPath, const std::string& fragmentPath) {
    const std::optional<std::string> vs = readTextFile(vertexPath);
    const std::optional<std::string> fs = readTextFile(fragmentPath);
    if (!vs || !fs) {
        return false;
    }
    return build(vs->c_str(), fs->c_str(), vertexPath.c_str());
}

void Shader::bind() const {
    gl::UseProgram(program_);
}

GLint Shader::uniform(const char* name) const {
    return gl::GetUniformLocation(program_, name);
}

void Shader::destroy() {
    if (program_) {
        gl::DeleteProgram(program_);
        program_ = 0;
    }
}

}  // namespace engine
