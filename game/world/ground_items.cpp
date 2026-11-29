#include "game/world/ground_items.h"

#include <algorithm>
#include <cmath>
#include <optional>

#include "engine/gfx/shader.h"
#include "engine/math/hash.h"
#include "engine/math/mat4.h"
#include "engine/math/scalar.h"
#include "game/combat/weapon_models.h"
#include "game/world/prop_models.h"
#include "game/world/props.h"

namespace rpg {
namespace {

using engine::MeshData;
using engine::Vec2;
using engine::Vec3;

constexpr float kBounceDamping = 0.3f;    // vertical speed kept by a bounce
constexpr float kBounceFriction = 0.45f;  // horizontal speed kept by a bounce
constexpr float kMaxSpin = 6.0f;          // radians per second while flying
constexpr float kSlabPixels = 1.5f;       // extruded icons are this many pixels thick

struct Bounds {
    Vec3 lo{1e9f, 1e9f, 1e9f};
    Vec3 hi{-1e9f, -1e9f, -1e9f};
};

// The pickable prop kind that gives this item, if any.
std::optional<PropKind> propFor(std::string_view item) {
    for (std::size_t k = 0; k < kPropKindCount; ++k) {
        if (propInfo(static_cast<PropKind>(k)).item == item) return static_cast<PropKind>(k);
    }
    return std::nullopt;
}

Bounds boundsOf(const MeshData& mesh) {
    Bounds b;
    for (const engine::LitVertex& v : mesh.vertices) {
        b.lo = {std::min(b.lo.x, v.position.x), std::min(b.lo.y, v.position.y), std::min(b.lo.z, v.position.z)};
        b.hi = {std::max(b.hi.x, v.position.x), std::max(b.hi.y, v.position.y), std::max(b.hi.z, v.position.z)};
    }
    return b;
}

}  // namespace

std::uint32_t GroundItems::spawn(std::string_view item, int count, Vec3 position, Vec3 velocity, int quality) {
    return spawn(ItemStack{std::string(item), count, quality}, position, velocity);
}

std::uint32_t GroundItems::spawn(const ItemStack& stack, Vec3 position, Vec3 velocity) {
    GroundItem g;
    g.id = nextId_++;
    g.stack = stack;
    g.stack.quality = clampQuality(stack.quality);
    g.position = g.prevPosition = position;
    g.velocity = velocity;
    g.yaw = g.prevYaw = engine::unitFloat(engine::hash32(g.id)) * engine::kTwoPi;
    const bool moving = engine::length(velocity) > 0.01f;
    g.spin = moving ? (2.0f * engine::unitFloat(engine::hash32(g.id ^ 0x5b1d0u)) - 1.0f) * kMaxSpin : 0.0f;
    items_.push_back(std::move(g));
    return items_.back().id;
}

std::uint32_t GroundItems::restore(GroundItem item) {
    item.id = nextId_++;
    item.prevPosition = item.position;
    item.prevYaw = item.yaw;
    if (item.settled) {
        item.velocity = {};
        item.spin = 0.0f;
    }
    items_.push_back(std::move(item));
    return items_.back().id;
}

void GroundItems::tick(float dt, const SurfaceFn& ground, const ColliderQuery& colliders,
                       const std::function<int(std::string_view item)>& maxStack) {
    std::vector<Collider> nearby;
    bool merged = false;
    for (std::size_t i = 0; i < items_.size(); ++i) {
        GroundItem& g = items_[i];
        g.prevPosition = g.position;
        g.prevYaw = g.yaw;
        if (g.settled || g.stack.empty()) continue;

        g.velocity.y -= kGravity * dt;
        Vec3 p = g.position + g.velocity * dt;
        g.yaw += g.spin * dt;

        // Bounce off trunks, rocks and walls sideways.
        if (colliders) {
            nearby.clear();
            colliders(p.x, p.z, kRadius + 0.5f, nearby);
            const Vec2 before{p.x, p.z};
            const Vec2 after = resolveCollisions(before, kRadius, p.y, 0.2f, nearby);
            const Vec2 push = after - before;
            if (engine::dot(push, push) > 0.0f) {
                const Vec2 n = engine::normalize(push);
                const float into = g.velocity.x * n.x + g.velocity.z * n.y;
                if (into < 0.0f) {
                    g.velocity.x -= 1.4f * into * n.x;
                    g.velocity.z -= 1.4f * into * n.y;
                }
                p.x = after.x;
                p.z = after.y;
            }
        }

        const SurfacePoint s = ground(p.x, p.z);
        if (p.y <= s.height) {
            if (-g.velocity.y > kMaxBounceSpeed && g.bounces < 2) {
                p.y = s.height;
                g.velocity.y = -g.velocity.y * kBounceDamping;
                g.velocity.x *= kBounceFriction;
                g.velocity.z *= kBounceFriction;
                g.spin *= 0.5f;
                ++g.bounces;
            } else {
                p.y = s.height - kSink;
                g.velocity = {};
                g.spin = 0.0f;
                g.up = s.normal;
                g.settled = true;
            }
        }
        g.position = p;

        // Settled next to a stack of the same item and quality with room: join it (the older one).
        if (g.settled && maxStack) {
            const int most = maxStack(g.stack.item);
            for (GroundItem& other : items_) {
                if (&other == &g || !other.settled || other.stack.empty() || !other.stack.sameKind(g.stack)) continue;
                if (other.stack.count + g.stack.count > most) continue;
                if (engine::length(other.position - g.position) > kMergeDistance) continue;
                other.stack.count += g.stack.count;
                g.stack.clear();
                merged = true;
                break;
            }
        }
    }
    if (merged) std::erase_if(items_, [](const GroundItem& g) { return g.stack.empty(); });
}

void GroundItems::settleAll(float dt, const SurfaceFn& ground, const ColliderQuery& colliders, int maxTicks) {
    for (int t = 0; t < maxTicks; ++t) {
        if (std::all_of(items_.begin(), items_.end(), [](const GroundItem& g) { return g.settled; })) break;
        tick(dt, ground, colliders, {});
    }
    for (GroundItem& g : items_) {
        g.prevPosition = g.position;
        g.prevYaw = g.yaw;
    }
}

GroundItem* GroundItems::find(std::uint32_t id) {
    for (GroundItem& g : items_) {
        if (g.id == id) return &g;
    }
    return nullptr;
}

bool GroundItems::remove(std::uint32_t id) {
    return std::erase_if(items_, [&](const GroundItem& g) { return g.id == id; }) > 0;
}

void GroundItems::near(Vec3 point, float radius, std::vector<const GroundItem*>& out) const {
    for (const GroundItem& g : items_) {
        if (!g.stack.empty() && engine::length(g.position - point) <= radius) out.push_back(&g);
    }
}

// --- models -------------------------------------------------------------------------------

MeshData extrudeIcon(const IconPixels& icon, float size, float thickness) {
    MeshData m;
    const float p = size / static_cast<float>(kIconSize);
    const float half = 0.5f * static_cast<float>(kIconSize);
    const auto at = [&](int x, int y) -> const engine::Rgba8* {
        if (x < 0 || y < 0 || x >= kIconSize || y >= kIconSize) return nullptr;
        const engine::Rgba8& c = icon[static_cast<std::size_t>(y * kIconSize + x)];
        return c.a > 0 ? &c : nullptr;
    };
    const auto surface = [](const engine::Rgba8& c) { return engine::flatSurface({c.r, c.g, c.b, 255}); };
    const float y0 = 0.0f, y1 = thickness;
    for (int y = 0; y < kIconSize; ++y) {
        const float z0 = (static_cast<float>(y) - half) * p, z1 = z0 + p;
        // Tops and bottoms: runs of one color along the row.
        for (int x = 0; x < kIconSize;) {
            const engine::Rgba8* c = at(x, y);
            if (!c) {
                ++x;
                continue;
            }
            int end = x + 1;
            while (end < kIconSize && at(end, y) && at(end, y)->r == c->r && at(end, y)->g == c->g &&
                   at(end, y)->b == c->b) {
                ++end;
            }
            const float x0 = (static_cast<float>(x) - half) * p, x1 = (static_cast<float>(end) - half) * p;
            m.addQuad({x0, y1, z1}, {x1, y1, z1}, {x1, y1, z0}, {x0, y1, z0}, surface(*c));  // +Y
            m.addQuad({x0, y0, z0}, {x1, y0, z0}, {x1, y0, z1}, {x0, y0, z1}, surface(*c));  // -Y
            x = end;
        }
        // Sides where a pixel borders a transparent one.
        for (int x = 0; x < kIconSize; ++x) {
            const engine::Rgba8* c = at(x, y);
            if (!c) continue;
            const float x0 = (static_cast<float>(x) - half) * p, x1 = x0 + p;
            const engine::Surface s = surface(*c);
            if (!at(x, y - 1)) m.addQuad({x1, y0, z0}, {x0, y0, z0}, {x0, y1, z0}, {x1, y1, z0}, s);  // -Z
            if (!at(x, y + 1)) m.addQuad({x0, y0, z1}, {x1, y0, z1}, {x1, y1, z1}, {x0, y1, z1}, s);  // +Z
            if (!at(x + 1, y)) m.addQuad({x1, y0, z1}, {x1, y0, z0}, {x1, y1, z0}, {x1, y1, z1}, s);  // +X
            if (!at(x - 1, y)) m.addQuad({x0, y0, z0}, {x0, y0, z1}, {x0, y1, z1}, {x0, y1, z0}, s);  // -X
        }
    }
    return m;
}

MeshData groundItemModel(const ItemDef& item, const PropModels* props) {
    const std::optional<PropKind> kind = propFor(item.id);
    if (kind && props && props->built()) {
        MeshData m;
        m.append(props->model(*kind, 0));
        Bounds b = boundsOf(m);
        const float wide = std::max(b.hi.x - b.lo.x, b.hi.z - b.lo.z);
        if (b.hi.y - b.lo.y > 1.5f * wide) {  // tall (a flower): lay it on its side
            MeshData lying;
            lying.append(m, engine::rotationZ(0.5f * engine::kPi));
            m = std::move(lying);
            b = boundsOf(m);
        }
        MeshData centered;
        centered.append(m, engine::translation({-0.5f * (b.lo.x + b.hi.x), -b.lo.y, -0.5f * (b.lo.z + b.hi.z)}));
        for (engine::LitVertex& v : centered.vertices) v.color.a = 0;  // no wind sway
        return centered;
    }
    const float size = item.groundSize();
    return extrudeIcon(item.icon, size, size / static_cast<float>(kIconSize) * kSlabPixels);
}

bool forgedOnGround(const ItemStack& stack, const ItemDef* def) {
    return !stack.shape.empty() && def && forgedModel(def->weapon);
}

engine::Mat4 groundItemPose(const GroundItem& g, float alpha) {
    PropInstance pose;
    pose.position = engine::lerp(g.prevPosition, g.position, alpha);
    pose.up = g.up;
    pose.yaw = engine::lerp(g.prevYaw, g.yaw, alpha);
    return propTransform(pose);
}

void GroundItemModels::build(const ItemDb& db, const PropModels& props) {
    models_.clear();
    db_ = &db;
    for (const ItemDef& item : db.items()) {
        Model& model = models_[item.id];
        model.mesh.upload(groundItemModel(item, &props));
        const bool slab = !propFor(item.id) || !props.built();
        model.stackLift = slab ? item.groundSize() / static_cast<float>(kIconSize) * kSlabPixels : 0.0f;
    }
    ItemDef unknown;
    std::vector<engine::Rgba8> pixels = db.iconPixels();
    std::copy_n(pixels.begin() + static_cast<std::ptrdiff_t>(db.unknownIconLayer() * kIconSize * kIconSize),
                kIconSize * kIconSize, unknown.icon.begin());
    unknown_.mesh.upload(groundItemModel(unknown, nullptr));
    unknown_.stackLift = unknown.groundSize() / static_cast<float>(kIconSize) * kSlabPixels;
}

const GroundItemModels::Model& GroundItemModels::model(const std::string& item) const {
    const auto found = models_.find(item);
    return found == models_.end() ? unknown_ : found->second;
}

void GroundItemModels::draw(GLint modelLocation, const GroundItems& items, float alpha, Vec3 eye,
                            float maxDistance) const {
    // Extra copies for bigger stacks: offset and turned on the ground plane.
    struct Copy {
        float x, z, yaw;
    };
    constexpr Copy kCopies[] = {{0.0f, 0.0f, 0.0f}, {0.12f, 0.07f, 1.3f}, {-0.09f, 0.11f, -0.8f}};
    for (const GroundItem& g : items.items()) {
        if (g.stack.empty()) continue;
        const Vec3 p = engine::lerp(g.prevPosition, g.position, alpha);
        if (std::hypot(p.x - eye.x, p.z - eye.z) > maxDistance) continue;
        if (db_ && forgedOnGround(g.stack, db_->find(g.stack.item))) continue;  // drawn as its weapon model
        const engine::Mat4 base = groundItemPose(g, alpha);
        const Model& m = model(g.stack.item);
        const int copies = g.stack.count >= 5 ? 3 : (g.stack.count >= 2 ? 2 : 1);
        for (int c = 0; c < copies; ++c) {
            const Copy& k = kCopies[c];
            engine::setUniform(modelLocation, base * engine::translation({k.x, m.stackLift * static_cast<float>(c), k.z}) *
                                                  engine::rotationY(k.yaw));
            m.mesh.draw();
        }
    }
}

void GroundItemModels::drawHeld(GLint modelLocation, const std::string& item, Vec3 at, float yaw, float scale) const {
    const Model& m = model(item);
    // The slab lies flat (+Y up) on the ground: stand it up, its face toward where the holder faces.
    engine::setUniform(modelLocation, engine::translation(at) * engine::rotationY(yaw) *
                                          engine::rotationX(-0.5f * engine::kPi) *
                                          engine::scaling({scale, scale, scale}));
    m.mesh.draw();
}

}  // namespace rpg
