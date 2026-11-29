#include "game/npc/villagers.h"

#include <algorithm>
#include <cmath>

#include "engine/math/hash.h"
#include "engine/math/scalar.h"
#include "game/character/character_builder.h"
#include "game/world/props.h"

namespace rpg {
namespace {

using engine::Vec2;
using engine::Vec3;

constexpr float kLinkDistance = 24.0f;    // longest walk between two linked spots
constexpr float kArriveDistance = 0.35f;
constexpr float kStuckSeconds = 2.5f;
constexpr float kPersonalSpace = 1.1f;    // villagers steer apart inside this
constexpr float kTalkTurnSpeed = 7.0f;    // rad/s turning to face someone
constexpr float kStandTurnSpeed = 3.0f;
constexpr float kShelterSpeed = 4.2f;      // m/s hurrying home from danger
constexpr double kMotionTimeWrap = 3600.0;

Vec2 xz(Vec3 p) {
    return {p.x, p.z};
}

// World point into a box's frame (rotationY(yaw) convention, like Collider::box).
Vec2 toLocal(Vec2 center, float yaw, Vec2 p) {
    const Vec2 w = p - center;
    const float c = std::cos(yaw), s = std::sin(yaw);
    return {c * w.x - s * w.y, s * w.x + c * w.y};
}

// Does segment ab come within `grow` of the box (center, half, yaw)?
bool segmentHitsBox(Vec2 a, Vec2 b, Vec2 center, Vec2 half, float yaw, float grow) {
    const Vec2 la = toLocal(center, yaw, a), lb = toLocal(center, yaw, b);
    const Vec2 h{half.x + grow, half.y + grow};
    float t0 = 0.0f, t1 = 1.0f;
    const Vec2 d = lb - la;
    for (int axis = 0; axis < 2; ++axis) {
        const float o = axis == 0 ? la.x : la.y, dir = axis == 0 ? d.x : d.y, e = axis == 0 ? h.x : h.y;
        if (std::fabs(dir) < 1e-8f) {
            if (o < -e || o > e) return false;
            continue;
        }
        float ta = (-e - o) / dir, tb = (e - o) / dir;
        if (ta > tb) std::swap(ta, tb);
        t0 = std::max(t0, ta);
        t1 = std::min(t1, tb);
        if (t0 > t1) return false;
    }
    return true;
}

float segmentPointDistance(Vec2 a, Vec2 b, Vec2 p) {
    const Vec2 ab = b - a;
    const float len2 = engine::dot(ab, ab);
    const float t = len2 > 1e-8f ? engine::clamp(engine::dot(p - a, ab) / len2, 0.0f, 1.0f) : 0.0f;
    return engine::length(p - (a + ab * t));
}

float yawFacing(Vec2 dir) {
    return std::atan2(-dir.x, -dir.y);
}

void turnToward(float& facing, float target, float maxStep) {
    facing += engine::clamp(angleDelta(facing, target), -maxStep, maxStep);
}

std::uint32_t idHash(std::uint64_t id) {
    return engine::hashCombine(static_cast<std::uint32_t>(id), static_cast<std::uint32_t>(id >> 32));
}

bool isGuard(const Villager& v) {
    return v.resident.role == "guard";
}

}  // namespace

// --- walk graph -------------------------------------------------------------------------------

bool walkClear(const Settlement& s, Vec2 a, Vec2 b, float clearance) {
    const Vec2 mid = (a + b) * 0.5f;
    const float reach = engine::length(b - a) * 0.5f;
    const auto nearSegment = [&](Vec2 c, float r) { return engine::length(c - mid) <= reach + r + clearance; };
    for (const auto* list : {&s.buildings, &s.walls}) {
        for (const Building& building : *list) {
            if (!nearSegment(building.center, engine::length(building.halfSize))) continue;
            if (segmentHitsBox(a, b, building.center, building.halfSize, building.yaw, clearance)) return false;
        }
    }
    // Props, and the crafting stations (placed clear of every walk, so they never cut one:
    // this only keeps it that way).
    for (const auto* list : {&s.props, &s.stations}) {
        for (const SettlementProp& prop : *list) {
            PropInstance instance;
            instance.kind = prop.kind;
            instance.variant = prop.variant;
            instance.position = {prop.position.x, 0.0f, prop.position.y};
            instance.yaw = prop.yaw;
            instance.scale = prop.scale;
            const std::optional<Collider> c = propCollider(instance);
            if (!c) continue;
            const float r = c->shape == Collider::Shape::Circle ? c->radius : engine::length(c->halfExtents);
            if (!nearSegment(c->center, r)) continue;
            if (c->shape == Collider::Shape::Circle) {
                if (segmentPointDistance(a, b, c->center) < c->radius + clearance) return false;
            } else if (segmentHitsBox(a, b, c->center, c->halfExtents, c->yaw, clearance)) {
                return false;
            }
        }
    }
    return true;
}

WalkGraph buildWalkGraph(const Settlement& s, float clearance) {
    WalkGraph g;
    for (std::size_t i = 0; i < s.spots.size(); ++i) {
        const SettlementSpot& spot = s.spots[i];
        if (spot.kind == SpotKind::Vendor) continue;
        g.nodes.push_back({spot.position, spot.yaw, spot.kind, static_cast<int>(i)});
    }
    g.links.resize(g.nodes.size());
    for (std::size_t i = 0; i < g.nodes.size(); ++i) {
        for (std::size_t j = i + 1; j < g.nodes.size(); ++j) {
            const Vec2 a = g.nodes[i].position, b = g.nodes[j].position;
            const float d = engine::length(b - a);
            if (d > kLinkDistance || d < 0.5f) continue;
            if (!walkClear(s, a, b, clearance)) continue;
            g.links[i].push_back(static_cast<int>(j));
            g.links[j].push_back(static_cast<int>(i));
        }
    }
    return g;
}

int WalkGraph::nodeOfSpot(int spot) const {
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        if (nodes[i].spot == spot) return static_cast<int>(i);
    }
    return -1;
}

