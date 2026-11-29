#include "game/combat/combat.h"

#include <algorithm>
#include <cmath>

#include "engine/gfx/particles.h"
#include "engine/math/hash.h"
#include "engine/math/scalar.h"
#include "game/palette.h"

namespace rpg {
namespace {

using engine::Vec2;
using engine::Vec3;

constexpr float kChest = 0.58f;  // attacks start from this share of the player's height

Vec3 forwardOf(float yaw) {
    return {-std::sin(yaw), 0.0f, -std::cos(yaw)};
}

float yawOf(Vec2 dir) {
    return std::atan2(-dir.x, -dir.y);
}

engine::Rgba8 paint(Pal p, float alpha = 1.0f) {
    engine::Rgba8 c = engine::toRgba8(color(p));
    c.a = static_cast<std::uint8_t>(engine::clamp(alpha, 0.0f, 1.0f) * 255.0f + 0.5f);
    return c;
}

engine::Particle spark(Vec3 at, Pal c, float size, float life) {
    engine::Particle p;
    p.position = at;
    p.color = paint(c);
    p.size = size;
    p.endSize = 0.0f;
    p.life = life;
    p.gravity = 9.0f;
    p.drag = 3.0f;
    p.fadeOut = 0.2f;
    return p;
}

}  // namespace

// --- queries -------------------------------------------------------------------------------------

std::optional<CreatureTarget> softTarget(const Creatures& creatures, Vec3 from, float yaw, float range, float halfAngle) {
    std::vector<CreatureTarget> found;
    creatures.inArc(from + Vec3{0.0f, 0.6f, 0.0f}, yaw, halfAngle, range, found);
    std::optional<CreatureTarget> best;
    float bestScore = 1e9f;
    for (const CreatureTarget& t : found) {
        const Vec2 v{t.position.x - from.x, t.position.z - from.z};
        const float off = std::fabs(angleDelta(yaw, yawOf(v)));
        float score = std::max(0.0f, t.distance - t.radius) * (1.0f + 1.5f * off);
        const Creature* c = creatures.find(t.id);
        if (c && c->hostile) score *= 0.6f;
        if (score < bestScore) {
            bestScore = score;
            best = t;
        }
    }
    return best;
}

void attackTargets(const Creatures& creatures, const HitShape& shape, float reachScale, Vec3 feet, float chestHeight,
                   float yaw, std::vector<CreatureTarget>& out) {
    const Vec3 chest = feet + Vec3{0.0f, chestHeight, 0.0f};
    const Vec3 forward = forwardOf(yaw);
    switch (shape.kind) {
        case HitShape::Kind::None: break;
        case HitShape::Kind::Arc: creatures.inArc(chest, yaw, shape.angle, shape.reach * reachScale, out); break;
        case HitShape::Kind::Thrust:
            creatures.alongSegment(chest - forward * 0.2f, chest + forward * (shape.reach * reachScale), shape.width, out);
            break;
        case HitShape::Kind::Slam: {
            const Vec3 center = feet + forward * (shape.width * reachScale) + Vec3{0.0f, 0.3f, 0.0f};
            creatures.near(center, shape.reach * reachScale, out);
            break;
        }
    }
}

// --- setup ---------------------------------------------------------------------------------------

void PlayerCombat::setWeapons(const WeaponDb* db) {
    db_ = db;
    runner_.cancel();
    projectiles_.clear();
    fadeFrom_ = lastLayer_ = {};
    fade_ = 0.0f;
    set_ = db_ ? db_->forWeapon(stats_.weapon) : nullptr;
}

void PlayerCombat::equip(const ItemDef* item) {
    const WeaponStats stats = weaponStats(item);
    const Moveset* set = db_ ? db_->forWeapon(stats.weapon) : nullptr;
    if (set != set_) {
        runner_.cancel();
        loopAttack_ = -1;
        loopChain_.clear();
        fadeFrom_ = {};
        fade_ = 0.0f;
    }
    set_ = set;
    stats_ = stats;
}

void PlayerCombat::reset() {
    runner_.cancel();
    loopAttack_ = -1;
    loopChain_.clear();
    hitStop_ = 0.0f;
    aim_ = prevAim_ = 0.0f;
    target_ = 0;
    fadeFrom_ = lastLayer_ = {};
    fade_ = 0.0f;
}

void PlayerCombat::showAttack(int attack, bool dodge, float t) {
    if (!set_ || !db_) return;
    loopChain_.clear();
    if (t < 0.0f) {  // replayed: the next tick starts it like any attack (facing, aim assist)
        runner_.cancel();
        loopAttack_ = attack;
        loopDodge_ = dodge;
        return;
    }
    runner_.start(attack, dodge, stats_.speed, *set_, db_->dodge());
    runner_.freezeAt(t);
    poseT_ = prevPoseT_ = runner_.normalized();
    poseSwing_ = prevPoseSwing_ = runner_.swing();
    fade_ = 0.0f;
    fadeFrom_ = {};
}

void PlayerCombat::showChain(std::string chain) {
    runner_.cancel();
    loopAttack_ = -1;
    loopChain_ = std::move(chain);
    loopPause_ = 0.0f;
    loopNext_ = 0;
}

ActionButtons PlayerCombat::replayButtons(float dt) {
    ActionButtons b;
    if (loopChain_.empty()) return b;
    if (runner_.busy()) {
        // In a step: give the next input once the strike is under way (it's buffered).
        const ActionPhase p = runner_.phase();
        if (runner_.dodging() || runner_.queued() >= 0 || loopNext_ == 0 || loopNext_ >= loopChain_.size() ||
            (p != ActionPhase::Active && p != ActionPhase::Recovery)) {
            return b;
        }
    } else {
        // Over (or cut short): wait for the combo window to close, a moment more, then again.
        if (!runner_.chain().empty() || loopNext_ > 0) {
            loopNext_ = 0;
            loopPause_ = 0.35f;
            if (!runner_.chain().empty()) return b;
        }
        loopPause_ -= dt;
        if (loopPause_ > 0.0f) return b;
    }
    if (loopChain_[loopNext_++] == kHeavy) {
        b.secondaryPressed = b.secondaryDown = true;
    } else {
        b.primaryPressed = b.primaryDown = true;
    }
    return b;
}

ComboView PlayerCombat::combo() const {
    ComboView v;
    v.finisher = finisher_;
    v.finisherAge = finisherAge_;
    if (!set_ || !set_->hasChains()) return v;
    v.chain = runner_.chain();
    v.open = runner_.comboLeft();
    return v;
}

const AttackDef* PlayerCombat::attack() const {
    return set_ && db_ ? runner_.current(*set_, db_->dodge()) : nullptr;
}

bool PlayerCombat::guarding() const {
    const AttackDef* a = attack();
    return a && a->guard > 0.0f && runner_.holding();
}

void PlayerCombat::impact(float hitstop, float shake) {
    hitStop_ = std::max(hitStop_, hitstop);
    shake_ = std::min(1.0f, shake_ + shake);
}

void PlayerCombat::toast(CombatEvents& out, std::string text) {
    if (toastWait_ > 0.0f) return;
    out.toasts.push_back(std::move(text));
    toastWait_ = 1.5f;
}

// --- the tick ------------------------------------------------------------------------------------

bool PlayerCombat::gate(const AttackDef& a, bool dodge, PlayerController& player, const CombatWorld& world,
                        CombatEvents& out) {
    PlayerVitals& v = player.vitals();
    if (a.stamina > 0.0f && v.exhausted) return false;
    if (a.mana > 0.0f && v.mana < a.mana) {
        toast(out, "Not enough mana");
        return false;
    }
    if (const ProjectileDef* p = db_->projectile(a.projectile); p && !p->ammo.empty() && world.countItem &&
                                                                world.countItem(p->ammo) <= 0) {
        toast(out, "No arrows");
        return false;
    }
    (void)dodge;
    v.spendStamina(a.stamina);
    v.spendMana(a.mana);
    return true;
}

void PlayerCombat::tick(float dt, const CombatInput& in, PlayerController& player, const CombatWorld& world,
                        CombatEvents& out) {
    dealt_.clear();
    toastWait_ = std::max(0.0f, toastWait_ - dt);
    prevPoseT_ = poseT_;
    prevPoseSwing_ = poseSwing_;
    prevAim_ = aim_;
    prevReady_ = ready_;
    tickFeedback(dt, player, world);
    if (!db_ || !set_) {
        player.setDrive({});
        tickProjectiles(dt, world);
        return;
    }
    const Moveset& set = *set_;
    const Moveset* dodge = db_->dodge();

    ActionButtons buttons = in.buttons;
    if (!loopChain_.empty()) buttons = replayButtons(dt);
    if (!player.controllable()) buttons = {};
    if (!player.alive() && runner_.busy()) {
        runner_.cancel();
        loopAttack_ = -1;
        loopChain_.clear();
    }
    const bool aiming = set.aim && (in.aim || forceAim_) && player.controllable();
    aim_ += ((aiming ? 1.0f : 0.0f) - aim_) * std::min(1.0f, 12.0f * dt);

    const ActionGate gateFn = [&](const AttackDef& a, bool isDodge) { return gate(a, isDodge, player, world, out); };
    events_.clear();
    const bool frozen = hitStop_ > 0.0f;
    if (frozen) {
        hitStop_ = std::max(0.0f, hitStop_ - dt);
        runner_.tick(0.0f, buttons, set, dodge, stats_.speed, gateFn, events_);  // clicks still buffer
    } else {
        runner_.tick(dt, buttons, set, dodge, stats_.speed, gateFn, events_);
    }
    if (loopAttack_ >= 0 && !runner_.busy()) {  // showAttack's replay
        runner_.start(loopAttack_, loopDodge_, stats_.speed, set, dodge);
        if (const AttackDef* a = attack()) started(*a, loopDodge_, in, player, world, out);
    }

    for (const ActionEvent& e : events_) {
        if (e.kind == ActionEvent::Kind::End || e.kind == ActionEvent::Kind::Cancel) {
            fadeFrom_ = lastLayer_;  // into the next pose (or the aim, or the walk) smoothly
            fade_ = kCrossFade;
        }
        const Moveset* from = e.dodge ? dodge : &set;
        if (!from || e.attack < 0 || e.attack >= static_cast<int>(from->attacks.size())) continue;
        const AttackDef& a = from->attacks[static_cast<std::size_t>(e.attack)];
        if (e.kind == ActionEvent::Kind::Start) started(a, e.dodge, in, player, world, out);
        if (e.kind == ActionEvent::Kind::Release) released(a, e.charge, in, player, world, out);
    }
    if (const AttackDef* a = attack(); a && !runner_.dodging() && runner_.phase() == ActionPhase::Active && !frozen) {
        strikeActive(*a, player, world);
    }

    PlayerDrive d = drive(in, player, aiming);
    d.frozen = frozen;
    player.setDrive(d);

    // The pose: normalized time of the current swing, and the cross-fade into it.
    poseT_ = runner_.normalized();
    poseSwing_ = runner_.busy() ? runner_.swing() : 0;
    fade_ = std::max(0.0f, fade_ - (frozen ? 0.0f : dt));
    lastLayer_ = currentLayer(poseT_);

    // The combat stance: while fighting, a while after, and while something hunts the player.
    sinceAttack_ = runner_.busy() && !runner_.dodging() ? 0.0f : std::min(sinceAttack_ + dt, 1e9f);
    const bool hunted = std::any_of(bars_.begin(), bars_.end(), [](const HealthBar& b) { return b.hunting; });
    const bool fighting = player.alive() && !aiming && (sinceAttack_ < kReadySeconds || hunted);
    ready_ += ((fighting ? 1.0f : 0.0f) - ready_) * std::min(1.0f, (fighting ? 5.0f : 1.5f) * dt);

    tickProjectiles(dt, world);
}

void PlayerCombat::started(const AttackDef& a, bool dodge, const CombatInput& in, PlayerController& player,
                           const CombatWorld& world, CombatEvents& out) {
    hitIds_.clear();
    fadeFrom_ = lastLayer_;
    fade_ = kCrossFade;
    const PlayerState& body = player.body();
    const bool moving = engine::length(in.move) > 0.1f;
    if (dodge) {
        // Rolls go where the player is steering (or straight ahead).
        dashDir_ = moving ? engine::normalize(in.move) : Vec2{forwardOf(body.facing).x, forwardOf(body.facing).z};
        faceYaw_ = yawOf(dashDir_);
        target_ = 0;
        if (world.particles) {  // a puff of dust from the feet
            engine::Particle dust;
            dust.position = body.position + Vec3{0.0f, 0.1f, 0.0f};
            dust.color = paint(Pal::Sand, 0.9f);
            dust.size = 0.12f;
            dust.endSize = 0.22f;
            dust.life = 0.5f;
            dust.gravity = -0.4f;
            dust.drag = 4.0f;
            dust.fadeOut = 0.6f;
            world.particles->burst(dust, 8, {-dashDir_.x, 0.25f, -dashDir_.y}, 1.0f, 0.6f, 2.2f, ++effects_);
        }
        return;
    }
    // Aim assist: turn toward the best creature near where the player means to strike.
    const bool aimed = set_ && set_->aim && aim_ > 0.5f;
    // (showAttack's replays keep the player's facing, so screenshots can look from the side.)
    const float wanted = aimed ? in.cameraYaw : (moving ? yawOf(in.move) : (replaying() ? body.facing : in.cameraYaw));
    const bool ranged = a.projectile >= 0;
    const float range = ranged ? kShotAssistRange : a.shape.reach * stats_.reach + kAssistMargin;
    const float angle = ranged ? kShotAssistAngle : kAssistAngle;
    target_ = 0;
    faceYaw_ = wanted;
    if (world.creatures && (a.dealsDamage() || a.guard > 0.0f) && !aimed) {
        if (const std::optional<CreatureTarget> t = softTarget(*world.creatures, body.position, wanted, range, angle)) {
            target_ = t->id;
            faceYaw_ = yawOf({t->position.x - body.position.x, t->position.z - body.position.z});
        }
    }
    if (!target_ && world.fallbackTarget && a.dealsDamage() && !ranged && !aimed) {
        if (const std::optional<Vec3> p = world.fallbackTarget(body.position, wanted, range, angle)) {
            const Vec2 to{p->x - body.position.x, p->z - body.position.z};
            if (engine::length(to) > 1e-3f) faceYaw_ = yawOf(to);
        }
    }
    if (a.dealsDamage()) out.alarms.push_back(body.position);
}

void PlayerCombat::released(const AttackDef& a, float charge, const CombatInput& in, PlayerController& player,
                            const CombatWorld& world, CombatEvents& out) {
    if (a.projectile >= 0) shoot(a, charge, in, player, world, out);
    if (a.shake > 0.0f) shake_ = std::max(shake_, a.shake);
    if (a.isFinisher()) {
        finisher_ = a.finisher;
        finisherAge_ = 0.0f;
    }
    if (!world.particles) return;
    const PlayerState& body = player.body();
    const Vec3 forward = forwardOf(body.facing);
    if (a.isFinisher()) {  // a flourish: a ring of sparkles around the chest, thrown forward
        const Vec3 chest = body.position + Vec3{0.0f, player.height() * 0.5f, 0.0f};
        engine::Particle p = spark(chest, Pal::Butter, 0.07f, 0.42f);
        p.gravity = -0.5f;
        p.drag = 4.0f;
        world.particles->ring(p, 18, 0.25f, 4.5f, ++effects_);
        p.color = paint(Pal::Yellow);
        p.size = 0.05f;
        world.particles->burst(p, 12, forward + Vec3{0.0f, 0.3f, 0.0f}, 0.8f, 2.0f, 6.0f, ++effects_);
    }
    if (a.shape.kind == HitShape::Kind::Slam) {
        const float radius = a.shape.reach * stats_.reach;
        const Vec3 center = body.position + forward * (a.shape.width * stats_.reach) + Vec3{0.0f, 0.08f, 0.0f};
        const bool frost = a.slow > 0.0f;
        shockwaves_.push_back({center, radius * 1.15f, 0.0f, frost ? 0.5f : 0.38f, frost});
        engine::Particle p;
        p.position = center;
        p.size = frost ? 0.12f : 0.16f;
        p.endSize = frost ? 0.04f : 0.3f;
        p.life = frost ? 0.55f : 0.5f;
        p.drag = 3.5f;
        p.gravity = frost ? -0.6f : -0.3f;
        p.fadeOut = 0.5f;
        p.floor = body.position.y - 1.0f;
        // A ring rushing outward, and a second, slower one.
        p.color = paint(frost ? Pal::SkyLight : Pal::Sand, 0.95f);
        world.particles->ring(p, frost ? 56 : 40, radius * 0.25f, radius * 3.2f, ++effects_);
        p.color = paint(frost ? Pal::Cream : Pal::Dirt, 0.9f);
        p.velocity = {0.0f, 0.6f, 0.0f};
        world.particles->ring(p, frost ? 24 : 18, radius * 0.15f, radius * 1.8f, ++effects_);
        if (frost) {  // glittering shards thrown up
            engine::Particle shard = spark(center + Vec3{0.0f, 0.4f, 0.0f}, Pal::Sky, 0.07f, 0.7f);
            shard.gravity = 6.0f;
            world.particles->burst(shard, 22, {0.0f, 1.0f, 0.0f}, 1.2f, 2.5f, 6.0f, ++effects_);
        } else {  // pebbles
            engine::Particle pebble = spark(center + Vec3{0.0f, 0.15f, 0.0f}, Pal::Umber, 0.07f, 0.6f);
            pebble.gravity = 14.0f;
            pebble.drag = 1.0f;
            world.particles->burst(pebble, 14, {0.0f, 1.0f, 0.0f}, 0.9f, 3.0f, 6.5f, ++effects_);
        }
    }
}

void PlayerCombat::shoot(const AttackDef& a, float charge, const CombatInput& in, PlayerController& player,
                         const CombatWorld& world, CombatEvents& out) {
    const ProjectileDef* p = db_->projectile(a.projectile);
    if (!p) return;
    if (!p->ammo.empty() && world.takeItem && !world.takeItem(p->ammo)) {
        toast(out, "No arrows");
        return;
    }
    const PlayerState& body = player.body();
    const Vec3 forward = forwardOf(body.facing);
    const Vec3 right{std::cos(body.facing), 0.0f, -std::sin(body.facing)};
    const Vec3 from = body.position + Vec3{0.0f, player.height() * 0.62f, 0.0f} + forward * 0.45f +
                      right * (p->look == ProjectileDef::Look::Arrow ? -0.05f : 0.12f);
    const float speed = engine::lerp(p->speedMin, p->speedMax, charge);

    // Where it should go: the crosshair while aiming, the soft target, or straight ahead.
    Vec3 aimPoint = from + forward * 25.0f;
    const Creature* target = world.creatures && target_ ? world.creatures->find(target_) : nullptr;
    if (set_ && set_->aim && aim_ > 0.5f) {
        const float maxDistance = 70.0f;
        aimPoint = in.eye + in.look * maxDistance;
        float hitAt = maxDistance;
        if (world.creatures) {
            std::vector<CreatureTarget> along;
            world.creatures->alongSegment(in.eye, aimPoint, 0.25f, along);
            const float flat = std::hypot(in.look.x, in.look.z) * maxDistance;
            if (!along.empty() && flat > 1e-3f) hitAt = std::min(hitAt, along.front().distance / flat * maxDistance);
        }
        // The ground or something solid (trunks, rocks, walls, chests) in the way.
        std::vector<Collider> solid;
        for (float s = 1.5f; s < hitAt; s += 0.5f) {
            const Vec3 q = in.eye + in.look * s;
            bool blocked = world.ground && q.y <= world.ground(q.x, q.z);
            if (!blocked && world.colliders) {
                solid.clear();
                world.colliders(q.x, q.z, 0.3f, solid);
                for (const Collider& c : solid) blocked = blocked || insideCollider(q, c);
            }
            if (blocked) {
                hitAt = s;
                break;
            }
        }
        aimPoint = in.eye + in.look * std::max(hitAt, 3.0f);
    } else if (target && target->alive()) {
        aimPoint = target->body.position + Vec3{0.0f, 0.5f * target->height, 0.0f};
    }
    // Aim above the point by the drop over the flight (up to 30 m; farther shots drop).
    const float flight = std::min(engine::length(aimPoint - from), 30.0f) / speed;
    aimPoint.y += 0.5f * p->gravity * flight * flight;
    Vec3 dir = aimPoint - from;
    dir = engine::length(dir) > 1e-4f ? engine::normalize(dir) : forward;

    const float damage = stats_.damage * a.damage * engine::lerp(1.0f, a.chargeDamage, charge) * world.damageScale;
    const float knockback = a.knockback * engine::lerp(1.0f, a.chargeKnockback, charge);
    // Volleys fan out around the aim (homing bolts curve back in on the target).
    const int shots = std::max(1, a.shots);
    for (int i = 0; i < shots; ++i) {
        const float turn = shots > 1 ? a.spread * (static_cast<float>(i) / static_cast<float>(shots - 1) - 0.5f) : 0.0f;
        const float c = std::cos(turn), s = std::sin(turn);
        const Vec3 d{dir.x * c + dir.z * s, dir.y, -dir.x * s + dir.z * c};
        projectiles_.spawn(*p, a.projectile, from, d * speed, damage, knockback,
                           runner_.swing() + static_cast<std::uint32_t>(i) * 7919u, target_, a.slow, stats_.weapon);
    }
    if (world.particles) {
        const bool bolt = p->look == ProjectileDef::Look::Bolt;
        engine::Particle puff = spark(from, bolt ? Pal::LavenderLight : Pal::Cream, bolt ? 0.08f : 0.05f, 0.3f);
        puff.gravity = 0.0f;
        world.particles->burst(puff, bolt ? 10 : 4, dir, 0.7f, 0.5f, 2.5f, ++effects_);
    }
}

void PlayerCombat::strikeActive(const AttackDef& a, PlayerController& player, const CombatWorld& world) {
    if (!world.creatures || a.shape.kind == HitShape::Kind::None) return;
    const PlayerState& body = player.body();
    scratch_.clear();
    attackTargets(*world.creatures, a.shape, stats_.reach, body.position, player.height() * kChest, body.facing, scratch_);
    Blow blow;
    blow.damage = stats_.damage * a.damage * engine::lerp(1.0f, a.chargeDamage, runner_.charge()) * world.damageScale;
    blow.knockback = a.knockback * engine::lerp(1.0f, a.chargeKnockback, runner_.charge());
    blow.slow = a.slow;
    blow.launch = a.launch;
    blow.stagger = a.stagger;
    blow.hitstop = a.hitstop;
    blow.finisher = a.isFinisher();
    blow.weapon = stats_.weapon;
    for (const CreatureTarget& t : scratch_) {
        if (a.shape.pierce > 0 && static_cast<int>(hitIds_.size()) >= a.shape.pierce) break;
        if (std::find(hitIds_.begin(), hitIds_.end(), t.id) != hitIds_.end()) continue;
        hitIds_.push_back(t.id);
        Vec3 dir{t.position.x - body.position.x, 0.0f, t.position.z - body.position.z};
        dir = engine::length(dir) > 1e-3f ? engine::normalize(dir) : forwardOf(body.facing);
        strike(t, blow, body.position, dir, runner_.swing(), world);
    }
}

void PlayerCombat::strike(const CreatureTarget& t, const Blow& blow, Vec3 from, Vec3 dir, std::uint32_t swing,
                          const CombatWorld& world) {
    const bool melee = blow.melee;
    const DamageRoll roll = rollDamage(blow.damage, swing, t.id);
    CreatureHit hit;
    hit.damage = roll.amount;
    hit.knockback = blow.knockback * (roll.crit ? 1.25f : 1.0f);
    hit.source = from;
    hit.lift = blow.launch;
    const HitResult r = world.creatures->hit(t.id, hit);
    if (!r.hit) return;
    dealt_.push_back({blow.weapon, std::min(roll.amount, std::max(0.0f, t.health))});
    float stop = blow.hitstop >= 0.0f ? blow.hitstop : hitstopFor(roll.amount);
    if (roll.crit) stop *= 1.35f;
    if (melee) hitStop_ = std::max(hitStop_, stop);
    world.creatures->freeze(t.id, melee ? stop : 0.05f);
    if (blow.slow > 0.0f) world.creatures->slow(t.id, blow.slow);
    if (blow.stagger > 0.0f && !r.killed) world.creatures->stagger(t.id, blow.stagger, from);
    shake_ = std::min(1.0f, shake_ + (melee ? 0.14f : 0.06f) + 0.01f * roll.amount + (roll.crit ? 0.15f : 0.0f) +
                                (blow.finisher ? 0.12f : 0.0f));

    DamageNumber n;
    n.position = t.position + Vec3{0.0f, t.height + 0.15f, 0.0f};
    n.amount = roll.amount;
    n.kind = roll.crit ? DamageNumber::Kind::Crit : DamageNumber::Kind::Hit;
    n.drift = 2.0f * engine::unitFloat(engine::hashCombine(swing, static_cast<std::uint32_t>(t.id))) - 1.0f;
    numbers_.push_back(n);
    touchBar(t.id, t.maxHealth > 0.0f ? r.health / t.maxHealth : 0.0f);

    if (!world.particles) return;
    const Vec3 at = t.position + Vec3{0.0f, 0.55f * t.height, 0.0f} - dir * (0.8f * t.radius);
    world.particles->burst(spark(at, Pal::Cream, 0.07f, 0.32f), roll.crit ? 12 : 8, -dir + Vec3{0.0f, 0.4f, 0.0f}, 1.1f,
                           2.5f, 6.0f, ++effects_);
    world.particles->burst(spark(at, roll.crit ? Pal::Yellow : Pal::Butter, 0.05f, 0.28f), roll.crit ? 10 : 5,
                           Vec3{0.0f, 1.0f, 0.0f}, 1.4f, 1.5f, 4.0f, ++effects_);
    if (blow.finisher) {  // a finisher's hit bursts brighter
        world.particles->burst(spark(at, Pal::Yellow, 0.08f, 0.4f), 10, -dir + Vec3{0.0f, 0.6f, 0.0f}, 1.6f, 3.0f, 7.5f,
                               ++effects_);
    }
    if (r.killed) {  // a soft puff where it fell
        engine::Particle puff;
        puff.position = t.position + Vec3{0.0f, 0.3f * t.height, 0.0f};
        puff.color = paint(Pal::StoneLight, 0.9f);
        puff.size = 0.14f;
        puff.endSize = 0.3f;
        puff.life = 0.7f;
        puff.gravity = -0.8f;
        puff.drag = 3.0f;
        puff.fadeOut = 0.6f;
        world.particles->burst(puff, 12, {0.0f, 1.0f, 0.0f}, 1.5f, 0.8f, 2.4f, ++effects_);
    }
}

void PlayerCombat::tickProjectiles(float dt, const CombatWorld& world) {
    if (!db_) return;
    ProjectileWorld pw;
    pw.ground = world.ground;
    pw.colliders = world.colliders;
    pw.creatures = world.creatures;
    projectileEvents_.clear();
    projectiles_.tick(dt, *db_, pw, projectileEvents_);
    for (const ProjectileHit& h : projectileEvents_.hits) {
        if (!world.creatures) break;
        const Creature* c = world.creatures->find(h.creature);
        if (!c) continue;
        const CreatureTarget t{c->id, c->species, c->body.position, c->radius, c->height, c->health, c->maxHealth, 0.0f};
        Blow blow;
        blow.damage = h.damage;
        blow.knockback = h.knockback;
        blow.slow = h.slow;
        blow.melee = false;
        blow.weapon = h.weapon;
        strike(t, blow, h.position - h.direction * 2.0f, h.direction, h.swing, world);
        const ProjectileDef* def = db_->projectile(h.def);
        if (def && def->burst > 0.0f) {  // the blast hurts the others close by, less
            scratch_.clear();
            world.creatures->near(h.position, def->burst, scratch_);
            for (const CreatureTarget& o : scratch_) {
                if (o.id == h.creature) continue;
                Blow splash = blow;
                splash.damage *= 0.5f;
                splash.knockback *= 0.6f;
                strike(o, splash, h.position, h.direction, h.swing + 7919u, world);
            }
        }
        if (world.particles && def && def->look == ProjectileDef::Look::Bolt) {
            engine::Particle p = spark(h.position, Pal::Lavender, 0.09f, 0.45f);
            p.gravity = 0.0f;
            world.particles->burst(p, 16, {0.0f, 1.0f, 0.0f}, engine::kPi, 1.5f, 4.5f, ++effects_);
            p.color = paint(Pal::LavenderLight);
            world.particles->burst(p, 10, {0.0f, 1.0f, 0.0f}, engine::kPi, 0.5f, 2.0f, ++effects_);
        }
    }
    if (!world.particles) return;
    for (const Vec3& at : projectileEvents_.stuck) {  // a little dirt kicked up
        engine::Particle p = spark(at, Pal::Dirt, 0.05f, 0.35f);
        world.particles->burst(p, 5, {0.0f, 1.0f, 0.0f}, 0.8f, 1.0f, 2.5f, ++effects_);
    }
    for (const Vec3& at : projectileEvents_.fizzled) {
        engine::Particle p = spark(at + Vec3{0.0f, 0.1f, 0.0f}, Pal::LavenderLight, 0.07f, 0.4f);
        p.gravity = -1.0f;
        world.particles->burst(p, 10, {0.0f, 1.0f, 0.0f}, 1.2f, 0.8f, 2.5f, ++effects_);
    }
    // Bolts shed sparkles as they fly.
    for (const Projectile& p : projectiles_.all()) {
        if (p.look != ProjectileDef::Look::Bolt || !p.flying()) continue;
        engine::Particle s;
        s.position = p.position;
        s.size = 0.09f;
        s.endSize = 0.0f;
        s.life = 0.4f;
        s.drag = 2.0f;
        s.fadeOut = 0.4f;
        const std::uint32_t h = engine::hashCombine(p.id, static_cast<std::uint32_t>(p.age * 60.0f));
        s.color = paint(engine::unitFloat(h) < 0.5f ? Pal::Lavender : Pal::LavenderLight);
        world.particles->burst(s, 2, {0.0f, 1.0f, 0.0f}, engine::kPi, 0.1f, 0.6f, h);
    }
}

// --- feedback ------------------------------------------------------------------------------------

void PlayerCombat::touchBar(std::uint64_t id, float health) {
    for (HealthBar& b : bars_) {
        if (b.id != id) continue;
        if (health < b.health) {
            b.trail = std::max(b.trail, b.health);
            b.trailHold = 0.4f;
        }
        b.health = health;
        b.sinceHit = 0.0f;
        return;
    }
    HealthBar b;
    b.id = id;
    b.health = health;
    b.trail = 1.0f;
    b.trailHold = 0.4f;
    b.sinceHit = 0.0f;
    bars_.push_back(b);
}

void PlayerCombat::tickFeedback(float dt, const PlayerController& player, const CombatWorld& world) {
    shake_ = std::max(0.0f, shake_ - 2.2f * dt);
    finisherAge_ = std::min(finisherAge_ + dt, 1e9f);
    for (Shockwave& w : shockwaves_) w.age += dt;
    std::erase_if(shockwaves_, [](const Shockwave& w) { return w.age >= w.life; });
    for (DamageNumber& n : numbers_) n.age += dt;
    std::erase_if(numbers_, [](const DamageNumber& n) { return n.age >= DamageNumber::kLife; });

    if (!world.creatures) return;
    // Creatures hunting the player nearby show their bars too.
    const Vec3 me = player.body().position;
    for (const auto& ptr : world.creatures->all()) {
        const Creature& c = *ptr;
        if (!c.alive() || !c.hostile || !player.alive()) continue;
        if (engine::length(c.body.position - me) > kBarRange) continue;
        if (std::none_of(bars_.begin(), bars_.end(), [&](const HealthBar& b) { return b.id == c.id; })) {
            HealthBar b;
            b.id = c.id;
            b.health = b.trail = c.maxHealth > 0.0f ? c.health / c.maxHealth : 0.0f;
            bars_.push_back(b);
        }
    }
    for (HealthBar& b : bars_) {
        b.sinceHit += dt;
        const Creature* c = world.creatures->find(b.id);
        const bool alive = c && c->alive();
        b.hunting = alive && c->hostile && player.alive() && engine::length(c->body.position - me) <= kBarRange;
        if (c) b.health = c->maxHealth > 0.0f ? std::max(0.0f, c->health / c->maxHealth) : 0.0f;
        if (b.trailHold > 0.0f) {
            b.trailHold -= dt;
        } else {
            b.trail = std::max(b.health, b.trail - 0.8f * dt);
        }
        const bool show = c && (b.hunting || (alive ? b.sinceHit < kBarSeconds : b.sinceHit < 0.8f));
        b.visible = engine::clamp(b.visible + (show ? 6.0f : -3.0f) * dt, 0.0f, 1.0f);
    }
    std::erase_if(bars_, [&](const HealthBar& b) { return b.visible <= 0.0f && b.sinceHit > 0.1f && !b.hunting; });
}

void PlayerCombat::defend(const CreatureAttack& a, PlayerController& player, const CombatWorld& world) {
    if (!player.vulnerable()) return;  // rolling through it, or just hit
    const AttackDef* def = attack();
    const GuardResult g = resolveGuard(guarding(), runner_.holdTime(), def ? def->parry : 0.0f, player.body().facing,
                                       a.direction);
    const Vec3 me = player.body().position;
    const Vec3 forward = forwardOf(player.body().facing);
    const Vec3 guardPoint = me + Vec3{0.0f, player.height() * 0.55f, 0.0f} + forward * 0.45f;
    DamageNumber n;
    n.position = me + Vec3{0.0f, player.height() + 0.2f, 0.0f};
    n.drift = 0.0f;
    if (g == GuardResult::Parry) {
        if (world.creatures) {
            world.creatures->stagger(a.creature, 1.6f, me);
            world.creatures->freeze(a.creature, 0.14f);
        }
        hitStop_ = std::max(hitStop_, 0.14f);
        shake_ = std::min(1.0f, shake_ + 0.35f);
        n.kind = DamageNumber::Kind::Parry;
        numbers_.push_back(n);
        if (world.particles) {
            world.particles->burst(spark(guardPoint, Pal::Butter, 0.08f, 0.4f), 18, forward, 1.3f, 3.0f, 7.0f, ++effects_);
            world.particles->burst(spark(guardPoint, Pal::Cream, 0.06f, 0.3f), 10, forward, 1.6f, 2.0f, 5.0f, ++effects_);
        }
        return;
    }
    if (g == GuardResult::Block && def) {
        PlayerVitals& v = player.vitals();
        const float blocked = a.damage * def->guard;
        if (v.spendStamina(blocked * 1.5f + 6.0f) && !v.exhausted) {
            player.hurt(a.damage - blocked, a.direction, a.knockback * 0.6f, false);
            n.kind = DamageNumber::Kind::Block;
            numbers_.push_back(n);
            shake_ = std::min(1.0f, shake_ + 0.15f);
            if (world.particles) {
                world.particles->burst(spark(guardPoint, Pal::StoneLight, 0.06f, 0.3f), 9, forward, 1.2f, 2.0f, 4.5f,
                                       ++effects_);
            }
            return;
        }
        // Out of stamina: the guard breaks and the blow lands in full.
        n.kind = DamageNumber::Kind::Broken;
        numbers_.push_back(n);
        runner_.cancel();
        fadeFrom_ = lastLayer_;
        fade_ = kCrossFade;
    }
    const bool armored = def && def->armored && runner_.busy();
    const float taken = player.hurt(a.damage, a.direction, a.knockback, !armored);
    if (taken <= 0.0f) return;
    n.kind = DamageNumber::Kind::Player;
    n.amount = taken;
    n.drift = -0.4f;
    numbers_.push_back(n);
    shake_ = std::min(1.0f, shake_ + 0.3f);
    if (runner_.busy() && !armored) {
        runner_.cancel();
        fadeFrom_ = lastLayer_;
        fade_ = kCrossFade;
    }
    if (world.particles) {
        const Vec3 at = me + Vec3{0.0f, player.height() * 0.55f, 0.0f};
        world.particles->burst(spark(at, Pal::Pink, 0.07f, 0.35f), 9, a.direction + Vec3{0.0f, 0.5f, 0.0f}, 1.0f, 2.0f,
                               5.0f, ++effects_);
    }
}

// --- movement and pose ---------------------------------------------------------------------------

PlayerDrive PlayerCombat::drive(const CombatInput& in, const PlayerController& player, bool aiming) const {
    PlayerDrive d;
    const AttackDef* a = attack();
    if (!a || !player.alive()) {
        if (aiming) {
            d.speedScale = 0.55f;
            d.noSprint = true;
            d.face = true;
            d.facing = in.cameraYaw;
            d.turnRate = 25.0f;
        }
        return d;
    }
    const ActionPhase phase = runner_.phase();
    d.noSprint = true;
    d.noJump = true;
    d.face = true;
    d.facing = runner_.dodging() ? yawOf(dashDir_) : (aiming ? in.cameraYaw : faceYaw_);
    if (runner_.frozen()) d.facing = player.body().facing;  // a screenshot's pose: keep the facing
    d.turnRate = runner_.dodging() ? 40.0f : (phase == ActionPhase::Windup || phase == ActionPhase::Charge ? 20.0f : 9.0f);
    d.speedScale = a->move;
    if (phase == ActionPhase::Recovery) {  // free to move again as it ends
        const float recovery = std::max(1e-3f, runner_.total() - runner_.activeEnd());
        d.speedScale = engine::lerp(a->move, 1.0f, engine::clamp((runner_.time() - runner_.activeEnd()) / recovery, 0.0f, 1.0f));
    }
    // Lunges and rolls carry the player from mid-windup to the end of the active phase.
    if (a->lunge != 0.0f && phase != ActionPhase::Charge && !runner_.holding() && !runner_.frozen()) {
        const float t0 = runner_.windup() * 0.5f, t1 = runner_.activeEnd();
        const float t = runner_.time();
        if (t >= t0 && t < t1 && t1 > t0) {
            const Vec2 dir = runner_.dodging() ? dashDir_ : Vec2{-std::sin(player.body().facing), -std::cos(player.body().facing)};
            // Ease out: quick at first, slowing to a stop (the area under 1.5 (1 - u^2) is 1).
            const float u = (t - t0) / (t1 - t0);
            const float v = a->lunge / (t1 - t0) * 1.5f * (1.0f - u * u);
            d.dash = true;
            d.dashVelocity = dir * v;
        }
    }
    if (a->iframeEnd > a->iframeStart) {
        const float t = runner_.time() * runner_.speed();
        d.iframes = t >= a->iframeStart && t < a->iframeEnd;
    }
    return d;
}

float PlayerCombat::layerWeight(float time) const {
    // Fades out over the last part of the recovery (holds and charges stay at full).
    const float recovery = runner_.total() - runner_.activeEnd();
    if (recovery <= 1e-4f) return 1.0f;
    return engine::clamp((runner_.total() - time) / (0.4f * recovery), 0.0f, 1.0f);
}

PoseValues PlayerCombat::currentLayer(float t) const {
    const AttackDef* a = attack();
    PoseValues v;
    if (a) {
        v = PoseValues::of(a->pose, t);
        const float w = layerWeight(t * runner_.total());
        for (float& weight : v.weight) weight *= w;
    } else if (set_ && set_->aim && aim_ > 0.0f) {
        // Aiming: the shot's fully drawn pose.
        const int shot = set_->first(AttackInput::Primary);
        if (shot >= 0) {
            const AttackDef& s = set_->attacks[static_cast<std::size_t>(shot)];
            v = PoseValues::of(s.pose, s.total() > 0.0f ? s.windup / s.total() : 0.0f);
            for (float& weight : v.weight) weight *= aim_;
        }
    }
    return v;
}

PoseValues PlayerCombat::attackLayerAt(float t) const {
    const AttackDef* a = attack();
    if (!a) return {};
    return PoseValues::of(a->pose, t);
}

PlayerPoseLayers PlayerCombat::poseLayers(float alpha) const {
    PlayerPoseLayers layers;
    if (!set_) return layers;
    layers.stance = PoseValues::of(set_->stance, 0.0f);
    layers.grip = set_->grip;
    layers.carry = set_->carry;
    layers.hasCarry = set_->hasCarry;
    layers.leftHand = set_->hand == Hand::Left;
    const float t = poseSwing_ != 0 && poseSwing_ == prevPoseSwing_ ? engine::lerp(prevPoseT_, poseT_, alpha) : poseT_;
    PoseValues current;
    const AttackDef* a = attack();
    if (a) {
        current = PoseValues::of(a->pose, t);
        const float w = layerWeight(t * runner_.total());
        for (float& weight : current.weight) weight *= w;
    } else if (set_->aim) {
        const float aim = this->aim(alpha);
        const int shot = set_->first(AttackInput::Primary);
        if (aim > 0.0f && shot >= 0) {
            const AttackDef& s = set_->attacks[static_cast<std::size_t>(shot)];
            current = PoseValues::of(s.pose, s.total() > 0.0f ? s.windup / s.total() : 0.0f);
            for (float& weight : current.weight) weight *= aim;
        }
    }
    const float fade = fade_ > 0.0f ? 1.0f - std::max(0.0f, fade_ - alpha * (1.0f / 60.0f)) / kCrossFade : 1.0f;
    layers.attack = fade < 1.0f ? PoseValues::mix(fadeFrom_, current, engine::clamp(fade, 0.0f, 1.0f)) : current;
    layers.attackWeight = 1.0f;
    layers.ready = ready(alpha);
    return layers;
}

bool PlayerCombat::trailSpan(float alpha, float& from, float& to) const {
    const AttackDef* a = attack();
    if (!a || runner_.dodging() || a->shape.kind == HitShape::Kind::None || a->total() <= 0.0f) return false;
    const float t = poseSwing_ != 0 && poseSwing_ == prevPoseSwing_ ? engine::lerp(prevPoseT_, poseT_, alpha) : poseT_;
    const float total = runner_.total();
    const float start = std::max(0.0f, runner_.windup() - 0.03f) / total;
    const float end = (runner_.activeEnd() + 0.02f) / total;
    const float span = 0.11f / total;  // the trail covers this many seconds of the swing
    to = std::min(t, end);
    from = std::max(start, t - span);
    return to > from + 1e-4f;
}

}  // namespace rpg
