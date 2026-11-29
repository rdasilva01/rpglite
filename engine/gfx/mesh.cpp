#include "engine/gfx/mesh.h"

#include <cstddef>
#include <utility>

namespace engine {
namespace {

const void* offsetPtr(std::size_t offset) {
    return reinterpret_cast<const void*>(offset);
}

constexpr VertexAttrib kLitVertexAttribs[] = {
    {0, 3, gl::FLOAT, false, offsetof(LitVertex, position)},
    {1, 3, gl::FLOAT, false, offsetof(LitVertex, normal)},
    {2, 4, gl::UNSIGNED_BYTE, true, offsetof(LitVertex, color)},
    {3, 2, gl::FLOAT, false, offsetof(LitVertex, uv)},
    {4, 1, gl::FLOAT, false, offsetof(LitVertex, layer)},
};

const VertexLayout kLitVertexLayout{static_cast<GLsizei>(sizeof(LitVertex)), kLitVertexAttribs};

constexpr VertexAttrib kSkinnedVertexAttribs[] = {
    {0, 3, gl::FLOAT, false, offsetof(SkinnedVertex, position)},
    {1, 3, gl::FLOAT, false, offsetof(SkinnedVertex, normal)},
    {2, 4, gl::UNSIGNED_BYTE, true, offsetof(SkinnedVertex, color)},
    {3, 2, gl::FLOAT, false, offsetof(SkinnedVertex, uv)},
    {4, 1, gl::FLOAT, false, offsetof(SkinnedVertex, layer)},
    {5, 4, gl::UNSIGNED_BYTE, false, offsetof(SkinnedVertex, bone)},
};

const VertexLayout kSkinnedVertexLayout{static_cast<GLsizei>(sizeof(SkinnedVertex)), kSkinnedVertexAttribs};

}  // namespace

const VertexLayout& litVertexLayout() {
    return kLitVertexLayout;
}

const VertexLayout& skinnedVertexLayout() {
    return kSkinnedVertexLayout;
}

Mesh::~Mesh() {
    destroy();
}

Mesh::Mesh(Mesh&& other) noexcept
    : vao_(std::exchange(other.vao_, 0)),
      vbo_(std::exchange(other.vbo_, 0)),
      ibo_(std::exchange(other.ibo_, 0)),
      indexCount_(std::exchange(other.indexCount_, 0)) {}

Mesh& Mesh::operator=(Mesh&& other) noexcept {
    if (this != &other) {
        destroy();
        vao_ = std::exchange(other.vao_, 0);
        vbo_ = std::exchange(other.vbo_, 0);
        ibo_ = std::exchange(other.ibo_, 0);
        indexCount_ = std::exchange(other.indexCount_, 0);
    }
    return *this;
}

void Mesh::upload(const void* vertices, std::size_t vertexCount, const VertexLayout& layout,
                  std::span<const std::uint32_t> indices) {
    destroy();  // fresh VAO, so no attribute from an older layout stays enabled
    gl::GenVertexArrays(1, &vao_);
    gl::GenBuffers(1, &vbo_);
    gl::GenBuffers(1, &ibo_);
    gl::BindVertexArray(vao_);

    gl::BindBuffer(gl::ARRAY_BUFFER, vbo_);
    gl::BufferData(gl::ARRAY_BUFFER, static_cast<GLsizeiptr>(vertexCount * static_cast<std::size_t>(layout.stride)),
                   vertices, gl::STATIC_DRAW);
    for (const VertexAttrib& attrib : layout.attribs) {
        gl::EnableVertexAttribArray(attrib.location);
        gl::VertexAttribPointer(attrib.location, attrib.components, attrib.type, attrib.normalized ? 1 : 0,
                                layout.stride, offsetPtr(attrib.offset));
    }

    // The element buffer binding is stored in the VAO, so bind it while the VAO is bound.
    gl::BindBuffer(gl::ELEMENT_ARRAY_BUFFER, ibo_);
    gl::BufferData(gl::ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(indices.size_bytes()), indices.data(),
                   gl::STATIC_DRAW);

    gl::BindVertexArray(0);
    indexCount_ = static_cast<GLsizei>(indices.size());
}

void Mesh::upload(const MeshData& data) {
    upload(data.vertices.data(), data.vertices.size(), litVertexLayout(), data.indices);
}

void Mesh::upload(const SkinnedMeshData& data) {
    upload(data.vertices.data(), data.vertices.size(), skinnedVertexLayout(), data.indices);
}

void Mesh::draw() const {
    if (indexCount_ == 0) {
        return;
    }
    gl::BindVertexArray(vao_);
    gl::DrawElements(gl::TRIANGLES, indexCount_, gl::UNSIGNED_INT, nullptr);
}

void Mesh::destroy() {
    if (vao_) {
        gl::DeleteVertexArrays(1, &vao_);
        gl::DeleteBuffers(1, &vbo_);
        gl::DeleteBuffers(1, &ibo_);
        vao_ = vbo_ = ibo_ = 0;
    }
    indexCount_ = 0;
}

}  // namespace engine