int WalkGraph::nearest(Vec2 p) const {
    int best = -1;
    float bestD = 0.0f;
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        const float d = engine::length(nodes[i].position - p);
        if (best < 0 || d < bestD) {
            best = static_cast<int>(i);
            bestD = d;
        }
    }
    return best;
}

// --- moving -------------------------------------------------------------------------------------

PlayerTuning villagerTuning(float height, float radius, float leg) {
    PlayerTuning t;
    t.walkSpeed = 1.5f;
    t.sprintSpeed = 2.4f;
    t.groundAccel = 10.0f;
    t.turnSpeed = 6.0f;
    t.maxWadeDepth = 0.15f;
    t.strideLength = 1.1f;
    t.strideLeg = leg > 0.0f ? leg : 0.36f;  // planted feet keep up with the ground
    t.fullStrideSpeed = 1.0f;
    t.radius = radius;
    t.height = height;
    return t;
}

float walkToward(PlayerState& body, Vec2 target, Vec2 avoid, float dt, const GroundFn& ground,
                 const ColliderQuery& colliders, const PlayerTuning& tuning) {
    Vec2 to = target - xz(body.position);
    const float distance = engine::length(to);
    Vec2 wish = distance > 1e-4f ? to / distance : Vec2{};
    wish += avoid;
    const float wishLength = engine::length(wish);
    PlayerInput input;
    float yaw = 0.0f;
    if (wishLength > 1e-4f) {
        wish = wish / wishLength;
        yaw = yawFacing(wish);  // the "camera" looks where the villager wants to go
        // Ease into the stop instead of overshooting.
        input.forward = engine::clamp(distance / 1.2f, 0.25f, 1.0f) * std::min(1.0f, wishLength);
        if (distance < kArriveDistance * 0.5f && engine::length(avoid) < 0.05f) input.forward = 0.0f;
    }
    stepPlayer(body, input, yaw, dt, ground, colliders, tuning);
    return engine::length(target - xz(body.position));
}

