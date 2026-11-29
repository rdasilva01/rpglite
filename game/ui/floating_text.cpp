#include "game/ui/floating_text.h"

#include <algorithm>
#include <cmath>

#include "engine/math/scalar.h"
#include "game/ui/hud.h"

namespace rpg {

void FloatingTexts::add(engine::Vec3 position, std::string text, Pal color, bool big, float life) {
    // The same words again replace the old ones (a "Needs ..." repeated), so they don't stack up.
    std::erase_if(texts_, [&](const Text& t) { return t.text == text && engine::length(t.position - position) < 1.5f; });
    texts_.push_back({position, std::move(text), color, big, std::max(0.2f, life), 0.0f});
    if (texts_.size() > 16) texts_.erase(texts_.begin());
}

void FloatingTexts::tick(float dt) {
    for (Text& t : texts_) t.age += dt;
    std::erase_if(texts_, [](const Text& t) { return t.age >= t.life; });
}

void FloatingTexts::draw(engine::UiBatch& batch, const ui::Canvas& canvas, const engine::Mat4& viewProj) const {
    for (const Text& t : texts_) {
        const float u = t.age / t.life;
        const float rise = 0.7f * (1.0f - (1.0f - u) * (1.0f - u));  // eases up and slows
        const std::optional<engine::Vec2> at = projectToScreen(viewProj, t.position + engine::Vec3{0.0f, rise, 0.0f},
                                                               canvas.pixelWidth, canvas.pixelHeight);
        if (!at) continue;
        int scale = canvas.scale + (t.big ? 1 : 0);
        if (t.age < 0.1f) ++scale;  // pop in a size bigger, then settle
        const float fade = engine::clamp((t.life - t.age) / 0.4f, 0.0f, 1.0f);
        const float w = batch.textWidth(t.text, scale);
        const float h = batch.textHeight(t.text, scale);
        batch.textOutlined(std::round(at->x - 0.5f * w), std::round(at->y - h), t.text, scale, ui::rgba(t.color, fade),
                           ui::rgba(Pal::Black, fade));
    }
}

}  // namespace rpg
