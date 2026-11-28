#include "engine/gfx/mesh.h"

#include <cstddef>
#include <utility>

namespace engine {
namespace {

const void* offsetPtr(std::size_t offset) {
    return reinterpret_cast<const void*>(offset);
}

}  // namespace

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

void Mesh::upload(const MeshData& data) {
    if (!vao_) {
        gl::GenVertexArrays(1, &vao_);
        gl::GenBuffers(1, &vbo_);
        gl::GenBuffers(1, &ibo_);
    }
    gl::BindVertexArray(vao_);

    gl::BindBuffer(gl::ARRAY_BUFFER, vbo_);
    gl::BufferData(gl::ARRAY_BUFFER, static_cast<GLsizeiptr>(data.vertices.size() * sizeof(LitVertex)),
                   data.vertices.data(), gl::STATIC_DRAW);

    constexpr auto stride = static_cast<GLsizei>(sizeof(LitVertex));
    gl::EnableVertexAttribArray(0);
    gl::VertexAttribPointer(0, 3, gl::FLOAT, 0, stride, offsetPtr(offsetof(LitVertex, position)));
    gl::EnableVertexAttribArray(1);
    gl::VertexAttribPointer(1, 3, gl::FLOAT, 0, stride, offsetPtr(offsetof(LitVertex, normal)));
    gl::EnableVertexAttribArray(2);
    gl::VertexAttribPointer(2, 4, gl::UNSIGNED_BYTE, 1, stride, offsetPtr(offsetof(LitVertex, color)));
    gl::EnableVertexAttribArray(3);
    gl::VertexAttribPointer(3, 2, gl::FLOAT, 0, stride, offsetPtr(offsetof(LitVertex, uv)));
    gl::EnableVertexAttribArray(4);
    gl::VertexAttribPointer(4, 1, gl::FLOAT, 0, stride, offsetPtr(offsetof(LitVertex, layer)));

    // The element buffer binding is stored in the VAO, so bind it while the VAO is bound.
    gl::BindBuffer(gl::ELEMENT_ARRAY_BUFFER, ibo_);
    gl::BufferData(gl::ELEMENT_ARRAY_BUFFER,
                   static_cast<GLsizeiptr>(data.indices.size() * sizeof(std::uint32_t)), data.indices.data(),
                   gl::STATIC_DRAW);

    gl::BindVertexArray(0);
    indexCount_ = static_cast<GLsizei>(data.indices.size());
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
