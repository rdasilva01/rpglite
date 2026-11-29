#include "game/world/buildings.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>

#include "engine/math/hash.h"
#include "engine/math/mat4.h"
#include "engine/math/scalar.h"
#include "game/world/settlement_layout.h"

namespace rpg {
namespace {

using engine::MeshData;
using engine::Surface;
using engine::Vec2;
using engine::Vec3;

constexpr float kPi = engine::kPi;
constexpr float kTwoPi = engine::kTwoPi;
constexpr float kFloor = Building::kFloor;

Surface paint(Pal entry) {
    return engine::flatSurface(engine::toRgba8(color(entry)));
}

Surface tiled(Surface s, float tileSize) {
    s.tileSize = tileSize;
    return s;
}

std::size_t idx(WallLook look) {
    return static_cast<std::size_t>(look);
}
std::size_t idx(RoofLook look) {
    return static_cast<std::size_t>(look);
}

// Seeded random numbers for one building's small details.
struct Rng {
    std::uint32_t state;
    float next() {
        state = engine::hash32(state + 0x9e3779b9U);
        return engine::unitFloat(state);
    }
    float range(float lo, float hi) { return lo + (hi - lo) * next(); }
    bool chance(float p) { return next() < p; }
};

// --- primitives ------------------------------------------------------------------------------

enum : unsigned { kPX = 1, kNX = 2, kPY = 4, kNY = 8, kPZ = 16, kNZ = 32, kAll = 63, kNoBottom = 63 & ~8u };

// An axis-aligned box from lo to hi, box-mapped in model space (so neighboring boxes'
// textures line up); `faces` picks the sides to emit.
void box(MeshData& m, Vec3 lo, Vec3 hi, const Surface& s, unsigned faces = kAll) {
    const float x0 = lo.x, y0 = lo.y, z0 = lo.z, x1 = hi.x, y1 = hi.y, z1 = hi.z;
    const auto quad = [&](Vec3 a, Vec3 b, Vec3 c, Vec3 d) {
        const Vec3 q[4] = {a, b, c, d};
        m.addPolygon(q, s);
    };
    if (faces & kPZ) quad({x0, y0, z1}, {x1, y0, z1}, {x1, y1, z1}, {x0, y1, z1});
    if (faces & kNZ) quad({x1, y0, z0}, {x0, y0, z0}, {x0, y1, z0}, {x1, y1, z0});
    if (faces & kPX) quad({x1, y0, z1}, {x1, y0, z0}, {x1, y1, z0}, {x1, y1, z1});
    if (faces & kNX) quad({x0, y0, z0}, {x0, y0, z1}, {x0, y1, z1}, {x0, y1, z0});
    if (faces & kPY) quad({x0, y1, z1}, {x1, y1, z1}, {x1, y1, z0}, {x0, y1, z0});
    if (faces & kNY) quad({x0, y0, z0}, {x1, y0, z0}, {x1, y0, z1}, {x0, y0, z1});
}

// A convex polygon, wound so its front faces away from `inside`.
void outward(MeshData& m, Vec3 inside, std::initializer_list<Vec3> corners, const Surface& s) {
    std::array<Vec3, 8> p{};
    std::size_t n = 0;
    Vec3 centroid;
    for (const Vec3 c : corners) {
        if (n < p.size()) p[n++] = c;
        centroid += c;
    }
    centroid = centroid / static_cast<float>(n);
    Vec3 normal;
    for (std::size_t i = 0; i < n; ++i) {
        const Vec3 a = p[i], b = p[(i + 1) % n];
        normal.x += (a.y - b.y) * (a.z + b.z);
        normal.y += (a.z - b.z) * (a.x + b.x);
        normal.z += (a.x - b.x) * (a.y + b.y);
    }
    if (engine::dot(normal, centroid - inside) < 0.0f) std::reverse(p.begin(), p.begin() + static_cast<std::ptrdiff_t>(n));
    m.addPolygon(std::span<const Vec3>(p.data(), n), s);
}

// A thin slab under the quad abcd (any order around it), `thickness` deep.
void slab(MeshData& m, Vec3 a, Vec3 b, Vec3 c, Vec3 d, float thickness, const Surface& top, const Surface& under) {
    const Vec3 down{0.0f, -thickness, 0.0f};
    const Vec3 inside = (a + b + c + d) * 0.25f + down * 0.5f;
    outward(m, inside, {a, b, c, d}, top);
    outward(m, inside, {a + down, b + down, c + down, d + down}, under);
    const Vec3 q[4] = {a, b, c, d};
    for (int i = 0; i < 4; ++i) {
        const Vec3 p0 = q[i], p1 = q[(i + 1) % 4];
        outward(m, inside, {p0, p1, p1 + down, p0 + down}, under);
    }
}

// A beam in a wall's plane (canonical wall space: the wall at z = 0, outside toward -Z),
// from (u, y) point a to b, `width` wide and standing `depth` out of the wall.
void slantedBeam(MeshData& m, Vec2 a, Vec2 b, float width, float depth, const Surface& s) {
    const Vec2 dir = engine::normalize(b - a);
    const Vec2 n = settlement::perpendicular(dir) * (0.5f * width);
    const Vec2 q[4] = {a + n, b + n, b - n, a - n};
    const Vec3 inside{0.5f * (a.x + b.x), 0.5f * (a.y + b.y), -0.5f * depth};
    outward(m, inside,
            {{q[0].x, q[0].y, -depth}, {q[1].x, q[1].y, -depth}, {q[2].x, q[2].y, -depth}, {q[3].x, q[3].y, -depth}}, s);
    for (int i = 0; i < 4; ++i) {
        const Vec2 p0 = q[i], p1 = q[(i + 1) % 4];
        outward(m, inside, {{p0.x, p0.y, 0.0f}, {p1.x, p1.y, 0.0f}, {p1.x, p1.y, -depth}, {p0.x, p0.y, -depth}}, s);
    }
}

// A cylinder lying along +X, centered on `center`.
void lyingCylinder(MeshData& m, Vec3 center, float radius, float length, int sides, const Surface& s, const Surface& ends) {
    MeshData c;
    c.addCylinder({0.0f, -0.5f * length, 0.0f}, radius, radius, length, sides, s, false);
    MeshData disc;
    disc.addDisc({0.0f, 0.5f * length, 0.0f}, radius, sides, ends);
    c.append(disc);
    MeshData bottom;
    bottom.addDisc({}, radius, sides, ends);
    c.append(bottom, engine::translation({0.0f, -0.5f * length, 0.0f}) * engine::rotationX(kPi));
    m.append(c, engine::translation(center) * engine::rotationZ(-0.5f * kPi));
}

// A double-sided blade, for crops.
void blade(MeshData& m, Vec3 base, Vec3 tip, float width, const Surface& s) {
    Vec3 side = engine::cross(engine::normalize(Vec3{tip.x - base.x + 1e-4f, 0.0f, tip.z - base.z}), {0.0f, 1.0f, 0.0f});
    if (engine::length(side) < 1e-4f) side = {1.0f, 0.0f, 0.0f};
    side = engine::normalize(side) * (0.5f * width);
    m.addTriangle(base - side, base + side, tip, engine::doubleSided(s));
}

// --- one building ---------------------------------------------------------------------------

bool isPlaster(WallLook w) {
    return w >= WallLook::PlasterCream && w <= WallLook::PlasterLavender;
}

bool hasPorch(const Building& b) {
    return b.porch && (b.stories > 1 || b.ridgeAlongDepth) && b.kind != BuildingKind::MarketHall;
}

struct DoorSize {
    float w, h;
};
DoorSize doorSize(const Building& b) {
    switch (b.kind) {
        case BuildingKind::Hut: return {0.85f, 1.75f};
        case BuildingKind::Tavern: return {1.35f, 2.05f};
        default: return {1.0f, 1.95f};
    }
}

struct WindowSize {
    float w, h, center;  // center: above the story's floor
};
WindowSize windowSize(const Building& b) {
    switch (b.kind) {
        case BuildingKind::Hut: return {0.55f, 0.6f, 1.25f};
        case BuildingKind::Cottage:
        case BuildingKind::House: return {0.75f, 0.85f, 1.4f};
        case BuildingKind::Tavern: return {0.8f, 1.0f, 1.45f};
        case BuildingKind::MarketHall: return {0.75f, 0.9f, 1.45f};
        default: return {0.7f, 1.05f, 1.45f};
    }
}

// --- roofs -----------------------------------------------------------------------------------
// Built in a roof frame: the ridge runs along x, the walls' top is at yW.

struct RoofFrame {
    float lx, lz;  // half lengths of the top story, along and across the ridge
    float yW;      // wall top
    float k;       // rise per meter
    float oE, oG;  // overhang at the eaves and at the gable ends
    float t;       // thickness
};

void gableRoof(MeshData& m, const RoofFrame& f, const Surface& roof, const Surface* gableWall, const Surface& ridge,
               bool thatch) {
    const float X = f.lx + f.oG, Z = f.lz + f.oE, k = f.k, t = f.t;
    const float yR = f.yW + k * f.lz + t, yE = yR - k * Z;
    const Vec3 F0{-X, yE, -Z}, F1{X, yE, -Z}, R0{-X, yR, 0.0f}, R1{X, yR, 0.0f}, B0{-X, yE, Z}, B1{X, yE, Z};
    const Vec3 dn{0.0f, -t, 0.0f};
    m.addQuad(F1, F0, R0, R1, roof);
    m.addQuad(B0, B1, R1, R0, roof);
    m.addQuad(F0 + dn, F1 + dn, R1 + dn, R0 + dn, roof);
    m.addQuad(B1 + dn, B0 + dn, R0 + dn, R1 + dn, roof);
    const auto poly = [&](std::initializer_list<Vec3> pts) {
        std::array<Vec3, 4> p{};
        std::size_t n = 0;
        for (const Vec3 q : pts) p[n++] = q;
        m.addPolygon(std::span<const Vec3>(p.data(), n), roof);
    };
    poly({F1 + dn, F0 + dn, F0, F1});  // fascia, front
    poly({B0 + dn, B1 + dn, B1, B0});  // fascia, back
    poly({F1 + dn, F1, R1, R1 + dn});  // verges at +X
    poly({B1 + dn, R1 + dn, R1, B1});
    poly({R0 + dn, R0, F0, F0 + dn});  // verges at -X
    poly({B0, R0, R0 + dn, B0 + dn});
    if (gableWall) {
        const float lx = f.lx, lz = f.lz, apex = f.yW + k * lz;
        const Vec3 a{lx, f.yW, -lz}, b{lx, f.yW, lz}, c{lx, apex, 0.0f};
        m.addTriangle(a, c, b, *gableWall);
        m.addTriangle({-lx, f.yW, -lz}, {-lx, f.yW, lz}, {-lx, apex, 0.0f}, *gableWall);
    }
    if (thatch) {
        box(m, {-X - 0.02f, yR - 0.12f, -0.26f}, {X + 0.02f, yR + 0.1f, 0.26f}, ridge, kAll & ~kNY);
    } else {
        box(m, {-X - 0.03f, yR - 0.06f, -0.12f}, {X + 0.03f, yR + 0.08f, 0.12f}, ridge, kAll & ~kNY);
    }
}

void hipRoof(MeshData& m, const RoofFrame& f, const Surface& roof, const Surface& ridge, bool thatch) {
    const float X = f.lx + f.oE, Z = f.lz + f.oE, k = f.k, t = f.t;
    const float r = std::max(0.0f, X - Z);
    const float yR = f.yW + k * f.lz + t, yE = yR - k * Z, yB = yE - t;
    const auto poly = [&](std::initializer_list<Vec3> pts) {
        std::array<Vec3, 4> p{};
        std::size_t n = 0;
        for (const Vec3 q : pts) p[n++] = q;
        m.addPolygon(std::span<const Vec3>(p.data(), n), roof);
    };
    if (r > 0.01f) {
        poly({{X, yE, -Z}, {-X, yE, -Z}, {-r, yR, 0.0f}, {r, yR, 0.0f}});
        poly({{-X, yE, Z}, {X, yE, Z}, {r, yR, 0.0f}, {-r, yR, 0.0f}});
    } else {
        poly({{X, yE, -Z}, {-X, yE, -Z}, {0.0f, yR, 0.0f}});
        poly({{-X, yE, Z}, {X, yE, Z}, {0.0f, yR, 0.0f}});
    }
    poly({{X, yE, -Z}, {r, yR, 0.0f}, {X, yE, Z}});
    poly({{-X, yE, Z}, {-r, yR, 0.0f}, {-X, yE, -Z}});
    poly({{-X, yB, -Z}, {X, yB, -Z}, {X, yB, Z}, {-X, yB, Z}});  // soffit
    poly({{X, yB, -Z}, {-X, yB, -Z}, {-X, yE, -Z}, {X, yE, -Z}});
    poly({{-X, yB, Z}, {X, yB, Z}, {X, yE, Z}, {-X, yE, Z}});
    poly({{X, yB, Z}, {X, yB, -Z}, {X, yE, -Z}, {X, yE, Z}});
    poly({{-X, yB, -Z}, {-X, yB, Z}, {-X, yE, Z}, {-X, yE, -Z}});
    if (r > 0.2f) {
        const float w = thatch ? 0.24f : 0.12f;
        box(m, {-r - 0.1f, yR - 0.08f, -w}, {r + 0.1f, yR + (thatch ? 0.1f : 0.07f), w}, ridge, kAll & ~kNY);
    }
}

// Where a building's roof goes: its frame, shape, orientation and center. Draws the pitch
// jitter from `rng` (a building's dice give it first), so the Mesher and chimneyTop agree.
struct RoofSetup {
    RoofFrame frame{};
    bool hip = false;
    bool alongDepth = false;  // the ridge runs along the building's depth (z)
    float centerZ = 0.0f;
};
RoofSetup roofSetup(const Building& b, Rng& rng) {
    const float j = b.stories > 1 ? b.jetty : 0.0f;  // the top story's jetty
    const float hx = b.halfSize.x, hz = b.halfSize.y + 0.5f * j;
    RoofSetup r;
    r.hip = b.roof == RoofShape::Hip;
    r.alongDepth = r.hip ? hz > hx : b.ridgeAlongDepth;
    r.centerZ = -0.5f * j;
    const bool thatch = b.roofLook == RoofLook::Thatch;
    RoofFrame& f = r.frame;
    f.lx = r.alongDepth ? hz : hx;
    f.lz = r.alongDepth ? hx : hz;
    f.yW = kFloor + static_cast<float>(b.stories) * b.storyHeight;
    f.k = (thatch ? 1.05f : (r.hip ? 0.72f : 0.84f)) * rng.range(0.93f, 1.07f);
    f.oE = thatch ? 0.55f : 0.42f;
    f.oG = thatch ? 0.42f : 0.3f;
    f.t = thatch ? 0.32f : 0.14f;
    return r;
}

// Height of the roof's top surface over building point (x, z).
float roofSurfaceAt(const RoofSetup& r, float x, float z) {
    const RoofFrame& f = r.frame;
    // Into the roof frame: rotationY(pi/2) maps frame (x, z) to building (z, -x).
    const float fx = r.alongDepth ? -(z - r.centerZ) : x;
    const float fz = r.alongDepth ? x : z - r.centerZ;
    const float yR = f.yW + f.k * f.lz + f.t;
    if (r.hip) {
        const float rr = std::max(0.0f, f.lx - f.lz);
        return yR - f.k * std::max(std::fabs(fz), std::fabs(fx) - rr);
    }
    return yR - f.k * std::fabs(fz);
}

// The chimney's footprint center (x, z) and the top of its stack (y), in building space.
// Draws its side from `rng`, after roofSetup.
Vec3 chimneySpot(const Building& b, const RoofSetup& r, Rng& rng) {
    const float side = rng.chance(0.5f) ? -1.0f : 1.0f;
    const float hw = b.halfSize.x, hd = b.halfSize.y;
    float x, z;
    if (r.alongDepth) {
        x = hw * 0.32f;
        z = side * (hd - 0.75f);
    } else {
        x = side * (hw - 0.7f);
        z = hd * 0.32f;
    }
    return {x, roofSurfaceAt(r, x, z) + 0.9f, z};
}

class Mesher {
public:
    Mesher(const Building& b, const BuildingLook& look) : b_(b), look_(look), rng_{b.detail ^ 0x6b1du} {
        hw_ = b.halfSize.x;
        hd_ = b.halfSize.y;
        sh_ = b.storyHeight;
        wallTop_ = kFloor + static_cast<float>(b.stories) * sh_;
        // Window and door frames: dark wood on timber and wooden walls, pale stone on
        // stone, cream on colored plaster.
        const WallLook upper = b.upperWall;
        if (b.timberFrame || upper == WallLook::Logs || upper == WallLook::Planks || upper == WallLook::PlasterCream) {
            frame_ = look.beam;
        } else if (upper == WallLook::Stone || upper == WallLook::Brick || upper == WallLook::Fieldstone) {
            frame_ = look.stoneTrim;
        } else {
            frame_ = look.trim;
        }
    }

