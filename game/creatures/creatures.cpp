#include "game/creatures/creatures.h"

#include <algorithm>
#include <cmath>
#include <unordered_set>

#include "engine/math/hash.h"
#include "engine/math/scalar.h"
#include "game/items/loot.h"

namespace rpg {
namespace {

using engine::Vec2;
using engine::Vec3;
using State = Creature::State;

constexpr float kMotionTimeWrap = 3600.0f;
constexpr float kStuckSeconds = 2.0f;
constexpr float kStrikeSeconds = 0.32f;
constexpr float kRecoverSeconds = 0.55f;
constexpr float kHurtSeconds = 0.35f;
constexpr float kWatchSeconds = 1.3f;
constexpr float kGiveUpCalm = 8.0f;     // seconds a creature that gave up a chase ignores the player
constexpr float kDeathSeconds = 0.55f;  // the fall
constexpr float kNoticeSeconds = 1.2f;  // at the edge of the alert radius, walking

Vec2 xz(Vec3 p) {
    return {p.x, p.z};
}

float yawFacing(Vec2 dir) {
    return std::atan2(-dir.x, -dir.y);
}

Vec2 forwardOf(float yaw) {
    return {-std::sin(yaw), -std::cos(yaw)};
}

Vec2 rotate(Vec2 v, float a) {
    const float c = std::cos(a), s = std::sin(a);
    return {c * v.x - s * v.y, s * v.x + c * v.y};
}

void turnToward(float& facing, float target, float maxStep) {
    facing += engine::clamp(angleDelta(facing, target), -maxStep, maxStep);
}

void approach(float& v, float target, float rate, float dt) {
    v += (target - v) * std::min(1.0f, rate * dt);
}

std::uint32_t idHash(std::uint64_t id) {
    return engine::hashCombine(static_cast<std::uint32_t>(id), static_cast<std::uint32_t>(id >> 32));
}

// How far a creature notices the player: farther when they sprint, nearer when they stand still.
float alertDistance(float alert, const CreaturePlayer& player) {
    return alert * (player.sprinting ? 1.6f : (player.moving ? 1.0f : 0.55f));
}

// The health below which a neutral creature gives up the fight and runs.
float fleeHealth(const Creature& c) {
    return 0.25f * (1.0f - 0.5f * c.stats.bold) * c.maxHealth;
}

bool fighting(State s) {
    return s == State::Chase || s == State::Circle || s == State::Windup || s == State::Strike || s == State::Recover;
}

}  // namespace

float Creature::fade() const {
    return alive() ? 0.0f : engine::clamp(deadTime / Creatures::kCorpseSeconds, 0.0f, 1.0f);
}

// --- bookkeeping ---------------------------------------------------------------------------

void Creatures::setLoot(const LootTables* tables, LootSink sink) {
    loot_ = tables;
    lootSink_ = std::move(sink);
}

float Creatures::typicalPace(int species) {
    if (!db_ || species < 0 || species >= static_cast<int>(db_->size())) return 1.0f;
    if (typicalPace_.size() != db_->size()) typicalPace_.assign(db_->size(), 0.0f);
    float& pace = typicalPace_[static_cast<std::size_t>(species)];
    if (pace <= 0.0f) pace = creatureShape(db_->species()[static_cast<std::size_t>(species)]).move.pace;
    return pace;
}

void Creatures::reset() {
    typicalPace_.clear();
    creatures_.clear();
    groups_.clear();
    cells_.clear();
    ++changes_;
    ticksToUpdate_ = 0;
}

void Creatures::update(std::uint32_t seed, Vec3 player, const CreatureDb& db, const GroundFn& ground) {
    if (seed != seed_ || db_ != &db) {
        reset();
        seed_ = seed;
        db_ = &db;
    }
    if (ticksToUpdate_-- > 0) return;
    ticksToUpdate_ = 30;
    std::erase_if(respawnAt_, [&](const auto& record) { return record.second <= tick_; });

    // Leave: groups now far away (home and every member).
    const Vec2 p = xz(player);
    std::vector<std::uint64_t> gone;
    for (const auto& g : groups_) {
        bool close = engine::length(g->home - p) <= kDespawnDistance;
        for (const Creature* c : g->members) close = close || engine::length(xz(c->body.position) - p) <= kDespawnDistance;
        if (!close) gone.push_back(g->id);
    }
    for (const std::uint64_t id : gone) despawnGroup(id);

    // Arrive: groups whose home is in range, nearest first, while there's room.
    if (cells_.size() > 400) cells_.clear();
    std::vector<std::pair<float, const SpawnGroup*>> candidates;
    const int x0 = spawnCellOf(p.x - kSpawnDistance), x1 = spawnCellOf(p.x + kSpawnDistance);
    const int z0 = spawnCellOf(p.y - kSpawnDistance), z1 = spawnCellOf(p.y + kSpawnDistance);
    for (int cz = z0; cz <= z1; ++cz) {
        for (int cx = x0; cx <= x1; ++cx) {
            const std::uint64_t key = (static_cast<std::uint64_t>(static_cast<std::uint32_t>(cx)) << 32) |
                                      static_cast<std::uint32_t>(cz);
            auto it = cells_.find(key);
            if (it == cells_.end()) it = cells_.emplace(key, spawnGroupsInCell(seed, cx, cz, db)).first;
            for (const SpawnGroup& g : it->second) {
                const float d = engine::length(g.home - p);
                if (d > kSpawnDistance || group(g.id)) continue;
                candidates.emplace_back(d, &g);
            }
        }
    }
    std::sort(candidates.begin(), candidates.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (const auto& [distance, g] : candidates) {
        if (creatures_.size() + g->members.size() > kMaxActive) break;
        spawnGroup(*g, db, ground);
    }
}

void Creatures::spawnGroup(const SpawnGroup& sg, const CreatureDb& db, const GroundFn& ground) {
    if (db_ != &db) {
        reset();
        db_ = &db;
    }
    if (group(sg.id) || sg.species < 0 || sg.species >= static_cast<int>(db.size())) return;
    const CreatureDef& def = db.species()[static_cast<std::size_t>(sg.species)];
    auto g = std::make_unique<CreatureGroup>();
    g->id = sg.id;
    g->species = sg.species;
    g->animal = sg.animal;
    g->home = sg.home;
    g->roam = sg.roam;
    for (const SpawnMember& m : sg.members) {
        if (waitingToRespawn(m.id)) continue;
        auto c = std::make_unique<Creature>();
        c->id = m.id;
        c->group = sg.id;
        c->species = sg.species;
        // A member without genes of this family (a hand-made group) is the family's typical one.
        c->genome = m.genome.family == def.key() ? m.genome : baseGenome(def);
        c->mesh = meshGenome(c->genome);
        const CreatureShape sh = creatureShape(c->mesh);
        const float s = c->genome.value(Gene::Size);
        c->scale = s;
        c->move = sh.move;
        c->legPairs = sh.legPairs;
        c->stats = creatureStats(db, def, c->genome);
        // Its body's pace against its family's typical one: longer legs are quicker, weight slower.
        const float pace = engine::clamp(sh.move.pace / std::max(typicalPace(sg.species), 1e-4f), 0.8f, 1.25f);
        c->stats.walkSpeed *= pace, c->stats.runSpeed *= pace;
        c->stride = strideAt(c->move, c->stats.walkSpeed, s);
        c->motion.pep = c->genome.value(Gene::Pep);
        c->radius = sh.radius * s;
        c->height = sh.height * s;
        c->length = sh.length * s;
        c->solid = def.solid.value_or(c->radius >= 0.32f);
        c->body.position = {m.position.x, ground ? ground(m.position.x, m.position.y) : 0.0f, m.position.y};
        c->body.facing = m.yaw;
        c->health = c->maxHealth = c->stats.health;
        c->rolls = 1;
        c->motion.time = 50.0f * roll(*c);
        c->motion.deadSide = roll(*c) < 0.5f ? -1.0f : 1.0f;
        c->state = def.grazes && roll(*c) < 0.5f ? State::Graze : State::Idle;
        c->timer = 1.0f + 6.0f * roll(*c);
        const float a = engine::kTwoPi * roll(*c);
        c->slot = Vec2{std::cos(a), std::sin(a)} * ((1.3f + 1.7f * roll(*c)) * std::max(1.0f, 2.6f * c->radius));
        c->slotTimer = 6.0f + 10.0f * roll(*c);
        c->circleDir = roll(*c) < 0.5f ? -1.0f : 1.0f;
        c->lookTimer = 2.0f * roll(*c);
        c->prevBody = c->body;
        c->prevMotion = c->motion;
        g->members.push_back(c.get());
        creatures_.push_back(std::move(c));
    }
    g->leader = g->members.empty() ? nullptr : g->members.front();
    groups_.push_back(std::move(g));
    ++changes_;
}

void Creatures::despawnGroup(std::uint64_t groupId) {
    std::erase_if(creatures_, [&](const auto& c) { return c->group == groupId; });
    std::erase_if(groups_, [&](const auto& g) { return g->id == groupId; });
    ++changes_;
}

const Creature* Creatures::find(std::uint64_t id) const {
    for (const auto& c : creatures_) {
        if (c->id == id) return c.get();
    }
    return nullptr;
}

Creature* Creatures::find(std::uint64_t id) {
    for (const auto& c : creatures_) {
        if (c->id == id) return c.get();
    }
    return nullptr;
}

const CreatureGroup* Creatures::group(std::uint64_t id) const {
    for (const auto& g : groups_) {
        if (g->id == id) return g.get();
    }
    return nullptr;
}

CreatureGroup* Creatures::groupOf(const Creature& c) {
    for (const auto& g : groups_) {
        if (g->id == c.group) return g.get();
    }
    return nullptr;
}

int Creatures::alive() const {
    int n = 0;
    for (const auto& c : creatures_) n += c->alive() ? 1 : 0;
    return n;
}

bool Creatures::waitingToRespawn(std::uint64_t id) const {
    const auto it = respawnAt_.find(id);
    return it != respawnAt_.end() && it->second > tick_;
}

std::uint64_t Creatures::respawnTick(std::uint64_t id) const {
    const auto it = respawnAt_.find(id);
    return it != respawnAt_.end() ? it->second : 0;
}

std::vector<KillRecord> Creatures::killRecords() const {
    std::unordered_map<std::uint64_t, KillRecord> records;
    for (const auto& [id, kills] : kills_) records[id] = {id, 0.0, kills};
    for (const auto& [id, at] : respawnAt_) {
        if (at <= tick_) continue;
        KillRecord& r = records[id];
        r.id = id;
        r.respawnSeconds = static_cast<double>(at - tick_) / static_cast<double>(kTicksPerSecond);
    }
    std::vector<KillRecord> out;
    out.reserve(records.size());
    for (const auto& [id, r] : records) out.push_back(r);
    std::sort(out.begin(), out.end(), [](const KillRecord& a, const KillRecord& b) { return a.id < b.id; });
    return out;
}

void Creatures::restoreKills(std::span<const KillRecord> records) {
    respawnAt_.clear();
    kills_.clear();
    for (const KillRecord& r : records) {
        if (r.kills > 0) kills_[r.id] = r.kills;
        if (r.respawnSeconds > 0.0) {
            respawnAt_[r.id] = tick_ + static_cast<std::uint64_t>(std::ceil(r.respawnSeconds * kTicksPerSecond));
        }
    }
}

float Creatures::roll(Creature& c) const {
    return engine::unitFloat(engine::hashCombine(idHash(c.id), c.rolls++));
}

// --- moving ----------------------------------------------------------------------------------

PlayerTuning Creatures::tuning(const Creature& c, const CreatureDef& def) const {
    PlayerTuning t;
    t.walkSpeed = c.stats.walkSpeed;
    t.sprintSpeed = c.stats.runSpeed;
    t.groundAccel = 16.0f;
    t.airAccel = 3.0f;
    t.jumpSpeed = 0.0f;
    t.maxWadeDepth = def.swims ? 1000.0f : 0.12f;
    t.turnSpeed = c.legPairs == 1 ? 9.0f : 6.5f;  // two-legged things turn on the spot
    t.strideLength = c.stride;
    t.radius = c.radius;
    t.height = c.height;
    if (c.slowed > 0.0f) {
        t.walkSpeed *= 0.5f;
        t.sprintSpeed *= 0.5f;
    }
    return t;
}

float Creatures::move(Creature& c, Vec2 target, Vec2 avoid, bool run, float dt, const CreatureWorld& world,
                      const ColliderQuery& colliders, float speedScale) {
    const CreatureDef& def = db_->species()[static_cast<std::size_t>(c.species)];
    PlayerTuning t = tuning(c, def);
    t.walkSpeed *= speedScale;
    const Vec2 to = target - xz(c.body.position);
    const float distance = engine::length(to);
    Vec2 wish = distance > 1e-4f ? to / distance : Vec2{};
    wish += avoid;
    const float wishLength = engine::length(wish);
    PlayerInput input;
    float yaw = c.body.facing;
    if (wishLength > 1e-4f) {
        wish = wish / wishLength;
        yaw = yawFacing(wish);  // the "camera" looks where it wants to go
        input.forward = engine::clamp(distance / 1.0f, 0.25f, 1.0f) * std::min(1.0f, wishLength);
        if (distance < 0.2f && engine::length(avoid) < 0.05f) input.forward = 0.0f;
    }
    input.sprint = run;
    step(c, input, yaw, dt, world, colliders, t);
    return engine::length(target - xz(c.body.position));
}

void Creatures::stand(Creature& c, Vec2 avoid, float dt, const CreatureWorld& world, const ColliderQuery& colliders) {
    const CreatureDef& def = db_->species()[static_cast<std::size_t>(c.species)];
    PlayerInput input;
    float yaw = c.body.facing;
    if (engine::length(avoid) > 0.05f) {
        yaw = yawFacing(engine::normalize(avoid));
        input.forward = std::min(1.0f, engine::length(avoid)) * 0.5f;
    }
    step(c, input, yaw, dt, world, colliders, tuning(c, def));
}

void Creatures::step(Creature& c, const PlayerInput& input, float yaw, float dt, const CreatureWorld& world,
                     const ColliderQuery& colliders, const PlayerTuning& t) {
    stepPlayer(c.body, input, yaw, dt, world.ground, colliders, t);
    const CreatureDef& def = db_->species()[static_cast<std::size_t>(c.species)];
    if (!def.swims || !world.ground) return;
    // Afloat where the water is deeper than about a third of it.
    const float waterline = kSeaLevel - 0.3f * c.height;
    if (world.ground(c.body.position.x, c.body.position.z) < waterline && c.body.position.y <= waterline + 0.05f) {
        c.body.position.y = waterline;
        c.body.velocity.y = 0.0f;
        c.body.onGround = true;
    }
}

bool Creatures::pickGoal(Creature& c, CreatureGroup& g, const CreatureDef& def, const CreatureWorld& world) {
    const bool keepAway = def.settlements == SettlementRule::Away && world.settlementGap;
    for (int k = 0; k < 4; ++k) {
        const float a = engine::kTwoPi * roll(c);
        const float r = std::sqrt(roll(c)) * g.roam;
        const Vec2 goal = g.home + Vec2{std::cos(a), std::sin(a)} * r;
        if (engine::length(goal - xz(c.body.position)) < 2.0f) continue;
        if (world.ground && world.ground(goal.x, goal.y) < (def.swims ? kSeaLevel - 8.0f : kSeaLevel + 0.3f)) continue;
        if (keepAway && world.settlementGap(goal) < def.settlementDistance * 0.5f) continue;
        c.goal = goal;
        return true;
    }
    return false;
}

// --- behaviour ---------------------------------------------------------------------------------

void Creatures::tick(float dt, const CreaturePlayer& player, const CreatureWorld& world, CreatureEvents& events) {
    ++tick_;
    if (!db_) return;
    const Vec2 pp = xz(player.position);

    // Groups first: leaders, alarms, hunts and whose turn it is.
    for (const auto& gp : groups_) {
        CreatureGroup& g = *gp;
        const CreatureDef& def = db_->species()[static_cast<std::size_t>(g.species)];
        g.leader = nullptr;
        float nearest = 1e9f;
        bool noticed = false;
        for (Creature* c : g.members) {
            if (!c->alive()) continue;
            if (!g.leader) g.leader = c;
            nearest = std::min(nearest, engine::length(xz(c->body.position) - pp));
            noticed = noticed || c->notice >= 1.0f;
        }
        g.alarm = std::max(0.0f, g.alarm - dt);
        const float alertRadius = alertDistance(def.alert, player);
        switch (def.temper) {
            case Temper::Skittish:
                if (g.alarm > 0.0f) {
                    if (nearest < def.flee * 0.85f && player.targetable) {
                        g.alarm = std::max(g.alarm, 1.0f);
                        g.threat = pp;
                    }
                } else if (g.watch > 0.0f) {
                    g.watch -= dt;
                    const bool closer = nearest < alertRadius * 0.5f;
                    if (closer || (g.watch <= 0.0f && nearest < alertRadius)) {
                        g.alarm = 2.5f;
                        g.threat = pp;
                        g.watch = 0.0f;
                    }
                } else if (noticed && player.targetable) {
                    g.watch = kWatchSeconds;
                }
                break;
            case Temper::Passive:
                if (g.alarm > 0.0f && nearest < def.flee * 0.6f) {
                    g.alarm = std::max(g.alarm, 0.5f);
                    g.threat = pp;
                }
                break;
            case Temper::Neutral: break;
            case Temper::Aggressive:
                if (noticed && player.targetable && def.attack.damage > 0.0f) {
                    for (Creature* c : g.members) {
                        if (c->alive() && c->calm <= 0.0f && !c->hostile) {
                            c->hostile = true;
                            c->provoked = 0.0f;
                        }
                    }
                }
                break;
        }
        bool hostile = false;
        for (const Creature* c : g.members) hostile = hostile || (c->alive() && c->hostile);
        g.hunting = hostile;
        // Packs take turns: one attacks while the others circle.
        if (g.attacker) {
            const Creature* a = nullptr;
            for (const Creature* c : g.members) a = c->id == g.attacker ? c : a;
            if (!a || !a->alive() || !a->hostile || !(fighting(a->state) || a->state == State::Hurt)) g.attacker = 0;
        }
        if (!g.attacker && g.hunting) {
            float best = 1e9f;
            for (const Creature* c : g.members) {
                if (!c->alive() || !c->hostile || c->cooldown > 0.0f) continue;
                const float d = engine::length(xz(c->body.position) - pp);
                if (d < best) {
                    best = d;
                    g.attacker = c->id;
                }
            }
        }
    }

    std::vector<Creature*> gone;
    for (const auto& ptr : creatures_) {
        Creature& c = *ptr;
        c.prevBody = c.body;
        c.prevMotion = c.motion;
        c.slowed = std::max(0.0f, c.slowed - dt);
        if (c.freeze > 0.0f) {  // hit-stop: stock still, flash and all
            c.freeze -= dt;
            continue;
        }
        c.motion.time += dt;
        if (c.motion.time > kMotionTimeWrap) {
            c.motion.time -= kMotionTimeWrap;
            c.prevMotion.time = c.motion.time;
        }
        c.flash = std::max(0.0f, c.flash - 5.0f * dt);
        c.motion.hurt = std::max(0.0f, c.motion.hurt - 2.5f * dt);
        CreatureGroup* g = groupOf(c);
        if (!g) continue;
        const CreatureDef& def = db_->species()[static_cast<std::size_t>(c.species)];

        if (!c.alive()) {
            c.deadTime += dt;
            c.motion.dead = std::min(1.0f, c.deadTime / kDeathSeconds);
            c.motion.windup = c.motion.strike = 0.0f;
            step(c, {}, c.body.facing, dt, world, world.colliders, tuning(c, def));  // slides, falls
            c.body.walkAmount = 0.0f;
            c.motion.walkAmount = 0.0f;
            if (c.deadTime >= kCorpseSeconds) gone.push_back(&c);
            continue;
        }
        const float d = engine::length(xz(c.body.position) - pp);
        c.frozen = d > kFreezeDistance && !c.hostile && g->alarm <= 0.0f;
        if (c.frozen) continue;

        // Everything solid around it, the player included.
        const ColliderQuery colliders = [&](float x, float z, float radius, std::vector<Collider>& out) {
            if (world.colliders) world.colliders(x, z, radius, out);
            collidersNear(x, z, radius, out, c.id);
            if (engine::length(pp - Vec2{x, z}) < radius + player.radius) {
                Collider pc = Collider::circle(pp, player.radius);
                pc.bottom = player.position.y;
                pc.top = player.position.y + player.height;
                out.push_back(pc);
            }
        };
        think(c, *g, def, dt, player, world, colliders, events);

        // What the animation needs.
        if (c.body.walkPhase > engine::kTwoPi) {  // wrap both so the blend stays continuous
            c.body.walkPhase -= engine::kTwoPi;
            c.prevBody.walkPhase -= engine::kTwoPi;
            c.prevMotion.walkPhase -= engine::kTwoPi;  // rendering blends the motions
        }
        c.motion.walkPhase = c.body.walkPhase;
        c.motion.walkAmount = c.body.walkAmount;
        const float speed = std::hypot(c.body.velocity.x, c.body.velocity.z);
        // How much of a run that is for its legs, and what a cycle covers at it: eased, as the
        // feet are placed by it (quickly longer, over a few ticks shorter, like the characters').
        approach(c.motion.run, runAt(c.move, speed, c.scale), 8.0f, dt);
        const float want = strideAt(c.move, speed, c.scale);
        c.stride += (want - c.stride) * std::min(1.0f, (want > c.stride ? 30.0f : 8.0f) * dt);
        c.motion.stride = c.stride / c.scale;
        if (c.move.slither > 0.0f) {
            // A winding body lies along the path it came by: how hard that turns over its
            // length (1: a quarter turn). Going straight on, the bend passes down the body
            // and out at the tail; lying still, it stays in the curve it stopped in.
            const float whole = std::max(c.move.length * c.scale, 0.05f);
            const float turned = angleDelta(c.prevBody.facing, c.body.facing);
            if (std::fabs(turned) > 1e-4f) {
                const float went = std::max(speed * dt, 0.02f * whole);
                approach(c.motion.bend, engine::clamp(turned * whole / (0.5f * engine::kPi * went), -1.0f, 1.0f), 5.0f, dt);
            } else {
                approach(c.motion.bend, 0.0f, speed / (0.5f * whole), dt);
            }
        }
        approach(c.motion.air, c.body.onGround ? 0.0f : 1.0f, c.body.onGround ? 18.0f : 10.0f, dt);
        approach(c.motion.graze, c.state == State::Graze ? 1.0f : 0.0f, 3.0f, dt);
        const bool afloat = def.swims && world.ground &&
                            world.ground(c.body.position.x, c.body.position.z) < c.body.position.y - 0.05f;
        approach(c.motion.swim, afloat ? 1.0f : 0.0f, 6.0f, dt);
        approach(c.motion.alert, c.state == State::Watch || c.hostile ? 1.0f : 0.0f, 4.0f, dt);
        float look = c.lookYaw;
        if (c.state == State::Watch || (c.hostile && d < 12.0f)) {
            look = engine::clamp(angleDelta(c.body.facing, yawFacing(pp - xz(c.body.position))), -1.0f, 1.0f);
        } else if (c.state != State::Idle && c.state != State::Graze) {
            look = 0.0f;
        }
        approach(c.motion.lookYaw, look, 5.0f, dt);
        if (c.state == State::Windup) {
            c.motion.windup = 1.0f - engine::clamp(c.timer / std::max(0.05f, def.attack.windup), 0.0f, 1.0f);
        } else {
            approach(c.motion.windup, 0.0f, 12.0f, dt);
        }
        c.motion.strike = c.state == State::Strike ? 1.0f - engine::clamp(c.timer / kStrikeSeconds, 0.0f, 1.0f) : 0.0f;
    }

    // Bodies that have sunk away leave.
    if (!gone.empty()) {
        const std::unordered_set<const Creature*> leaving(gone.begin(), gone.end());
        for (const auto& g : groups_) {
            std::erase_if(g->members, [&](const Creature* c) { return leaving.contains(c); });
            if (g->leader && leaving.contains(g->leader)) g->leader = nullptr;
        }
        std::erase_if(creatures_, [&](const auto& c) { return leaving.contains(c.get()); });
        ++changes_;
    }
}

void Creatures::think(Creature& c, CreatureGroup& g, const CreatureDef& def, float dt, const CreaturePlayer& player,
                      const CreatureWorld& world, const ColliderQuery& colliders, CreatureEvents& events) {
    const Vec2 me = xz(c.body.position), pp = xz(player.position);
    const float d = engine::length(pp - me);
    c.cooldown = std::max(0.0f, c.cooldown - dt);
    c.calm = std::max(0.0f, c.calm - dt);

    // Keep a little apart from the rest of the group.
    Vec2 avoid;
    for (const Creature* o : g.members) {
        if (o == &c || !o->alive()) continue;
        const Vec2 delta = me - xz(o->body.position);
        const float dist = engine::length(delta);
        const float space = std::max({0.6f, 2.4f * std::max(c.radius, o->radius), 0.6f * (c.length + o->length)});
        if (dist < space && dist > 1e-3f) avoid += delta / dist * ((space - dist) / space);
    }

    // Knocked back: no control until it lands.
    if (c.state == State::Hurt) {
        c.timer -= dt;
        step(c, {}, c.body.facing, dt, world, colliders, tuning(c, def));
        if (c.timer <= 0.0f && c.body.onGround) {
            c.state = c.hostile ? State::Chase : (g.alarm > 0.0f ? State::Flee : State::Idle);
            c.timer = 0.5f;
        }
        return;
    }

    // Noticing the player: sooner up close and when they sprint.
    float alertRadius = alertDistance(c.stats.alert, player);
    if (!player.targetable || c.calm > 0.0f) alertRadius = 0.0f;
    if (d < alertRadius) {
        const float rate = (player.sprinting ? 2.5f : 1.0f) * (d < alertRadius * 0.5f ? 3.0f : 1.0f) / kNoticeSeconds;
        c.notice = std::min(1.0f, c.notice + rate * dt);
    } else {
        c.notice = std::max(0.0f, c.notice - 0.4f * dt);
    }

    if (c.hostile) return fight(c, g, def, dt, player, world, colliders, avoid, events);
    if (g.alarm > 0.0f) return flee(c, g, def, dt, world, colliders, avoid);
    if (g.watch > 0.0f && c.state != State::Return) {
        // Freeze and stare.
        c.state = State::Watch;
        stand(c, avoid * 0.5f, dt, world, colliders);
        turnToward(c.body.facing, yawFacing(pp - me), 2.5f * dt);
        return;
    }
    calmly(c, g, def, dt, world, colliders, avoid);
}

void Creatures::calmly(Creature& c, CreatureGroup& g, const CreatureDef& def, float dt, const CreatureWorld& world,
                       const ColliderQuery& colliders, Vec2 avoid) {
    const Vec2 me = xz(c.body.position);
    if (c.state == State::Flee || c.state == State::Watch || fighting(c.state)) {
        c.state = State::Idle;
        c.timer = 1.0f + 2.0f * roll(c);
    }
    // Glances around now and then.
    c.lookTimer -= dt;
    if (c.lookTimer <= 0.0f) {
        c.lookTimer = 1.5f + 3.0f * roll(c);
        c.lookYaw = roll(c) < 0.4f ? 0.0f : (roll(c) - 0.5f) * 1.6f;
    }

    if (c.state == State::Return) {
        const float left = move(c, g.home, avoid, false, dt, world, colliders);
        c.health = std::min(c.maxHealth, c.health + c.maxHealth * 0.08f * dt);
        if (left < c.bestDistance - 0.25f) {
            c.bestDistance = left;
            c.stuck = 0.0f;
        } else {
            c.stuck += dt;
        }
        if (left < std::max(2.0f, g.roam * 0.4f) || c.stuck > kStuckSeconds) {
            c.state = State::Idle;
            c.timer = 2.0f + 3.0f * roll(c);
        }
        return;
    }

    const bool follower = def.group != GroupKind::Alone && g.leader && g.leader != &c;
    if (follower) {
        c.slotTimer -= dt;
        if (c.slotTimer <= 0.0f) {
            c.slotTimer = 8.0f + 10.0f * roll(c);
            const float a = engine::kTwoPi * roll(c);
            c.slot = Vec2{std::cos(a), std::sin(a)} * ((1.3f + 1.7f * roll(c)) * std::max(1.0f, 2.6f * c.radius));
        }
        const Creature& lead = *g.leader;
        const Vec2 target = xz(lead.body.position) + c.slot;
        const float off = engine::length(target - me);
        const bool leaderMoving = lead.state == State::Wander || lead.state == State::Return;
        if (off > (leaderMoving ? 0.9f : 2.6f) || (c.state == State::Follow && off > 0.5f)) {
            c.state = State::Follow;
            move(c, target, avoid, off > 9.0f, dt, world, colliders);
            return;
        }
        if (c.state == State::Follow) {
            c.state = def.grazes && roll(c) < 0.6f ? State::Graze : State::Idle;
            c.timer = 2.0f + 5.0f * roll(c);
        }
        stand(c, avoid, dt, world, colliders);
        turnToward(c.body.facing, lead.body.facing, 0.4f * dt);  // loosely aligned with the leader
        c.timer -= dt;
        if (c.timer <= 0.0f) {
            c.state = def.grazes && roll(c) < 0.55f ? State::Graze : State::Idle;
            c.timer = 2.0f + 6.0f * roll(c);
        }
        return;
    }

    // Leaders and loners: rest a while, then amble to another spot.
    if (c.state == State::Wander) {
        const float left = move(c, c.goal, avoid, false, dt, world, colliders, 0.75f);
        if (left < c.bestDistance - 0.25f) {
            c.bestDistance = left;
            c.stuck = 0.0f;
        } else {
            c.stuck += dt;
        }
        if (left < 0.6f || c.stuck > kStuckSeconds) {
            c.state = def.grazes && roll(c) < 0.65f ? State::Graze : State::Idle;
            c.timer = 3.0f + 6.0f * roll(c);
        }
        return;
    }
    if (c.state != State::Idle && c.state != State::Graze) {
        c.state = State::Idle;
        c.timer = 1.0f + roll(c);
    }
    stand(c, avoid, dt, world, colliders);
    c.timer -= dt;
    if (c.timer <= 0.0f) {
        if (pickGoal(c, g, def, world)) {
            c.state = State::Wander;
            c.stuck = 0.0f;
            c.bestDistance = engine::length(c.goal - me);
        } else {
            c.timer = 1.0f + 2.0f * roll(c);
        }
    }
}

void Creatures::flee(Creature& c, CreatureGroup& g, const CreatureDef& def, float dt, const CreatureWorld& world,
                     const ColliderQuery& colliders, Vec2 avoid) {
    const Vec2 me = xz(c.body.position);
    if (c.state != State::Flee) {
        c.state = State::Flee;
        c.fleeTimer = 0.0f;
    }
    Vec2 away = me - g.threat;
    away = engine::length(away) > 0.01f ? engine::normalize(away) : -forwardOf(c.body.facing);
    c.fleeTimer -= dt;
    if (c.fleeTimer <= 0.0f || engine::length(c.fleeDir) < 0.5f) {
        // The first direction close to "away" that leads onto dry, not too steep land.
        c.fleeTimer = 0.4f + 0.3f * roll(c);
        const bool keepAway = def.settlements == SettlementRule::Away && world.settlementGap;
        const float here = world.ground ? world.ground(me.x, me.y) : 0.0f;
        static constexpr float kOffsets[] = {0.0f, 0.5f, -0.5f, 1.0f, -1.0f, 1.5f, -1.5f, 2.2f, -2.2f};
        Vec2 best = away;
        for (const float o : kOffsets) {
            const Vec2 dir = rotate(away, o * c.circleDir);
            const Vec2 probe = me + dir * 5.0f;
            if (world.ground) {
                const float h = world.ground(probe.x, probe.y);
                if ((!def.swims && h < kSeaLevel + 0.25f) || std::fabs(h - here) > 4.5f) continue;
            }
            if (keepAway && world.settlementGap(probe) < 5.0f) continue;
            best = dir;
            break;
        }
        c.fleeDir = best;
    }
    Vec2 dir = c.fleeDir;
    if (def.group != GroupKind::Alone) {  // stay together
        Vec2 centroid;
        int n = 0;
        for (const Creature* o : g.members) {
            if (!o->alive()) continue;
            centroid += xz(o->body.position);
            ++n;
        }
        centroid = centroid / static_cast<float>(std::max(1, n));
        const Vec2 toCenter = centroid - me;
        if (engine::length(toCenter) > 3.0f) dir += engine::normalize(toCenter) * 0.3f;
    }
    move(c, me + dir * 6.0f, avoid, true, dt, world, colliders);
}

void Creatures::fight(Creature& c, CreatureGroup& g, const CreatureDef& def, float dt, const CreaturePlayer& player,
                      const CreatureWorld& world, const ColliderQuery& colliders, Vec2 avoid, CreatureEvents& events) {
    const Vec2 me = xz(c.body.position), pp = xz(player.position);
    const Vec2 toPlayer = pp - me;
    const float d = engine::length(toPlayer);
    const float faceYaw = yawFacing(toPlayer);
    c.provoked += dt;
    if (d < std::max(c.stats.alert, 8.0f)) c.provoked = 0.0f;  // still in sight

    // Give up: too far from home, lost the player, near a settlement, or the player is down.
    const bool keepAway = def.settlements == SettlementRule::Away && world.settlementGap;
    const bool tooFar = engine::length(me - g.home) > c.stats.leash || d > std::max(c.stats.alert * 3.0f, 30.0f) || c.provoked > 15.0f;
    if (!player.targetable || tooFar || def.attack.damage <= 0.0f || (keepAway && world.settlementGap(me) < 6.0f)) {
        c.hostile = false;
        c.state = State::Return;
        c.calm = kGiveUpCalm;
        c.notice = 0.0f;
        c.stuck = 0.0f;
        c.bestDistance = engine::length(g.home - me);
        if (g.attacker == c.id) g.attacker = 0;
        return;
    }
    // Neutral ones run when badly hurt (the timid sooner, the fierce later).
    if (def.temper == Temper::Neutral && c.health < fleeHealth(c)) {
        c.hostile = false;
        g.alarm = 6.0f;
        g.threat = pp;
        if (g.attacker == c.id) g.attacker = 0;
        return flee(c, g, def, dt, world, colliders, avoid);
    }

    const float reach = def.attack.range + c.radius + player.radius;
    switch (c.state) {
        case State::Windup:
            c.timer -= dt;
            stand(c, {}, dt, world, colliders);
            turnToward(c.body.facing, faceYaw, 8.0f * dt);
            if (c.timer <= 0.0f) {
                c.state = State::Strike;
                c.timer = kStrikeSeconds;
                c.struck = false;
                const Vec2 f = forwardOf(c.body.facing);
                const float lunge = 2.0f + 2.5f * def.attack.range;
                c.body.velocity.x += f.x * lunge;
                c.body.velocity.z += f.y * lunge;
                if (c.move.leaps() > 0.5f) {
                    c.body.velocity.y = 3.0f;
                    c.body.onGround = false;
                }
            }
            return;
        case State::Strike: {
            c.timer -= dt;
            step(c, {}, c.body.facing, dt, world, colliders, tuning(c, def));  // the lunge carries it
            const float progress = 1.0f - c.timer / kStrikeSeconds;
            if (!c.struck && progress >= 0.45f) {
                c.struck = true;
                const Vec2 to = pp - xz(c.body.position);
                const float dist = engine::length(to);
                const float angle = std::fabs(angleDelta(c.body.facing, yawFacing(to)));
                const float dy = player.position.y - c.body.position.y;
                if (dist <= reach + 0.4f && angle < 1.15f && dy > -1.0f && dy < c.height + 0.8f) {
                    CreatureAttack a;
                    a.creature = c.id;
                    a.species = c.species;
                    a.damage = c.stats.damage;
                    a.from = c.body.position;
                    const Vec2 dir = dist > 1e-3f ? to / dist : forwardOf(c.body.facing);
                    a.direction = {dir.x, 0.0f, dir.y};
                    a.knockback = def.attack.knockback;
                    events.attacks.push_back(a);
                }
            }
            if (c.timer <= 0.0f) {
                c.state = State::Recover;
                c.timer = kRecoverSeconds;
                c.cooldown = def.attack.cooldown;
            }
            return;
        }
        case State::Recover:
            c.timer -= dt;
            move(c, me - (d > 1e-3f ? toPlayer / d : Vec2{}) * 2.0f, avoid, false, dt, world, colliders, 0.6f);
            turnToward(c.body.facing, faceYaw, 10.0f * dt);
            if (c.timer <= 0.0f) {
                c.state = State::Chase;
                if (g.attacker == c.id) g.attacker = 0;
            }
            return;
        default: break;
    }

    // Chase, or circle while a pack mate attacks.
    int living = 0;
    for (const Creature* o : g.members) living += o->alive() && o->hostile ? 1 : 0;
    const bool pack = def.group != GroupKind::Alone && living > 1;
    if (!pack || g.attacker == c.id) {
        c.state = State::Chase;
        if (d > reach * 0.9f) {
            move(c, pp, avoid * 0.5f, true, dt, world, colliders);
        } else {
            stand(c, avoid * 0.5f, dt, world, colliders);
            turnToward(c.body.facing, faceYaw, 8.0f * dt);
        }
        if (d <= reach && c.cooldown <= 0.0f && std::fabs(angleDelta(c.body.facing, faceYaw)) < 0.6f) {
            c.state = State::Windup;
            c.timer = def.attack.windup;
        }
        return;
    }
    c.state = State::Circle;
    const float ring = reach + 1.6f + c.radius;
    const Vec2 from = d > 1e-3f ? (me - pp) / d : Vec2{1.0f, 0.0f};
    const Vec2 target = pp + rotate(from, 0.5f * c.circleDir) * ring;
    const float left = move(c, target, avoid, d > ring + 4.0f, dt, world, colliders, 0.85f);
    if (left < 1.0f) turnToward(c.body.facing, faceYaw, 5.0f * dt);
}

// --- combat -------------------------------------------------------------------------------------

void Creatures::provoke(Creature& c, CreatureGroup& g, const CreatureDef& def, Vec3 source) {
    c.notice = 1.0f;
    const bool fights = def.attack.damage > 0.0f && (def.temper == Temper::Neutral || def.temper == Temper::Aggressive);
    if (!fights || (def.temper == Temper::Neutral && c.health < fleeHealth(c))) {
        g.alarm = std::max(g.alarm, 5.0f);
        g.threat = xz(source);
        g.watch = 0.0f;
        c.hostile = false;
        return;
    }
    const float reach = def.temper == Temper::Aggressive ? 1e9f : 20.0f;  // neutral: the mates nearby join in
    for (Creature* o : g.members) {
        if (!o->alive() || engine::length(xz(o->body.position) - xz(c.body.position)) > reach) continue;
        o->hostile = true;
        o->provoked = 0.0f;
        o->calm = 0.0f;
    }
    g.hunting = true;
}

HitResult Creatures::hit(std::uint64_t id, const CreatureHit& h, CreatureEvents* events) {
    Creature* c = find(id);
    if (!c || !c->alive() || !db_) return {};
    CreatureGroup* g = groupOf(*c);
    const CreatureDef& def = db_->species()[static_cast<std::size_t>(c->species)];
    c->health = std::max(0.0f, c->health - std::max(0.0f, h.damage) / c->stats.defense);
    c->flash = 1.0f;
    c->motion.hurt = 1.0f;

    // Knockback: lighter creatures fly farther; it slides with collisions as it lands.
    Vec2 dir = xz(c->body.position) - xz(h.source);
    dir = engine::length(dir) > 1e-3f ? engine::normalize(dir) : -forwardOf(c->body.facing);
    const float mass = std::max(0.5f, std::cbrt(std::max(0.05f, c->height * c->radius * 4.0f)));
    const float impulse = h.knockback / mass;
    c->body.velocity.x = dir.x * impulse;
    c->body.velocity.z = dir.y * impulse;
    c->body.velocity.y = std::max(c->body.velocity.y, std::min(4.0f, 1.5f + 0.25f * impulse) + h.lift / mass);
    c->body.onGround = false;

    if (g && g->attacker == c->id) g->attacker = 0;
    if (c->health <= 0.0f) {
        die(*c, h.source, events);
        // The rest of the group answers as if they'd been hit: they scatter, or turn on the attacker.
        if (g) {
            for (Creature* o : g->members) {
                if (o->alive()) {
                    provoke(*o, *g, def, h.source);
                    break;
                }
            }
        }
        return {true, true, 0.0f};
    }
    c->state = State::Hurt;
    c->timer = kHurtSeconds;
    if (g) provoke(*c, *g, def, h.source);
    return {true, false, c->health};
}

void Creatures::freeze(std::uint64_t id, float seconds) {
    if (Creature* c = find(id)) c->freeze = std::max(c->freeze, seconds);
}

void Creatures::stagger(std::uint64_t id, float seconds, Vec3 source) {
    Creature* c = find(id);
    if (!c || !c->alive()) return;
    if (CreatureGroup* g = groupOf(*c); g && g->attacker == c->id) g->attacker = 0;
    Vec2 dir = xz(c->body.position) - xz(source);
    dir = engine::length(dir) > 1e-3f ? engine::normalize(dir) : -forwardOf(c->body.facing);
    c->body.velocity.x = dir.x * 3.0f;
    c->body.velocity.z = dir.y * 3.0f;
    c->body.velocity.y = std::max(c->body.velocity.y, 1.5f);
    c->body.onGround = false;
    c->state = State::Hurt;
    c->timer = seconds;
    c->motion.hurt = 1.0f;
    c->motion.windup = c->motion.strike = 0.0f;
    c->cooldown = std::max(c->cooldown, seconds + 0.6f);
}

void Creatures::slow(std::uint64_t id, float seconds) {
    if (Creature* c = find(id)) c->slowed = std::max(c->slowed, seconds);
}

void Creatures::die(Creature& c, Vec3 source, CreatureEvents* events) {
    const CreatureDef& def = db_->species()[static_cast<std::size_t>(c.species)];
    c.state = State::Dead;
    c.deadTime = 0.0f;
    c.hostile = false;
    // Falls away from the blow.
    const Vec2 away = xz(c.body.position) - xz(source);
    const Vec2 right{std::cos(c.body.facing), -std::sin(c.body.facing)};
    c.motion.deadSide = engine::dot(away, right) >= 0.0f ? -1.0f : 1.0f;
    respawnAt_[c.id] = tick_ + kRespawnTicks;
    const std::uint32_t kills = ++kills_[c.id];

    if (loot_ && lootSink_ && !def.loot.empty()) {
        if (const LootTable* table = loot_->find(def.loot)) {
            const std::uint32_t seed = engine::hashCombine(engine::hashCombine(seed_, idHash(c.id)), kills);
            const Vec3 at = c.body.position + Vec3{0.0f, 0.5f * c.height, 0.0f};
            std::uint32_t k = 0;
            for (const ItemStack& stack : rollLoot(*table, seed)) {
                const std::uint32_t h = engine::hashCombine(seed, 0x700u + k++);
                const float a = engine::kTwoPi * engine::unitFloat(h);
                const float speed = 1.0f + 1.2f * engine::unitFloat(engine::hash32(h));
                lootSink_(stack.item, stack.count, at, {std::cos(a) * speed, 3.2f, std::sin(a) * speed});
            }
        }
    }
    if (events) events->deaths.push_back({c.id, c.species, c.body.position});
}

// --- queries -------------------------------------------------------------------------------------

void Creatures::near(Vec3 center, float radius, std::vector<CreatureTarget>& out) const {
    const std::size_t first = out.size();
    for (const auto& ptr : creatures_) {
        const Creature& c = *ptr;
        if (!c.alive()) continue;
        const float d = engine::length(xz(c.body.position) - xz(center));
        if (d - c.radius > radius) continue;
        if (center.y < c.body.position.y - radius || center.y > c.body.position.y + c.height + radius) continue;
        out.push_back({c.id, c.species, c.body.position, c.radius, c.height, c.health, c.maxHealth, d});
    }
    std::sort(out.begin() + static_cast<std::ptrdiff_t>(first), out.end(),
              [](const CreatureTarget& a, const CreatureTarget& b) { return a.distance < b.distance; });
}

void Creatures::inArc(Vec3 origin, float yaw, float halfAngle, float reach, std::vector<CreatureTarget>& out) const {
    const std::size_t first = out.size();
    for (const auto& ptr : creatures_) {
        const Creature& c = *ptr;
        if (!c.alive()) continue;
        const Vec2 v = xz(c.body.position) - xz(origin);
        const float d = engine::length(v);
        if (d - c.radius > reach) continue;
        if (origin.y < c.body.position.y - 1.0f || origin.y > c.body.position.y + c.height + 1.0f) continue;
        if (d > c.radius) {  // inside it: always a hit
            const float widen = std::asin(std::min(1.0f, c.radius / d));
            if (std::fabs(angleDelta(yaw, yawFacing(v))) > halfAngle + widen) continue;
        }
        out.push_back({c.id, c.species, c.body.position, c.radius, c.height, c.health, c.maxHealth, d});
    }
    std::sort(out.begin() + static_cast<std::ptrdiff_t>(first), out.end(),
              [](const CreatureTarget& a, const CreatureTarget& b) { return a.distance < b.distance; });
}

void Creatures::alongSegment(Vec3 a, Vec3 b, float thickness, std::vector<CreatureTarget>& out) const {
    const std::size_t first = out.size();
    const Vec2 a2 = xz(a), ab = xz(b) - a2;
    const float len2 = engine::dot(ab, ab);
    const float length = std::sqrt(len2);
    for (const auto& ptr : creatures_) {
        const Creature& c = *ptr;
        if (!c.alive()) continue;
        const Vec2 p = xz(c.body.position);
        const float t = len2 > 1e-8f ? engine::clamp(engine::dot(p - a2, ab) / len2, 0.0f, 1.0f) : 0.0f;
        if (engine::length(p - (a2 + ab * t)) > c.radius + thickness) continue;
        const float y = engine::lerp(a.y, b.y, t);
        if (y < c.body.position.y - thickness || y > c.body.position.y + c.height + thickness) continue;
        out.push_back({c.id, c.species, c.body.position, c.radius, c.height, c.health, c.maxHealth, t * length});
    }
    std::sort(out.begin() + static_cast<std::ptrdiff_t>(first), out.end(),
              [](const CreatureTarget& x, const CreatureTarget& y) { return x.distance < y.distance; });
}

void Creatures::collidersNear(float x, float z, float radius, std::vector<Collider>& out, std::uint64_t except) const {
    for (const auto& ptr : creatures_) {
        const Creature& c = *ptr;
        if (!c.solid || !c.alive() || c.id == except) continue;
        const Vec2 p = xz(c.body.position);
        if (engine::length(p - Vec2{x, z}) > radius + c.radius) continue;
        Collider col = Collider::circle(p, c.radius);
        col.bottom = c.body.position.y;
        col.top = c.body.position.y + c.height;
        out.push_back(col);
    }
}

}  // namespace rpg
