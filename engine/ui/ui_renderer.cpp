#include "engine/ui/ui_renderer.h"

#include <cstddef>
#include <vector>

#include "engine/math/mat4.h"

namespace engine {
namespace {

const void* offsetPtr(std::size_t offset) {
    return reinterpret_cast<const void*>(offset);
}

}  // namespace

UiRenderer::~UiRenderer() {
    if (vao_) {
        gl::DeleteVertexArrays(1, &vao_);
        gl::DeleteBuffers(1, &vbo_);
        gl::DeleteBuffers(1, &ibo_);
    }
}

bool UiRenderer::load(const std::string& vertexPath, const std::string& fragmentPath) {
    shader_.loadFiles(vertexPath, fragmentPath);
    if (!shader_.valid()) return false;
    projection_ = shader_.uniform("uProjection");
    texture_ = shader_.uniform("uTexture");

    if (glyphs_.layers() == 0) {
        const std::vector<Rgba8> pixels = bakeGlyphs(builtinFont(), kGlyphTile);
        glyphs_.upload(kGlyphTile, BitmapFont::kGlyphCount, pixels.data(), TextureFilter::Pixel);
        batch_.setFont(&builtinFont(), &glyphs_, kGlyphTile);
    }
    if (!vao_) {
        gl::GenVertexArrays(1, &vao_);
        gl::GenBuffers(1, &vbo_);
        gl::GenBuffers(1, &ibo_);
        gl::BindVertexArray(vao_);
        gl::BindBuffer(gl::ARRAY_BUFFER, vbo_);
        constexpr auto stride = static_cast<GLsizei>(sizeof(UiVertex));
        gl::EnableVertexAttribArray(0);
        gl::VertexAttribPointer(0, 2, gl::FLOAT, 0, stride, offsetPtr(offsetof(UiVertex, position)));
        gl::EnableVertexAttribArray(2);
        gl::VertexAttribPointer(2, 4, gl::UNSIGNED_BYTE, 1, stride, offsetPtr(offsetof(UiVertex, color)));
        gl::EnableVertexAttribArray(3);
        gl::VertexAttribPointer(3, 2, gl::FLOAT, 0, stride, offsetPtr(offsetof(UiVertex, uv)));
        gl::EnableVertexAttribArray(4);
        gl::VertexAttribPointer(4, 1, gl::FLOAT, 0, stride, offsetPtr(offsetof(UiVertex, layer)));
        gl::BindBuffer(gl::ELEMENT_ARRAY_BUFFER, ibo_);  // stored in the VAO
        gl::BindVertexArray(0);
    }
    return true;
}

void UiRenderer::begin() {
    batch_.clear();
    batch_.setFont(&builtinFont(), &glyphs_, kGlyphTile);
}

void UiRenderer::render(int pixelWidth, int pixelHeight) {
    drawCalls_ = 0;
    if (!vao_ || batch_.draws().empty() || pixelWidth <= 0 || pixelHeight <= 0) return;

    gl::Disable(gl::DEPTH_TEST);
    gl::Disable(gl::CULL_FACE);
    gl::Enable(gl::BLEND);
    gl::BlendFunc(gl::SRC_ALPHA, gl::ONE_MINUS_SRC_ALPHA);

    shader_.bind();
    setUniform(projection_, orthographic(0.0f, static_cast<float>(pixelWidth), static_cast<float>(pixelHeight), 0.0f,
                                         -1.0f, 1.0f));
    setUniform(texture_, 0);

    // Stream this frame's quads: orphan the buffers and refill them.
    gl::BindVertexArray(vao_);
    gl::BindBuffer(gl::ARRAY_BUFFER, vbo_);
    gl::BufferData(gl::ARRAY_BUFFER, static_cast<GLsizeiptr>(batch_.vertices().size() * sizeof(UiVertex)),
                   batch_.vertices().data(), gl::STREAM_DRAW);
    gl::BufferData(gl::ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(batch_.indices().size() * sizeof(std::uint32_t)),
                   batch_.indices().data(), gl::STREAM_DRAW);

    for (const UiBatch::Draw& draw : batch_.draws()) {
        (draw.texture ? *draw.texture : glyphs_).bind(0);
        gl::DrawElements(gl::TRIANGLES, static_cast<GLsizei>(draw.indexCount), gl::UNSIGNED_INT,
                         offsetPtr(draw.firstIndex * sizeof(std::uint32_t)));
        ++drawCalls_;
    }
    gl::BindVertexArray(0);
    gl::Disable(gl::BLEND);
}

}  // namespace engine
