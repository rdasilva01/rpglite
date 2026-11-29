#pragma once

#include <string>

#include "engine/gfx/gl.h"
#include "engine/gfx/shader.h"
#include "engine/gfx/texture_array.h"
#include "engine/ui/font.h"
#include "engine/ui/ui_batch.h"

namespace engine {

// Draws a UiBatch over the frame: one streamed vertex buffer, one draw call per
// UiBatch::Draw. Owns the built-in font's glyph texture.
//
// Per frame: begin(), add to batch(), then render(width, height) after the 3D scene.
class UiRenderer {
public:
    UiRenderer() = default;
    ~UiRenderer();
    UiRenderer(const UiRenderer&) = delete;
    UiRenderer& operator=(const UiRenderer&) = delete;

    // Bakes the font and loads the UI shader (shaders/ui.vert + ui.frag). Call again to
    // reload the shader; on failure the old one stays. Returns false if there is no
    // working shader.
    bool load(const std::string& vertexPath, const std::string& fragmentPath);

    void begin();  // clears the batch
    UiBatch& batch() { return batch_; }
    const BitmapFont& font() const { return builtinFont(); }

    // Draws the batch in window pixels (y down) with alpha blending, no depth test and no
    // culling. Leaves blending and depth testing off.
    void render(int pixelWidth, int pixelHeight);
    int lastDrawCalls() const { return drawCalls_; }

private:
    static constexpr int kGlyphTile = 16;

    Shader shader_;
    GLint projection_ = -1;
    GLint texture_ = -1;
    TextureArray glyphs_;
    GLuint vao_ = 0, vbo_ = 0, ibo_ = 0;
    UiBatch batch_;
    int drawCalls_ = 0;
};

}  // namespace engine
