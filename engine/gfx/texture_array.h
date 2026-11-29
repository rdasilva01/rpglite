#pragma once

#include "engine/gfx/color.h"
#include "engine/gfx/gl.h"

namespace engine {

// A GL_TEXTURE_2D_ARRAY of square, same-size tiles: one layer per baked texture.
// Nearest filtering when magnified (crisp pixels), mipmapped when minified, repeat wrapping.
class TextureArray {
public:
    TextureArray() = default;
    ~TextureArray();
    TextureArray(const TextureArray&) = delete;
    TextureArray& operator=(const TextureArray&) = delete;

    // `pixels` holds `layers` images of size x size, back to back, each with row 0 at the
    // top. Mesh UVs follow the same convention (v = 0 is the image's top row).
    void upload(int size, int layers, const Rgba8* pixels);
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
