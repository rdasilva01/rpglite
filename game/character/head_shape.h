#pragma once

#include <functional>
#include <span>
#include <vector>

#include "engine/gfx/mesh_data.h"
#include "engine/math/scalar.h"
#include "engine/math/vec.h"

namespace rpg {

// --- the head ------------------------------------------------------------------------------
//
// The skull and what sits on it (hair, hoods, bands, the face's small parts) are built
// around the head's center in directions given by two angles: psi turns around the
// vertical axis from the front (-z, 0) to the character's right (+x, pi/2) and the back
// (pi); theta goes down from the crown (0) to under the chin (pi). Model axes: x right,
// y up, the character faces -Z. Pure CPU geometry, no GL.

engine::Vec3 headDir(float psi, float theta);

// The skull: a little wider than tall, with soft full cheeks low on the face, a jaw that
// narrows to a small chin, and a face flatter than the back of the head, so it reads as a
// chibi face rather than a ball. Human units around `center`, sized by `scale` (the race's
// head size).
struct HeadShape {
    engine::Vec3 center;
    float scale = 1.0f;

    // The skin's distance from the center along a unit direction.
    float radius(engine::Vec3 dir) const;
    // The point `lift` out from the skin along a direction (lift < 0: under the skin).
    engine::Vec3 point(engine::Vec3 dir, float lift = 0.0f) const { return center + dir * (radius(dir) + lift); }
    engine::Vec3 point(float psi, float theta, float lift = 0.0f) const { return point(headDir(psi, theta), lift); }
    // The skin's outward normal along a direction.
    engine::Vec3 normal(engine::Vec3 dir) const;
    // The direction whose skin point is at (x, y) seen from the front: where the face's
    // small parts go.
    engine::Vec3 frontDir(float x, float y) const;
};

// --- smooth pieces on the head -------------------------------------------------------------

// A shell over the skull (hair caps, hoods, bands): `columns` columns at angles psi from
// psiFrom to psiTo (all the way round puts the texture's seam behind the head), each
// running from theta top(psi) down to bottom(psi) through the shares `rows` (0 the top .. 1
// the bottom, increasing), `lift(psi, t)` off the skin. Its edges should tuck under the
// skin (a negative lift) so the shell looks closed. Shared vertices and smooth normals, so
// it shades round and takes the ink outline. u runs around (meters at the widest), v down
// the columns: strands drawn along v run from the crown down.
struct HeadShell {
    std::function<float(float psi)> top;
    std::function<float(float psi)> bottom;
    std::function<float(float psi, float t)> lift;
    std::vector<float> rows;
    int columns = 32;
    float psiFrom = -engine::kPi, psiTo = engine::kPi;
};
engine::MeshData buildShell(const HeadShape& head, const HeadShell& shell, const engine::Surface& surface);

// Row shares for a shell: `body` rows evenly over [0, 1 - lip], then `lipRows` crowded
// toward the bottom edge over the last `lip` share (a rounded edge needs them).
std::vector<float> shellRows(int body, int lipRows, float lip);
// The lift of a shell `thickness` thick that rounds its bottom edge over the last `lip`
// share of its rows, ending `tuck` under the skin.
float lipLift(float t, float thickness, float lip, float tuck);

// A curtain of hair (long hair down the back, a beard): a thick sheet through columns
// of middle points, each from its top (tucked under other hair) down to its hem, closed
// round the hem and along the two side columns (give those no thickness). Every column
// lists as many points; `out` is the side facing away from what the sheet lies on.
struct CurtainColumn {
    std::vector<engine::Vec3> center;
    std::vector<engine::Vec3> out;
    std::vector<float> thick;  // half thickness
};
engine::MeshData buildCurtain(std::span<const CurtainColumn> columns, const engine::Surface& surface, int hemRows = 4);

// One point of a lock's middle line.
struct LockKnot {
    engine::Vec3 at;
    engine::Vec3 out;      // the lock lies flat across this (away from the head)
    float width = 0.05f;   // half width across the lock
    float thick = 0.02f;   // half thickness along `out`
};

// A lock of hair (or a stroke of the face: brows, closed eyes, the mouth): a smooth tube
// along a Catmull-Rom curve through the knots, elliptical across (flat against what it
// lies on), its ends rounded. u runs around, v along it from the root (strands along v
// follow the lock). `caps` rings round each end (1: a blunt point, for small strokes).
// `along` holds each vertex's share of the way from the root (0) to the tip (1), to fade
// the ink outline where the root lies over other hair.
struct LockMesh {
    engine::MeshData mesh;
    std::vector<float> along;
};
LockMesh buildLock(std::span<const LockKnot> knots, const engine::Surface& surface, int samples = 10, int sides = 10,
                   int caps = 3);

}  // namespace rpg