// --- villagers -------------------------------------------------------------------------------------

void Villagers::reset() {
    villagers_.clear();
    present_.clear();
    ++changes_;
    ticksToUpdate_ = 0;
}

void Villagers::update(std::uint32_t seed, Vec3 player, const CharacterDb& db, const GroundFn& ground) {
    if (seed != seed_) {
        reset();
        seed_ = seed;
    }
    if (ticksToUpdate_-- > 0) return;
    ticksToUpdate_ = 30;
    // Leave: settlements now far away.
    std::vector<std::uint64_t> gone;
    for (const auto& [id, present] : present_) {
        const Settlement& s = *present.settlement;
        if (engine::length(s.center - xz(player)) - s.radius > kDespawnDistance) gone.push_back(id);
    }
    for (const std::uint64_t id : gone) despawn(id);
    // Arrive: settlements in range, nearest first, while there's room.
    for (const SettlementPtr& s : settlementsNear(seed, player.x, player.z, kSpawnDistance)) {
        if (present_.contains(s->id)) continue;
        if (engine::length(s->center - xz(player)) - s->radius > kSpawnDistance) continue;
        spawn(seed, s, db, ground);
    }
}

void Villagers::spawn(std::uint32_t seed, const SettlementPtr& settlement, const CharacterDb& db, const GroundFn& ground) {
    if (!settlement || present_.contains(settlement->id)) return;
    seed_ = seed;
    const Settlement& s = *settlement;
    std::vector<Resident> residents = residentsOf(seed, s, db);
    if (villagers_.size() + residents.size() > kMaxActive) return;
    auto graph = std::make_shared<const WalkGraph>(buildWalkGraph(s));
    present_[s.id] = {settlement, graph};
    ++changes_;
    std::vector<int> used(graph->nodes.size(), 0);  // people starting at each node, to spread them out

    for (Resident& r : residents) {
        auto v = std::make_unique<Villager>();
        v->settlement = settlement;
        v->graph = graph;
        v->height = characterHeight(db, r.appearance);
        v->leg = characterLegLength(db, r.appearance);
        const RaceDef* race = db.race(r.appearance.race);
        v->radius = engine::clamp(0.27f * (race ? race->torsoWidth : 1.0f) * v->height / 1.45f, 0.2f, 0.36f);
        v->rolls = 1;
        v->resident = std::move(r);
        const Resident& res = v->resident;
        const std::uint32_t h = idHash(res.id);
        const auto dice = [&](std::uint32_t salt) { return engine::unitFloat(engine::hashCombine(h, salt)); };

        Vec2 at = s.heart;
        float yaw = 0.0f;
        if (res.stall >= 0 && res.stall < static_cast<int>(s.stalls.size())) {
            const MarketStall& stall = s.stalls[static_cast<std::size_t>(res.stall)];
            at = stall.vendor;
            yaw = stall.yaw;
            v->home = stall.vendor;
            v->mode = Villager::Mode::Stall;
        } else {
            v->home = res.home >= 0 ? s.spots[static_cast<std::size_t>(res.home)].position : s.heart;
            // Start at home, or out and about at a spot they may walk to.
            // The least crowded of the spots they may walk to (guards: streets and plazas).
            std::vector<int> options;
            int fewest = 1 << 30;
            for (std::size_t i = 0; i < graph->nodes.size(); ++i) {
                const WalkGraph::Node& n = graph->nodes[i];
                if (n.kind == SpotKind::Door) continue;
                if (isGuard(*v) && n.kind != SpotKind::Street && n.kind != SpotKind::Plaza) continue;
                if (res.leash > 0.0f && engine::length(n.position - v->home) > res.leash) continue;
                if (used[i] < fewest) options.clear();
                fewest = std::min(fewest, used[i]);
                if (used[i] == fewest) options.push_back(static_cast<int>(i));
            }
            const int homeNode = graph->nodeOfSpot(res.home);
            if (homeNode >= 0 && (options.empty() || dice(1) < 0.3f)) {
                v->node = homeNode;
            } else if (!options.empty()) {
                v->node = options[static_cast<std::size_t>(engine::hashCombine(h, 2) % options.size())];
            } else {
                v->node = graph->nearest(v->home);
            }
            if (v->node >= 0) ++used[static_cast<std::size_t>(v->node)];
            if (v->node >= 0) {
                const WalkGraph::Node& n = graph->nodes[static_cast<std::size_t>(v->node)];
                // A little apart from anyone else starting at the same spot.
                const float a = engine::kTwoPi * dice(3);
                at = n.position + Vec2{std::cos(a), std::sin(a)} * (0.25f + 0.9f * dice(4));
                yaw = n.yaw + (dice(5) - 0.5f) * 1.2f;
            }
            v->mode = Villager::Mode::Idle;
            v->timer = 0.5f + 5.0f * dice(6);
        }
        // Night: when they go in and get up, and the door they go in by (vendors: the
        // nearest one to their stall). Guards and innkeepers stay out.
        v->nightOwl = isGuard(*v) || res.role == "innkeeper";
        v->bedtime = 20.3f + 1.8f * dice(11);
        v->wakeTime = 5.8f + 1.7f * dice(12);
        v->door = v->home;
        v->doorYaw = yaw;
        if (res.home >= 0 && res.home < static_cast<int>(s.spots.size())) {
            v->door = s.spots[static_cast<std::size_t>(res.home)].position;
            v->doorYaw = s.spots[static_cast<std::size_t>(res.home)].yaw;
        } else {
            float best = 1e9f;
            for (const SettlementSpot& spot : s.spots) {
                if (spot.kind != SpotKind::Door) continue;
                const float d = engine::length(spot.position - v->home);
                if (d < best) {
                    best = d;
                    v->door = spot.position;
                    v->doorYaw = spot.yaw;
                }
            }
        }
        if (v->asleepAt(hour_)) {  // already in for the night
            v->indoors = true;
            v->mode = Villager::Mode::Home;
            at = v->door;
            yaw = v->doorYaw;
        }
        v->body.position = {at.x, ground(at.x, at.y), at.y};
        v->body.facing = yaw;
        v->faceYaw = yaw;
        v->motion.time = 40.0f * dice(7);
        v->motion.faceSeed = h;
        v->prevBody = v->body;
        v->prevMotion = v->motion;
        villagers_.push_back(std::move(v));
    }
}

