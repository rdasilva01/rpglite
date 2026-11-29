#include "game/gathering/gathering_view.h"

#include <algorithm>
#include <cmath>
#include <optional>

#include "engine/gfx/shader.h"
#include "engine/math/scalar.h"
#include "game/ui/hud.h"

namespace rpg {
namespace {

using engine::UiRect;
using engine::Vec3;

constexpr int kBarWidth = 24;
constexpr int kBarHeight = 5;

// A compact bar: ink frame, Cream inside, the pale trail, then what's left.
void bar(engine::UiBatch& batch, float u, UiRect frame, float health, float trail, float alpha) {
    batch.rect(frame, ui::rgba(Pal::Black, alpha));
    const UiRect inner = frame.inset(u);
    batch.rect(inner, ui::rgba(Pal::Cream, 0.85f * alpha));
    batch.rect({inner.x, inner.y, std::round(inner.w * trail / u) * u, inner.h}, ui::rgba(Pal::Butter, alpha));
    const float w = std::round(inner.w * health / u) * u;
    batch.rect({inner.x, inner.y, w, inner.h}, ui::rgba(Pal::Grass, alpha));
    batch.rect({inner.x, inner.y, w, u}, ui::rgba(Pal::MintLight, alpha));
}

}  // namespace

void GatheringView::drawFalling(GLint modelUniform, const Gathering& gathering, const PropModels& models, float alpha) {
    if (!models.built()) return;
    for (const FallingProp& f : gathering.falling()) {
        if (f.prevAge >= FallingProp::kLife) continue;
        const int key = static_cast<int>(f.prop.kind) * 16 + f.prop.variant;
        auto found = meshes_.find(key);
        if (found == meshes_.end()) {
            found = meshes_.emplace(key, engine::Mesh{}).first;
            found->second.upload(models.model(f.prop.kind, f.prop.variant));
        }
        const float age = engine::lerp(f.prevAge, f.age, alpha);
        const FallPose pose = fallPose(age, f.endAngle, 2.0f * f.crown + 0.8f);
        engine::setUniform(modelUniform, fallTransform(f, pose));
        found->second.draw();
    }
}

void GatheringView::drawUi(engine::UiBatch& batch, const ui::Canvas& canvas, const engine::Mat4& viewProj,
                           const Gathering& gathering, Vec3 viewer, float maxDistance, bool quiet) const {
    const int s = canvas.scale;
    const float u = canvas.px(1.0f);
    const auto snap = [&](float v) { return std::round(v / u) * u; };
    const auto onScreen = [&](Vec3 at) -> std::optional<engine::Vec2> {
        if (engine::length(at - viewer) > maxDistance) return std::nullopt;
        return projectToScreen(viewProj, at, canvas.pixelWidth, canvas.pixelHeight);
    };
    const std::optional<GatherFocus>& focus = quiet ? std::nullopt : gathering.focus();

    // Bars of the resources being worked (the focused one shows in its hint instead).
    for (const ResourceBar& b : gathering.bars()) {
        if (b.visible <= 0.0f || (focus && focus->id == b.id)) continue;
        const std::optional<engine::Vec2> at = onScreen(b.anchor);
        if (!at) continue;
        const float w = u * kBarWidth, h = u * kBarHeight;
        bar(batch, u, {snap(at->x - 0.5f * w), snap(at->y - h), w, h}, b.health, b.trail, b.visible);
    }

    // The hint: a small panel with the name, and the bar or what it needs.
    if (!focus) return;
    const std::optional<engine::Vec2> at = onScreen(focus->anchor);
    if (!at) return;
    float trail = focus->health;
    for (const ResourceBar& b : gathering.bars()) {
        if (b.id == focus->id) trail = b.trail;
    }
    const bool gated = !focus->message.empty();
    const float nameW = batch.textWidth(focus->name, s);
    const float messageW = gated ? batch.textWidth(focus->message, s) : 0.0f;
    const float lineH = u * static_cast<float>(batch.font().lineHeight);
    const float w = std::max({nameW, messageW, u * kBarWidth}) + u * 8;
    const float h = u * 5 + lineH + (gated ? lineH : u * (kBarHeight + 2));
    const float x = snap(at->x - 0.5f * w), y = snap(at->y - h - u * 2);
    batch.panel({x, y, w, h}, ui::rgba(Pal::Cream, 0.9f), ui::rgba(Pal::Black, 0.9f), u);
    batch.text(snap(x + 0.5f * (w - nameW)), y + u * 3, focus->name, s, ui::rgba(Pal::Black));
    if (gated) {
        batch.text(snap(x + 0.5f * (w - messageW)), y + u * 3 + lineH, focus->message, s, ui::rgba(Pal::Rose));
    } else {
        const float bw = w - u * 8;
        bar(batch, u, {x + u * 4, y + u * 3 + lineH, bw, u * kBarHeight}, focus->health, std::max(trail, focus->health), 1.0f);
    }
}

}  // namespace rpg