    MeshData build() {
        plinth();
        for (int s = 0; s < b_.stories; ++s) story(s);
        corners();
        roof();
        if (b_.chimney) chimney();
        if (hasPorch(b_)) porch();
        if (b_.kind == BuildingKind::Shop && b_.stories > 1) shopAwning();
        if (b_.kind == BuildingKind::Tavern) tavernSign();
        return std::move(m_);
    }

private:
    bool open() const { return b_.kind == BuildingKind::MarketHall; }
    float jetty(int story) const { return story > 0 ? b_.jetty : 0.0f; }
    WallLook wallLook(int story) const { return story == 0 ? b_.wall : b_.upperWall; }
    const Surface& wall(int story) const { return look_.walls[idx(wallLook(story))]; }
    bool timber(int story) const { return b_.timberFrame && isPlaster(wallLook(story)); }

    // Canonical wall space -> building space, for wall side 0 front (-Z), 1 right (+X),
    // 2 back (+Z), 3 left (-X). u runs along the wall: x, z, -x, -z.
    engine::Mat4 sideTransform(int side, int story) const {
        switch (side) {
            case 0: return engine::translation({0.0f, 0.0f, -hd_ - jetty(story)});
            case 1: return engine::translation({hw_, 0.0f, 0.0f}) * engine::rotationY(-0.5f * kPi);
            case 2: return engine::translation({0.0f, 0.0f, hd_}) * engine::rotationY(kPi);
            default: return engine::translation({-hw_, 0.0f, 0.0f}) * engine::rotationY(0.5f * kPi);
        }
    }
    // The u range a side covers.
    Vec2 sideRange(int side, int story) const {
        switch (side) {
            case 0:
            case 2: return {-hw_, hw_};
            case 1: return {-hd_ - jetty(story), hd_};
            default: return {-hd_, hd_ + jetty(story)};
        }
    }