void Villagers::despawn(std::uint64_t settlementId) {
    std::erase_if(villagers_, [&](const auto& v) { return v->settlement->id == settlementId; });
    present_.erase(settlementId);
    ++changes_;
}

float Villagers::roll(Villager& v) const {
    return engine::unitFloat(engine::hashCombine(idHash(v.resident.id), v.rolls++));
}

void Villagers::tick(float dt, Vec3 player, const GroundFn& ground, const ColliderQuery& world) {
    for (const auto& ptr : villagers_) {
        Villager& v = *ptr;
        v.prevBody = v.body;
        v.prevMotion = v.motion;
        v.motion.time += dt;
        if (v.motion.time > kMotionTimeWrap) {
            v.motion.time -= static_cast<float>(kMotionTimeWrap);
            v.prevMotion.time = v.motion.time;
        }
        if (!v.line.empty()) v.lineAge += dt;
        if (v.indoors) {
            if (v.asleepAt(hour_)) continue;
            // Morning: out of the door, then on with the day (vendors back to their stalls).
            v.indoors = false;
            const Vec2 out = v.door + Vec2{-std::sin(v.doorYaw), -std::cos(v.doorYaw)} * 0.4f;
            v.body.position = {out.x, ground(out.x, out.y), out.y};
            v.body.velocity = {};
            v.body.facing = v.faceYaw = v.doorYaw;
            v.prevBody = v.body;
            v.mode = v.resident.stall >= 0 ? Villager::Mode::Stall : Villager::Mode::Idle;
            v.timer = 1.0f + 3.0f * roll(v);
            v.node = v.graph ? v.graph->nearest(out) : -1;
            v.target = -1;
        }
        v.frozen = engine::length(xz(v.body.position - player)) > kFreezeDistance && !v.talking();
        if (v.frozen) {
            if (v.asleepAt(hour_)) {  // too far to watch them walk home: they're just in
                v.indoors = true;
                v.mode = Villager::Mode::Home;
                v.body.position = {v.door.x, ground(v.door.x, v.door.y), v.door.y};
                v.prevBody = v.body;
            }
            continue;
        }

        // Everyone else, and the player, are obstacles too.
        const ColliderQuery colliders = [&](float x, float z, float radius, std::vector<Collider>& out) {
            if (world) world(x, z, radius, out);
            collidersNear(x, z, radius, out, v.resident.id);
            const Vec2 p{player.x, player.z};
            if (engine::length(p - Vec2{x, z}) < radius + 0.3f) {
                Collider c = Collider::circle(p, 0.3f);
                c.bottom = player.y;
                c.top = player.y + 1.4f;
                out.push_back(c);
            }
        };
        behave(v, dt, player, ground, colliders);

        if (v.body.walkPhase > engine::kTwoPi) {  // wrap both so the blend stays continuous
            v.body.walkPhase -= engine::kTwoPi;
            v.prevBody.walkPhase -= engine::kTwoPi;
            v.prevMotion.walkPhase -= engine::kTwoPi;  // rendering blends the motions
        }
        v.motion.walkPhase = v.body.walkPhase;
        v.motion.walkAmount = v.body.walkAmount;
        v.motion.stride = v.body.stride;
        v.motion.speed = std::hypot(v.body.velocity.x, v.body.velocity.z);
        v.motion.verticalSpeed = v.body.velocity.y;
        // A stroll stays a stroll; hurrying home (danger) breaks into a run.
        v.motion.run += (engine::clamp((v.motion.speed - 2.0f) / 1.6f, 0.0f, 1.0f) - v.motion.run) * std::min(1.0f, 8.0f * dt);
        easeAir(v.motion, v.body.onGround, dt);
    }
}

