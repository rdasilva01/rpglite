#include "game/character/head_shape.h"

#include <algorithm>
#include <cmath>

namespace rpg {
namespace {

using engine::MeshData;
using engine::Surface;
using engine::Vec2;
using engine::Vec3;

// The skull in human units (times HeadShape::scale): half width, half heights above and
// below the center, and depths to the face and to the back.
constexpr float kHalfWidth = 0.352f;
constexpr float kAbove = 0.318f, kBelow = 0.322f;
constexpr float kFront = 0.302f, kBack = 0.335f;
constexpr float kJaw = 0.2f;           // how much narrower the jaw gets toward the chin
constexpr float kCheek = 0.024f;       // the cheeks' fullness
constexpr float kChin = 0.012f;        // the chin's little point

float smoothstep(float e0, float e1, float x) {
    const float t = engine::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// A soft round bump of the radius around a direction: 1 there, fading over about `width` radians.
float bump(Vec3 dir, Vec3 center, float width) {
    return std::exp(-2.0f * (1.0f - engine::dot(dir, center)) / (width * width));
}

// A grid of points: `rows` rows of `cols` points. Shells run their rows down and their
// columns around; locks run their rows along and their columns around. A closed grid's last
// column repeats its first (the texture's seam).
struct Grid {
    int rows = 0, cols = 0;
    bool closed = false;
    std::vector<Vec3> p;
    std::vector<Vec2> uv;
    Vec3 at(int i, int j) const { return p[static_cast<std::size_t>(i * cols + j)]; }
};

// Appends a grid as one smooth surface: shared vertices, normals from each point's
// neighbors (outward is cross(around, down)), and a pole row (all its points together)
// takes the average normal of the row next to it.
void emit(const Grid& g, MeshData& m, const Surface& s) {
    const auto base = static_cast<std::uint32_t>(m.vertices.size());
    const auto layer = static_cast<float>(s.layer);
    const engine::Rgba8 color = engine::vertexColor(s);
    const int unique = g.closed ? g.cols - 1 : g.cols;
    std::vector<Vec3> normals(g.p.size());
    std::vector<bool> pole(static_cast<std::size_t>(g.rows), false);
    for (int i = 0; i < g.rows; ++i) {
        float spread = 0.0f;
        for (int j = 0; j < g.cols; ++j) spread = std::max(spread, engine::length(g.at(i, j) - g.at(i, 0)));
        pole[static_cast<std::size_t>(i)] = spread < 1e-6f;
        for (int j = 0; j < g.cols; ++j) {
            int jm = j - 1, jp = j + 1;
            if (g.closed) {
                const int jj = j % unique;
                jm = (jj - 1 + unique) % unique;
                jp = (jj + 1) % unique;
            } else {
                jm = std::max(jm, 0);
                jp = std::min(jp, g.cols - 1);
            }
            const Vec3 around = g.at(i, jp) - g.at(i, jm);
            const Vec3 down = g.at(std::min(i + 1, g.rows - 1), j) - g.at(std::max(i - 1, 0), j);
            const Vec3 n = engine::cross(around, down);
            normals[static_cast<std::size_t>(i * g.cols + j)] = engine::length(n) > 1e-12f ? engine::normalize(n) : Vec3{};
        }
    }
    for (int i = 0; i < g.rows; ++i) {
        if (!pole[static_cast<std::size_t>(i)]) continue;
        const int next = i == 0 ? 1 : i - 1;
        Vec3 sum;
        for (int j = 0; j < unique; ++j) sum += normals[static_cast<std::size_t>(next * g.cols + j)];
        const Vec3 n = engine::length(sum) > 1e-9f ? engine::normalize(sum) : Vec3{0.0f, 1.0f, 0.0f};
        for (int j = 0; j < g.cols; ++j) normals[static_cast<std::size_t>(i * g.cols + j)] = n;
    }
    for (std::size_t k = 0; k < g.p.size(); ++k) {
        Vec3 n = normals[k];
        if (engine::length(n) < 0.5f) n = {0.0f, 1.0f, 0.0f};
        m.vertices.push_back({g.p[k], n, g.uv[k], layer, color});
    }
    const auto at = [&](int i, int j) { return base + static_cast<std::uint32_t>(i * g.cols + j); };
    for (int i = 0; i + 1 < g.rows; ++i) {
        for (int j = 0; j + 1 < g.cols; ++j) {
            const std::uint32_t a = at(i, j), b = at(i + 1, j), c = at(i + 1, j + 1), d = at(i, j + 1);
            m.indices.insert(m.indices.end(), {a, d, c, a, c, b});  // counter-clockwise from outside
        }
    }
}

Vec3 catmullRom(Vec3 p0, Vec3 p1, Vec3 p2, Vec3 p3, float t) {
    const float t2 = t * t, t3 = t2 * t;
    return (p1 * 2.0f + (p2 - p0) * t + (p0 * 2.0f - p1 * 5.0f + p2 * 4.0f - p3) * t2 + (p1 * 3.0f - p0 - p2 * 3.0f + p3) * t3) *
           0.5f;
}

}  // namespace

Vec3 headDir(float psi, float theta) {
    const float s = std::sin(theta);
    return {s * std::sin(psi), std::cos(theta), -s * std::cos(psi)};
}

float HeadShape::radius(Vec3 d) const {
    const float below = smoothstep(0.25f, 0.95f, -d.y);  // the jaw narrows toward the chin
    const float ax = kHalfWidth * (1.0f - kJaw * below);
    const float ay = d.y > 0.0f ? kAbove : kBelow;
    const float az = d.z < 0.0f ? kFront : kBack;
    const float inv = (d.x / ax) * (d.x / ax) + (d.y / ay) * (d.y / ay) + (d.z / az) * (d.z / az);
    float r = 1.0f / std::sqrt(std::max(inv, 1e-6f));
    static const Vec3 kCheekR = engine::normalize(Vec3{0.62f, -0.4f, -0.68f});
    static const Vec3 kCheekL = {-kCheekR.x, kCheekR.y, kCheekR.z};
    static const Vec3 kChinDir = engine::normalize(Vec3{0.0f, -0.74f, -0.67f});
    r += kCheek * (bump(d, kCheekR, 0.5f) + bump(d, kCheekL, 0.5f));
    r += kChin * bump(d, kChinDir, 0.3f);
    return r * scale;
}

Vec3 HeadShape::normal(Vec3 d) const {
    const Vec3 helper = std::fabs(d.y) < 0.9f ? Vec3{0.0f, 1.0f, 0.0f} : Vec3{1.0f, 0.0f, 0.0f};
    const Vec3 t1 = engine::normalize(engine::cross(helper, d));
    const Vec3 t2 = engine::cross(d, t1);
    constexpr float e = 0.01f;
    const Vec3 p0 = point(d);
    const Vec3 n = engine::cross(point(engine::normalize(d + t1 * e)) - p0, point(engine::normalize(d + t2 * e)) - p0);
    const Vec3 unit = engine::normalize(n);
    return engine::dot(unit, d) < 0.0f ? -unit : unit;
}

Vec3 HeadShape::frontDir(float x, float y) const {
    const float tx = x - center.x, ty = y - center.y;
    float z = -0.3f * scale;
    Vec3 d = engine::normalize(Vec3{tx, ty, z});
    for (int i = 0; i < 12; ++i) {
        const float r = radius(d);
        z = -std::sqrt(std::max(r * r - tx * tx - ty * ty, 1e-6f * scale * scale));
        d = engine::normalize(Vec3{tx, ty, z});
    }
    return d;
}

std::vector<float> shellRows(int body, int lipRows, float lip) {
    std::vector<float> rows;
    for (int i = 0; i <= body; ++i) rows.push_back((1.0f - lip) * static_cast<float>(i) / static_cast<float>(body));
    for (int k = 1; k <= lipRows; ++k) {
        rows.push_back(1.0f - lip + lip * std::sin(0.5f * engine::kPi * static_cast<float>(k) / static_cast<float>(lipRows)));
    }
    return rows;
}

float lipLift(float t, float thickness, float lip, float tuck) {
    if (t <= 1.0f - lip || lip <= 0.0f) return thickness;
    const float u = engine::clamp((t - (1.0f - lip)) / lip, 0.0f, 1.0f);  // 0 .. 1 over the lip
    // A quarter circle in (share, lift): straight down at the very edge, then a little
    // further under the skin so the edge closes without a gap.
    return (thickness + tuck) * std::sqrt(std::max(0.0f, 1.0f - u * u)) - tuck;
}

MeshData buildShell(const HeadShape& head, const HeadShell& shell, const Surface& surface) {
    MeshData m;
    if (shell.rows.size() < 2 || shell.columns < 2 || !shell.top || !shell.bottom || !shell.lift) return m;
    const float span = shell.psiTo - shell.psiFrom;
    const bool closed = std::fabs(span - engine::kTwoPi) < 1e-3f;
    Grid g;
    g.rows = static_cast<int>(shell.rows.size());
    g.cols = shell.columns + 1;
    g.closed = closed;
    const float equator = 0.38f * head.scale;  // u in meters at about the widest
    for (int i = 0; i < g.rows; ++i) {
        const float t = shell.rows[static_cast<std::size_t>(i)];
        for (int j = 0; j < g.cols; ++j) {
            // Closed shells wrap exactly: the seam column is the first one again.
            const float u = static_cast<float>(closed && j == g.cols - 1 ? 0 : j) / static_cast<float>(shell.columns);
            const float psi = shell.psiFrom + span * u;
            const float theta = engine::lerp(shell.top(psi), shell.bottom(psi), t);
            g.p.push_back(head.point(psi, theta, shell.lift(psi, t)));
            const float uu = static_cast<float>(j) / static_cast<float>(shell.columns) * span * equator;
            g.uv.push_back({uu / surface.tileSize, theta * equator / surface.tileSize});
        }
    }
    emit(g, m, surface);
    return m;
}

MeshData buildCurtain(std::span<const CurtainColumn> columns, const Surface& surface, int hemRows) {
    MeshData m;
    const int cols = static_cast<int>(columns.size());
    if (cols < 2) return m;
    const int n = static_cast<int>(columns.front().center.size());
    if (n < 2) return m;
    for (const CurtainColumn& c : columns) {
        if (static_cast<int>(c.center.size()) != n || static_cast<int>(c.out.size()) != n || static_cast<int>(c.thick.size()) != n) return m;
    }
    hemRows = std::max(hemRows, 2);
    Grid g;
    g.cols = cols;
    g.rows = 2 * n + hemRows - 1;
    g.p.resize(static_cast<std::size_t>(g.rows * g.cols));
    g.uv.resize(g.p.size());
    for (int j = 0; j < cols; ++j) {
        const CurtainColumn& c = columns[static_cast<std::size_t>(j)];
        const auto set = [&](int row, Vec3 p) { g.p[static_cast<std::size_t>(row * cols + j)] = p; };
        // Down the outer side, round the hem, up the inner side.
        for (int k = 0; k < n; ++k) {
            const auto i = static_cast<std::size_t>(k);
            set(k, c.center[i] + engine::normalize(c.out[i]) * c.thick[i]);
        }
        const Vec3 end = c.center.back();
        const Vec3 down = engine::normalize(end - c.center[static_cast<std::size_t>(n - 2)]);
        const Vec3 out = engine::normalize(c.out.back());
        const float t = c.thick.back();
        for (int h = 1; h < hemRows; ++h) {
            const float a = engine::kPi * static_cast<float>(h) / static_cast<float>(hemRows);
            set(n - 1 + h, end + out * (t * std::cos(a)) + down * (t * std::sin(a)));
        }
        for (int k = 0; k < n; ++k) {
            const auto src = static_cast<std::size_t>(n - 1 - k);
            set(n + hemRows - 1 + k, c.center[src] - engine::normalize(c.out[src]) * c.thick[src]);
        }
    }
    // u: meters across, measured along the outer row where the curtain is widest; v: down
    // each column, round the hem and back up.
    int widest = 0;
    float widestSpan = -1.0f;
    for (int k = 0; k < n; ++k) {
        float span = 0.0f;
        for (int j = 1; j < cols; ++j) span += engine::length(g.at(k, j) - g.at(k, j - 1));
        if (span > widestSpan) {
            widestSpan = span;
            widest = k;
        }
    }
    float across = 0.0f;
    for (int j = 0; j < cols; ++j) {
        if (j > 0) across += engine::length(g.at(widest, j) - g.at(widest, j - 1));
        float run = 0.0f;
        for (int row = 0; row < g.rows; ++row) {
            if (row > 0) run += engine::length(g.at(row, j) - g.at(row - 1, j));
            g.uv[static_cast<std::size_t>(row * cols + j)] = {across / surface.tileSize, run / surface.tileSize};
        }
    }
    emit(g, m, surface);
    return m;
}

LockMesh buildLock(std::span<const LockKnot> knots, const Surface& surface, int samples, int sides, int caps) {
    LockMesh out;
    const int n = static_cast<int>(knots.size());
    if (n < 2) return out;
    samples = std::max(samples, 2);
    sides = std::max(sides, 4);
    // The middle line at t (0 root .. 1 tip), and the width, thickness and out direction.
    const auto knot = [&](int i) { return knots[static_cast<std::size_t>(std::clamp(i, 0, n - 1))]; };
    const auto mirror = [&](int i) {  // phantom end points continue the line straight on
        if (i < 0) return knot(0).at * 2.0f - knot(1).at;
        if (i >= n) return knot(n - 1).at * 2.0f - knot(n - 2).at;
        return knot(i).at;
    };
    const auto lineAt = [&](float t) {
        const float f = engine::clamp(t, 0.0f, 1.0f) * static_cast<float>(n - 1);
        const int k = std::min(static_cast<int>(f), n - 2);
        return catmullRom(mirror(k - 1), mirror(k), mirror(k + 1), mirror(k + 2), f - static_cast<float>(k));
    };
    const auto knotAt = [&](float t) {
        const float f = engine::clamp(t, 0.0f, 1.0f) * static_cast<float>(n - 1);
        const int k = std::min(static_cast<int>(f), n - 2);
        const float u = f - static_cast<float>(k);
        const LockKnot& a = knots[static_cast<std::size_t>(k)];
        const LockKnot& b = knots[static_cast<std::size_t>(k + 1)];
        return LockKnot{lineAt(t), engine::lerp(a.out, b.out, u), engine::lerp(a.width, b.width, u),
                        engine::lerp(a.thick, b.thick, u)};
    };
    const auto tangentAt = [&](float t) {
        constexpr float e = 0.002f;
        const Vec3 d = lineAt(std::min(t + e, 1.0f)) - lineAt(std::max(t - e, 0.0f));
        return engine::length(d) > 1e-9f ? engine::normalize(d) : Vec3{0.0f, -1.0f, 0.0f};
    };

    // Rings: the root's rounded cap, the body, the tip's rounded cap.
    struct Ring {
        Vec3 center, side, out;
        float width, thick, along;
    };
    std::vector<Ring> rings;
    const auto frame = [&](float t, float along, float shift, float shrink) {
        const LockKnot k = knotAt(t);
        const Vec3 tangent = tangentAt(t);
        Vec3 o = k.out - tangent * engine::dot(k.out, tangent);
        if (engine::length(o) < 1e-5f) o = engine::cross(tangent, std::fabs(tangent.x) < 0.9f ? Vec3{1, 0, 0} : Vec3{0, 1, 0});
        o = engine::normalize(o);
        const Vec3 side = engine::cross(tangent, o);
        rings.push_back({k.at + tangent * shift, side, o, k.width * shrink, k.thick * shrink, along});
    };
    const int kCap = std::max(caps, 1);
    const LockKnot first = knots.front(), last = knots.back();
    for (int c = kCap; c >= 1; --c) {
        const float a = 0.5f * engine::kPi * static_cast<float>(c) / static_cast<float>(kCap);
        frame(0.0f, 0.0f, -std::min(first.width, 2.0f * first.thick) * std::sin(a), std::cos(a));
    }
    for (int i = 0; i <= samples; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(samples);
        frame(t, t, 0.0f, 1.0f);
    }
    for (int c = 1; c <= kCap; ++c) {
        const float a = 0.5f * engine::kPi * static_cast<float>(c) / static_cast<float>(kCap);
        frame(1.0f, 1.0f, std::min(last.width, 2.0f * last.thick) * std::sin(a), std::cos(a));
    }

    Grid g;
    g.rows = static_cast<int>(rings.size());
    g.cols = sides + 1;
    g.closed = true;
    float perimeter = 0.0f;
    for (const LockKnot& k : knots) perimeter = std::max(perimeter, engine::kPi * (k.width + k.thick));
    float run = 0.0f;
    for (std::size_t i = 0; i < rings.size(); ++i) {
        const Ring& r = rings[i];
        if (i > 0) run += engine::length(r.center - rings[i - 1].center);
        for (int j = 0; j <= sides; ++j) {
            const float a = engine::kTwoPi * static_cast<float>(j % sides) / static_cast<float>(sides);
            // Around the other way from the angle: outward is cross(around, along).
            g.p.push_back(r.center + r.side * (r.width * std::cos(a)) - r.out * (r.thick * std::sin(a)));
            g.uv.push_back({static_cast<float>(j) / static_cast<float>(sides) * perimeter / surface.tileSize,
                            run / surface.tileSize});
            out.along.push_back(r.along);
        }
    }
    emit(g, out.mesh, surface);
    return out;
}

}  // namespace rpg
