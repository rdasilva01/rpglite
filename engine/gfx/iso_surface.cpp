#include "engine/gfx/iso_surface.h"

#include <algorithm>
#include <cmath>

namespace engine {

void FieldGrid::resize(int x, int y, int z, float fill) {
    nx = x, ny = y, nz = z;
    values.assign(static_cast<std::size_t>(x) * static_cast<std::size_t>(y) * static_cast<std::size_t>(z), fill);
}

namespace {

// The field between samples (trilinear), clamped to the grid; mirrored fields read |x|.
float sample(const FieldGrid& g, Vec3 p, bool mirrorX) {
    if (mirrorX) p.x = std::fabs(p.x);
    const Vec3 q = (p - g.origin) / g.cell;
    const float fx = std::clamp(q.x, 0.0f, static_cast<float>(g.nx - 1));
    const float fy = std::clamp(q.y, 0.0f, static_cast<float>(g.ny - 1));
    const float fz = std::clamp(q.z, 0.0f, static_cast<float>(g.nz - 1));
    const int i = std::min(static_cast<int>(fx), g.nx - 2), j = std::min(static_cast<int>(fy), g.ny - 2);
    const int k = std::min(static_cast<int>(fz), g.nz - 2);
    const float tx = fx - static_cast<float>(i), ty = fy - static_cast<float>(j), tz = fz - static_cast<float>(k);
    const auto row = [&](int jj, int kk) { return g.at(i, jj, kk) + (g.at(i + 1, jj, kk) - g.at(i, jj, kk)) * tx; };
    const float a = row(j, k) + (row(j + 1, k) - row(j, k)) * ty;
    const float b = row(j, k + 1) + (row(j + 1, k + 1) - row(j, k + 1)) * ty;
    return a + (b - a) * tz;
}

}  // namespace

IsoMesh surfaceNets(const FieldGrid& g, bool mirrorX) {
    IsoMesh mesh;
    const int x0 = mirrorX ? -1 : 0;  // the first layer of cells: the mirrored one straddles x = 0
    const int cx = g.nx - 1 - x0, cy = g.ny - 1, cz = g.nz - 1;
    if (g.nx < 2 || g.ny < 2 || g.nz < 2) return mesh;
    const auto value = [&](int i, int j, int k) { return g.at(std::max(i, 0), j, k); };
    std::vector<std::int32_t> cellVertex(static_cast<std::size_t>(cx) * static_cast<std::size_t>(cy) *
                                             static_cast<std::size_t>(cz), -1);
    const auto cell = [&](int ci, int cj, int ck) -> std::int32_t& {
        return cellVertex[(static_cast<std::size_t>(ck) * static_cast<std::size_t>(cy) + static_cast<std::size_t>(cj)) *
                              static_cast<std::size_t>(cx) + static_cast<std::size_t>(ci - x0)];
    };
    static constexpr int kEdges[12][2] = {{0, 1}, {2, 3}, {4, 5}, {6, 7}, {0, 2}, {1, 3},
                                          {4, 6}, {5, 7}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
    for (int ck = 0; ck < cz; ++ck) {
        for (int cj = 0; cj < cy; ++cj) {
            for (int ci = x0; ci < g.nx - 1; ++ci) {
                float v[8];
                int inside = 0;
                for (int c = 0; c < 8; ++c) {
                    v[c] = value(ci + (c & 1), cj + ((c >> 1) & 1), ck + ((c >> 2) & 1));
                    inside += v[c] < 0.0f ? 1 : 0;
                }
                if (inside == 0 || inside == 8) continue;
                Vec3 sum;
                int crossings = 0;
                for (const auto& e : kEdges) {
                    const float a = v[e[0]], b = v[e[1]];
                    if ((a < 0.0f) == (b < 0.0f)) continue;
                    const float t = a / (a - b);
                    const Vec3 pa{static_cast<float>(e[0] & 1), static_cast<float>((e[0] >> 1) & 1),
                                  static_cast<float>((e[0] >> 2) & 1)};
                    const Vec3 pb{static_cast<float>(e[1] & 1), static_cast<float>((e[1] >> 1) & 1),
                                  static_cast<float>((e[1] >> 2) & 1)};
                    sum += lerp(pa, pb, t);
                    ++crossings;
                }
                Vec3 p = g.origin + (Vec3{static_cast<float>(ci), static_cast<float>(cj), static_cast<float>(ck)} +
                                     sum / static_cast<float>(crossings)) * g.cell;
                if (ci < 0) p.x = 0.0f;
                cell(ci, cj, ck) = static_cast<std::int32_t>(mesh.positions.size());
                mesh.positions.push_back(p);
            }
        }
    }
    // A quad around every grid edge the surface cuts, through the four cells that share it,
    // wound counter-clockwise seen from the outside end of the edge.
    const auto quad = [&](std::int32_t a, std::int32_t b, std::int32_t c, std::int32_t d, bool flip) {
        if (a < 0 || b < 0 || c < 0 || d < 0) return;
        if (flip) std::swap(b, d);
        const auto ua = static_cast<std::uint32_t>(a), ub = static_cast<std::uint32_t>(b);
        const auto uc = static_cast<std::uint32_t>(c), ud = static_cast<std::uint32_t>(d);
        const Vec3 ac = mesh.positions[uc] - mesh.positions[ua], bd = mesh.positions[ud] - mesh.positions[ub];
        if (dot(ac, ac) <= dot(bd, bd)) {
            mesh.indices.insert(mesh.indices.end(), {ua, ub, uc, ua, uc, ud});
        } else {
            mesh.indices.insert(mesh.indices.end(), {ua, ub, ud, ub, uc, ud});
        }
    };
    for (int k = 0; k < g.nz; ++k) {
        for (int j = 0; j < g.ny; ++j) {
            for (int i = 0; i < g.nx; ++i) {
                const bool in = g.at(i, j, k) < 0.0f;
                if (i + 1 < g.nx && j >= 1 && j < cy && k >= 1 && k < cz && in != (g.at(i + 1, j, k) < 0.0f)) {
                    quad(cell(i, j - 1, k - 1), cell(i, j, k - 1), cell(i, j, k), cell(i, j - 1, k), !in);
                }
                if (j + 1 < g.ny && i >= x0 + 1 && i < g.nx - 1 && k >= 1 && k < cz && in != (g.at(i, j + 1, k) < 0.0f)) {
                    quad(cell(i - 1, j, k - 1), cell(i - 1, j, k), cell(i, j, k), cell(i, j, k - 1), !in);
                }
                if (k + 1 < g.nz && i >= x0 + 1 && i < g.nx - 1 && j >= 1 && j < cy && in != (g.at(i, j, k + 1) < 0.0f)) {
                    quad(cell(i - 1, j - 1, k), cell(i, j - 1, k), cell(i, j, k), cell(i - 1, j, k), !in);
                }
            }
        }
    }
    mesh.normals.reserve(mesh.positions.size());
    const float h = 0.5f * g.cell;
    for (const Vec3 p : mesh.positions) {
        Vec3 n{sample(g, p + Vec3{h, 0.0f, 0.0f}, mirrorX) - sample(g, p - Vec3{h, 0.0f, 0.0f}, mirrorX),
               sample(g, p + Vec3{0.0f, h, 0.0f}, mirrorX) - sample(g, p - Vec3{0.0f, h, 0.0f}, mirrorX),
               sample(g, p + Vec3{0.0f, 0.0f, h}, mirrorX) - sample(g, p - Vec3{0.0f, 0.0f, h}, mirrorX)};
        if (mirrorX && p.x == 0.0f) n.x = 0.0f;
        const float len = length(n);
        mesh.normals.push_back(len > 1e-12f ? n / len : Vec3{0.0f, 1.0f, 0.0f});
    }
    return mesh;
}

}  // namespace engine