void Villagers::behave(Villager& v, float dt, Vec3 player, const GroundFn& ground, const ColliderQuery& colliders) {
    const PlayerTuning tuning = villagerTuning(v.height, v.radius, v.leg);
    const Vec2 me = xz(v.body.position);

    // Keep a little apart from the others and the player.
    Vec2 avoid;
    for (const auto& other : villagers_) {
        if (other.get() == &v || other->settlement != v.settlement || other->indoors) continue;
        const Vec2 d = me - xz(other->body.position);
        const float dist = engine::length(d);
        if (dist < kPersonalSpace && dist > 1e-3f) avoid += d / dist * ((kPersonalSpace - dist) / kPersonalSpace);
    }
    {
        const Vec2 d = me - xz(player);
        const float dist = engine::length(d);
        if (dist < kPersonalSpace && dist > 1e-3f) avoid += d / dist * ((kPersonalSpace - dist) / kPersonalSpace);
    }

    // Glances around while standing.
    const auto glance = [&] {
        v.lookTimer -= dt;
        if (v.lookTimer <= 0.0f) {
            v.lookTimer = 1.2f + 2.5f * roll(v);
            v.lookYaw = roll(v) < 0.4f ? 0.0f : (roll(v) - 0.5f) * 1.6f;
        }
        v.motion.lookYaw += (v.lookYaw - v.motion.lookYaw) * std::min(1.0f, 4.0f * dt);
    };
    const auto stand = [&](Vec2 spot, float faceYaw, float turnSpeed) {
        // Stays put (drifting back if pushed), turned toward faceYaw.
        const float off = engine::length(spot - me);
        if (off > 0.6f) {
            walkToward(v.body, spot, avoid * 0.5f, dt, ground, colliders, tuning);
        } else {
            walkToward(v.body, me, avoid * 0.6f, dt, ground, colliders, tuning);
            turnToward(v.body.facing, faceYaw, turnSpeed * dt);
        }
    };
    v.motion.talk += ((v.mode == Villager::Mode::Talk ? 1.0f : 0.0f) - v.motion.talk) * std::min(1.0f, 5.0f * dt);
    // The mouth chatters while the line is being said (about as long as it takes to read).
    const float saying = std::min(v.lineTime - 0.5f, 0.4f + 0.05f * static_cast<float>(v.line.size()));
    const bool speaking = v.talking() && !v.line.empty() && v.lineAge < saying;
    v.motion.speak += ((speaking ? 1.0f : 0.0f) - v.motion.speak) * std::min(1.0f, 12.0f * dt);

    // Bedtime: whatever they were doing (but talking or sheltering), they head home.
    if (v.asleepAt(hour_) && v.mode != Villager::Mode::Home && v.mode != Villager::Mode::Talk &&
        v.mode != Villager::Mode::Shelter) {
        v.mode = Villager::Mode::Home;
        v.target = -1;
        v.stuck = 0.0f;
        v.bestDistance = engine::length(v.door - me);
    }

    switch (v.mode) {
        case Villager::Mode::Home: {
            // An unhurried walk to the door, then in. Stuck for long (someone in the way, a
            // wall): they find another way in.
            v.motion.lookYaw *= std::max(0.0f, 1.0f - 4.0f * dt);
            const float left = walkToward(v.body, v.door, avoid * 0.5f, dt, ground, colliders, tuning);
            if (left < v.bestDistance - 0.3f) {
                v.bestDistance = left;
                v.stuck = 0.0f;
            } else {
                v.stuck += dt;
            }
            if (left < 0.6f || v.stuck > 6.0f) {
                v.indoors = true;
                v.body.velocity = {};
                v.line.clear();
            }
            if (!v.asleepAt(hour_)) {  // morning came before they got there
                v.mode = v.resident.stall >= 0 ? Villager::Mode::Stall : Villager::Mode::Idle;
                v.timer = 1.0f;
                v.faceYaw = v.body.facing;
            }
            break;
        }
        case Villager::Mode::Stall:
            stand(v.home, v.faceYaw, kStandTurnSpeed);
            glance();
            break;
        case Villager::Mode::Idle: {
            stand(me, v.faceYaw, kStandTurnSpeed);
            glance();
            v.timer -= dt;
            if (v.timer <= 0.0f) chooseTarget(v);
            break;
        }
        case Villager::Mode::Walk: {
            v.motion.lookYaw *= std::max(0.0f, 1.0f - 4.0f * dt);
            if (!v.graph || v.target < 0) {
                v.mode = Villager::Mode::Idle;
                v.timer = 1.0f;
                break;
            }
            const WalkGraph::Node& goal = v.graph->nodes[static_cast<std::size_t>(v.target)];
            const float left = walkToward(v.body, goal.position, avoid, dt, ground, colliders, tuning);
            if (left < v.bestDistance - 0.3f) {
                v.bestDistance = left;
                v.stuck = 0.0f;
            } else {
                v.stuck += dt;
            }
            if (left < kArriveDistance + 0.15f) {
                v.node = v.target;
                v.target = -1;
                v.mode = Villager::Mode::Idle;
                const bool sit = goal.kind == SpotKind::Bench || goal.kind == SpotKind::Well;
                v.timer = (sit ? 5.0f : 2.0f) + (sit ? 7.0f : 5.0f) * roll(v);
                if (isGuard(v)) v.timer = 1.5f + 3.0f * roll(v);
                v.faceYaw = goal.yaw;
            } else if (v.stuck > kStuckSeconds) {
                // Blocked (someone in the way, water, a prop): think again from here.
                v.node = v.graph->nearest(xz(v.body.position));
                v.target = -1;
                v.mode = Villager::Mode::Idle;
                v.timer = 0.4f + roll(v);
                v.faceYaw = v.body.facing;
            }
            break;
        }
        case Villager::Mode::Shelter: {
            // Hurry home (a brisk run), then wait facing the door.
            PlayerTuning hurry = tuning;
            hurry.walkSpeed = kShelterSpeed;
            hurry.groundAccel = 20.0f;
            const float left = engine::length(v.home - me);
            if (left > 0.7f) {
                walkToward(v.body, v.home, avoid * 0.5f, dt, ground, colliders, hurry);
            } else {
                stand(v.home, v.faceYaw, kTalkTurnSpeed);
            }
            v.motion.lookYaw *= std::max(0.0f, 1.0f - 4.0f * dt);
            v.timer -= dt;
            if (v.timer <= 0.0f) {
                v.mode = v.resident.stall >= 0 ? Villager::Mode::Stall : Villager::Mode::Idle;
                v.timer = 1.0f + 2.0f * roll(v);
                v.target = -1;
                if (v.mode == Villager::Mode::Idle) v.faceYaw = v.body.facing;
            }
            break;
        }
        case Villager::Mode::Talk: {
            stand(me, yawFacing(xz(player) - me), kTalkTurnSpeed);
            v.motion.lookYaw *= std::max(0.0f, 1.0f - 6.0f * dt);
            v.timer -= dt;
            if (v.timer <= 0.0f) {
                v.mode = v.afterTalk;
                v.timer = 1.0f + 2.0f * roll(v);
                if (v.mode == Villager::Mode::Walk) v.mode = Villager::Mode::Idle;
                if (v.mode == Villager::Mode::Idle) v.faceYaw = v.body.facing;
            }
            break;
        }
    }
}

