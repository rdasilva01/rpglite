#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

#include "engine/gfx/gl.h"
#include "engine/gfx/mesh_data.h"
#include "engine/gfx/skinned_mesh.h"

namespace engine {

struct VertexAttrib {
    GLuint location;
    GLint components;
    GLenum type;
    bool normalized;
    std::uint32_t offset;
};

struct VertexLayout {
    GLsizei stride;
    std::span<const VertexAttrib> attribs;
};

// LitVertex attribute locations: 0 = position, 1 = normal, 2 = color, 3 = uv,
// 4 = texture layer. Shaders drawing MeshData must use these.
const VertexLayout& litVertexLayout();
// SkinnedVertex: the LitVertex locations, plus 5 = (bone, flags, bone2, weight) as four
// unnormalized bytes.
const VertexLayout& skinnedVertexLayout();

// Indexed triangle mesh on the GPU (VAO + vertex buffer + index buffer), in any vertex
// format described by a VertexLayout.
class Mesh {
public:
    Mesh() = default;
    ~Mesh();
    Mesh(const Mesh&) = delete;
    Mesh& operator=(const Mesh&) = delete;
    Mesh(Mesh&& other) noexcept;
    Mesh& operator=(Mesh&& other) noexcept;

    // Replaces any previous contents.
    void upload(const void* vertices, std::size_t vertexCount, const VertexLayout& layout,
                std::span<const std::uint32_t> indices);
    void upload(const MeshData& data);
    void upload(const SkinnedMeshData& data);
    void draw() const;
    void destroy();

    bool empty() const { return indexCount_ == 0; }
    GLsizei indexCount() const { return indexCount_; }

private:
    GLuint vao_ = 0;
    GLuint vbo_ = 0;
    GLuint ibo_ = 0;
    GLsizei indexCount_ = 0;
};

}  // namespace engine