    void plinth() {
        if (open()) return;
        box(m_, {-hw_ - 0.12f, -1.6f, -hd_ - 0.12f}, {hw_ + 0.12f, kFloor, hd_ + 0.12f}, look_.fieldstone, kNoBottom);
    }

    void story(int s) {
        const float y0 = kFloor + static_cast<float>(s) * sh_, y1 = y0 + sh_;
        if (open() && s == 0) {
            marketColumns(y1);
        } else {
            unsigned faces = kAll & ~kPY & ~kNY;
            if (jetty(s) > 0.0f || (open() && s == 1)) faces |= kNY;
            box(m_, {-hw_, y0, -hd_ - jetty(s)}, {hw_, y1, hd_}, wall(s), faces);
            if (s == 0 && b_.jetty > 0.0f && b_.stories > 1) {
                // Joist ends under the overhang.
                for (float u = -hw_ + 0.3f; u < hw_ - 0.1f; u += 0.6f) {
                    box(m_, {u - 0.06f, y1 - 0.14f, -hd_ - b_.jetty}, {u + 0.06f, y1, -hd_}, look_.beam, kAll & ~kPZ);
                }
            }
            if (s == 0 && b_.stories > 1 && !isPlaster(b_.wall) && isPlaster(b_.upperWall) && b_.jetty <= 0.0f) {
                box(m_, {-hw_ - 0.05f, y1 - 0.14f, -hd_ - 0.05f}, {hw_ + 0.05f, y1, hd_ + 0.05f}, look_.stoneTrim);
            }
        }
        const WindowSize ws = windowSize(b_);
        const MeshData window = windowPiece(ws.w, ws.h, s, b_.hasShutters, false);
        const MeshData frontWindow = windowPiece(ws.w, ws.h, s, b_.hasShutters, b_.flowerBoxes);  // flower boxes face the street
        for (int side = 0; side < 4; ++side) {
            MeshData deco;
            const Vec2 range = sideRange(side, s);
            std::vector<float> windows = windowSlots(side, s, range, ws.w);
            for (const float u : windows) {
                deco.append(side == 0 ? frontWindow : window, engine::translation({u, y0 + ws.center, 0.0f}));
            }
            if (side == 0 && s == 0 && !open()) door(deco);
            if (side == 0 && s == 0 && b_.kind == BuildingKind::Shop && b_.stories > 1) displayWindow(deco, y0);
            if (timber(s)) timberFrame(deco, range, y0, y1, windows, ws, side == 0 && s == 0);
            if (!deco.vertices.empty()) m_.append(deco, sideTransform(side, s));
        }
    }

    // Window centers along one side of one story.
    std::vector<float> windowSlots(int side, int s, Vec2 range, float w) const {
        std::vector<float> out;
        const float length = range.y - range.x;
        if (open() && s == 0) return out;
        float spacing = 2.1f;
        if (b_.kind == BuildingKind::TownHouse || b_.kind == BuildingKind::Shop) spacing = 1.75f;
        int n = std::max(1, static_cast<int>((length - 0.8f) / spacing));
        if (b_.kind == BuildingKind::Hut) {
            if (side == 2) return out;  // the back faces the forest
            n = 1;
        }
        // Row houses stand close together: no windows on their sides.
        if ((b_.kind == BuildingKind::TownHouse || b_.kind == BuildingKind::Shop) && (side == 1 || side == 3)) return out;
        const DoorSize door = doorSize(b_);
        for (int i = 0; i < n; ++i) {
            float u = range.x + length * (static_cast<float>(i) + 0.5f) / static_cast<float>(n);
            if (side == 0 && s == 0) {
                if (b_.kind == BuildingKind::Shop && b_.stories > 1) continue;  // the display window
                if (std::fabs(u - b_.doorOffset) < 0.5f * (door.w + w) + 0.45f) {
                    if (b_.kind != BuildingKind::Hut) continue;
                    // A hut has room for one window: beside the door, on the wider side.
                    const float left = b_.doorOffset - 0.5f * door.w - range.x, right = range.y - b_.doorOffset - 0.5f * door.w;
                    u = left > right ? range.x + 0.5f * left : range.y - 0.5f * right;
                    if (std::max(left, right) < w + 0.4f) continue;
                }
            }
            out.push_back(u);
        }
        return out;
    }

    // A window centered on the origin of canonical wall space: glass, muntins, a frame,
    // a sill, maybe shutters and a flower box.
    MeshData windowPiece(float w, float h, int s, bool shutters, bool flowers) {
        MeshData m;
        const float hw = 0.5f * w, hh = 0.5f * h;
        box(m, {-hw, -hh, -0.05f}, {hw, hh, 0.0f}, tiled(look_.glass, std::max(w, h)), kNZ);  // the frame hides its sides
        const Surface& bars = frame_;
        box(m, {-0.025f, -hh, -0.075f}, {0.025f, hh, -0.05f}, bars, kAll & ~kPZ);
        box(m, {-hw, -0.025f, -0.075f}, {hw, 0.025f, -0.05f}, bars, kAll & ~kPZ);
        box(m, {-hw - 0.08f, -hh - 0.04f, -0.09f}, {-hw, hh + 0.08f, 0.0f}, bars, kAll & ~kPZ);
        box(m, {hw, -hh - 0.04f, -0.09f}, {hw + 0.08f, hh + 0.08f, 0.0f}, bars, kAll & ~kPZ);
        box(m, {-hw, hh, -0.09f}, {hw, hh + 0.08f, 0.0f}, bars, kAll & ~kPZ);
        box(m, {-hw - 0.13f, -hh - 0.11f, -0.16f}, {hw + 0.13f, -hh - 0.03f, 0.0f}, bars, kAll & ~kPZ);
        if (shutters) {
            const Surface shutter = paint(b_.shutters);
            for (const float side : {-1.0f, 1.0f}) {
                const float x0 = side * (hw + 0.09f), x1 = side * (hw + 0.09f + 0.5f * w);
                box(m, {std::min(x0, x1), -hh, -0.06f}, {std::max(x0, x1), hh, 0.0f}, shutter, kAll & ~kPZ);
                // A dark slat line across each shutter.
                box(m, {std::min(x0, x1) + 0.05f, -0.03f, -0.07f}, {std::max(x0, x1) - 0.05f, 0.03f, -0.06f}, look_.ink,
                    kNZ | kPY | kNY);
            }
        }
        if (flowers && (s == 0 || b_.kind != BuildingKind::Hut)) {
            // A box of greenery with a few blooms poking out.
            box(m, {-hw - 0.05f, -hh - 0.36f, -0.3f}, {hw + 0.05f, -hh - 0.12f, -0.02f}, look_.planks, kAll & ~kPZ & ~kPY);
            box(m, {-hw, -hh - 0.12f, -0.27f}, {hw, -hh - 0.05f, -0.05f}, paint(Pal::Moss), kAll & ~kPZ & ~kNY);
            const Pal colors[] = {Pal::Pink, Pal::Butter, Pal::Lavender, Pal::Rose, Pal::PeachLight, Pal::Sky};
            const int n = std::max(2, static_cast<int>(w / 0.26f));
            for (int i = 0; i < n; ++i) {
                const float x = -hw + w * (static_cast<float>(i) + 0.5f) / static_cast<float>(n);
                const float z = i % 2 == 0 ? -0.2f : -0.12f;
                box(m, {x - 0.05f, -hh - 0.06f, z - 0.05f}, {x + 0.05f, -hh + 0.03f, z + 0.05f},
                    paint(colors[(static_cast<std::uint32_t>(i) + b_.detail) % 6]), kAll & ~kNY);
            }
        }
        return m;
    }

