#include "game/gathering/gathering.h"

#include <algorithm>
#include <cmath>

#include "engine/gfx/particles.h"
#include "engine/math/hash.h"
#include "engine/math/scalar.h"
#include "game/player/player.h"

namespace rpg {
namespace {

using engine::Vec2;
using engine::Vec3;

constexpr Vec3 kUp{0.0f, 1.0f, 0.0f};
constexpr float kBarSeconds = 4.0f;       // a bar stays up this long after a hit
constexpr float kHealPerSecond = 0.25f;   // share of its health a resource heals per second, after kHealDelay

Vec3 forwardOf(float yaw) {
    return {-std::sin(yaw), 0.0f, -std::cos(yaw)};
}

float yawOf(Vec2 dir) {
    return std::atan2(-dir.x, -dir.y);
}

Vec2 xz(Vec3 v) {
    return {v.x, v.z};
}

engine::Rgba8 paint(Pal p, float alpha = 1.0f) {
    engine::Rgba8 c = engine::toRgba8(color(p));
    c.a = static_cast<std::uint8_t>(engine::clamp(alpha, 0.0f, 1.0f) * 255.0f + 0.5f);
    return c;
}

float smooth(float x) {
    x = engine::clamp(x, 0.0f, 1.0f);
    return x * x * (3.0f - 2.0f * x);
}

// The part of a prop a swing meets, seen from `from`: the center of its collider circle, or
// the nearest point of a box's long axis (logs), with the radius around it.
Vec2 bodyOf(const PropInstance& prop, Vec2 from, float& radius) {
    const std::optional<Collider> c = propCollider(prop);
    if (!c) {
        radius = 0.3f * prop.scale;
        return xz(prop.position);
    }
    if (c->shape == Collider::Shape::Circle) {
        radius = c->radius;
        return c->center;
    }
    const float cs = std::cos(c->yaw), sn = std::sin(c->yaw);
    const bool alongX = c->halfExtents.x >= c->halfExtents.y;
    const Vec2 axis = alongX ? Vec2{cs, -sn} : Vec2{sn, cs};  // rotationY: local x -> (c, -s), z -> (s, c)
    const float half = alongX ? c->halfExtents.x : c->halfExtents.y;
    radius = alongX ? c->halfExtents.y : c->halfExtents.x;
    const float t = engine::clamp(engine::dot(from - c->center, axis), -std::max(0.0f, half - radius),
                                  std::max(0.0f, half - radius));
    return c->center + axis * t;
}

// Whether an attack's shape (from the feet, facing yaw) covers a body of `radius` at
// `body`; `score` says how squarely (lower is better).
bool covers(const HitShape& shape, float reachScale, Vec3 feet, float yaw, Vec2 body, float radius, float& score) {
    const Vec2 f = xz(feet);
    const Vec3 fwd3 = forwardOf(yaw);
    const Vec2 fwd{fwd3.x, fwd3.z};
    switch (shape.kind) {
        case HitShape::Kind::None: return false;
        case HitShape::Kind::Arc: {
            const Vec2 v = body - f;
            const float d = engine::length(v);
            if (d - radius > shape.reach * reachScale) return false;
            float off = 0.0f;
            if (d > radius) {
                off = std::fabs(angleDelta(yaw, yawOf(v)));
                if (off > shape.angle + std::asin(std::min(1.0f, radius / d))) return false;
            }
            score = std::max(0.0f, d - radius) * (1.0f + 1.5f * off);
            return true;
        }
        case HitShape::Kind::Thrust: {
            const Vec2 a = f - fwd * 0.2f;
            const float length = shape.reach * reachScale + 0.2f;
            const float t = engine::clamp(engine::dot(body - a, fwd), 0.0f, length);
            if (engine::length(body - (a + fwd * t)) > radius + shape.width) return false;
            score = t;
            return true;
        }
        case HitShape::Kind::Slam: {
            const Vec2 center = f + fwd * (shape.width * reachScale);
            const float d = engine::length(body - center);
            if (d > shape.reach * reachScale + radius) return false;
            score = d;
            return true;
        }
    }
    return false;
}

// A model's height and its crown (the widest part in its upper half), in model units.
void crownOf(const engine::MeshData& model, float& height, float& crown) {
    height = 0.0f;
    for (const engine::LitVertex& v : model.vertices) height = std::max(height, v.position.y);
    crown = 0.0f;
    for (const engine::LitVertex& v : model.vertices) {
        if (v.position.y > 0.45f * height) crown = std::max(crown, std::hypot(v.position.x, v.position.z));
    }
    crown = std::min(crown, 0.45f * height);
}

engine::Particle chip(Vec3 at, Pal c, float size, float life, float floor) {
    engine::Particle p;
    p.position = at;
    p.color = paint(c);
    p.size = size;
    p.endSize = size * 0.5f;
    p.life = life;
    p.gravity = 11.0f;
    p.drag = 1.2f;
    p.fadeOut = 0.25f;
    p.floor = floor;
    return p;
}

engine::Particle dust(Vec3 at, Pal c, float size, float life) {
    engine::Particle p;
    p.position = at;
    p.color = paint(c, 0.85f);
    p.size = size;
    p.endSize = size * 2.2f;
    p.life = life;
    p.gravity = -0.5f;
    p.drag = 3.5f;
    p.fadeIn = 0.05f;
    p.fadeOut = 0.6f;
    return p;
}

}  // namespace

// --- falls ---------------------------------------------------------------------------------------

FallPose fallPose(float age, float endAngle, float sinkDepth) {
    FallPose pose;
    if (age < FallingProp::kFallSeconds) {
        // Slow to start, then faster and faster, like a real trunk letting go.
        const float u = std::max(0.0f, age) / FallingProp::kFallSeconds;
        pose.angle = endAngle * std::pow(u, 2.2f);
        return pose;
    }
    const float v = age - FallingProp::kFallSeconds;
    pose.angle = endAngle;
    if (v < 0.45f) {  // one bounce off the crown
        const float b = v / 0.45f;
        pose.angle -= 0.09f * std::sin(engine::kPi * b) * (1.0f - b);
    }
    pose.sink = sinkDepth * smooth((v - FallingProp::kLieSeconds) / FallingProp::kSinkSeconds);
    return pose;
}

engine::Mat4 fallTransform(const FallingProp& fall, const FallPose& pose) {
    Vec3 axis = engine::cross(kUp, fall.direction);
    axis = engine::length(axis) > 1e-5f ? engine::normalize(axis) : Vec3{1.0f, 0.0f, 0.0f};
    const Vec3 base = fall.prop.position;
    return engine::translation(base - kUp * pose.sink) * engine::rotationAxis(axis, pose.angle) *
           engine::translation(-base) * propTransform(fall.prop);
}

float fallEndAngle(Vec3 base, Vec3 direction, float length, float crown, const GroundFn& ground) {
    constexpr float kMin = 0.9f;  // ~50 degrees: even on a steep slope it falls a good way
    constexpr float kMax = 1.53f;
    for (float a = kMin; a < kMax; a += 0.035f) {
        const Vec3 c = base + (kUp * std::cos(a) + direction * std::sin(a)) * length;
        if (ground && c.y - 0.5f * crown <= ground(c.x, c.z)) return a;  // the crown squashes in a little
    }
    return kMax;
}

// --- setup ---------------------------------------------------------------------------------------

void Gathering::setData(const ResourceDb* db) {
    db_ = db;
    reset();
}

void Gathering::reset() {
    work_.clear();
    bars_.clear();
    focus_.reset();
    lastSwing_ = 0;
}

float Gathering::damage(std::uint64_t id) const {
    const auto found = work_.find(id);
    return found == work_.end() ? 0.0f : found->second.damage;
}

int Gathering::timesGathered(std::uint64_t id) const {
    const auto found = gathered_.find(id);
    return found == gathered_.end() ? 0 : found->second;
}

void Gathering::restore(std::unordered_map<std::uint64_t, int> gathered) {
    reset();
    falling_.clear();
    gathered_ = std::move(gathered);
}

std::vector<GatherDrop> Gathering::pendingDrops() const {
    std::vector<GatherDrop> out;
    for (const FallingProp& f : falling_) {
        if (f.landed) continue;  // it already dropped its loot
        const Vec3 along = kUp * std::cos(f.endAngle) + f.direction * std::sin(f.endAngle);
        const Vec3 at = f.prop.position + along * (0.5f * f.length) + kUp * 0.5f;
        for (const ItemStack& stack : f.loot) out.push_back({stack.item, stack.count, at, {}});
    }
    return out;
}

int Gathering::skillLevel(const GatherWorld& w, const std::string& skill) const {
    return w.playerSkills && w.skills ? w.playerSkills->level(*w.skills, skill) : 1;
}

void Gathering::say(GatherEvents& out, Vec3 at, std::string text, Pal color) {
    out.messages.push_back({at, std::move(text), color});
}

// --- finding resources ---------------------------------------------------------------------------

std::optional<GatherTarget> Gathering::targetInFront(const World& world, Vec3 from, float yaw, float range,
                                                     float halfAngle, std::string_view toolKind) const {
    if (!db_) return std::nullopt;
    std::vector<PropInstance> props;
    world.propsNear(from, range + 3.0f, db_->toolKinds(), props);
    std::optional<GatherTarget> best;
    float bestScore = 1e9f;
    const HitShape cone{HitShape::Kind::Arc, halfAngle, range, 0.0f, 0};
    for (const PropInstance& prop : props) {
        const ResourceDef* def = db_->find(prop.kind, prop.variant);
        if (!def || def->byHand() || world.isHarvested(prop.id)) continue;
        if (!toolKind.empty() && def->tool != toolKind) continue;
        if (std::fabs(prop.position.y - from.y) > 2.5f) continue;
        float radius = 0.0f, score = 0.0f;
        const Vec2 body = bodyOf(prop, xz(from), radius);
        if (!covers(cone, 1.0f, from, yaw, body, radius, score) || score >= bestScore) continue;
        bestScore = score;
        best = GatherTarget{prop, def, radius, std::max(0.0f, engine::length(body - xz(from)) - radius)};
    }
    return best;
}

std::optional<GatherTarget> Gathering::nearestGatherable(const World& world, Vec3 from, float range, const ToolStats& tool,
                                                         const std::function<int(const std::string&)>& level) const {
    if (!db_ || tool.kind.empty()) return std::nullopt;
    std::vector<PropInstance> props;
    world.propsNear(from, range, db_->toolKinds(), props);
    std::optional<GatherTarget> best;
    for (const PropInstance& prop : props) {
        const ResourceDef* def = db_->find(prop.kind, prop.variant);
        if (!def || def->byHand() || world.isHarvested(prop.id)) continue;
        if (checkGate(*def, tool, level ? level(def->skill) : 1) != Gate::Ok) continue;
        float radius = 0.0f;
        const Vec2 body = bodyOf(prop, xz(from), radius);
        const float d = std::max(0.0f, engine::length(body - xz(from)) - radius);
        if (!best || d < best->distance) best = GatherTarget{prop, def, radius, d};
    }
    return best;
}

// --- the tick ------------------------------------------------------------------------------------

void Gathering::tick(float dt, const GatherInput& in, const GatherWorld& w, GatherEvents& out) {
    messageWait_ = std::max(0.0f, messageWait_ - dt);
    for (auto it = work_.begin(); it != work_.end();) {  // untouched resources heal
        Work& work = it->second;
        work.sinceHit += dt;
        if (work.sinceHit > kHealDelay) work.damage -= kHealPerSecond * work.health * dt;
        it = work.damage <= 0.0f ? work_.erase(it) : std::next(it);
    }
    tickBars(dt);
    tickFalls(dt, in.position, w, out);
    focus_.reset();
    if (!db_ || !w.world) return;

    // The hint: what a tool in hand would gather here.
    if (!in.tool.kind.empty()) {
        if (const std::optional<GatherTarget> t = targetInFront(*w.world, in.position, in.facing, kFocusRange, kFocusAngle)) {
            const ResourceDef& def = *t->resource;
            GatherFocus f;
            f.id = t->prop.id;
            f.name = def.name;
            f.anchor = t->prop.position + kUp * (def.top * t->prop.scale);
            f.health = def.health > 0.0f ? std::max(0.0f, 1.0f - damage(f.id) / def.health) : 1.0f;
            f.gate = checkGate(def, in.tool, skillLevel(w, def.skill));
            if (f.gate != Gate::Ok && w.skills) f.message = gateMessage(f.gate, def, *w.skills);
            focus_ = std::move(f);
        }
    }

    // The swing: the resource its shape covers best, once per swing.
    if (!in.attack || !in.active || in.swing == lastSwing_ || in.attack->shape.kind == HitShape::Kind::None) return;
    scratch_.clear();
    w.world->propsNear(in.position, in.attack->shape.reach * in.reach + 3.0f, db_->toolKinds(), scratch_);
    std::optional<GatherTarget> best;
    float bestScore = 1e9f;
    for (const PropInstance& prop : scratch_) {
        const ResourceDef* def = db_->find(prop.kind, prop.variant);
        if (!def || def->byHand() || w.world->isHarvested(prop.id)) continue;
        if (std::fabs(prop.position.y - in.position.y) > 2.5f) continue;
        float radius = 0.0f, score = 0.0f;
        const Vec2 body = bodyOf(prop, xz(in.position), radius);
        if (!covers(in.attack->shape, in.reach, in.position, in.facing, body, radius, score) || score >= bestScore) continue;
        bestScore = score;
        best = GatherTarget{prop, def, radius, score};
    }
    if (!best) return;
    lastSwing_ = in.swing;
    strike(*best, in, w, out);
}

void Gathering::strike(const GatherTarget& t, const GatherInput& in, const GatherWorld& w, GatherEvents& out) {
    const ResourceDef& def = *t.resource;
    const PropInstance& prop = t.prop;
    float radius = 0.0f;
    const Vec2 body = bodyOf(prop, xz(in.position), radius);
    Vec2 toward = body - xz(in.position);
    toward = engine::length(toward) > 1e-4f ? engine::normalize(toward) : Vec2{forwardOf(in.facing).x, forwardOf(in.facing).z};
    const float hitHeight = engine::clamp(def.top * prop.scale * 0.55f, 0.25f, in.height * 0.6f);
    const Vec3 hit{body.x - toward.x * radius, prop.position.y + hitHeight, body.y - toward.y * radius};
    const Vec3 back{-toward.x, 0.0f, -toward.y};  // from the hit toward the player
    const Vec3 anchor = prop.position + kUp * (def.top * prop.scale);

    const Gate gate = checkGate(def, in.tool, skillLevel(w, def.skill));
    if (gate != Gate::Ok && in.tool.kind.empty()) {  // not a tool (a sword, a fist): a quiet thud, a few chips
        out.hitstop = std::max(out.hitstop, 0.025f);
        if (w.particles) {
            const Pal c = def.chips.empty() ? Pal::Stone : def.chips.front();
            w.particles->burst(chip(hit, c, 0.06f, 0.5f, prop.position.y - 0.05f), 3, back + kUp * 0.6f, 1.0f, 1.5f, 3.0f,
                               ++effects_);
        }
        return;
    }
    if (gate != Gate::Ok) {  // a clank: sparks, a jolt, and why
        out.hitstop = std::max(out.hitstop, 0.045f);
        out.shake += 0.06f;
        if (w.particles) {
            engine::Particle s = chip(hit, Pal::Cream, 0.05f, 0.25f, prop.position.y);
            s.gravity = 6.0f;
            w.particles->burst(s, 7, back + kUp * 0.5f, 1.0f, 2.5f, 5.5f, ++effects_);
            s.color = paint(Pal::StoneLight);
            w.particles->burst(s, 4, back + kUp * 0.3f, 1.2f, 1.5f, 3.5f, ++effects_);
        }
        if (!in.hitCreature && messageWait_ <= 0.0f && w.skills) {
            say(out, anchor + kUp * 0.6f, gateMessage(gate, def, *w.skills));  // above the hint
            messageWait_ = kMessageWait;
        }
        return;
    }

    const float charge = in.attack ? engine::lerp(1.0f, in.attack->chargeDamage, in.charge) : 1.0f;
    const float scale = w.playerSkills && w.skills ? w.playerSkills->gatherScale(*w.skills, def.skill) : 1.0f;
    const float power = gatherPower(in.tool, in.attack ? in.attack->damage : 1.0f, charge, scale);
    Work& work = work_[prop.id];
    work.damage += power;
    work.health = def.health;
    work.sinceHit = 0.0f;
    const float left = def.health > 0.0f ? std::max(0.0f, 1.0f - work.damage / def.health) : 0.0f;
    out.hitstop = std::max(out.hitstop, 0.06f + 0.05f * std::min(1.0f, 3.0f * power / std::max(def.health, 1.0f)));
    out.shake += 0.1f;
    touchBar(prop, def, left);

    if (w.particles) {  // chips in its colors, and a little dust
        const std::size_t colors = std::max<std::size_t>(1, def.chips.size());
        for (std::size_t k = 0; k < colors; ++k) {
            const Pal c = def.chips.empty() ? Pal::Stone : def.chips[k];
            w.particles->burst(chip(hit, c, k == 0 ? 0.08f : 0.065f, 0.7f, prop.position.y - 0.05f), k == 0 ? 5 : 3,
                               back + kUp * 0.7f, 1.0f, 2.0f, 4.5f, ++effects_);
        }
        w.particles->burst(dust(hit, Pal::Sand, 0.09f, 0.5f), 4, back + kUp * 0.4f, 1.2f, 0.4f, 1.2f, ++effects_);
    }
    if (left <= 0.0f) {
        work_.erase(prop.id);
        gather(prop, def, in.position, w, out);
    }
}

std::vector<ItemStack> Gathering::rollFor(const PropInstance& prop, const ResourceDef& def, const GatherWorld& w) const {
    if (def.loot.empty() || !w.loot) {
        const std::string_view item = propInfo(prop.kind).item;
        if (item.empty()) return {};
        return {ItemStack{std::string(item), 1}};
    }
    const LootTable* table = w.loot->find(def.loot);
    if (!table) return {};
    std::uint32_t seed = engine::hashCombine(w.seed, static_cast<std::uint32_t>(prop.id));
    seed = engine::hashCombine(seed, static_cast<std::uint32_t>(prop.id >> 32));
    seed = engine::hashCombine(seed, static_cast<std::uint32_t>(timesGathered(prop.id)));
    return rollLoot(*table, seed);
}

void Gathering::gather(const PropInstance& prop, const ResourceDef& def, Vec3 from, const GatherWorld& w,
                       GatherEvents& out) {
    std::vector<ItemStack> loot = rollFor(prop, def, w);
    ++gathered_[prop.id];
    if (def.regrowDays > 0.0f) {
        HarvestedProp state;
        state.regrowAt = w.hours + static_cast<double>(def.regrowDays) * 24.0;
        state.standIn = def.leaves;
        state.standInVariant = static_cast<std::uint8_t>(def.leavesVariant);
        state.standInScale = def.leavesScale;
        w.world->harvestProp(prop.id, state);
    } else {
        w.world->removeProp(prop.id);
    }
    if (def.xp > 0.0f) out.xp.push_back({def.skill, def.xp});
    out.gathered.push_back({def.id, def.skill});

    const Vec3 center = prop.position + kUp * (0.5f * def.top * prop.scale);
    switch (def.fall) {
        case ResourceFall::Topple: topple(prop, def, from, std::move(loot), w); return;
        case ResourceFall::Shatter: {
            out.shake += 0.2f;
            if (w.particles) {
                const std::size_t colors = std::max<std::size_t>(1, def.chips.size());
                for (std::size_t k = 0; k < colors; ++k) {
                    const Pal c = def.chips.empty() ? Pal::Stone : def.chips[k];
                    w.particles->burst(chip(center, c, 0.11f, 0.9f, prop.position.y - 0.05f), 9, kUp, 1.3f, 2.5f, 6.0f,
                                       ++effects_);
                }
                engine::Particle puff = dust(prop.position + kUp * 0.3f, Pal::StoneLight, 0.16f, 0.9f);
                w.particles->ring(puff, 16, 0.4f * prop.scale, 2.2f, ++effects_);
                w.particles->burst(dust(center, Pal::Sand, 0.18f, 0.8f), 8, kUp, 1.4f, 0.5f, 1.8f, ++effects_);
            }
            // The loot flies out of it, spread around.
            int k = 0;
            for (const ItemStack& stack : loot) {
                const float a = engine::kTwoPi * engine::unitFloat(engine::hashCombine(static_cast<std::uint32_t>(prop.id), static_cast<std::uint32_t>(k++)));
                out.drops.push_back({stack.item, stack.count, center + kUp * 0.3f,
                                     Vec3{std::cos(a) * 1.6f, 3.2f, std::sin(a) * 1.6f}});
            }
            return;
        }
        case ResourceFall::Vanish:
            for (const ItemStack& stack : loot) out.drops.push_back({stack.item, stack.count, center, Vec3{0.0f, 1.5f, 0.0f}});
            return;
    }
}

void Gathering::topple(const PropInstance& prop, const ResourceDef& def, Vec3 from, std::vector<ItemStack> loot,
                       const GatherWorld& w) {
    FallingProp f;
    f.prop = prop;
    Vec2 away = xz(prop.position) - xz(from);
    away = engine::length(away) > 1e-3f ? engine::normalize(away) : Vec2{0.0f, -1.0f};
    f.direction = {away.x, 0.0f, away.y};
    float height = 5.8f, crown = 1.9f;
    if (w.models && w.models->built()) crownOf(w.models->model(prop.kind, prop.variant), height, crown);
    f.crown = crown * prop.scale;
    f.length = std::max(1.0f, height * prop.scale - f.crown);
    GroundFn ground;
    if (w.world) ground = [&](float x, float z) { return w.world->surfaceHeight(x, z); };
    f.endAngle = fallEndAngle(prop.position, f.direction, f.length, f.crown, ground);
    f.loot = std::move(loot);
    f.chips = def.chips;
    falling_.push_back(std::move(f));
}

void Gathering::tickFalls(float dt, Vec3 viewer, const GatherWorld& w, GatherEvents& out) {
    for (FallingProp& f : falling_) {
        f.prevAge = f.age;
        f.age += dt;
        if (!f.landed && f.age >= FallingProp::kFallSeconds) {
            f.landed = true;
            land(f, viewer, w, out);
        }
    }
    std::erase_if(falling_, [](const FallingProp& f) { return f.prevAge >= FallingProp::kLife; });
}

void Gathering::land(const FallingProp& f, Vec3 viewer, const GatherWorld& w, GatherEvents& out) {
    const Vec3 along = kUp * std::cos(f.endAngle) + f.direction * std::sin(f.endAngle);
    const Vec3 crown = f.prop.position + along * f.length;
    out.shake += 0.3f * engine::clamp(1.0f - engine::length(crown - viewer) / 25.0f, 0.0f, 1.0f);
    const auto groundAt = [&](float x, float z) { return w.world ? w.world->surfaceHeight(x, z) : f.prop.position.y; };
    if (w.particles) {
        const float floorY = groundAt(crown.x, crown.z);
        // Dust where the crown hits, rolling out over the ground, and along the trunk.
        engine::Particle puff = dust({crown.x, floorY + 0.3f, crown.z}, Pal::Sand, 0.22f, 1.1f);
        w.particles->ring(puff, 22, 0.6f * f.crown, 3.0f, ++effects_);
        puff.color = paint(Pal::Dirt, 0.8f);
        w.particles->burst(puff, 10, kUp, 1.3f, 0.6f, 2.2f, ++effects_);
        for (int k = 1; k <= 4; ++k) {
            const Vec3 p = f.prop.position + along * (f.length * 0.2f * static_cast<float>(k));
            w.particles->burst(dust({p.x, groundAt(p.x, p.z) + 0.2f, p.z}, Pal::Sand, 0.16f, 0.8f), 4, kUp, 1.5f, 0.4f,
                               1.4f, ++effects_);
        }
        // Leaves (or petals, or needles) shaken loose from the crown, drifting down.
        if (!f.chips.empty()) {
            engine::Particle leaf;
            leaf.position = crown + kUp * (0.5f * f.crown);
            leaf.color = paint(f.chips.back());
            leaf.size = 0.09f;
            leaf.life = 1.8f;
            leaf.gravity = 1.6f;
            leaf.drag = 2.5f;
            leaf.wobble = 0.6f;
            leaf.wobbleRate = 1.2f;
            leaf.fadeOut = 0.3f;
            leaf.floor = floorY + 0.02f;
            w.particles->burst(leaf, 26, kUp, 1.4f, 1.5f, 4.0f, ++effects_);
        }
    }
    // The loot lands along the trunk, a piece at a time (up to four of each), like a trunk
    // cut into logs.
    std::vector<ItemStack> pieces;
    for (const ItemStack& stack : f.loot) {
        const int parts = std::clamp(stack.count, 1, 4);
        for (int i = 0; i < parts; ++i) pieces.push_back({stack.item, stack.count / parts + (i < stack.count % parts ? 1 : 0)});
    }
    const auto n = static_cast<float>(std::max<std::size_t>(1, pieces.size()));
    int k = 0;
    for (const ItemStack& stack : pieces) {
        const float t = 0.25f + 0.65f * (static_cast<float>(k) + 0.5f) / n;
        Vec3 p = f.prop.position + along * (f.length * t);
        p.y = std::min(p.y, groundAt(p.x, p.z) + 1.0f);
        const float side = engine::unitFloat(engine::hashCombine(static_cast<std::uint32_t>(f.prop.id), static_cast<std::uint32_t>(k))) - 0.5f;
        const Vec3 across = engine::cross(kUp, f.direction);
        out.drops.push_back({stack.item, stack.count, p, across * (3.0f * side) + kUp * 2.2f});
        ++k;
    }
}

// --- by hand -------------------------------------------------------------------------------------

Gathering::Pick Gathering::pick(std::uint64_t id, const GatherWorld& w,
                                const std::function<bool(const std::vector<ItemStack>&)>& fits, GatherEvents& out) {
    if (!w.world || w.world->isHarvested(id)) return Pick::Nothing;
    const PropInstance* found = w.world->findProp(id);
    if (!found) return Pick::Nothing;
    const PropInstance prop = *found;
    const ResourceDef* def = db_ ? db_->find(prop.kind, prop.variant) : nullptr;
    if (!def || !def->byHand()) {  // not a resource: a pickable prop is gone for good
        const std::string_view item = propInfo(prop.kind).item;
        if (item.empty()) return Pick::Nothing;
        const std::vector<ItemStack> give{{std::string(item), 1}};
        if (fits && !fits(give)) return Pick::Full;
        w.world->removeProp(id);
        out.picked.insert(out.picked.end(), give.begin(), give.end());
        return Pick::Picked;
    }
    const Gate gate = checkGate(*def, ToolStats{}, skillLevel(w, def->skill));
    if (gate != Gate::Ok) {
        if (w.skills) say(out, prop.position + kUp * (def->top * prop.scale), gateMessage(gate, *def, *w.skills));
        return Pick::Gated;
    }
    const std::vector<ItemStack> give = rollFor(prop, *def, w);
    if (fits && !fits(give)) return Pick::Full;
    ++gathered_[id];
    if (def->regrowDays > 0.0f) {
        HarvestedProp state;
        state.regrowAt = w.hours + static_cast<double>(def->regrowDays) * 24.0;
        state.standIn = def->leaves;
        state.standInVariant = static_cast<std::uint8_t>(def->leavesVariant);
        state.standInScale = def->leavesScale;
        w.world->harvestProp(id, state);
    } else {
        w.world->removeProp(id);
    }
    if (def->xp > 0.0f) out.xp.push_back({def->skill, def->xp});
    out.gathered.push_back({def->id, def->skill});
    out.picked.insert(out.picked.end(), give.begin(), give.end());
    if (w.particles && def->leaves != PropKind::Count) {  // a rustle where it was picked
        engine::Particle leaf = chip(prop.position + kUp * (0.6f * def->top * prop.scale), Pal::Moss, 0.06f, 0.6f,
                                     prop.position.y);
        leaf.gravity = 3.0f;
        w.particles->burst(leaf, 8, kUp, 1.2f, 1.0f, 2.5f, ++effects_);
    }
    return Pick::Picked;
}

// --- bars ----------------------------------------------------------------------------------------

void Gathering::touchBar(const PropInstance& prop, const ResourceDef& def, float health) {
    for (ResourceBar& b : bars_) {
        if (b.id != prop.id) continue;
        if (health < b.health) {
            b.trail = std::max(b.trail, b.health);
            b.trailHold = 0.35f;
        }
        b.health = health;
        b.sinceHit = 0.0f;
        return;
    }
    ResourceBar b;
    b.id = prop.id;
    b.name = def.name;
    b.anchor = prop.position + kUp * (def.top * prop.scale);
    b.health = health;
    b.trail = 1.0f;
    b.trailHold = 0.35f;
    bars_.push_back(std::move(b));
}

void Gathering::tickBars(float dt) {
    for (ResourceBar& b : bars_) {
        b.sinceHit += dt;
        if (const auto found = work_.find(b.id); found != work_.end() && found->second.health > 0.0f) {
            b.health = std::max(0.0f, 1.0f - found->second.damage / found->second.health);  // healing shows
        }
        if (b.trailHold > 0.0f) {
            b.trailHold -= dt;
        } else {
            b.trail = std::max(b.health, b.trail - 0.9f * dt);
        }
        const bool show = b.health > 0.0f ? b.sinceHit < kBarSeconds && work_.contains(b.id) : b.sinceHit < 0.5f;
        b.visible = engine::clamp(b.visible + (show ? 8.0f : -3.0f) * dt, 0.0f, 1.0f);
    }
    std::erase_if(bars_, [](const ResourceBar& b) { return b.visible <= 0.0f && b.sinceHit > 0.1f; });
}

}  // namespace rpg
