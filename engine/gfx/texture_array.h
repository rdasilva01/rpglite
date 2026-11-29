#pragma once

#include "engine/gfx/color.h"
#include "engine/gfx/gl.h"

namespace engine {

// How a texture array is sampled.
enum class TextureFilter {
    // Nearest when magnified (crisp pixels), trilinear mipmaps when minified, repeat
    // wrapping. For textures on 3D surfaces.
    Mipmapped,
    // Nearest always, no mipmaps, clamped edges. For pixel art drawn at whole-number
    // scales (UI icons and glyphs).
    Pixel,
};

// A GL_TEXTURE_2D_ARRAY of square, same-size tiles: one layer per baked texture.
class TextureArray {
public:
    TextureArray() = default;
    ~TextureArray();
    TextureArray(const TextureArray&) = delete;
    TextureArray& operator=(const TextureArray&) = delete;

    // `pixels` holds `layers` images of size x size, back to back, each with row 0 at the
    // top. Mesh UVs follow the same convention (v = 0 is the image's top row).
    void upload(int size, int layers, const Rgba8* pixels, TextureFilter filter = TextureFilter::Mipmapped);
    void bind(int unit) const;
    void destroy();

    int size() const { return size_; }
    int layers() const { return layers_; }

private:
    GLuint id_ = 0;
    int size_ = 0;
    int layers_ = 0;
};

}  // namespace engine
