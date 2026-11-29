#include "game/ui/ui_style.h"

#include <algorithm>
#include <cmath>
#include <string>

#include "game/items/items.h"

namespace rpg::ui {

engine::Rgba8 rgba(Pal entry, float alpha) {
    engine::Rgba8 c = engine::toRgba8(color(entry));
    c.a = static_cast<std::uint8_t>(std::clamp(alpha, 0.0f, 1.0f) * 255.0f + 0.5f);
    return c;
}

Canvas Canvas::forWindow(int pixelWidth, int pixelHeight) {
    return {engine::uiScaleToFit(pixelWidth, pixelHeight, kDesignWidth, kDesignHeight), pixelWidth, pixelHeight};
}

void drawPanel(engine::UiBatch& batch, const Canvas& canvas, engine::UiRect r, Pal fill) {
    const float s = canvas.px(1.0f);
    batch.panel(r, rgba(fill), rgba(Pal::Black), s);
    // A light inner edge along the top and left, like the lit side of a raised board.
    const engine::UiRect inner = r.inset(s);
    batch.rect({inner.x, inner.y, inner.w, s}, rgba(Pal::Cream));
    batch.rect({inner.x, inner.y, s, inner.h}, rgba(Pal::Cream));
}

void drawSlot(engine::UiBatch& batch, const Canvas& canvas, engine::UiRect r, SlotLook look) {
    const float s = canvas.px(1.0f);
    const Pal fill = look == SlotLook::Selected ? Pal::Butter : (look == SlotLook::Hover ? Pal::PeachLight : Pal::Sand);
    batch.panel(r, rgba(fill), rgba(Pal::Black), s);
    // Recessed: a shade line along the inner top and left edges.
    const engine::UiRect inner = r.inset(s);
    const Pal shade = look == SlotLook::Selected ? Pal::Yellow : Pal::Dirt;
    batch.rect({inner.x, inner.y, inner.w, s}, rgba(shade));
    batch.rect({inner.x, inner.y, s, inner.h}, rgba(shade));
    if (look == SlotLook::Selected) {  // a second ink ring outside, so the hand slot stands out
        batch.border({r.x - s, r.y - s, r.w + 2.0f * s, r.h + 2.0f * s}, s, rgba(Pal::Black));
    }
}

void drawStackIcon(engine::UiBatch& batch, const Canvas& canvas, const Items& items, const ItemStack& stack,
                   engine::UiRect slot) {
    if (stack.empty()) return;
    const float inset = canvas.px(static_cast<float>(kIconInset));
    const float size = canvas.px(static_cast<float>(kIconSize));
    batch.image(&items.icons(), items.db().iconLayer(stack.item), {slot.x + inset, slot.y + inset, size, size});
}

void drawStackCount(engine::UiBatch& batch, const Canvas& canvas, const ItemStack& stack, engine::UiRect slot) {
    if (stack.count <= 1) return;
    const std::string text = engine::smallDigits(std::to_string(stack.count));
    const float w = batch.textWidth(text, canvas.scale);
    const float h = canvas.px(static_cast<float>(batch.font().ascent));
    batch.textOutlined(slot.right() - w - canvas.px(2.0f), slot.bottom() - h - canvas.px(2.0f), text, canvas.scale,
                       rgba(Pal::Cream), rgba(Pal::Black));
}

void drawCoin(engine::UiBatch& batch, const Canvas& canvas, float x, float y) {
    // K ink, Y gold, O its shade, W the glint.
    static constexpr const char* kRows[kCoinSize] = {
        "..KKK..", ".KWYYK.", "KWYYYOK", "KYYYYOK", "KYYYOOK", ".KYOOK.", "..KKK..",
    };
    const float u = canvas.px(1.0f);
    for (int row = 0; row < kCoinSize; ++row) {
        const std::string_view line = kRows[row];
        for (std::size_t start = 0; start < line.size();) {
            std::size_t end = start + 1;
            while (end < line.size() && line[end] == line[start]) ++end;
            const char c = line[start];
            if (c != '.') {
                const Pal pal = c == 'K' ? Pal::Black : c == 'Y' ? Pal::Yellow : c == 'O' ? Pal::Ochre : Pal::Butter;
                batch.rect({x + u * static_cast<float>(start), y + u * static_cast<float>(row),
                            u * static_cast<float>(end - start), u},
                           rgba(pal));
            }
            start = end;
        }
    }
}

float coinsWidth(const engine::UiBatch& batch, const Canvas& canvas, int coins) {
    return batch.textWidth(std::to_string(coins), canvas.scale) + canvas.px(2.0f + kCoinSize);
}

float drawCoins(engine::UiBatch& batch, const Canvas& canvas, float x, float y, int coins, Pal color, bool outlined) {
    const std::string text = std::to_string(coins);
    const float w = batch.textWidth(text, canvas.scale);
    if (outlined) {
        batch.textOutlined(x, y, text, canvas.scale, rgba(color), rgba(Pal::Black));
    } else {
        batch.text(x, y, text, canvas.scale, rgba(color));
    }
    drawCoin(batch, canvas, x + w + canvas.px(2.0f), y);
    return w + canvas.px(2.0f + kCoinSize);
}

engine::UiRect keyCapRect(const engine::UiBatch& batch, const Canvas& canvas, float x, float y, std::string_view key) {
    const float w = std::max(batch.textWidth(key, canvas.scale) + canvas.px(6.0f), canvas.px(11.0f));
    return {x, y, w, canvas.px(11.0f)};
}

void drawKeyCapFrame(engine::UiBatch& batch, const Canvas& canvas, engine::UiRect r) {
    const float s = canvas.px(1.0f);
    batch.panel(r, rgba(Pal::Butter), rgba(Pal::Black), s);
    batch.rect({r.x + s, r.bottom() - 2.0f * s, r.w - 2.0f * s, s}, rgba(Pal::Ochre));  // key depth
}

void drawKeyCapText(engine::UiBatch& batch, const Canvas& canvas, engine::UiRect r, std::string_view key) {
    const float w = batch.textWidth(key, canvas.scale);
    batch.text(r.x + std::round((r.w - w) / (2.0f * static_cast<float>(canvas.scale))) * static_cast<float>(canvas.scale),
               r.y + canvas.px(2.0f), key, canvas.scale, rgba(Pal::Black));
}

}  // namespace rpg::ui
