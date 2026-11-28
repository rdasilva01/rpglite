#pragma once

#include "engine/gfx/gl.h"
#include "engine/gfx/mesh_data.h"

namespace engine {

// Indexed triangle mesh on the GPU (VAO + vertex buffer + index buffer).
// Attribute locations: 0 = position, 1 = normal, 2 = color, 3 = uv, 4 = texture layer.
// Shaders must use these.
class Mesh {
public:
    Mesh() = default;
    ~Mesh();
    Mesh(const Mesh&) = delete;
    Mesh& operator=(const Mesh&) = delete;
    Mesh(Mesh&& other) noexcept;
    Mesh& operator=(Mesh&& other) noexcept;

    // Replaces any previous contents.
    void upload(const MeshData& data);
    void draw() const;
    void destroy();

    bool empty() const { return indexCount_ == 0; }

private:
    GLuint vao_ = 0;
    GLuint vbo_ = 0;
    GLuint ibo_ = 0;
    GLsizei indexCount_ = 0;
};

}  // namespace engine
