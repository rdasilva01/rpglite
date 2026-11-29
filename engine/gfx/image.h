#pragma once

#include <cstddef>
#include <vector>

#include "engine/gfx/color.h"

namespace engine {

// An RGBA image on the CPU, row 0 at the top.
struct Image {
    int width = 0;
    int height = 0;
    std::vector<Rgba8> pixels;  // width x height

    bool empty() const { return width <= 0 || height <= 0 || pixels.empty(); }
    const Rgba8& at(int x, int y) const { return pixels[static_cast<std::size_t>(y * width + x)]; }
};

// The image shrunk to width x height by averaging the source pixels each one covers (a
// box filter; also fine for ratios that aren't whole). Pure.
Image downscale(const Image& source, int width, int height);

// The largest part of the image with this aspect ratio (width / height), centered.
Image cropToAspect(const Image& source, float aspect);

}  // namespace engine