    void door(MeshData& deco) {
        const DoorSize d = doorSize(b_);
        const float x = b_.doorOffset, hw = 0.5f * d.w;
        const float y0 = kFloor;
        const Surface& wood = look_.doors[static_cast<std::size_t>(b_.doorLook)];
        box(deco, {x - hw, y0, -0.06f}, {x + hw, y0 + d.h, 0.0f}, tiled(wood, 1.0f), kAll & ~kPZ);
        const Surface& trim = (b_.wall == WallLook::Stone || b_.wall == WallLook::Brick || b_.wall == WallLook::Fieldstone)
                                  ? look_.stoneTrim
                                  : look_.beam;
        box(deco, {x - hw - 0.11f, y0, -0.1f}, {x - hw, y0 + d.h + 0.06f, 0.0f}, trim, kAll & ~kPZ);
        box(deco, {x + hw, y0, -0.1f}, {x + hw + 0.11f, y0 + d.h + 0.06f, 0.0f}, trim, kAll & ~kPZ);
        box(deco, {x - hw - 0.16f, y0 + d.h, -0.11f}, {x + hw + 0.16f, y0 + d.h + 0.16f, 0.0f}, trim, kAll & ~kPZ);
        if (b_.kind == BuildingKind::Tavern) {  // a double door: a dark seam down the middle
            box(deco, {x - 0.02f, y0, -0.075f}, {x + 0.02f, y0 + d.h, -0.06f}, look_.ink, kAll & ~kPZ);
        }
        const float knob = b_.kind == BuildingKind::Tavern ? 0.14f : hw - 0.14f;
        box(deco, {x + knob - 0.03f, y0 + 0.95f, -0.1f}, {x + knob + 0.03f, y0 + 1.05f, -0.06f}, paint(Pal::Black), kAll & ~kPZ);
        // The step in front of the threshold, over the plinth.
        box(deco, {x - hw - 0.25f, -0.6f, -0.62f}, {x + hw + 0.25f, y0 - 0.12f, -0.12f}, look_.stoneTrim, kNoBottom & ~kPZ);
    }

    void displayWindow(MeshData& deco, float y0) {
        const DoorSize d = doorSize(b_);
        const float ua = b_.doorOffset > 0.0f ? -hw_ + 0.35f : b_.doorOffset + 0.5f * d.w + 0.35f;
        const float ub = b_.doorOffset > 0.0f ? b_.doorOffset - 0.5f * d.w - 0.35f : hw_ - 0.35f;
        const float w = std::min(ub - ua - 0.3f, 2.2f);
        if (w < 0.8f) return;
        const MeshData window = windowPiece(w, 1.25f, 0, false, false);  // display windows have no shutters
        deco.append(window, engine::translation({0.5f * (ua + ub), y0 + 1.3f, 0.0f}));
    }

    // Dark beams over plaster: rails at the floor and ceiling, posts at the corners and
    // beside the windows, braces in wide bare stretches.
    void timberFrame(MeshData& deco, Vec2 range, float y0, float y1, const std::vector<float>& windows, const WindowSize& ws,
                     bool withDoor) {
        const Surface& beam = look_.beam;
        constexpr float kW = 0.15f, kD = 0.06f;
        box(deco, {range.x, y0, -kD}, {range.y, y0 + kW, 0.0f}, beam, kAll & ~kPZ);
        box(deco, {range.x, y1 - kW, -kD}, {range.y, y1, 0.0f}, beam, kAll & ~kPZ);
        box(deco, {range.x, y0, -kD}, {range.x + kW, y1, 0.0f}, beam, kAll & ~kPZ);
        box(deco, {range.y - kW, y0, -kD}, {range.y, y1, 0.0f}, beam, kAll & ~kPZ);
        // Features along the wall (windows and the door), to put posts and braces between.
        std::vector<Vec2> features;
        const float frameHalf = 0.5f * ws.w + 0.09f + (b_.hasShutters ? 0.5f * ws.w + 0.02f : 0.0f);
        for (const float u : windows) features.push_back({u - frameHalf, u + frameHalf});
        if (withDoor) {
            const DoorSize d = doorSize(b_);
            features.push_back({b_.doorOffset - 0.5f * d.w - 0.12f, b_.doorOffset + 0.5f * d.w + 0.12f});
        }
        std::sort(features.begin(), features.end(), [](Vec2 a, Vec2 b) { return a.x < b.x; });
        if (!b_.hasShutters) {
            for (const float u : windows) {
                for (const float side : {-1.0f, 1.0f}) {
                    const float x = u + side * (0.5f * ws.w + 0.16f);
                    box(deco, {x - 0.06f, y0, -kD}, {x + 0.06f, y1, 0.0f}, beam, kAll & ~kPZ);
                }
            }
        }
        // Braces in the bare stretch at each end of the wall.
        const float first = features.empty() ? range.y : features.front().x;
        const float last = features.empty() ? range.x : features.back().y;
        const float leftGap = first - (range.x + kW), rightGap = (range.y - kW) - last;
        if (leftGap > 0.8f) {
            const float x0 = range.x + kW, x1 = x0 + std::min(leftGap - 0.15f, 1.4f);
            slantedBeam(deco, {x0 + 0.05f, y0 + kW}, {x1, y1 - kW}, 0.13f, kD, beam);
        }
        // A bare wall gets one brace, or two if they don't cross.
        if (rightGap > 0.8f && (!features.empty() || rightGap > 3.2f)) {
            const float x1 = range.y - kW, x0 = x1 - std::min(rightGap - 0.15f, 1.4f);
            slantedBeam(deco, {x1 - 0.05f, y0 + kW}, {x0, y1 - kW}, 0.13f, kD, beam);
        }
    }

    void corners() {
        for (int s = 0; s < b_.stories; ++s) {
            if (open() && s == 0) continue;
            const float y0 = kFloor + static_cast<float>(s) * sh_, y1 = y0 + sh_;
            const WallLook w = wallLook(s);
            const float zFront = -hd_ - jetty(s);
            for (const float sx : {-1.0f, 1.0f}) {
                for (const float sz : {-1.0f, 1.0f}) {
                    const float cx = sx * hw_, cz = sz > 0.0f ? hd_ : zFront;
                    if (w == WallLook::Logs) {  // crossed log ends
                        box(m_, {cx - 0.16f, y0 - 0.02f, cz - 0.16f}, {cx + 0.16f, y1 + 0.04f, cz + 0.16f},
                            look_.walls[idx(WallLook::Logs)]);
                    } else if (w == WallLook::Planks) {
                        box(m_, {cx - 0.08f, y0, cz - 0.08f}, {cx + 0.08f, y1, cz + 0.08f}, look_.beam, kAll & ~kNY);
                    } else if (w == WallLook::Stone || w == WallLook::Brick) {  // quoins
                        int i = 0;
                        for (float y = y0 + 0.04f; y + 0.26f < y1; y += 0.42f, ++i) {
                            const float lx = i % 2 == 0 ? 0.48f : 0.26f, lz = i % 2 == 0 ? 0.26f : 0.48f;
                            box(m_, {std::min(cx - sx * lx, cx + sx * 0.035f), y, std::min(cz - sz * lz, cz + sz * 0.035f)},
                                {std::max(cx - sx * lx, cx + sx * 0.035f), y + 0.3f, std::max(cz - sz * lz, cz + sz * 0.035f)},
                                look_.stoneTrim);
                        }
                    }
                }
            }
        }
    }

    void marketColumns(float y1) {
        // Columns around the open floor, a beam over them.
        const int nx = std::max(2, static_cast<int>(std::ceil(2.0f * hw_ / 2.4f)) + 1);
        const int nz = std::max(2, static_cast<int>(std::ceil(2.0f * hd_ / 2.4f)) + 1);
        const auto column = [&](float x, float z) {
            box(m_, {x - 0.2f, -0.4f, z - 0.2f}, {x + 0.2f, y1, z + 0.2f}, look_.stone, kNoBottom);
        };
        for (int i = 0; i < nx; ++i) {
            const float x = -hw_ + 0.2f + (2.0f * hw_ - 0.4f) * static_cast<float>(i) / static_cast<float>(nx - 1);
            column(x, -hd_ + 0.2f);
            column(x, hd_ - 0.2f);
        }
        for (int i = 1; i + 1 < nz; ++i) {
            const float z = -hd_ + 0.2f + (2.0f * hd_ - 0.4f) * static_cast<float>(i) / static_cast<float>(nz - 1);
            column(-hw_ + 0.2f, z);
            column(hw_ - 0.2f, z);
        }
        box(m_, {-hw_, y1 - 0.3f, -hd_}, {hw_, y1, hd_}, look_.beam, kAll & ~kPY);
    }

    // --- roof --------------------------------------------------------------------------------
    void roof() {
        roof_ = roofSetup(b_, rng_);
        const RoofFrame& f = roof_.frame;
        const RoofLook rl = b_.roofLook;
        const bool thatch = rl == RoofLook::Thatch;
        MeshData r;
        const Surface& surface = look_.roofs[idx(rl)];
        if (roof_.hip) {
            hipRoof(r, f, surface, paint(look_.ridges[idx(rl)]), thatch);
        } else {
            gableRoof(r, f, surface, &wall(b_.stories - 1), paint(look_.ridges[idx(rl)]), thatch);
        }
        m_.append(r, engine::translation({0.0f, 0.0f, roof_.centerZ}) *
                         engine::rotationY(roof_.alongDepth ? 0.5f * kPi : 0.0f));
    }

    void chimney() {
        const Vec3 spot = chimneySpot(b_, roof_, rng_);
        const float x = spot.x, z = spot.z, top = spot.y;
        const bool brick = b_.wall == WallLook::Brick || b_.upperWall == WallLook::Brick ||
                           b_.kind == BuildingKind::TownHouse || b_.kind == BuildingKind::Shop;
        const Surface& s = brick ? look_.brick : look_.fieldstone;
        box(m_, {x - 0.3f, wallTop_ - 0.5f, z - 0.3f}, {x + 0.3f, top, z + 0.3f}, s, kAll & ~kNY & ~kPY);
        box(m_, {x - 0.37f, top, z - 0.37f}, {x + 0.37f, top + 0.1f, z + 0.37f}, look_.stoneTrim, kAll & ~kNY);
        box(m_, {x - 0.2f, top + 0.1f, z - 0.2f}, {x + 0.2f, top + 0.12f, z + 0.2f}, look_.ink, kPY | kPX | kNX | kPZ | kNZ);
    }