void Villagers::alarm(Vec2 at, float radius) {
    for (const auto& ptr : villagers_) {
        Villager& v = *ptr;
        if (isGuard(v) || v.indoors || engine::length(xz(v.body.position) - at) > radius) continue;
        if (v.mode != Villager::Mode::Shelter) {
            v.mode = Villager::Mode::Shelter;
            // Wait facing the door (a Door spot faces out of it), or the stall's counter.
            const Settlement& s = *v.settlement;
            const int home = v.resident.home;
            if (v.resident.stall >= 0 && v.resident.stall < static_cast<int>(s.stalls.size())) {
                v.faceYaw = s.stalls[static_cast<std::size_t>(v.resident.stall)].yaw;
            } else if (home >= 0 && home < static_cast<int>(s.spots.size())) {
                v.faceYaw = s.spots[static_cast<std::size_t>(home)].yaw + engine::kPi;
            } else {
                v.faceYaw = v.body.facing;
            }
            v.line.clear();
        }
        v.timer = kShelterSeconds;
    }
}

void Villagers::chooseTarget(Villager& v) {
    v.timer = 1.5f + 3.0f * roll(v);
    if (!v.graph || v.graph->nodes.empty()) return;
    const WalkGraph& g = *v.graph;
    const Vec2 me = xz(v.body.position);
    if (v.node < 0 || engine::length(g.nodes[static_cast<std::size_t>(v.node)].position - me) > 4.0f) {
        v.node = g.nearest(me);
    }
    if (v.node < 0) return;
    const float leash = v.resident.leash;
    std::vector<int> options;
    for (const int n : g.links[static_cast<std::size_t>(v.node)]) {
        const WalkGraph::Node& node = g.nodes[static_cast<std::size_t>(n)];
        if (leash > 0.0f && engine::length(node.position - v.home) > leash) continue;
        if (isGuard(v) && node.kind != SpotKind::Street && node.kind != SpotKind::Plaza) continue;
        // Others' doors are private: only visit your own.
        if (node.kind == SpotKind::Door && node.spot != v.resident.home) continue;
        options.push_back(n);
    }
    if (options.empty()) {
        // Nowhere to go from here: try the way home, if it's clear.
        const int home = g.nodeOfSpot(v.resident.home);
        if (home >= 0 && home != v.node) options.push_back(home);
        if (options.empty()) return;
    }
    int pick = options[static_cast<std::size_t>(roll(v) * static_cast<float>(options.size())) % options.size()];
    // Now and then, head for the option closest to home, so people drift back.
    if (roll(v) < 0.2f) {
        for (const int n : options) {
            if (engine::length(g.nodes[static_cast<std::size_t>(n)].position - v.home) <
                engine::length(g.nodes[static_cast<std::size_t>(pick)].position - v.home)) {
                pick = n;
            }
        }
    }
    v.target = pick;
    v.mode = Villager::Mode::Walk;
    v.stuck = 0.0f;
    v.bestDistance = engine::length(g.nodes[static_cast<std::size_t>(pick)].position - me);
}

