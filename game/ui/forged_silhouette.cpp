#include "game/ui/forged_silhouette.h"

#include <algorithm>
#include <cmath>
#include <optional>

namespace rpg::ui {
namespace {

constexpr float kMinCell = 0.35f;  // less metal than this in a column: none (as on the anvil)
constexpr int kPadding = 2;        // UI pixels between the box's border and the piece
constexpr int kCell = 2;           // UI pixels per cell of the piece

}  // namespace

Silhouette::Cell Silhouette::at(int x, int y) const {
    if (x < 0 || y < 0 || x >= width || y >= height) return Empty;
    return static_cast<Cell>(cells[static_cast<std::size_t>(y * width + x)]);
}

Silhouette silhouetteOf(const ForgedShape& shape) {
    Silhouette out;
    if (shape.empty()) return out;
    const int columns = shape.length;
    // Each column's rows [top, bottom) as the anvil rounds them, then the rows they all cover.
    struct Span {
        int top = 0, bottom = 0;
        bool edge = false;
    };
    std::vector<Span> spans(static_cast<std::size_t>(columns));
    int lo = 1 << 20, hi = -(1 << 20);
    for (int x = 0; x < columns; ++x) {
        const ForgedShape::Sample p = shape.at((static_cast<float>(x) + 0.5f) / static_cast<float>(columns));
        Span& s = spans[static_cast<std::size_t>(x)];
        if (p.thick < kMinCell) continue;
        s.top = static_cast<int>(std::lround(p.center - p.thick * 0.5f));
        s.bottom = std::max(s.top + 1, static_cast<int>(std::lround(p.center + p.thick * 0.5f)));
        s.edge = p.edge > 0.5f;
        lo = std::min(lo, s.top);
        hi = std::max(hi, s.bottom);
    }
    if (lo >= hi) return out;
    out.width = columns;
    out.height = hi - lo;
    out.cells.assign(static_cast<std::size_t>(out.width * out.height), Silhouette::Empty);
    for (int x = 0; x < columns; ++x) {
        const Span& s = spans[static_cast<std::size_t>(x)];
        for (int y = s.top; y < s.bottom; ++y) {
            Silhouette::Cell c = Silhouette::Metal;
            if (s.bottom - s.top >= 2 && (y == s.top || y == s.bottom - 1)) {
                c = s.edge ? Silhouette::Glint : (y == s.top ? Silhouette::Lit : Silhouette::Shade);
            }
            out.cells[static_cast<std::size_t>((y - lo) * out.width + x)] = c;
        }
    }
    return out;
}

MetalTones metalTones(std::string_view material) {
    if (material == "metal_copper") return {Pal::Peach, Pal::PeachLight, Pal::Clay};
    if (material == "metal_iron") return {Pal::Blue, Pal::SkyLight, Pal::Denim};
    if (material == "metal_silver") return {Pal::StoneLight, Pal::Cream, Pal::Stone};
    if (material == "metal_gold") return {Pal::Yellow, Pal::Butter, Pal::Ochre};
    if (material == "metal_moon") return {Pal::Lavender, Pal::LavenderLight, Pal::Violet};
    return {};
}

std::string_view tierMetal(int tier) {
    switch (tier) {
        case 2: return "metal_copper";
        case 3: return "metal_iron";
        case 4: return "metal_silver";
        case 5: return "metal_gold";
        case 6: return "metal_moon";
        default: return {};
    }
}

engine::Vec2 silhouetteBox(const Canvas& canvas, const Silhouette& s) {
    return {canvas.px(static_cast<float>(s.width * kCell + 2 * kPadding + 2)),
            canvas.px(static_cast<float>(s.height * kCell + 2 * kPadding + 2))};
}

void drawSilhouette(engine::UiBatch& batch, const Canvas& canvas, const Silhouette& s, MetalTones tones, float x,
                    float y) {
    if (s.empty()) return;
    const float u = canvas.px(1.0f), c = u * static_cast<float>(kCell);
    const engine::Vec2 box = silhouetteBox(canvas, s);
    batch.panel({x, y, box.x, box.y}, rgba(Pal::Sand), rgba(Pal::Black), u);
    const float ox = x + u * static_cast<float>(1 + kPadding), oy = y + u * static_cast<float>(1 + kPadding);
    // Runs of one color along each row, so a piece is a few dozen quads: the ink first (each
    // run a UI pixel bigger all round: a one-pixel outline, like the icons'), then the metal.
    const auto runs = [&](auto colorOf, float grow) {
        for (int row = 0; row < s.height; ++row) {
            for (int col = 0; col < s.width;) {
                const std::optional<Pal> color = colorOf(s.at(col, row));
                if (!color) {
                    ++col;
                    continue;
                }
                int end = col + 1;
                while (end < s.width && colorOf(s.at(end, row)) == color) ++end;
                batch.rect({ox + c * static_cast<float>(col) - grow, oy + c * static_cast<float>(row) - grow,
                            c * static_cast<float>(end - col) + 2.0f * grow, c + 2.0f * grow},
                           rgba(*color));
                col = end;
            }
        }
    };
    runs([](Silhouette::Cell cell) { return cell == Silhouette::Empty ? std::nullopt : std::optional<Pal>(Pal::Black); }, u);
    runs(
        [&](Silhouette::Cell cell) -> std::optional<Pal> {
            switch (cell) {
                case Silhouette::Empty: return std::nullopt;
                case Silhouette::Metal: return tones.body;
                case Silhouette::Lit: return tones.lit;
                case Silhouette::Shade: return tones.shade;
                case Silhouette::Glint: return Pal::Cream;
            }
            return std::nullopt;
        },
        0.0f);
}

}  // namespace rpg::ui
