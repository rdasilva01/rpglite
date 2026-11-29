#include "engine/gfx/texture_array.h"

namespace engine {

TextureArray::~TextureArray() {
    destroy();
}

void TextureArray::upload(int size, int layers, const Rgba8* pixels) {
    if (!id_) {
        gl::GenTextures(1, &id_);
    }
    gl::BindTexture(gl::TEXTURE_2D_ARRAY, id_);
    gl::PixelStorei(gl::UNPACK_ALIGNMENT, 1);
    gl::TexImage3D(gl::TEXTURE_2D_ARRAY, 0, static_cast<GLint>(gl::RGBA8), size, size, layers, 0, gl::RGBA,
                   gl::UNSIGNED_BYTE, pixels);
    // Crisp pixels up close (nearest when magnified); smooth mipmaps in the distance so
    // far terrain doesn't shimmer.
    gl::GenerateMipmap(gl::TEXTURE_2D_ARRAY);
    gl::TexParameteri(gl::TEXTURE_2D_ARRAY, gl::TEXTURE_MIN_FILTER, static_cast<GLint>(gl::LINEAR_MIPMAP_LINEAR));
    gl::TexParameteri(gl::TEXTURE_2D_ARRAY, gl::TEXTURE_MAG_FILTER, static_cast<GLint>(gl::NEAREST));
    gl::TexParameteri(gl::TEXTURE_2D_ARRAY, gl::TEXTURE_WRAP_S, static_cast<GLint>(gl::REPEAT));
    gl::TexParameteri(gl::TEXTURE_2D_ARRAY, gl::TEXTURE_WRAP_T, static_cast<GLint>(gl::REPEAT));
    size_ = size;
    layers_ = layers;
}

void TextureArray::bind(int unit) const {
    gl::ActiveTexture(gl::TEXTURE0 + static_cast<GLenum>(unit));
    gl::BindTexture(gl::TEXTURE_2D_ARRAY, id_);
}

void TextureArray::destroy() {
    if (id_) {
        gl::DeleteTextures(1, &id_);
        id_ = 0;
    }
    size_ = 0;
    layers_ = 0;
}

}  // namespace engine
