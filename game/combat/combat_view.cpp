#include "game/combat/combat_view.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "engine/gfx/gl.h"
#include "engine/gfx/shader.h"
#include "engine/math/scalar.h"
#include "game/character/character_builder.h"
#include "game/palette.h"
#include "game/ui/hud.h"
#include "game/world/ground_items.h"

namespace rpg {
namespace {

using engine::Mat4;
using engine::Rgba8;
using engine::Vec3;

constexpr int kTrailSamples = 12;
constexpr float kTrailOpacity = 0.6f;
constexpr float kStringWidth = 0.012f;
constexpr float kBarDistance = 45.0f;  // health bars aren't drawn farther away

// Rotation taking -Z to `dir` (and keeping +Y roughly up).
Mat4 orientTo(Vec3 dir) {
    const Vec3 f = engine::length(dir) > 1e-5f ? engine::normalize(dir) : Vec3{0.0f, 0.0f, -1.0f};
    const Vec3 worldUp = std::fabs(f.y) > 0.98f ? Vec3{1.0f, 0.0f, 0.0f} : Vec3{0.0f, 1.0f, 0.0f};
    const Vec3 r = engine::normalize(engine::cross(f, worldUp));
    const Vec3 u = engine::cross(r, f);
    Mat4 m;
    m.at(0, 0) = r.x, m.at(1, 0) = r.y, m.at(2, 0) = r.z;
    m.at(0, 1) = u.x, m.at(1, 1) = u.y, m.at(2, 1) = u.z;
    m.at(0, 2) = -f.x, m.at(1, 2) = -f.y, m.at(2, 2) = -f.z;
    return m;
}

Vec3 position(const Mat4& m) {
    return {m.at(0, 3), m.at(1, 3), m.at(2, 3)};
}

Rgba8 rgbaOf(Vec3 c, float alpha) {
    const auto byte = [](float v) { return static_cast<std::uint8_t>(engine::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); };
    return {byte(c.x), byte(c.y), byte(c.z), byte(alpha)};
}

// A thin strip from a to b facing the eye.
void line(engine::FxBatch& batch, Vec3 a, Vec3 b, float width, Vec3 eye, Rgba8 color) {
    const Vec3 along = b - a;
    Vec3 side = engine::cross(along, eye - (a + b) * 0.5f);
    if (engine::length(side) < 1e-6f) return;
    side = engine::normalize(side) * (0.5f * width);
    batch.quad(a - side, a + side, b + side, b - side, color);
}

}  // namespace

void CombatView::clear() {
    models_.clear();
    arrow_.destroy();
}

std::string CombatView::keyOf(const ItemDef& item, const ForgedShape& shape) {
    if (shape.empty() || !forgedModel(item.weapon)) return item.id;
    return item.id + "#" + encodeShape(shape);
}

const CombatView::Model* CombatView::model(const ItemDef& item, const ForgedShape& shape, const MaterialLookup& layerOf) {
    if (item.weapon == WeaponClass::None) return nullptr;
    const std::string key = keyOf(item, shape);
    auto it = models_.find(key);
    if (it == models_.end()) {
        auto m = std::make_unique<Model>();
        m->forged = key != item.id;
        m->data = buildWeaponModel(item, layerOf, m->forged ? shape : ForgedShape{});
        m->lying = weaponLyingDown(item.weapon, m->data.flat);
        CharacterBuild build;
        build.mesh = m->data.mesh;
        build.rig.addBone("weapon", -1, {});
        m->model.upload(build);
        m->data.mesh.clear();  // on the GPU now
        m->data.flat.clear();
        it = models_.emplace(key, std::move(m)).first;
    }
    it->second->used = frame_;
    return it->second->model.empty() ? nullptr : it->second.get();
}

void CombatView::collect(const ItemDef* hand, const ForgedShape& shape, const PlayerController& player,
                         const MaterialLookup& layerOf, std::vector<CharacterInstance>& out) {
    ++frame_;
    // Forged pieces neither held nor seen on the ground for a while go (designed models stay,
    // one per item); nothing this frame draws uses them yet.
    std::erase_if(models_, [&](const auto& entry) {
        return entry.second->forged && frame_ - entry.second->used > kForgedKeepFrames;
    });
    if (!hand || player.model().empty()) return;
    const Model* m = model(*hand, shape, layerOf);
    if (!m) return;
    CharacterInstance c;
    c.model = &m->model;
    c.world = player.weaponWorld();
    for (Mat4& bone : c.skin) bone = Mat4{};
    c.flash = player.flash();
    out.push_back(c);
}

void CombatView::collectGround(const GroundItems& items, const ItemDb& db, const MaterialLookup& layerOf, float alpha,
                               Vec3 eye, float maxDistance, std::vector<CharacterInstance>& out) {
    for (const GroundItem& g : items.items()) {
        if (g.stack.empty() || g.stack.shape.empty()) continue;
        const ItemDef* def = db.find(g.stack.item);
        if (!forgedOnGround(g.stack, def)) continue;
        const Vec3 p = engine::lerp(g.prevPosition, g.position, alpha);
        if (std::hypot(p.x - eye.x, p.z - eye.z) > maxDistance) continue;
        const Model* m = model(*def, g.stack.shape, layerOf);
        if (!m) continue;
        CharacterInstance c;
        c.model = &m->model;
        c.world = groundItemPose(g, alpha) * m->lying;
        for (Mat4& bone : c.skin) bone = Mat4{};
        out.push_back(c);
    }
}

bool CombatView::bowDrawn(const PlayerCombat& combat, float alpha) const {
    const Moveset* set = combat.moveset();
    if (!set || !set->aim) return false;
    const AttackDef* a = combat.attack();
    if (a && a->projectile >= 0 && !combat.runner().dodging()) {
        const ActionPhase phase = combat.runner().phase();
        return phase == ActionPhase::Windup || phase == ActionPhase::Charge;
    }
    return !a && combat.aim(alpha) > 0.6f;
}

void CombatView::drawArrows(GLint modelUniform, const PlayerCombat& combat, const PlayerController& player,
                            const ItemDef* hand, const MaterialLookup& layerOf, float alpha, Vec3 eye) {
    if (arrow_.empty()) arrow_.upload(buildArrowModel(layerOf));
    for (const Projectile& p : combat.projectiles().all()) {
        if (p.look != ProjectileDef::Look::Arrow) continue;
        const Vec3 at = engine::lerp(p.previous, p.position, alpha);
        if (engine::length(at - eye) > 80.0f) continue;
        const Vec3 dir = p.flying() ? p.velocity : p.stuckDirection;
        // The model's point is at local z = -0.3: put it at the projectile's position.
        engine::setUniform(modelUniform, engine::translation(at) * orientTo(dir) *
                                             engine::translation({0.0f, 0.0f, kArrowLength * 0.5f}));
        arrow_.draw();
    }
    // Nocked: from the drawing hand through the bow's grip.
    if (hand && hand->weapon == WeaponClass::Bow && bowDrawn(combat, alpha) && player.alive()) {
        const Vec3 nock = position(player.socketWorld(kSocketRightHand));
        const Vec3 grip = position(player.weaponWorld());
        const Vec3 dir = grip - nock;
        if (engine::length(dir) > 0.05f) {
            engine::setUniform(modelUniform, engine::translation(nock) * orientTo(dir) *
                                                 engine::translation({0.0f, 0.0f, -kArrowLength * 0.5f}));
            arrow_.draw();
        }
    }
}

void CombatView::appendEffects(engine::FxBatch& batch, const PlayerCombat& combat, const PlayerController& player,
                               const ItemDef* hand, const ForgedShape& shape, float alpha, Vec3 right, Vec3 up,
                               Vec3 eye) {
    // Shockwaves: a bright band racing out over the ground, thinning as it goes.
    for (const Shockwave& w : combat.shockwaves()) {
        const float t = engine::clamp(w.age / w.life, 0.0f, 1.0f);
        const float ease = 1.0f - (1.0f - t) * (1.0f - t);
        const float outer = w.radius * (0.25f + 0.75f * ease);
        const float inner = outer * (0.55f + 0.4f * t);
        const float fade = 1.0f - t;
        const Rgba8 edge = ui::rgba(w.frost ? Pal::SkyLight : Pal::Cream, 0.75f * fade);
        const Rgba8 soft = ui::rgba(w.frost ? Pal::Sky : Pal::Sand, 0.0f);
        constexpr int kSegments = 32;
        for (int k = 0; k < kSegments; ++k) {
            const float a0 = engine::kTwoPi * static_cast<float>(k) / kSegments;
            const float a1 = engine::kTwoPi * static_cast<float>(k + 1) / kSegments;
            const Vec3 d0{std::cos(a0), 0.0f, std::sin(a0)}, d1{std::cos(a1), 0.0f, std::sin(a1)};
            const Vec3 c = w.center + Vec3{0.0f, 0.05f, 0.0f};
            batch.quad(c + d0 * inner, c + d1 * inner, c + d1 * outer, c + d0 * outer, soft, soft, edge, edge);
        }
    }
    // Bolts: a bright core in soft layers.
    for (const Projectile& p : combat.projectiles().all()) {
        if (p.look != ProjectileDef::Look::Bolt || !p.flying()) continue;
        const Vec3 at = engine::lerp(p.previous, p.position, alpha);
        const float pulse = 1.0f + 0.15f * std::sin(p.age * 40.0f);
        batch.square(at, 0.5f * pulse, right, up, ui::rgba(Pal::LavenderLight, 0.35f));
        batch.square(at, 0.3f * pulse, right, up, ui::rgba(Pal::Lavender, 0.9f));
        batch.square(at, 0.15f, right, up, ui::rgba(Pal::Cream, 1.0f));
    }
    // Arrows in flight leave a short pale streak.
    for (const Projectile& p : combat.projectiles().all()) {
        if (p.look != ProjectileDef::Look::Arrow || !p.flying()) continue;
        const Vec3 at = engine::lerp(p.previous, p.position, alpha);
        const Vec3 back = at - p.velocity * 0.05f;
        Vec3 side = engine::cross(p.velocity, eye - at);
        if (engine::length(side) < 1e-5f) continue;
        side = engine::normalize(side) * 0.025f;
        batch.quad(back - side, back + side, at + side, at - side, ui::rgba(Pal::Cream, 0.0f), ui::rgba(Pal::Cream, 0.0f),
                   ui::rgba(Pal::Cream, 0.55f), ui::rgba(Pal::Cream, 0.55f));
    }
    if (!hand || !player.alive() || player.model().empty()) return;
    const auto it = models_.find(keyOf(*hand, shape));
    if (it == models_.end()) return;
    const WeaponModelData& data = it->second->data;

    // The weapon trail: the striking part's sweep over the last moments of the swing.
    float from = 0.0f, to = 0.0f;
    const Moveset* set = combat.moveset();
    if (set && engine::length(data.trailTip - data.trailBase) > 0.01f && combat.trailSpan(alpha, from, to)) {
        Vec3 prevBase, prevTip;
        for (int i = 0; i <= kTrailSamples; ++i) {
            const float u = static_cast<float>(i) / kTrailSamples;
            const float t = engine::lerp(from, to, u);
            const Mat4 m = player.weaponWorldWith(combat.attackLayerAt(t), 1.0f);
            const Vec3 base = engine::transformPoint(m, data.trailBase);
            const Vec3 tip = engine::transformPoint(m, data.trailTip);
            if (i > 0) {
                const float a0 = kTrailOpacity * (static_cast<float>(i - 1) / kTrailSamples);
                const float a1 = kTrailOpacity * u;
                const Rgba8 c0 = rgbaOf(set->trailColor, a0 * 0.35f), c1 = rgbaOf(set->trailColor, a1 * 0.35f);
                const Rgba8 t0 = rgbaOf(set->trailColor, a0), t1 = rgbaOf(set->trailColor, a1);
                batch.quad(prevBase, base, tip, prevTip, c0, c1, t1, t0);
            }
            prevBase = base;
            prevTip = tip;
        }
    }

    // The bow string: tip to tip, pulled back to the right hand while drawn.
    if (hand->weapon == WeaponClass::Bow) {
        const Mat4 w = player.weaponWorld();
        const Vec3 top = engine::transformPoint(w, data.stringTop);
        const Vec3 bottom = engine::transformPoint(w, data.stringBottom);
        const Rgba8 ink = ui::rgba(Pal::Black, 1.0f);
        if (bowDrawn(combat, alpha)) {
            const Vec3 nock = position(player.socketWorld(kSocketRightHand));
            line(batch, top, nock, kStringWidth, eye, ink);
            line(batch, nock, bottom, kStringWidth, eye, ink);
        } else {
            line(batch, top, bottom, kStringWidth, eye, ink);
        }
    }
}

void CombatView::drawUi(engine::UiBatch& batch, const ui::Canvas& canvas, const Mat4& viewProj,
                        const PlayerCombat& combat, const PlayerController& player, const Creatures& creatures,
                        float alpha) const {
    const int s = canvas.scale;
    const float u = canvas.px(1.0f);
    const auto snap = [&](float v) { return std::round(v / u) * u; };
    const Vec3 eyeSide{viewProj.at(0, 0), viewProj.at(0, 1), viewProj.at(0, 2)};  // roughly the camera's right
    const Vec3 sideways = engine::length(eyeSide) > 1e-5f ? engine::normalize(eyeSide) : Vec3{1.0f, 0.0f, 0.0f};

    // --- health bars over creatures ------------------------------------------------------
    for (const HealthBar& b : combat.bars()) {
        if (b.visible <= 0.0f || !showBars_) continue;
        const Creature* c = creatures.find(b.id);
        if (!c) continue;
        const Vec3 feet = engine::lerp(c->prevBody.position, c->body.position, alpha);
        if (engine::length(feet - position(player.world())) > kBarDistance) continue;
        const std::optional<engine::Vec2> at =
            projectToScreen(viewProj, feet + Vec3{0.0f, c->height + 0.32f, 0.0f}, canvas.pixelWidth, canvas.pixelHeight);
        if (!at) continue;
        const float w = u * 24, h = u * 5;
        const float x = snap(at->x - 0.5f * w), y = snap(at->y - h);
        const engine::UiRect frame{x, y, w, h};
        batch.rect(frame, ui::rgba(Pal::Black, b.visible));
        const engine::UiRect inner = frame.inset(u);
        batch.rect(inner, ui::rgba(Pal::Cream, 0.85f * b.visible));
        batch.rect({inner.x, inner.y, std::round(inner.w * b.trail / u) * u, inner.h}, ui::rgba(Pal::PinkLight, b.visible));
        const float hw = std::round(inner.w * b.health / u) * u;
        batch.rect({inner.x, inner.y, hw, inner.h}, ui::rgba(c->hostile ? Pal::Rose : Pal::Peach, b.visible));
        batch.rect({inner.x, inner.y, hw, u}, ui::rgba(c->hostile ? Pal::Pink : Pal::PeachLight, b.visible));
    }

    // --- the crosshair --------------------------------------------------------------------
    const float aim = combat.aim(alpha);
    if (aim > 0.3f && player.alive()) {
        const float a = engine::clamp((aim - 0.3f) / 0.5f, 0.0f, 1.0f);
        const float cx = snap(0.5f * static_cast<float>(canvas.pixelWidth)), cy = snap(0.5f * static_cast<float>(canvas.pixelHeight));
        const Rgba8 ink = ui::rgba(Pal::Black, a), fill = ui::rgba(Pal::Cream, a);
        // Four short arms around a one-pixel dot, ink-outlined (ink first, then the fill).
        const auto arms = [&](float grow, Rgba8 color) {
            const float len = u * 4.0f;
            batch.rect({cx + u * 4.0f - grow, cy - grow, len + 2 * grow, u + 2 * grow}, color);
            batch.rect({cx - u * 7.0f - grow, cy - grow, len + 2 * grow, u + 2 * grow}, color);
            batch.rect({cx - grow, cy + u * 4.0f - grow, u + 2 * grow, len + 2 * grow}, color);
            batch.rect({cx - grow, cy - u * 7.0f - grow, u + 2 * grow, len + 2 * grow}, color);
            batch.rect({cx - grow, cy - grow, u + 2 * grow, u + 2 * grow}, color);
        };
        arms(u, ink);
        arms(0.0f, fill);
    }

    // --- floating numbers -----------------------------------------------------------------
    for (const DamageNumber& n : combat.numbers()) {
        const bool amount = n.kind == DamageNumber::Kind::Hit || n.kind == DamageNumber::Kind::Crit ||
                            n.kind == DamageNumber::Kind::Player;
        if (amount && !showNumbers_) continue;
        const float t = n.age / DamageNumber::kLife;
        const float rise = 0.9f * (1.0f - (1.0f - t) * (1.0f - t));  // eases up and slows
        const Vec3 p = n.position + Vec3{0.0f, rise, 0.0f} + sideways * (n.drift * 0.35f * t);
        const std::optional<engine::Vec2> at = projectToScreen(viewProj, p, canvas.pixelWidth, canvas.pixelHeight);
        if (!at) continue;
        char text[32];
        Pal fill = Pal::Cream;
        int scale = s;
        switch (n.kind) {
            case DamageNumber::Kind::Hit: std::snprintf(text, sizeof(text), "%d", static_cast<int>(n.amount)); break;
            case DamageNumber::Kind::Crit:
                std::snprintf(text, sizeof(text), "%d!", static_cast<int>(n.amount));
                fill = Pal::Yellow;
                scale = s + 1;
                break;
            case DamageNumber::Kind::Player:
                std::snprintf(text, sizeof(text), "-%d", static_cast<int>(n.amount));
                fill = Pal::Pink;
                break;
            case DamageNumber::Kind::Parry:
                std::snprintf(text, sizeof(text), "Parry!");
                fill = Pal::Butter;
                scale = s + 1;
                break;
            case DamageNumber::Kind::Block: std::snprintf(text, sizeof(text), "Blocked"); fill = Pal::StoneLight; break;
            case DamageNumber::Kind::Broken: std::snprintf(text, sizeof(text), "Guard broken"); fill = Pal::Rose; break;
        }
        // Pop in a size bigger, then settle.
        if (n.age < 0.1f && n.kind != DamageNumber::Kind::Player) ++scale;
        const float fade = engine::clamp((1.0f - t) / 0.3f, 0.0f, 1.0f);
        const float w = batch.textWidth(text, scale);
        const float h = batch.textHeight(text, scale);
        const Rgba8 color = ui::rgba(fill, fade);
        const Rgba8 ink = ui::rgba(Pal::Black, fade);
        batch.textOutlined(std::round(at->x - 0.5f * w), std::round(at->y - h), text, scale, color, ink);
    }

    // --- defeat ---------------------------------------------------------------------------
    const PlayerLife& life = player.life();
    const float dark = life.darkness();
    if (dark > 0.0f) {
        batch.rect({0.0f, 0.0f, static_cast<float>(canvas.pixelWidth), static_cast<float>(canvas.pixelHeight)},
                   ui::rgba(Pal::Black, dark));
    }
    const float message = life.message();
    if (message > 0.0f) {
        const char* text = "You were defeated";
        const int scale = s * 2;
        const float w = batch.textWidth(text, scale);
        const float x = snap(0.5f * (static_cast<float>(canvas.pixelWidth) - w));
        const float y = snap(0.42f * static_cast<float>(canvas.pixelHeight));
        batch.textOutlined(x, y, text, scale, ui::rgba(Pal::Pink, message), ui::rgba(Pal::Black, message));
    }
}

}  // namespace rpg
