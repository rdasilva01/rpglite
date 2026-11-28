#pragma once

#include <string>
#include <vector>

#include "engine/gfx/mesh.h"

namespace rpg {

class Materials;

enum class GalleryPage {
    Materials,  // every material, each repeated 2x2 to show it tiles
    Patterns,   // rows = palettes, columns = patterns
};

// 2D views of the baked textures, laid out at the largest whole-pixel scale that fits
// the window. Every tile has a black frame and a label to show when hovered.
// Draw with an orthographic projection in window pixels (y down), with no culling.
class Gallery {
public:
    void build(GalleryPage page, const Materials& materials, int width, int height);
    void draw() const { mesh_.draw(); }

    // Label of the tile under (x, y) in window pixels, or nullptr if there's none.
    const std::string* labelAt(float x, float y) const;

private:
    struct Tile {
        float x0, y0, x1, y1;
        std::string label;
    };

    engine::Mesh mesh_;
    std::vector<Tile> tiles_;
};

}  // namespace rpg
