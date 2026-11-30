#include "game/menu/pause_menu.h"

#include <algorithm>
#include <cmath>

#include "engine/platform/input.h"
#include "game/menu/menu_style.h"

namespace rpg {
namespace {

constexpr int kWidth = 150;
constexpr int kButtonWidth = 128;
constexpr int kGap = 3;

}  // namespace

std::string_view PauseMenu::label(Item item) {
    switch (item) {
        case Item::Resume: return "Resume";
        case Item::Guide: return "Guide";
        case Item::Character: return "Character";
        case Item::Save: return "Save game";
        case Item::Load: return "Load game";
        case Item::Options: return "Options";
        case Item::Quit: return "Save and quit";
        case Item::Count: break;
    }
    return "";
}

PauseMenu::Layout PauseMenu::layout(const ui::Canvas& canvas) {
    Layout l;
    // Title, info line, the buttons (two group gaps), the hint.
    const int height = ui::kPad + 33 + 6 + static_cast<int>(kItems) * (menu::kButtonHeight + kGap) + 6 + 3 + 9 + 5;
    const int x = (canvas.width() - kWidth) / 2;
    const int y = std::max(4, (canvas.height() - height) / 2);
    l.panel = canvas.rect(x, y, kWidth, height);
    l.titleY = canvas.px(static_cast<float>(y + ui::kPad));
    l.infoY = canvas.px(static_cast<float>(y + ui::kPad + 11));
    int by = y + ui::kPad + 33 + 6;
    for (std::size_t i = 0; i < kItems; ++i) {
        l.buttons[i] = canvas.rect(x + (kWidth - kButtonWidth) / 2, by, kButtonWidth, menu::kButtonHeight);
        by += menu::kButtonHeight + kGap;
        if (static_cast<Item>(i) == Item::Character || static_cast<Item>(i) == Item::Load) by += 3;  // groups
    }
    l.hintY = canvas.px(static_cast<float>(by + 3));
    return l;
}

void PauseMenu::reset(Item focus) {
    focus_ = static_cast<int>(focus);
    lastMouse_ = {-1.0f, -1.0f};
}

std::optional<PauseMenu::Item> PauseMenu::handleInput(const engine::Input& input, const ui::Canvas& canvas,
                                                      engine::Vec2 mouse) {
    const Layout l = layout(canvas);
    const menu::Nav nav = menu::readNav(input);
    if (nav.back) return Item::Resume;
    const int n = static_cast<int>(kItems);
    if (nav.dy != 0) focus_ = (focus_ + nav.dy + n) % n;
    // The pointer takes the focus when it moves over a button (a still pointer doesn't
    // fight the keys).
    const bool moved = mouse.x != lastMouse_.x || mouse.y != lastMouse_.y;
    lastMouse_ = mouse;
    int hovered = -1;
    for (int i = 0; i < n; ++i) {
        if (l.buttons[static_cast<std::size_t>(i)].contains(mouse.x, mouse.y)) hovered = i;
    }
    if (moved && hovered >= 0) focus_ = hovered;
    if (input.mousePressed(engine::MouseButton::Left) && hovered >= 0) {
        focus_ = hovered;
        return static_cast<Item>(hovered);
    }
    if (nav.choose) return static_cast<Item>(focus_);
    return std::nullopt;
}

engine::UiRect PauseMenu::guideDot(const ui::Canvas& canvas, const Layout& layout) {
    constexpr int kDot = 3;  // as the Guide's own unread dots
    const float u = canvas.px(1.0f);
    const engine::UiRect& b = layout.buttons[static_cast<std::size_t>(Item::Guide)];
    return {b.right() - u * (kDot + 5), b.y + std::floor((b.h / u - kDot) / 2.0f) * u, u * kDot, u * kDot};
}

void PauseMenu::draw(engine::UiBatch& batch, const ui::Canvas& canvas, std::string_view info, bool guideUnread) const {
    const Layout l = layout(canvas);
    const float u = canvas.px(1.0f);
    ui::drawPanel(batch, canvas, l.panel);
    batch.rect({l.panel.x + u * ui::kPad, l.infoY + u * 23, l.panel.w - u * 2 * ui::kPad, u}, ui::rgba(Pal::Sand));
    for (std::size_t i = 0; i < kItems; ++i) {
        menu::drawButtonFrame(batch, canvas, l.buttons[i], static_cast<int>(i) == focus_ ? menu::Look::Focus : menu::Look::Normal);
    }
    if (guideUnread) batch.rect(guideDot(canvas, l), ui::rgba(Pal::Rose));  // something in the Guide isn't read yet
    const auto centered = [&](float y, std::string_view text, Pal color) {
        const float w = batch.textWidth(text, canvas.scale);
        batch.text(menu::snap(canvas, l.panel.x + (l.panel.w - w) * 0.5f), y, text, canvas.scale, ui::rgba(color));
    };
    centered(l.titleY, "Paused", Pal::Black);
    // The info's two lines: where, then when ("Brindlemoor", newline, "Day 3, 14:20 - World 42").
    const std::size_t split = info.find(kNewline);
    const float room = l.panel.w - u * 2 * ui::kPad;
    centered(l.infoY, menu::fitText(batch, canvas, info.substr(0, split), room), Pal::Umber);
    if (split != std::string_view::npos) {
        centered(l.infoY + u * 11, menu::fitText(batch, canvas, info.substr(split + 1), room), Pal::Slate);
    }
    for (std::size_t i = 0; i < kItems; ++i) {
        menu::drawButtonLabel(batch, canvas, l.buttons[i], label(static_cast<Item>(i)), menu::Look::Normal);
    }
    centered(l.hintY, "Esc: back to the game", Pal::Slate);
}

}  // namespace rpg
