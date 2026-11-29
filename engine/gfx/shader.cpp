#include "engine/gfx/shader.h"

#include <optional>
#include <sstream>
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

std::optional<std::string> loadShaderSource(const std::string& path, int depth) {
    if (depth > 8) {
        logError("%s: #include nested too deeply", path.c_str());
        return std::nullopt;
    }
    const std::optional<std::string> text = readTextFile(path);
    if (!text) {
        return std::nullopt;
    }
    const std::string directory = path.substr(0, path.find_last_of("/\\") + 1);

    std::string out;
    out.reserve(text->size());
    std::istringstream lines(*text);
    std::string line;
    int lineNumber = 0;
    while (std::getline(lines, line)) {
        ++lineNumber;
        const std::size_t start = line.find_first_not_of(" \t");
        if (start == std::string::npos || line.compare(start, 9, "#include ") != 0) {
            out += line;
            out += '\n';
            continue;
        }
        const std::size_t open = line.find('"', start);
        const std::size_t close = open == std::string::npos ? std::string::npos : line.find('"', open + 1);
        if (close == std::string::npos) {
            logError("%s:%d: expected #include \"file\"", path.c_str(), lineNumber);
            return std::nullopt;
        }
        const std::optional<std::string> included =
            loadShaderSource(directory + line.substr(open + 1, close - open - 1), depth + 1);
        if (!included) {
            return std::nullopt;
        }
        // Errors inside the include report its own line numbers; the parent's resume after.
        out += "#line 1\n" + *included + "#line " + std::to_string(lineNumber + 1) + "\n";
    }
    return out;
}

bool Shader::loadFiles(const std::string& vertexPath, const std::string& fragmentPath) {
    const std::optional<std::string> vs = loadShaderSource(vertexPath);
    const std::optional<std::string> fs = loadShaderSource(fragmentPath);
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
