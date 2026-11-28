#include "game/gallery.h"

#include <algorithm>

#include "engine/gfx/mesh_data.h"
#include "engine/proc/material_library.h"
#include "game/materials.h"
#include "game/palette.h"

namespace rpg {
namespace {

constexpr int kMargin = 12;
constexpr int kGap = 6;
constexpr int kFrame = 2;
constexpr int kMaxScale = 8;

// Grid placement in window pixels.
struct Grid {
    int cols = 1;
    int rows = 1;
    int cell = 32;  // tile size on screen, in pixels
    int originX = 0;
    int originY = 0;
};

bool fits(int cols, int rows, int cell, int width, int height) {
    return cols * (cell + kGap) - kGap + 2 * kMargin <= width && rows * (cell + kGap) - kGap + 2 * kMargin <= height;
}

void center(Grid& grid, int width, int height) {
    grid.originX = std::max(kMargin, (width - (grid.cols * (grid.cell + kGap) - kGap)) / 2);
    grid.originY = std::max(kMargin, (height - (grid.rows * (grid.cell + kGap) - kGap)) / 2);
}

// Fixed columns and rows: the largest whole-number scale that fits.
Grid fixedGrid(int cols, int rows, int texels, int width, int height) {
    Grid grid{cols, rows, texels, 0, 0};
    for (int scale = kMaxScale; scale >= 1; --scale) {
        if (fits(cols, rows, texels * scale, width, height)) {
            grid.cell = texels * scale;
            break;
        }
    }
    center(grid, width, height);
    return grid;
}

// `count` items that wrap into rows: the largest scale whose wrapped grid fits.
Grid flowGrid(int count, int texels, int width, int height) {
    Grid grid{count, 1, texels, 0, 0};
    for (int scale = kMaxScale; scale >= 1; --scale) {
        const int cell = texels * scale;
        const int cols = std::max(1, (width - 2 * kMargin + kGap) / (cell + kGap));
        const int rows = (count + cols - 1) / cols;
        grid = {std::min(cols, count), rows, cell, 0, 0};
        if (fits(grid.cols, rows, cell, width, height)) {
            break;
        }
    }
    center(grid, width, height);
    return grid;
}

// Quad in window pixels (y down): bottom-left, bottom-right, top-right, top-left.
void addRect(engine::MeshData& mesh, float x0, float y0, float x1, float y1, const engine::Surface& surface) {
    mesh.addQuad({x0, y1, 0}, {x1, y1, 0}, {x1, y0, 0}, {x0, y0, 0}, surface);
}

std::string describePalette(const engine::NamedPalette& palette) {
    std::string text = "palette " + palette.name + ":";
    for (const std::string& name : palette.colorNames) {
        text += " " + name;
    }
    return text;
}

}  // namespace

void Gallery::build(GalleryPage page, const Materials& materials, int width, int height) {
    const engine::MaterialLibrary& library = materials.library();
    const int tile = library.tileSize;
    const engine::Surface frame = engine::flatSurface(engine::toRgba8(color(Pal::Black)));

    engine::MeshData mesh;
    tiles_.clear();
    const auto addTile = [&](const Grid& grid, int col, int row, int layer, int repeats, std::string label) {
        const auto x0 = static_cast<float>(grid.originX + col * (grid.cell + kGap));
        const auto y0 = static_cast<float>(grid.originY + row * (grid.cell + kGap));
        const float x1 = x0 + static_cast<float>(grid.cell);
        const float y1 = y0 + static_cast<float>(grid.cell);
        addRect(mesh, x0 - kFrame, y0 - kFrame, x1 + kFrame, y1 + kFrame, frame);
        addRect(mesh, x0, y0, x1, y1, engine::texturedSurface(layer, static_cast<float>(grid.cell) / repeats));
        tiles_.push_back({x0, y0, x1, y1, std::move(label)});
    };

    if (page == GalleryPage::Materials) {
        constexpr int kRepeats = 2;
        const int count = static_cast<int>(library.materials.size());
        const Grid grid = flowGrid(count, tile * kRepeats, width, height);
        for (int i = 0; i < count; ++i) {
            const engine::TextureRecipe& recipe = library.materials[static_cast<std::size_t>(i)];
            const engine::NamedPalette* palette = nullptr;
            for (const engine::NamedPalette& p : library.palettes) {
                if (p.name == recipe.paletteName) palette = &p;
            }
            std::string label = "material " + recipe.name;
            if (palette) label += "  |  " + describePalette(*palette);
            addTile(grid, i % grid.cols, i / grid.cols, i, kRepeats, std::move(label));
        }
    } else {
        const int cols = engine::kPatternKindCount;
        const int rows = static_cast<int>(library.palettes.size());
        const Grid grid = fixedGrid(cols, rows, tile, width, height);
        for (int row = 0; row < rows; ++row) {
            const engine::NamedPalette& palette = library.palettes[static_cast<std::size_t>(row)];
            for (int col = 0; col < cols; ++col) {
                const engine::Pattern pattern = engine::defaultPattern(static_cast<engine::PatternKind>(col));
                addTile(grid, col, row, Materials::previewLayer(row, col), 1,
                        engine::describePattern(pattern) + "  |  " + describePalette(palette));
            }
        }
    }
    mesh_.upload(mesh);
}

const std::string* Gallery::labelAt(float x, float y) const {
    for (const Tile& tile : tiles_) {
        if (x >= tile.x0 && x < tile.x1 && y >= tile.y0 && y < tile.y1) {
            return &tile.label;
        }
    }
    return nullptr;
}

}  // namespace rpg