    void porch() {
        const DoorSize d = doorSize(b_);
        const float x = b_.doorOffset, half = 0.5f * d.w + 0.6f, depth = 1.15f;
        const float yWall = kFloor + d.h + 0.42f, yFront = yWall - 0.32f;
        const Surface& roof = look_.roofs[idx(b_.roofLook)];
        const float front = -hd_ - depth;
        slab(m_, {x - half, yWall, -hd_}, {x + half, yWall, -hd_}, {x + half, yFront, front}, {x - half, yFront, front}, 0.1f,
             roof, look_.beam);
        for (const float s : {-1.0f, 1.0f}) {
            const float px = x + s * (half - 0.14f);
            box(m_, {px - 0.07f, -0.2f, front + 0.08f}, {px + 0.07f, yFront - 0.08f, front + 0.22f}, look_.beam, kNoBottom);
        }
    }

    void shopAwning() {
        const DoorSize d = doorSize(b_);
        const float ua = b_.doorOffset > 0.0f ? -hw_ + 0.3f : b_.doorOffset + 0.5f * d.w + 0.3f;
        const float ub = b_.doorOffset > 0.0f ? b_.doorOffset - 0.5f * d.w - 0.3f : hw_ - 0.3f;
        if (ub - ua < 1.2f) return;
        const float y = kFloor + 2.3f, z = -hd_, depth = 1.2f, drop = 0.5f;
        const Surface& cloth = look_.awnings[b_.detail % 4];
        slab(m_, {ua, y, z}, {ub, y, z}, {ub, y - drop, z - depth}, {ua, y - drop, z - depth}, 0.04f, cloth, cloth);
        Surface valance = engine::doubleSided(cloth);
        const float lo = y - drop - 0.26f, hi = y - drop - 0.05f, front = z - depth;
        const Vec3 q[4] = {{ub, lo, front}, {ua, lo, front}, {ua, hi, front}, {ub, hi, front}};
        m_.addPolygon(q, valance);
    }

    void tavernSign() {
        const DoorSize d = doorSize(b_);
        const float u = b_.doorOffset + 0.5f * d.w + 0.9f;
        const float y = kFloor + sh_ + 0.15f, z = -hd_ - jetty(1);
        box(m_, {u - 0.035f, y - 0.04f, z - 1.0f}, {u + 0.035f, y + 0.04f, z}, look_.ink, kAll & ~kPZ);
        box(m_, {u - 0.02f, y - 0.15f, z - 0.3f}, {u + 0.02f, y, z - 0.02f}, look_.ink);  // brace
        box(m_, {u - 0.025f, y - 0.78f, z - 0.98f}, {u + 0.025f, y - 0.1f, z - 0.22f}, look_.ink);
        box(m_, {u - 0.035f, y - 0.74f, z - 0.94f}, {u + 0.035f, y - 0.14f, z - 0.26f}, look_.sign);
        for (const float s : {-1.0f, 1.0f}) {  // a mug on both faces
            const float x0 = u + s * 0.035f, x1 = u + s * 0.05f;
            box(m_, {std::min(x0, x1), y - 0.6f, z - 0.68f}, {std::max(x0, x1), y - 0.3f, z - 0.5f}, paint(Pal::Ochre));
            box(m_, {std::min(x0, x1), y - 0.54f, z - 0.5f}, {std::max(x0, x1), y - 0.38f, z - 0.44f}, paint(Pal::Ochre));
            box(m_, {std::min(x0, x1), y - 0.34f, z - 0.7f}, {std::max(x0, x1), y - 0.28f, z - 0.48f}, paint(Pal::Cream));
        }
    }

