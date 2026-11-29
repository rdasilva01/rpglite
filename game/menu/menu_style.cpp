#include "game/menu/menu_style.h"

#include <cmath>

#include "engine/platform/input.h"

namespace rpg::menu {

using ui::rgba;

void drawButtonFrame(engine::UiBatch& batch, const ui::Canvas& canvas, engine::UiRect r, Look look) {
    const float u = canvas.px(1.0f);
    Pal fill = Pal::Sand, lip = Pal::Dirt;
    switch (look) {
        case Look::Normal: break;
        case Look::Hover: fill = Pal::PeachLight, lip = Pal::Peach; break;
        case Look::Focus: fill = Pal::Butter, lip = Pal::Ochre; break;
        case Look::Active: fill = Pal::MintLight, lip = Pal::Mint; break;
        case Look::Disabled: fill = Pal::StoneLight, lip = Pal::Stone; break;
    }
    batch.panel(r, rgba(fill), rgba(Pal::Black), u);
    const engine::UiRect in = r.inset(u);
    batch.rect({in.x, in.y, in.w, u}, rgba(Pal::Cream));               // lit top edge
    batch.rect({in.x, in.bottom() - u, in.w, u}, rgba(lip));            // the lip
    if (look == Look::Focus) {  // the keyboard's choice: a second ink ring
        batch.border({r.x - u, r.y - u, r.w + 2 * u, r.h + 2 * u}, u, rgba(Pal::Black));
    }
}

void drawButtonLabel(engine::UiBatch& batch, const ui::Canvas& canvas, engine::UiRect r, std::string_view label, Look look) {
    drawRowText(batch, canvas, r, label, look == Look::Disabled ? Pal::Slate : Pal::Black, 1);
}

void drawRowText(engine::UiBatch& batch, const ui::Canvas& canvas, engine::UiRect r, std::string_view text, Pal color,
                 int align) {
    const float u = canvas.px(1.0f);
    const float w = batch.textWidth(text, canvas.scale);
    const float h = canvas.px(static_cast<float>(batch.font().ascent));
    float x = r.x + u * 3;
    if (align == 1) x = r.x + (r.w - w) * 0.5f;
    if (align == 2) x = r.right() - w - u * 3;
    const float y = r.y + (r.h - h) * 0.5f;
    batch.text(snap(canvas, x), snap(canvas, y), text, canvas.scale, rgba(color));
}

std::string fitText(const engine::UiBatch& batch, const ui::Canvas& canvas, std::string_view text, float width) {
    if (batch.textWidth(text, canvas.scale) <= width) return std::string(text);
    std::string out(text);
    while (!out.empty() && batch.textWidth(out + "...", canvas.scale) > width) out.pop_back();
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out + "...";
}

Nav readNav(const engine::Input& input, bool typing) {
    using engine::Key;
    Nav n;
    if (input.pressed(Key::Up) || (!typing && input.pressed(Key::W))) n.dy -= 1;
    if (input.pressed(Key::Down) || (!typing && input.pressed(Key::S))) n.dy += 1;
    if (input.pressed(Key::Left) || (!typing && input.pressed(Key::A))) n.dx -= 1;
    if (input.pressed(Key::Right) || (!typing && input.pressed(Key::D))) n.dx += 1;
    n.choose = input.pressed(Key::Return) || (!typing && input.pressed(Key::Space));
    n.back = input.pressed(Key::Escape);
    n.tab = input.pressed(Key::Tab);
    n.clear = input.pressed(Key::Backspace) || input.pressed(static_cast<Key>(76));  // Delete
    return n;
}

}  // namespace rpg::menu