void Villagers::collidersNear(float x, float z, float radius, std::vector<Collider>& out, std::uint64_t except) const {
    for (const auto& ptr : villagers_) {
        const Villager& v = *ptr;
        if (v.resident.id == except || v.indoors) continue;
        const Vec2 p = xz(v.body.position);
        if (engine::length(p - Vec2{x, z}) > radius + v.radius) continue;
        Collider c = Collider::circle(p, v.radius);
        c.bottom = v.body.position.y;
        c.top = v.body.position.y + v.height;
        out.push_back(c);
    }
}

void Villagers::gather(Vec3 center, float radius, std::vector<Interactable>& out) const {
    for (const auto& ptr : villagers_) {
        const Villager& v = *ptr;
        if (v.indoors || engine::length(xz(v.body.position - center)) > radius) continue;
        Interactable it;
        it.id = v.resident.id;
        it.position = v.body.position;
        it.promptHeight = v.height + 0.3f;
        it.verb = "Talk to";
        it.name = v.resident.name;
        out.push_back(std::move(it));
    }
}

const std::string* Villagers::talk(std::uint64_t id, const DialogueDb& dialogue, const CharacterDb& db,
                                   std::string_view trade) {
    for (const auto& ptr : villagers_) {
        Villager& v = *ptr;
        if (v.resident.id != id) continue;
        if (v.mode != Villager::Mode::Talk) v.afterTalk = v.mode;
        v.mode = Villager::Mode::Talk;
        v.target = -1;
        const Settlement& s = *v.settlement;
        const OutfitDef* role = db.outfit(v.resident.role);
        const std::string_view goods = !trade.empty() ? trade
                                       : v.resident.stall >= 0 && v.resident.stall < static_cast<int>(s.stalls.size())
                                           ? stallGoods(s.stalls[static_cast<std::size_t>(v.resident.stall)].variant)
                                           : std::string_view("fine wares");
        const DialogueVars vars{v.resident.name, s.name, settlementKindName(s.kind),
                                role ? std::string_view(role->name) : std::string_view(v.resident.role), goods};
        v.line = dialogue.line(v.resident.role, v.resident.id, v.talks, vars);
        if (v.line.empty()) v.line = "...";
        ++v.talks;
        v.lineAge = 0.0f;
        v.lineTime = engine::clamp(2.5f + 0.055f * static_cast<float>(v.line.size()), 3.0f, 9.0f);
        v.timer = v.lineTime;
        return &v.line;
    }
    return nullptr;
}

void Villagers::attend(std::uint64_t id, float seconds) {
    for (const auto& ptr : villagers_) {
        Villager& v = *ptr;
        if (v.resident.id != id || v.mode != Villager::Mode::Talk) continue;
        v.timer = std::max(v.timer, seconds);
        v.lineTime = std::max(v.lineTime, v.lineAge + seconds);
        return;
    }
}

const Villager* Villagers::find(std::uint64_t id) const {
    for (const auto& ptr : villagers_) {
        if (ptr->resident.id == id) return ptr.get();
    }
    return nullptr;
}

}  // namespace rpg
