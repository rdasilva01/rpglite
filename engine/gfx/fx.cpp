#include "engine/gfx/fx.h"

#include <cstddef>

namespace engine {
namespace {

const void* offsetPtr(std::size_t offset) {
    return reinterpret_cast<const void*>(offset);
}

}  // namespace

void FxBatch::clear() {
    vertices_.clear();
    indices_.clear();
}

void FxBatch::quad(Vec3 a, Vec3 b, Vec3 c, Vec3 d, Rgba8 color) {
    quad(a, b, c, d, color, color, color, color);
}

void FxBatch::quad(Vec3 a, Vec3 b, Vec3 c, Vec3 d, Rgba8 ca, Rgba8 cb, Rgba8 cc, Rgba8 cd) {
    const auto first = static_cast<std::uint32_t>(vertices_.size());
    vertices_.push_back({a, ca});
    vertices_.push_back({b, cb});
    vertices_.push_back({c, cc});
    vertices_.push_back({d, cd});
    for (const std::uint32_t i : {0u, 1u, 2u, 0u, 2u, 3u}) indices_.push_back(first + i);
}

void FxBatch::square(Vec3 center, float size, Vec3 right, Vec3 up, Rgba8 color) {
    const Vec3 r = right * (0.5f * size), u = up * (0.5f * size);
    quad(center - r - u, center + r - u, center + r + u, center - r + u, color);
}

FxRenderer::~FxRenderer() {
    if (vao_) {
        gl::DeleteVertexArrays(1, &vao_);
        gl::DeleteBuffers(1, &vbo_);
        gl::DeleteBuffers(1, &ibo_);
    }
}

bool FxRenderer::load(const std::string& vertexPath, const std::string& fragmentPath) {
    shader_.loadFiles(vertexPath, fragmentPath);
    if (!shader_.valid()) return false;
    viewProj_ = shader_.uniform("uViewProj");
    fogColor_ = shader_.uniform("uFogColor");
    fogStart_ = shader_.uniform("uFogStart");
    fogEnd_ = shader_.uniform("uFogEnd");
    cameraPos_ = shader_.uniform("uCameraPos");
    if (!vao_) {
        gl::GenVertexArrays(1, &vao_);
        gl::GenBuffers(1, &vbo_);
        gl::GenBuffers(1, &ibo_);
        gl::BindVertexArray(vao_);
        gl::BindBuffer(gl::ARRAY_BUFFER, vbo_);
        constexpr auto stride = static_cast<GLsizei>(sizeof(FxVertex));
        gl::EnableVertexAttribArray(0);
        gl::VertexAttribPointer(0, 3, gl::FLOAT, 0, stride, offsetPtr(offsetof(FxVertex, position)));
        gl::EnableVertexAttribArray(2);
        gl::VertexAttribPointer(2, 4, gl::UNSIGNED_BYTE, 1, stride, offsetPtr(offsetof(FxVertex, color)));
        gl::BindBuffer(gl::ELEMENT_ARRAY_BUFFER, ibo_);  // stored in the VAO
        gl::BindVertexArray(0);
    }
    return true;
}

void FxRenderer::draw(const FxBatch& batch, const Frame& frame) {
    drawCalls_ = 0;
    if (!vao_ || batch.empty()) return;
    shader_.bind();
    setUniform(viewProj_, frame.viewProj);
    setUniform(fogColor_, frame.fogColor);
    setUniform(fogStart_, frame.fogStart);
    setUniform(fogEnd_, frame.fogEnd);
    setUniform(cameraPos_, frame.eye);

    gl::Enable(gl::BLEND);
    gl::BlendFunc(gl::SRC_ALPHA, gl::ONE_MINUS_SRC_ALPHA);
    gl::DepthMask(0);
    gl::Disable(gl::CULL_FACE);

    // Stream this frame's triangles: orphan the buffers and refill them.
    gl::BindVertexArray(vao_);
    gl::BindBuffer(gl::ARRAY_BUFFER, vbo_);
    gl::BufferData(gl::ARRAY_BUFFER, static_cast<GLsizeiptr>(batch.vertices().size() * sizeof(FxVertex)),
                   batch.vertices().data(), gl::STREAM_DRAW);
    gl::BufferData(gl::ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(batch.indices().size() * sizeof(std::uint32_t)),
                   batch.indices().data(), gl::STREAM_DRAW);
    gl::DrawElements(gl::TRIANGLES, static_cast<GLsizei>(batch.indices().size()), gl::UNSIGNED_INT, offsetPtr(0));
    ++drawCalls_;
    gl::BindVertexArray(0);

    gl::Enable(gl::CULL_FACE);
    gl::DepthMask(1);
    gl::Disable(gl::BLEND);
}

}  // namespace engine
