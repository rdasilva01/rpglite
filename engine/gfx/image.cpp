#include "engine/gfx/image.h"

#include <algorithm>
#include <cmath>

namespace engine {

Image downscale(const Image& source, int width, int height) {
    Image out;
    if (source.empty() || width <= 0 || height <= 0) return out;
    out.width = width;
    out.height = height;
    out.pixels.resize(static_cast<std::size_t>(width * height));
    const double sx = static_cast<double>(source.width) / width;
    const double sy = static_cast<double>(source.height) / height;
    for (int y = 0; y < height; ++y) {
        const int y0 = std::min(source.height - 1, static_cast<int>(std::floor(y * sy)));
        const int y1 = std::max(y0 + 1, std::min(source.height, static_cast<int>(std::floor((y + 1) * sy))));
        for (int x = 0; x < width; ++x) {
            const int x0 = std::min(source.width - 1, static_cast<int>(std::floor(x * sx)));
            const int x1 = std::max(x0 + 1, std::min(source.width, static_cast<int>(std::floor((x + 1) * sx))));
            unsigned r = 0, g = 0, b = 0, a = 0, n = 0;
            for (int py = y0; py < y1; ++py) {
                for (int px = x0; px < x1; ++px) {
                    const Rgba8& c = source.at(px, py);
                    r += c.r;
                    g += c.g;
                    b += c.b;
                    a += c.a;
                    ++n;
                }
            }
            out.pixels[static_cast<std::size_t>(y * width + x)] = {
                static_cast<std::uint8_t>((r + n / 2) / n), static_cast<std::uint8_t>((g + n / 2) / n),
                static_cast<std::uint8_t>((b + n / 2) / n), static_cast<std::uint8_t>((a + n / 2) / n)};
        }
    }
    return out;
}

Image cropToAspect(const Image& source, float aspect) {
    if (source.empty() || aspect <= 0.0f) return source;
    int w = source.width, h = source.height;
    if (static_cast<float>(w) / static_cast<float>(h) > aspect) {
        w = std::max(1, static_cast<int>(std::lround(static_cast<float>(h) * aspect)));
    } else {
        h = std::max(1, static_cast<int>(std::lround(static_cast<float>(w) / aspect)));
    }
    Image out;
    out.width = w;
    out.height = h;
    out.pixels.resize(static_cast<std::size_t>(w * h));
    const int ox = (source.width - w) / 2, oy = (source.height - h) / 2;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) out.pixels[static_cast<std::size_t>(y * w + x)] = source.at(ox + x, oy + y);
    }
    return out;
}

}  // namespace engine
