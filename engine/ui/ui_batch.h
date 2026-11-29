#pragma once

#include <cstdint>
#include <string_view>
#include <vector>

#include "engine/gfx/color.h"
#include "engine/math/vec.h"
#include "engine/ui/font.h"

namespace engine {

class TextureArray;

// 24 bytes. Position in window pixels (y down). layer < 0: a flat color quad; otherwise
// the texel at (uv, layer) of the draw's texture array, multiplied by color.
struct UiVertex {
    Vec2 position;
    Vec2 uv;
    float layer;
    Rgba8 color;
};

// Axis-aligned rectangle in window pixels, y down.
struct UiRect {
    float x = 0.0f;
    float y = 0.0f;
    float w = 0.0f;
    float h = 0.0f;

    float right() const { return x + w; }
    float bottom() const { return y + h; }
    bool contains(float px, float py) const { return px >= x && px < x + w && py >= y && py < y + h; }
    UiRect inset(float d) const { return {x + d, y + d, w - 2.0f * d, h - 2.0f * d}; }
};

// The largest whole-number UI scale at which a design area of designWidth x
// designHeight UI pixels still fits the window (at least 1). The scale follows the
// window's size in real pixels, so high pixel density screens get a bigger scale.
int uiScaleToFit(int pixelWidth, int pixelHeight, int designWidth, int designHeight);

// CPU-side list of 2D quads for one frame of UI: filled rects, bordered panels, images
// from texture-array layers and bitmap-font text. Pure: no GL calls, so it's testable;
// UiRenderer uploads and draws it.
//
// Quads draw in the order they were added. Consecutive quads that use the same texture
// share a draw, and flat-color quads join whatever draw is current, so a frame needs one
// draw call per change of texture. Add things in passes (panels, then icons, then text)
// to keep the count low.
class UiBatch {
public:
    struct Draw {
        const TextureArray* texture = nullptr;  // null: only flat-color quads
        std::uint32_t firstIndex = 0;
        std::uint32_t indexCount = 0;
    };

    void clear();
    // The font for text() and its baked glyphs (bakeGlyphs layers, `glyphTile` px square).
    void setFont(const BitmapFont* font, const TextureArray* glyphs, int glyphTile);
    const BitmapFont& font() const { return *font_; }

    void rect(UiRect r, Rgba8 color);
    // Edges of `width` pixels inside r.
    void border(UiRect r, float width, Rgba8 color);
    // A filled rect with a border inside its edge.
    void panel(UiRect r, Rgba8 fill, Rgba8 borderColor, float borderWidth);
    // One layer of a texture array, tinted (white = as baked). uv in 0..1 of the layer.
    void image(const TextureArray* texture, int layer, UiRect r, Rgba8 tint = {255, 255, 255, 255},
               UiRect uv = {0.0f, 0.0f, 1.0f, 1.0f});
    // A line of text with its top-left corner at (x, y), rounded to whole pixels. Each font
    // pixel covers scale x scale screen pixels. '\n' starts a new line. Returns the width.
    float text(float x, float y, std::string_view text, int scale, Rgba8 color);
    // The same with a one-font-pixel outline all around, so it reads over the 3D world.
    float textOutlined(float x, float y, std::string_view text, int scale, Rgba8 color, Rgba8 outline);
    // Text size in screen pixels at this scale (measureText times scale).
    float textWidth(std::string_view text, int scale) const;
    float textHeight(std::string_view text, int scale) const;

    const std::vector<UiVertex>& vertices() const { return vertices_; }
    const std::vector<std::uint32_t>& indices() const { return indices_; }
    const std::vector<Draw>& draws() const { return draws_; }
    std::size_t quadCount() const { return vertices_.size() / 4; }

private:
    void quad(UiRect r, UiRect uv, float layer, Rgba8 color, const TextureArray* texture);

    const BitmapFont* font_ = &builtinFont();
    const TextureArray* glyphs_ = nullptr;
    int glyphTile_ = 16;
    std::vector<UiVertex> vertices_;
    std::vector<std::uint32_t> indices_;
    std::vector<Draw> draws_;
};

}  // namespace engine