    const Building& b_;
    const BuildingLook& look_;
    Rng rng_;
    MeshData m_;
    float hw_ = 0.0f, hd_ = 0.0f, sh_ = 0.0f, wallTop_ = 0.0f;
    Surface frame_;
    RoofSetup roof_;
};

// --- settlement props -------------------------------------------------------------------

MeshData barrel(const BuildingLook& look, int variant) {
    MeshData m;
    const Surface staves = tiled(look.staves, 0.6f);
    m.addCylinder({}, 0.27f, 0.32f, 0.42f, 8, staves, false);
    m.addCylinder({0.0f, 0.42f, 0.0f}, 0.32f, 0.27f, 0.43f, 8, staves, false);
    const Surface hoop = paint(Pal::Slate);
    m.addCylinder({0.0f, 0.06f, 0.0f}, 0.29f, 0.29f, 0.05f, 8, hoop, false);
    m.addCylinder({0.0f, 0.39f, 0.0f}, 0.335f, 0.335f, 0.06f, 8, hoop, false);
    m.addCylinder({0.0f, 0.74f, 0.0f}, 0.29f, 0.29f, 0.05f, 8, hoop, false);
    m.addDisc({0.0f, 0.85f, 0.0f}, 0.27f, 8, paint(variant == 1 ? Pal::Bark : Pal::Umber));
    if (variant == 1) box(m, {-0.12f, 0.85f, -0.03f}, {0.12f, 0.89f, 0.03f}, paint(Pal::Umber), kNoBottom);
    return m;
}

MeshData crate(const BuildingLook& look, int variant) {
    MeshData m;
    const Surface wood = tiled(look.crate, 0.88f);
    if (variant == 2) {  // open, with apples
        m.addBox({0.0f, 0.33f, 0.0f}, {0.44f, 0.33f, 0.44f}, wood);
        box(m, {-0.39f, 0.6f, -0.39f}, {0.39f, 0.665f, 0.39f}, paint(Pal::Umber), kPY);
        Rng rng{77};
        for (int i = 0; i < 9; ++i) {
            const Vec3 at{rng.range(-0.26f, 0.26f), 0.7f + rng.range(0.0f, 0.06f), rng.range(-0.26f, 0.26f)};
            m.addIcosphere(at, {0.1f, 0.09f, 0.1f}, paint(i % 4 == 0 ? Pal::Grass : Pal::Rose), 0);
        }
        return m;
    }
    m.addBox({0.0f, 0.44f, 0.0f}, {0.44f, 0.44f, 0.44f}, wood);
    if (variant == 1) {
        MeshData top;
        top.addBox({0.0f, 0.34f, 0.0f}, {0.34f, 0.34f, 0.34f}, tiled(look.crate, 0.68f));
        m.append(top, engine::translation({0.05f, 0.88f, -0.04f}) * engine::rotationY(0.4f));
    }
    return m;
}

void smallRoof(MeshData& m, float lx, float lz, float yW, float k, const Surface& roof, const Surface& ridge) {
    gableRoof(m, {lx, lz, yW, k, 0.22f, 0.2f, 0.08f}, roof, nullptr, ridge, false);
}

MeshData well(const BuildingLook& look, int variant) {
    MeshData m;
    m.addCylinder({}, 0.9f, 0.86f, 0.75f, 10, tiled(look.fieldstone, 1.2f), true);
    m.addCylinder({0.0f, 0.72f, 0.0f}, 0.95f, 0.95f, 0.12f, 10, look.stoneTrim, true);
    m.addDisc({0.0f, 0.855f, 0.0f}, 0.68f, 10, paint(Pal::Denim));
    for (const float s : {-1.0f, 1.0f}) {
        box(m, {s * 0.78f - 0.07f, 0.8f, -0.07f}, {s * 0.78f + 0.07f, 2.2f, 0.07f}, look.beam, kNoBottom);
    }
    lyingCylinder(m, {0.0f, 1.8f, 0.0f}, 0.06f, 1.5f, 6, look.bark, paint(Pal::Sand));
    box(m, {-0.012f, 1.25f, -0.012f}, {0.012f, 1.76f, 0.012f}, paint(Pal::Sand));
    m.addCylinder({0.0f, 1.05f, 0.0f}, 0.11f, 0.14f, 0.22f, 7, tiled(look.staves, 0.4f), true);
    const RoofLook roofs[] = {RoofLook::TilePink, RoofLook::TileSky, RoofLook::TileMint, RoofLook::Shingles};
    const RoofLook rl = roofs[variant % 4];
    smallRoof(m, 0.95f, 0.62f, 2.15f, 0.9f, look.roofs[idx(rl)], paint(look.ridges[idx(rl)]));
    return m;
}

MeshData fountain(const BuildingLook& look) {
    MeshData m;
    const Surface stone = tiled(look.stone, 1.2f);
    m.addCylinder({}, 1.6f, 1.6f, 0.5f, 12, stone, true);
    m.addCylinder({0.0f, 0.48f, 0.0f}, 1.66f, 1.66f, 0.14f, 12, look.stoneTrim, true);
    m.addDisc({0.0f, 0.635f, 0.0f}, 1.42f, 12, tiled(look.water, 2.0f));
    m.addCylinder({0.0f, 0.62f, 0.0f}, 0.24f, 0.2f, 0.85f, 8, look.stoneTrim, false);
    m.addCylinder({0.0f, 1.44f, 0.0f}, 0.2f, 0.62f, 0.24f, 10, stone, true);
    m.addDisc({0.0f, 1.685f, 0.0f}, 0.52f, 10, tiled(look.water, 2.0f));
    m.addCylinder({0.0f, 1.66f, 0.0f}, 0.1f, 0.06f, 0.35f, 6, look.stoneTrim, true);
    m.addIcosphere({0.0f, 2.08f, 0.0f}, {0.12f, 0.12f, 0.12f}, look.stoneTrim, 0);
    for (int k = 0; k < 4; ++k) {  // water pouring from the bowl
        const Vec2 d = settlement::direction(kPi * 0.25f + kPi * 0.5f * static_cast<float>(k));
        const Vec3 c{d.x * 0.64f, 1.15f, d.y * 0.64f};
        box(m, c - Vec3{0.035f, 0.5f, 0.035f}, c + Vec3{0.035f, 0.5f, 0.035f}, paint(Pal::SkyLight), kAll & ~kNY & ~kPY);
    }
    return m;
}

MeshData lampPost(const BuildingLook& look) {
    MeshData m;
    const Surface iron = paint(Pal::Black);
    box(m, {-0.13f, -0.1f, -0.13f}, {0.13f, 0.22f, 0.13f}, look.stoneTrim, kNoBottom);
    box(m, {-0.045f, 0.22f, -0.045f}, {0.045f, 2.32f, 0.045f}, iron, kAll & ~kNY & ~kPY);
    box(m, {-0.16f, 2.32f, -0.16f}, {0.16f, 2.37f, 0.16f}, iron);
    box(m, {-0.12f, 2.37f, -0.12f}, {0.12f, 2.68f, 0.12f}, look.lantern, kAll & ~kNY & ~kPY);
    for (const float sx : {-1.0f, 1.0f}) {
        for (const float sz : {-1.0f, 1.0f}) {
            box(m, {sx * 0.12f - 0.025f, 2.37f, sz * 0.12f - 0.025f}, {sx * 0.12f + 0.025f, 2.68f, sz * 0.12f + 0.025f}, iron,
                kAll & ~kNY & ~kPY);
        }
    }
    MeshData cap;
    cap.addCone({}, 0.24f, 0.24f, 4, iron, true);
    m.append(cap, engine::translation({0.0f, 2.68f, 0.0f}) * engine::rotationY(kPi * 0.25f));
    m.addIcosphere({0.0f, 2.97f, 0.0f}, {0.05f, 0.05f, 0.05f}, iron, 0);
    return m;
}

MeshData bench(const BuildingLook& look) {
    MeshData m;
    const Surface wood = tiled(look.planks, 1.0f);
    box(m, {-0.8f, 0.4f, -0.21f}, {0.8f, 0.47f, 0.21f}, wood);
    box(m, {-0.8f, 0.56f, 0.18f}, {0.8f, 0.8f, 0.24f}, wood);
    for (const float s : {-1.0f, 1.0f}) {
        box(m, {s * 0.62f - 0.05f, 0.0f, -0.18f}, {s * 0.62f + 0.05f, 0.4f, 0.16f}, look.beam, kNoBottom);
        box(m, {s * 0.62f - 0.04f, 0.4f, 0.17f}, {s * 0.62f + 0.04f, 0.8f, 0.25f}, look.beam, kNoBottom);
    }
    return m;
}

MeshData signpost(const BuildingLook& look) {
    MeshData m;
    box(m, {-0.06f, -0.1f, -0.06f}, {0.06f, 2.1f, 0.06f}, look.beam, kNoBottom);
    MeshData cap;
    cap.addCone({}, 0.1f, 0.12f, 4, look.beam, true);
    m.append(cap, engine::translation({0.0f, 2.1f, 0.0f}) * engine::rotationY(kPi * 0.25f));
    const Surface board = paint(Pal::Sand);
    const Surface ink = paint(Pal::Umber);
    for (const auto& [dir, y] : {std::pair{1.0f, 1.72f}, std::pair{-1.0f, 1.42f}}) {
        const float x0 = dir * 0.07f, x1 = dir * 0.62f, tip = dir * 0.8f;
        const unsigned faces = kAll & (dir > 0 ? ~kPX : ~kNX);  // the tip closes that end
        box(m, {std::min(x0, x1), y - 0.11f, -0.03f}, {std::max(x0, x1), y + 0.11f, 0.03f}, board, faces);
        const Vec3 inside{x1, y, 0.0f};
        outward(m, inside, {{x1, y - 0.11f, -0.03f}, {tip, y, -0.03f}, {x1, y + 0.11f, -0.03f}}, board);
        outward(m, inside, {{x1, y - 0.11f, 0.03f}, {tip, y, 0.03f}, {x1, y + 0.11f, 0.03f}}, board);
        outward(m, inside, {{x1, y - 0.11f, -0.03f}, {tip, y, -0.03f}, {tip, y, 0.03f}, {x1, y - 0.11f, 0.03f}}, board);
        outward(m, inside, {{x1, y + 0.11f, -0.03f}, {tip, y, -0.03f}, {tip, y, 0.03f}, {x1, y + 0.11f, 0.03f}}, board);
        for (const float line : {0.04f, -0.04f}) {  // a painted name, front and back
            const float a = dir * 0.16f, b = dir * (line > 0.0f ? 0.56f : 0.46f);
            box(m, {std::min(a, b), y + line - 0.012f, -0.036f}, {std::max(a, b), y + line + 0.012f, 0.036f}, ink, kPZ | kNZ);
        }
    }
    return m;
}

MeshData fence(const BuildingLook& look, int variant) {
    MeshData m;
    if (variant == 0) {
        for (const float s : {-1.0f, 1.0f}) {
            box(m, {s * 0.95f - 0.06f, -0.1f, -0.06f}, {s * 0.95f + 0.06f, 1.0f, 0.06f}, look.bark, kNoBottom);
        }
        for (const float y : {0.42f, 0.78f}) box(m, {-1.0f, y, -0.035f}, {1.0f, y + 0.09f, 0.035f}, look.bark);
        return m;
    }
    const Surface white = paint(Pal::Cream);
    for (const float s : {-1.0f, 1.0f}) {
        box(m, {s * 0.95f - 0.055f, -0.1f, -0.055f}, {s * 0.95f + 0.055f, 0.98f, 0.055f}, white, kNoBottom);
    }
    for (const float y : {0.22f, 0.66f}) box(m, {-1.0f, y, 0.025f}, {1.0f, y + 0.07f, 0.07f}, white);
    for (int i = 0; i < 9; ++i) {
        const float x = -0.8f + 0.2f * static_cast<float>(i);
        box(m, {x - 0.045f, 0.02f, -0.02f}, {x + 0.045f, 0.82f, 0.025f}, white, kAll & ~kPY & ~kNY);
        const Vec3 inside{x, 0.85f, 0.0f};
        outward(m, inside, {{x - 0.045f, 0.82f, -0.02f}, {x + 0.045f, 0.82f, -0.02f}, {x, 0.92f, -0.02f}}, white);
        outward(m, inside, {{x - 0.045f, 0.82f, 0.025f}, {x + 0.045f, 0.82f, 0.025f}, {x, 0.92f, 0.025f}}, white);
        for (const float edge : {x - 0.045f, x + 0.045f}) {
            outward(m, inside, {{edge, 0.82f, -0.02f}, {x, 0.92f, -0.02f}, {x, 0.92f, 0.025f}, {edge, 0.82f, 0.025f}}, white);
        }
    }
    return m;
}

MeshData marketStall(const BuildingLook& look, int variant) {
    MeshData m;
    const Surface wood = tiled(look.planks, 1.0f);
    box(m, {-1.15f, 0.0f, -0.5f}, {1.15f, 0.88f, 0.2f}, wood, kNoBottom);
    box(m, {-1.22f, 0.88f, -0.58f}, {1.22f, 0.95f, 0.26f}, look.beam);
    for (const float s : {-1.0f, 1.0f}) {
        box(m, {s * 1.15f - 0.05f, 0.0f, -0.6f}, {s * 1.15f + 0.05f, 2.15f, -0.5f}, look.beam, kNoBottom);
        box(m, {s * 1.15f - 0.05f, 0.0f, 0.7f}, {s * 1.15f + 0.05f, 2.5f, 0.8f}, look.beam, kNoBottom);
    }
    const Surface& cloth = look.awnings[static_cast<std::size_t>(variant % 4)];
    slab(m, {-1.35f, 2.55f, 0.9f}, {1.35f, 2.55f, 0.9f}, {1.35f, 2.12f, -0.95f}, {-1.35f, 2.12f, -0.95f}, 0.04f, cloth, cloth);
    const Vec3 v[4] = {{1.35f, 1.86f, -0.95f}, {-1.35f, 1.86f, -0.95f}, {-1.35f, 2.07f, -0.95f}, {1.35f, 2.07f, -0.95f}};
    m.addPolygon(v, engine::doubleSided(cloth));
    // Goods on the counter.
    Rng rng{static_cast<std::uint32_t>(301 + variant)};
    const float top = 0.95f;
    switch (variant % 4) {
        case 0:  // apples and pears in baskets
            for (int b = 0; b < 2; ++b) {
                const float x = b == 0 ? -0.55f : 0.45f;
                m.addCylinder({x, top, -0.2f}, 0.26f, 0.3f, 0.14f, 8, paint(Pal::Ochre), true);
                for (int i = 0; i < 6; ++i) {
                    const Vec3 at{x + rng.range(-0.17f, 0.17f), top + 0.18f, -0.2f + rng.range(-0.17f, 0.17f)};
                    m.addIcosphere(at, {0.085f, 0.08f, 0.085f}, paint(b == 0 ? Pal::Rose : Pal::Grass), 0);
                }
            }
            break;
        case 1:  // cabbages and carrots
            for (int i = 0; i < 5; ++i) {
                const float x = -0.8f + 0.28f * static_cast<float>(i);
                m.addIcosphere({x, top + 0.12f, -0.25f}, {0.13f, 0.12f, 0.13f}, paint(Pal::Mint), 0);
            }
            for (int i = 0; i < 4; ++i) {
                const float x = 0.55f + 0.1f * static_cast<float>(i);
                box(m, {x - 0.03f, top, -0.4f}, {x + 0.03f, top + 0.05f, -0.05f}, paint(Pal::Peach));
            }
            break;
        case 2:  // bread and cheese
            for (int i = 0; i < 4; ++i) {
                const float x = -0.8f + 0.32f * static_cast<float>(i);
                m.addIcosphere({x, top + 0.08f, -0.25f}, {0.16f, 0.08f, 0.1f}, paint(Pal::Ochre), 0);
            }
            m.addCylinder({0.6f, top, -0.2f}, 0.22f, 0.22f, 0.12f, 9, paint(Pal::Butter), true);
            m.addCylinder({0.6f, top + 0.12f, -0.2f}, 0.17f, 0.17f, 0.1f, 9, paint(Pal::Yellow), true);
            break;
        default:  // pots and jugs
            for (int i = 0; i < 5; ++i) {
                const float x = -0.85f + 0.4f * static_cast<float>(i);
                const float h = 0.18f + 0.1f * static_cast<float>(i % 2);
                m.addCylinder({x, top, -0.22f}, 0.12f, 0.08f, h, 7, paint(i % 2 == 0 ? Pal::Clay : Pal::Sky), true);
            }
            break;
    }
    return m;
}

MeshData cropRow(int variant) {
    MeshData m;
    Rng rng{static_cast<std::uint32_t>(401 + variant)};
    switch (variant) {
        case 0:  // cabbages
            for (int i = 0; i < 5; ++i) {
                const float x = -0.6f + 0.3f * static_cast<float>(i);
                m.addIcosphere({x, 0.12f, 0.0f}, {0.15f, 0.13f, 0.15f}, engine::swaying(paint(Pal::Mint), 0.08f), 0);
                m.addIcosphere({x, 0.06f, 0.0f}, {0.22f, 0.06f, 0.2f}, engine::swaying(paint(Pal::Moss), 0.12f), 0);
            }
            break;
        case 1:  // wheat
            for (int i = 0; i < 18; ++i) {
                const float x = -0.72f + 1.44f * (static_cast<float>(i) + rng.range(0.0f, 0.8f)) / 18.0f;
                const Vec3 base{x, 0.0f, rng.range(-0.15f, 0.15f)};
                const Vec3 tip = base + Vec3{rng.range(-0.08f, 0.08f), rng.range(0.65f, 0.85f), rng.range(-0.08f, 0.08f)};
                blade(m, base, tip, 0.09f, engine::swaying(paint(i % 3 == 0 ? Pal::Yellow : Pal::Ochre), 0.6f));
            }
            break;
        case 2:  // flowers
            for (int i = 0; i < 9; ++i) {
                const float x = -0.68f + 0.17f * static_cast<float>(i);
                const float h = rng.range(0.32f, 0.45f);
                const Vec3 base{x, 0.0f, rng.range(-0.1f, 0.1f)};
                blade(m, base, base + Vec3{0.0f, h, 0.0f}, 0.04f, engine::swaying(paint(Pal::Moss), 0.5f));
                const Pal petals[] = {Pal::Pink, Pal::Lavender, Pal::Butter, Pal::Peach, Pal::Sky};
                m.addIcosphere(base + Vec3{0.0f, h, 0.0f}, {0.07f, 0.05f, 0.07f}, engine::swaying(paint(petals[i % 5]), 0.5f), 0);
            }
            break;
        default:  // leafy greens
            for (int i = 0; i < 7; ++i) {
                const Vec3 c{-0.6f + 0.2f * static_cast<float>(i), 0.0f, 0.0f};
                for (int k = 0; k < 4; ++k) {
                    const float a = kTwoPi * static_cast<float>(k) / 4.0f + rng.range(0.0f, 1.0f);
                    blade(m, c, c + Vec3{std::cos(a) * 0.1f, 0.28f, std::sin(a) * 0.1f}, 0.09f,
                          engine::swaying(paint(k % 2 == 0 ? Pal::Grass : Pal::Forest), 0.4f));
                }
            }
            break;
    }
    m.fadeSwayToBase(0.6f);
    m.blendNormals({0.0f, 1.0f, 0.0f}, 0.5f);
    return m;
}

MeshData woodpile(const BuildingLook& look) {
    MeshData m;
    const Surface ends = paint(Pal::Sand);
    const float r = 0.13f;
    for (const auto& [y, z] : {std::pair{r, -0.27f}, std::pair{r, 0.0f}, std::pair{r, 0.27f}, std::pair{r * 2.7f, -0.135f},
                               std::pair{r * 2.7f, 0.135f}, std::pair{r * 4.4f, 0.0f}}) {
        lyingCylinder(m, {0.0f, y - 0.02f, z}, r, 1.6f, 6, look.bark, ends);
    }
    return m;
}

MeshData haystack(const BuildingLook& look) {
    MeshData m;
    const Surface hay = tiled(look.thatch, 1.4f);
    m.addCylinder({}, 1.0f, 0.9f, 0.85f, 9, hay, false);
    m.addCone({0.0f, 0.85f, 0.0f}, 0.9f, 0.95f, 9, hay, false);
    return m;
}

MeshData planter(const BuildingLook& look, int variant) {
    MeshData m;
    const Surface body = variant == 0 ? tiled(look.planks, 0.8f) : paint(Pal::Clay);
    box(m, {-0.5f, 0.0f, -0.2f}, {0.5f, 0.34f, 0.2f}, body, kNoBottom);
    box(m, {-0.45f, 0.34f, -0.15f}, {0.45f, 0.36f, 0.15f}, paint(Pal::Umber), kPY);
    const Pal sets[2][3] = {{Pal::Pink, Pal::Butter, Pal::Lavender}, {Pal::Rose, Pal::PeachLight, Pal::Sky}};
    box(m, {-0.45f, 0.34f, -0.15f}, {0.45f, 0.44f, 0.15f}, paint(Pal::Moss), kAll & ~kNY);
    for (int i = 0; i < 5; ++i) {
        const float x = -0.36f + 0.18f * static_cast<float>(i), z = i % 2 == 0 ? -0.06f : 0.06f;
        box(m, {x - 0.06f, 0.4f, z - 0.06f}, {x + 0.06f, 0.52f, z + 0.06f}, paint(sets[variant % 2][i % 3]), kAll & ~kNY);
    }
    return m;
}

}  // namespace

BuildingLook BuildingLook::make(const std::function<int(std::string_view)>& layerOf) {
    const auto material = [&](std::string_view name, float tileSize, Pal fallback) {
        const int layer = layerOf ? layerOf(name) : -1;
        return layer >= 0 ? engine::texturedSurface(layer, tileSize) : paint(fallback);
    };
    BuildingLook look;
    look.walls[idx(WallLook::Logs)] = material("logs", 1.2f, Pal::Bark);
    look.walls[idx(WallLook::Planks)] = material("planks", 1.0f, Pal::Bark);
    look.walls[idx(WallLook::PlasterCream)] = material("plaster_cream", 2.0f, Pal::Cream);
    look.walls[idx(WallLook::PlasterPeach)] = material("plaster_peach", 2.0f, Pal::PeachLight);
    look.walls[idx(WallLook::PlasterButter)] = material("plaster_butter", 2.0f, Pal::Butter);
    look.walls[idx(WallLook::PlasterPink)] = material("plaster_pink", 2.0f, Pal::PinkLight);
    look.walls[idx(WallLook::PlasterMint)] = material("plaster_mint", 2.0f, Pal::MintLight);
    look.walls[idx(WallLook::PlasterSky)] = material("plaster_sky", 2.0f, Pal::SkyLight);
    look.walls[idx(WallLook::PlasterLavender)] = material("plaster_lavender", 2.0f, Pal::LavenderLight);
    look.walls[idx(WallLook::Stone)] = material("stone_wall", 1.6f, Pal::Stone);
    look.walls[idx(WallLook::Brick)] = material("brick", 1.2f, Pal::Peach);
    look.walls[idx(WallLook::Fieldstone)] = material("fieldstone", 1.4f, Pal::StoneLight);

    look.roofs[idx(RoofLook::Thatch)] = material("thatch", 1.6f, Pal::Ochre);
    look.roofs[idx(RoofLook::Shingles)] = material("shingles", 1.2f, Pal::Bark);
    look.roofs[idx(RoofLook::TilePink)] = material("roof_pink", 1.2f, Pal::Pink);
    look.roofs[idx(RoofLook::TileSky)] = material("roof_sky", 1.2f, Pal::Sky);
    look.roofs[idx(RoofLook::TileMint)] = material("roof_mint", 1.2f, Pal::Mint);
    look.roofs[idx(RoofLook::TileLavender)] = material("roof_lavender", 1.2f, Pal::Lavender);
    look.roofs[idx(RoofLook::TilePeach)] = material("roof_peach", 1.2f, Pal::Peach);
    look.roofs[idx(RoofLook::TileButter)] = material("roof_butter", 1.2f, Pal::Yellow);
    look.roofs[idx(RoofLook::TileClay)] = material("roof_clay", 1.2f, Pal::Clay);
    look.roofs[idx(RoofLook::TileSlate)] = material("roof_slate", 1.2f, Pal::Slate);
    look.ridges = {Pal::Ochre, Pal::Umber, Pal::Rose, Pal::Blue, Pal::Moss, Pal::Violet,
                   Pal::Clay, Pal::Ochre, Pal::Umber, Pal::Stone};

    look.doors[static_cast<std::size_t>(DoorLook::Wood)] = material("door_wood", 1.0f, Pal::Bark);
    look.doors[static_cast<std::size_t>(DoorLook::Sky)] = material("door_sky", 1.0f, Pal::Sky);
    look.doors[static_cast<std::size_t>(DoorLook::Mint)] = material("door_mint", 1.0f, Pal::Mint);
    look.doors[static_cast<std::size_t>(DoorLook::Rose)] = material("door_rose", 1.0f, Pal::Rose);
    look.awnings = {material("awning_pink", 1.0f, Pal::Pink), material("awning_sky", 1.0f, Pal::Sky),
                    material("awning_mint", 1.0f, Pal::Mint), material("awning_butter", 1.0f, Pal::Butter)};

    look.glass = material("glass", 1.0f, Pal::Denim);
    look.lantern = material("lantern", 1.0f, Pal::Butter);
    look.embers = material("embers", 0.5f, Pal::Yellow);
    look.metal = material("metal_iron", 0.5f, Pal::Stone);
    look.water = material("water", 2.0f, Pal::Sky);
    look.staves = material("staves", 0.6f, Pal::Bark);
    look.crate = material("crate", 0.88f, Pal::Bark);
    look.planks = material("planks", 1.0f, Pal::Bark);
    look.thatch = material("thatch", 1.6f, Pal::Ochre);
    look.fieldstone = material("fieldstone", 1.4f, Pal::StoneLight);
    look.stone = material("stone_wall", 1.6f, Pal::Stone);
    look.brick = material("brick", 1.0f, Pal::Peach);
    look.bark = material("bark", 1.0f, Pal::Bark);
    look.beam = paint(Pal::Umber);
    look.trim = paint(Pal::Cream);
    look.stoneTrim = paint(Pal::StoneLight);
    look.ink = paint(Pal::Black);
    look.sign = paint(Pal::Butter);
    return look;
}

// One straight run of a town wall (fieldstone with a cap, a pillar at each end) or a town
// fence (rails between posts), exactly as long as the run.
MeshData wallRunModel(const Building& b, const BuildingLook& look) {
    MeshData m;
    const float half = b.halfSize.x;
    if (b.kind == BuildingKind::TownWall) {
        const float h = b.storyHeight, t = b.halfSize.y;
        box(m, {-half, -0.4f, -t}, {half, h, t}, tiled(look.fieldstone, 1.4f), kNoBottom);
        box(m, {-half - 0.02f, h, -t - 0.06f}, {half + 0.02f, h + 0.14f, t + 0.06f}, look.stoneTrim, kNoBottom);
        for (const float end : {-half, half}) {
            box(m, {end - 0.4f, -0.4f, -0.4f}, {end + 0.4f, h + 0.45f, 0.4f}, tiled(look.fieldstone, 1.4f), kNoBottom);
            box(m, {end - 0.47f, h + 0.45f, -0.47f}, {end + 0.47f, h + 0.58f, 0.47f}, look.stoneTrim, kNoBottom);
        }
        return m;
    }
    const int posts = std::max(1, static_cast<int>(std::round(2.0f * half / 2.0f)));
    for (int i = 0; i <= posts; ++i) {
        const float x = -half + 2.0f * half * static_cast<float>(i) / static_cast<float>(posts);
        box(m, {x - 0.06f, -0.1f, -0.06f}, {x + 0.06f, 1.0f, 0.06f}, look.bark, kNoBottom);
    }
    for (const float y : {0.42f, 0.78f}) box(m, {-half, y, -0.035f}, {half, y + 0.09f, 0.035f}, look.bark);
    return m;
}

std::optional<Vec3> chimneyTop(const Building& b) {
    if (!b.chimney || b.kind == BuildingKind::TownWall || b.kind == BuildingKind::TownFence) return std::nullopt;
    Rng rng{b.detail ^ 0x6b1du};  // the Mesher's dice, in the Mesher's order
    const RoofSetup roof = roofSetup(b, rng);
    const Vec3 spot = chimneySpot(b, roof, rng);
    const Vec3 mouth{spot.x, spot.y + 0.12f, spot.z};
    return engine::transformPoint(engine::translation({b.center.x, b.baseHeight, b.center.y}) * engine::rotationY(b.yaw),
                                  mouth);
}

MeshData buildingModel(const Building& b, const BuildingLook& look) {
    if (b.kind == BuildingKind::TownWall || b.kind == BuildingKind::TownFence) return wallRunModel(b, look);
    return Mesher(b, look).build();
}

void appendBuilding(const Building& b, const BuildingLook& look, MeshData& out) {
    const MeshData model = buildingModel(b, look);
    out.vertices.reserve(out.vertices.size() + model.vertices.size());
    out.indices.reserve(out.indices.size() + model.indices.size());
    out.append(model, engine::translation({b.center.x, b.baseHeight, b.center.y}) * engine::rotationY(b.yaw));
}

void appendBuildingColliders(const Building& b, std::vector<Collider>& out) {
    if (b.kind == BuildingKind::TownWall || b.kind == BuildingKind::TownFence) {
        Collider run = Collider::box(b.center, b.halfSize, b.yaw);
        run.bottom = b.baseHeight - 1.0f;
        run.top = b.baseHeight + b.storyHeight + 0.2f;
        out.push_back(run);
        return;
    }
    const float top = b.baseHeight + Building::kFloor + b.wallHeight() + 4.0f;
    if (b.kind == BuildingKind::MarketHall) {
        const float hw = b.halfSize.x, hd = b.halfSize.y;
        const int nx = std::max(2, static_cast<int>(std::ceil(2.0f * hw / 2.4f)) + 1);
        const int nz = std::max(2, static_cast<int>(std::ceil(2.0f * hd / 2.4f)) + 1);
        const auto column = [&](float x, float z) {
            Collider c = Collider::circle(settlement::toWorld(b.center, b.yaw, {x, z}), 0.26f);
            c.bottom = b.baseHeight - 1.0f;
            c.top = top;
            out.push_back(c);
        };
        for (int i = 0; i < nx; ++i) {
            const float x = -hw + 0.2f + (2.0f * hw - 0.4f) * static_cast<float>(i) / static_cast<float>(nx - 1);
            column(x, -hd + 0.2f);
            column(x, hd - 0.2f);
        }
        for (int i = 1; i + 1 < nz; ++i) {
            const float z = -hd + 0.2f + (2.0f * hd - 0.4f) * static_cast<float>(i) / static_cast<float>(nz - 1);
            column(-hw + 0.2f, z);
            column(hw - 0.2f, z);
        }
        return;
    }
    Collider walls = Collider::box(b.center, b.halfSize + Vec2{0.12f, 0.12f}, b.yaw);
    walls.bottom = b.baseHeight - 2.0f;
    walls.top = top;
    out.push_back(walls);
    if (hasPorch(b)) {
        const DoorSize d = doorSize(b);
        for (const float s : {-1.0f, 1.0f}) {
            const float px = b.doorOffset + s * (0.5f * d.w + 0.6f - 0.14f);
            Collider post = Collider::circle(settlement::toWorld(b.center, b.yaw, {px, -b.halfSize.y - 1.15f + 0.15f}), 0.1f);
            post.bottom = b.baseHeight - 1.0f;
            post.top = top;
            out.push_back(post);
        }
    }
}

MeshData settlementPropModel(PropKind kind, int variant, const BuildingLook& look) {
    switch (kind) {
        case PropKind::Barrel: return barrel(look, variant);
        case PropKind::Crate: return crate(look, variant);
        case PropKind::Well: return well(look, variant);
        case PropKind::Fountain: return fountain(look);
        case PropKind::LampPost: return lampPost(look);
        case PropKind::Bench: return bench(look);
        case PropKind::Signpost: return signpost(look);
        case PropKind::Fence: return fence(look, variant);
        case PropKind::MarketStall: return marketStall(look, variant);
        case PropKind::CropRow: return cropRow(variant);
        case PropKind::Woodpile: return woodpile(look);
        case PropKind::Haystack: return haystack(look);
        case PropKind::Planter: return planter(look, variant);
        default: return {};
    }
}

}  // namespace rpg
