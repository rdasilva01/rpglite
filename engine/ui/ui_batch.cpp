#include "engine/ui/ui_batch.h"

#include <algorithm>
#include <cmath>

namespace engine {

int uiScaleToFit(int pixelWidth, int pixelHeight, int designWidth, int designHeight) {
    if (designWidth <= 0 || designHeight <= 0) return 1;
    return std::max(1, std::min(pixelWidth / designWidth, pixelHeight / designHeight));
}

void UiBatch::clear() {
    vertices_.clear();
    indices_.clear();
    draws_.clear();
}

void UiBatch::setFont(const BitmapFont* font, const TextureArray* glyphs, int glyphTile) {
    font_ = font ? font : &builtinFont();
    glyphs_ = glyphs;
    glyphTile_ = glyphTile;
}

void UiBatch::quad(UiRect r, UiRect uv, float layer, Rgba8 color, const TextureArray* texture) {
    if (r.w <= 0.0f || r.h <= 0.0f || color.a == 0) return;
    // A new draw only when this quad needs a texture other than the current draw's.
    if (draws_.empty() || (texture && draws_.back().texture && draws_.back().texture != texture)) {
        draws_.push_back({texture, static_cast<std::uint32_t>(indices_.size()), 0});
    } else if (texture && !draws_.back().texture) {
        draws_.back().texture = texture;
    }
    const auto base = static_cast<std::uint32_t>(vertices_.size());
    vertices_.push_back({{r.x, r.y}, {uv.x, uv.y}, layer, color});
    vertices_.push_back({{r.right(), r.y}, {uv.right(), uv.y}, layer, color});
    vertices_.push_back({{r.right(), r.bottom()}, {uv.right(), uv.bottom()}, layer, color});
    vertices_.push_back({{r.x, r.bottom()}, {uv.x, uv.bottom()}, layer, color});
    indices_.insert(indices_.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
    draws_.back().indexCount += 6;
}

void UiBatch::rect(UiRect r, Rgba8 color) {
    quad(r, {}, -1.0f, color, nullptr);
}

void UiBatch::border(UiRect r, float width, Rgba8 color) {
    rect({r.x, r.y, r.w, width}, color);
    rect({r.x, r.bottom() - width, r.w, width}, color);
    rect({r.x, r.y + width, width, r.h - 2.0f * width}, color);
    rect({r.right() - width, r.y + width, width, r.h - 2.0f * width}, color);
}

void UiBatch::panel(UiRect r, Rgba8 fill, Rgba8 borderColor, float borderWidth) {
    rect(r.inset(borderWidth), fill);
    border(r, borderWidth, borderColor);
}

void UiBatch::image(const TextureArray* texture, int layer, UiRect r, Rgba8 tint, UiRect uv) {
    quad(r, uv, static_cast<float>(layer), tint, texture);
}

float UiBatch::text(float x, float y, std::string_view text, int scale, Rgba8 color) {
    const BitmapFont& font = *font_;
    const auto s = static_cast<float>(scale);
    const float left = std::round(x);
    float penX = left, penY = std::round(y), widest = 0.0f;
    const float tile = static_cast<float>(glyphTile_);
    for (const char c : text) {
        if (c == '\n') {
            widest = std::max(widest, penX - left - s * static_cast<float>(font.spacing));
            penX = left;
            penY += s * static_cast<float>(font.lineHeight);
            continue;
        }
        const int width = font.width(c);
        if (c != ' ') {
            const UiRect r{penX, penY, s * static_cast<float>(width), s * static_cast<float>(font.height)};
            const UiRect uv{0.0f, 0.0f, static_cast<float>(width) / tile, static_cast<float>(font.height) / tile};
            quad(r, uv, static_cast<float>(BitmapFont::glyphIndex(c)), color, glyphs_);
        }
        penX += s * static_cast<float>(width + font.spacing);
    }
    widest = std::max(widest, penX - left - (text.empty() ? 0.0f : s * static_cast<float>(font.spacing)));
    return widest;
}

float UiBatch::textOutlined(float x, float y, std::string_view text, int scale, Rgba8 color, Rgba8 outline) {
    const auto s = static_cast<float>(scale);
    for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
            if (dx != 0 || dy != 0) {
                this->text(x + s * static_cast<float>(dx), y + s * static_cast<float>(dy), text, scale, outline);
            }
        }
    }
    return this->text(x, y, text, scale, color);
}

float UiBatch::textWidth(std::string_view text, int scale) const {
    return static_cast<float>(measureText(*font_, text).width * scale);
}

float UiBatch::textHeight(std::string_view text, int scale) const {
    return static_cast<float>(measureText(*font_, text).height * scale);
}

}  // namespace engine
