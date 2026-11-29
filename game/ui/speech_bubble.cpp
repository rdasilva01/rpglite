#include "game/ui/speech_bubble.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "engine/math/scalar.h"
#include "engine/ui/font.h"

namespace rpg {

using ui::rgba;

void drawSpeechBubble(engine::UiBatch& batch, const ui::Canvas& canvas, std::string_view speaker, std::string_view text,
                      engine::Vec2 anchor, float alpha) {
    if (alpha <= 0.0f) return;
    const engine::BitmapFont& font = batch.font();
    const int s = canvas.scale;
    const float u = canvas.px(1.0f);
    const std::vector<std::string> lines = engine::wrapText(font, text, kSpeechBubbleWrap);

    int textW = engine::lineWidth(font, speaker);
    for (const std::string& line : lines) textW = std::max(textW, engine::lineWidth(font, line));
    const int pad = 6;
    const int titleH = speaker.empty() ? 0 : font.lineHeight + 2;
    const int bodyH = static_cast<int>(lines.size()) * font.lineHeight;
    const float w = u * static_cast<float>(textW + 2 * pad);
    const float h = u * static_cast<float>(titleH + bodyH + 2 * pad - (font.lineHeight - font.height));
    const float tail = u * 4.0f;

    // Above the anchor, kept on screen, on the UI pixel grid.
    float x = anchor.x - 0.5f * w;
    float y = anchor.y - h - tail;
    const float margin = u * 4.0f;
    x = std::round(engine::clamp(x, margin, std::max(margin, static_cast<float>(canvas.pixelWidth) - w - margin)) / u) * u;
    y = std::round(engine::clamp(y, margin, std::max(margin, static_cast<float>(canvas.pixelHeight) - h - margin)) / u) * u;

    // Panel pass: the board, its lit edge and the tail.
    const engine::UiRect box{x, y, w, h};
    batch.panel(box, rgba(Pal::Cream, alpha), rgba(Pal::Black, alpha), u);
    const engine::UiRect inner = box.inset(u);
    batch.rect({inner.x, inner.bottom() - u, inner.w, u}, rgba(Pal::PeachLight, alpha));  // a soft shade along the bottom
    const float tailX = std::round(engine::clamp(anchor.x, x + u * 6.0f, x + w - u * 7.0f) / u) * u;
    for (int k = 0; k < 4; ++k) {  // narrowing rows of ink with Cream inside; the first opens the border
        const float half = static_cast<float>(3 - k) * u;
        const float rowY = box.bottom() - u + static_cast<float>(k) * u;
        batch.rect({tailX - half, rowY, 2.0f * half + u, u}, rgba(Pal::Black, alpha));
        if (half >= u) batch.rect({tailX - half + u, rowY, 2.0f * half - u, u}, rgba(Pal::Cream, alpha));
    }

    // Text pass.
    float ty = y + u * static_cast<float>(pad);
    const float tx = x + u * static_cast<float>(pad);
    if (!speaker.empty()) {
        batch.text(tx, ty, speaker, s, rgba(Pal::Rose, alpha));
        ty += u * static_cast<float>(titleH);
    }
    for (const std::string& line : lines) {
        batch.text(tx, ty, line, s, rgba(Pal::Black, alpha));
        ty += u * static_cast<float>(font.lineHeight);
    }
}

}  // namespace rpg
