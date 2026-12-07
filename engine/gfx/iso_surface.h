#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "engine/math/vec.h"

namespace engine {

// A scalar field sampled on a regular grid: negative inside a shape, positive outside it
// (a distance, or anything that grows away from the surface). Sample (i, j, k) sits at
// origin + cell * (i, j, k).
struct FieldGrid {
    int nx = 0, ny = 0, nz = 0;
    float cell = 1.0f;
    Vec3 origin;
    std::vector<float> values;  // nx * ny * nz, x fastest, then y

    void resize(int x, int y, int z, float fill);
    std::size_t index(int i, int j, int k) const {
        return (static_cast<std::size_t>(k) * static_cast<std::size_t>(ny) + static_cast<std::size_t>(j)) *
                   static_cast<std::size_t>(nx) + static_cast<std::size_t>(i);
    }
    float at(int i, int j, int k) const { return values[index(i, j, k)]; }
    float& at(int i, int j, int k) { return values[index(i, j, k)]; }
    Vec3 point(int i, int j, int k) const {
        return origin + Vec3{static_cast<float>(i), static_cast<float>(j), static_cast<float>(k)} * cell;
    }
};

// A mesh of shared vertices with smooth normals.
struct IsoMesh {
    std::vector<Vec3> positions;
    std::vector<Vec3> normals;           // unit, pointing out of the shape (up the field)
    std::vector<std::uint32_t> indices;  // triangles, counter-clockwise seen from outside
};

// The surface where a field is zero, as one mesh (surface nets: a vertex in every cell the
// surface crosses, where its crossings of the cell's edges average, and a quad around every
// grid edge it cuts), with normals along the field's gradient. The mesh is closed when the
// surface stays inside the grid (the outermost samples all positive).
//
// With `mirrorX` the field is taken to be symmetric about x = 0 and sampled on x > 0 only,
// its first plane of samples half a cell from the plane (origin.x == cell / 2). Only the
// x >= 0 half is returned: open along x = 0, its border vertices exactly on that plane with
// normals lying in it, so that its mirror image closes it without a seam. Pure.
IsoMesh surfaceNets(const FieldGrid& grid, bool mirrorX = false);

}  // namespace engine
