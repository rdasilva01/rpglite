#pragma once

#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "engine/gfx/gl.h"
#include "engine/gfx/mesh.h"
#include "engine/gfx/mesh_data.h"
#include "engine/math/vec.h"
#include "game/items/inventory.h"
#include "game/items/items.h"
#include "game/world/collision.h"
#include "game/world/terrain.h"

namespace rpg {

class PropModels;

// A stack of items lying in the world: dropped by the player, or loot. Items are kept in
// memory however far the player walks (independent of chunk streaming), and drawn only
// nearby.
struct GroundItem {
    std::uint32_t id = 0;  // unique, never reused
    ItemStack stack;
    engine::Vec3 position;  // the point it rests on: bottom center of its model
    engine::Vec3 velocity;
    engine::Vec3 up{0.0f, 1.0f, 0.0f};  // ground normal once settled (the model tilts to it)
    float yaw = 0.0f;                   // radians about `up`
    float spin = 0.0f;                  // yaw speed in the air, radians per second
    bool settled = false;
    int bounces = 0;
    engine::Vec3 prevPosition;  // last tick, for render blending
    float prevYaw = 0.0f;
};

// Ground items and their physics. Pure (no GL): thrown items fly in an arc, bounce once
// or twice and settle flat on the ground mesh, tilted to its slope, then never move
// again. There is no bobbing or floating.
class GroundItems {
public:
    static constexpr float kGravity = 20.0f;
    static constexpr float kRadius = 0.15f;         // against colliders while flying
    static constexpr float kSink = 0.01f;           // settled items sink this far, so creases don't show a gap
    static constexpr float kMergeDistance = 0.6f;   // settling next to the same item (and quality) merges the stacks
    static constexpr float kMaxBounceSpeed = 3.0f;  // landing faster than this bounces

    // Adds a stack (of a quality) at `position` moving at `velocity` (zero drops it straight
    // down). Its yaw and spin are picked from its id, so runs are repeatable. Returns the id.
    std::uint32_t spawn(std::string_view item, int count, engine::Vec3 position, engine::Vec3 velocity,
                        int quality = 0);
    // The same for a whole stack: its quality and a forged piece's shape stay with it.
    std::uint32_t spawn(const ItemStack& stack, engine::Vec3 position, engine::Vec3 velocity);

    // One fixed tick for every item still moving. maxStack (may be empty: no merging)
    // gives the most of an item one stack holds, for merging.
    void tick(float dt, const SurfaceFn& ground, const ColliderQuery& colliders,
              const std::function<int(std::string_view item)>& maxStack);
    // Ticks until every item has settled (at most maxTicks), e.g. to set up a scene.
    void settleAll(float dt, const SurfaceFn& ground, const ColliderQuery& colliders, int maxTicks = 600);

    GroundItem* find(std::uint32_t id);
    bool remove(std::uint32_t id);
    // Appends the items within `radius` of `point` (3D distance to where they rest).
    void near(engine::Vec3 point, float radius, std::vector<const GroundItem*>& out) const;
    std::span<const GroundItem> items() const { return items_; }
    std::size_t size() const { return items_.size(); }

    // --- saves ------------------------------------------------------------------------
    void clear() { items_.clear(); }
    // Puts back a saved item as it was (where it lies, settled or still flying), with a new id.
    std::uint32_t restore(GroundItem item);

private:
    std::vector<GroundItem> items_;
    std::uint32_t nextId_ = 1;
};

// --- models -----------------------------------------------------------------------------

// The icon as a slab `size` meters across and `thickness` thick, lying flat: the icon's
// top row toward -Z, bottom face at y = 0, centered on the origin. Each opaque pixel is a
// little column; tops and bottoms merge into runs of one color, and sides are only built
// where a pixel borders a transparent one.
engine::MeshData extrudeIcon(const IconPixels& icon, float size, float thickness);

// An item's ground model in local space (centered on the origin, resting on y = 0): the
// world prop's model when a pickable prop gives this item (stick, stone, flower,
// mushroom; tall ones like the flower lie on their side), otherwise extrudeIcon.
// props may be null (icons only). Rigid: no wind sway.
engine::MeshData groundItemModel(const ItemDef& item, const PropModels* props);

// Whether a stack on the ground is drawn as its forged weapon model (a forged piece of a
// class whose models take its shape: CombatView::collectGround) instead of here.
bool forgedOnGround(const ItemStack& stack, const ItemDef* def);
// Where a ground item lies (its model's frame), blended between ticks.
engine::Mat4 groundItemPose(const GroundItem& item, float alpha);

// GPU models for every item, and drawing.
class GroundItemModels {
public:
    // Call again after items or materials reload.
    void build(const ItemDb& db, const PropModels& props);
    // With the lit shader bound (modelLocation = its uModel): every item within
    // maxDistance of `eye`, blended between ticks by alpha. A stack of 2+ shows two
    // copies, 5+ three. Forged pieces aren't drawn here (forgedOnGround).
    void draw(GLint modelLocation, const GroundItems& items, float alpha, engine::Vec3 eye, float maxDistance) const;
    // One item's model held up at `at` (world), facing along `yaw`, at `scale` of its size on
    // the ground: food in the hand while eating.
    void drawHeld(GLint modelLocation, const std::string& item, engine::Vec3 at, float yaw, float scale) const;

private:
    struct Model {
        engine::Mesh mesh;
        float stackLift = 0.0f;  // copies of a flat slab rest on each other
    };
    const Model& model(const std::string& item) const;

    std::unordered_map<std::string, Model> models_;
    const ItemDb* db_ = nullptr;
    Model unknown_;
};

}  // namespace rpg
