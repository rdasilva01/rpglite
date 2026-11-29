#include "game/menu/save_screen.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "engine/gfx/texture_array.h"
#include "engine/platform/input.h"
#include "game/menu/menu_style.h"

namespace rpg {
namespace {

using engine::UiRect;
using menu::Look;
using ui::rgba;

constexpr int kMaxWidth = 520;
constexpr int kMaxHeight = 236;
constexpr int kCardHeight = 40;
constexpr int kCardGap = 3;
constexpr int kMinCardWidth = 200;
constexpr int kNameLength = 28;
constexpr int kSeedLength = 10;

struct DialogShape {
    int width = 0, height = 0, buttons = 0;
};
DialogShape shapeOf(int dialog) {  // 1 Save, 2 Load, 3 NewGame
    switch (dialog) {
        case 1: return {250, 78, 2};
        case 2: return {250, 58, 2};
        default: return {250, 78, 3};
    }
}

UiRect dialogBox(const ui::Canvas& c, const SaveScreen::Layout& l, int dialog) {
    const DialogShape s = shapeOf(dialog);
    const float u = c.px(1.0f);
    const float w = std::min(u * static_cast<float>(s.width), l.panel.w - u * 12);
    return {menu::snap(c, l.panel.x + (l.panel.w - w) * 0.5f),
            menu::snap(c, l.panel.y + (l.panel.h - u * static_cast<float>(s.height)) * 0.5f), w,
            u * static_cast<float>(s.height)};
}

UiRect dialogButton(const ui::Canvas& c, UiRect box, int i, int count) {
    const float u = c.px(1.0f);
    const float bw = u * 60, gap = u * 6;
    const float x0 = menu::snap(c, box.x + (box.w - (static_cast<float>(count) * bw + static_cast<float>(count - 1) * gap)) * 0.5f);
    return {x0 + static_cast<float>(i) * (bw + gap), box.bottom() - u * (6 + menu::kButtonHeight), bw, u * menu::kButtonHeight};
}

UiRect fieldBox(const ui::Canvas& c, UiRect box) {
    const float u = c.px(1.0f);
    return {box.x + u * 6, box.y + u * 30, box.w - u * 12, u * 15};
}

bool printable(char ch) {
    return ch >= 32 && ch < 127;
}

}  // namespace

std::vector<int> SaveScreen::entries(Mode mode, const std::vector<SlotSummary>& slots) {
    std::vector<int> out;
    const auto add = [&](SlotKind kind) {
        for (std::size_t i = 0; i < slots.size(); ++i) {
            if (slots[i].ref.kind == kind && (kind != SlotKind::Legacy || slots[i].exists)) out.push_back(static_cast<int>(i));
        }
    };
    if (mode == Mode::Save) {
        add(SlotKind::Manual);
    } else {
        add(SlotKind::Auto);
        add(SlotKind::Quick);
        add(SlotKind::Manual);
        add(SlotKind::Legacy);
    }
    return out;
}

SaveScreen::Layout SaveScreen::layout(const ui::Canvas& canvas, Mode mode) {
    Layout l;
    const int w = std::min(kMaxWidth, canvas.width() - 12);
    const int h = std::min(kMaxHeight, canvas.height() - 8);
    const int x = (canvas.width() - w) / 2, y = (canvas.height() - h) / 2;
    l.panel = canvas.rect(x, y, w, h);
    const int inner = w - 2 * ui::kPad;
    l.columns = inner >= 2 * kMinCardWidth + 4 ? 2 : 1;
    const int gridY = y + ui::kPad + 14;
    const int buttonsY = y + h - ui::kPad - menu::kButtonHeight;
    const int helpY = buttonsY - 4 - 11;
    const int gridH = helpY - 3 - gridY;
    l.visibleRows = std::max(1, (gridH + kCardGap) / (kCardHeight + kCardGap));
    l.grid = canvas.rect(x + ui::kPad, gridY, inner, l.visibleRows * (kCardHeight + kCardGap) - kCardGap);
    l.help = canvas.rect(x + ui::kPad, helpY, inner, 11);
    l.back = canvas.rect(x + w - ui::kPad - 64, buttonsY, 64, menu::kButtonHeight);
    if (mode == Mode::Load) l.newGame = canvas.rect(x + ui::kPad, buttonsY, 80, menu::kButtonHeight);
    return l;
}

UiRect SaveScreen::cardRect(const Layout& l, const ui::Canvas& canvas, int index, int scroll) {
    const int row = index / l.columns - scroll, col = index % l.columns;
    if (row < 0 || row >= l.visibleRows) return {};
    const float u = canvas.px(1.0f);
    const float w = (l.grid.w - u * 4 * static_cast<float>(l.columns - 1)) / static_cast<float>(l.columns);
    return {menu::snap(canvas, l.grid.x + static_cast<float>(col) * (w + u * 4)),
            l.grid.y + u * static_cast<float>(row * (kCardHeight + kCardGap)), menu::snap(canvas, w),
            u * static_cast<float>(kCardHeight)};
}

void SaveScreen::open(Mode mode, std::optional<SlotRef> focus) {
    mode_ = mode;
    focus_ = 0;
    scroll_ = 0;
    dialog_ = Dialog::None;
    message_.clear();
    field_.clear();
    lastMouse_ = {-1.0f, -1.0f};
    focusRef_ = focus;
}

void SaveScreen::keepVisible(const Layout& l, int count) {
    if (focus_ >= count) return;
    const int row = focus_ / l.columns;
    if (row < scroll_) scroll_ = row;
    if (row >= scroll_ + l.visibleRows) scroll_ = row - l.visibleRows + 1;
}

void SaveScreen::choose(const Context& ctx, int entry) {
    if (!ctx.slots) return;
    const std::vector<int> list = entries(mode_, *ctx.slots);
    if (entry < 0 || entry >= static_cast<int>(list.size())) return;
    focus_ = entry;
    const SlotSummary& s = (*ctx.slots)[static_cast<std::size_t>(list[static_cast<std::size_t>(entry)])];
    message_.clear();
    if (!ctx.enabled) {
        message_ = "Saving is off in this test run (--save-dir turns it on).";
        return;
    }
    dialogEntry_ = list[static_cast<std::size_t>(entry)];
    dialogChoice_ = 0;
    if (mode_ == Mode::Save) {
        dialog_ = Dialog::Save;
        field_ = ctx.autoName.substr(0, kNameLength);
        fieldFresh_ = true;
    } else if (!s.exists) {
        message_ = slotTag(s.ref) + " is empty.";
    } else if (s.damaged) {
        message_ = slotTag(s.ref) + " is damaged and can't be loaded.";
    } else {
        dialog_ = Dialog::Load;
    }
}

SaveScreen::Request SaveScreen::confirm(const Context& ctx) {
    Request r;
    const Dialog d = dialog_;
    if (d == Dialog::NewGame) {
        if (dialogChoice_ == 1) {  // Random: another seed, the question stays
            field_ = std::to_string(ctx.randomSeed);
            fieldFresh_ = true;
            return r;
        }
        dialog_ = Dialog::None;
        if (dialogChoice_ == 2) return r;
        const unsigned long long seed = field_.empty() ? ctx.randomSeed : std::strtoull(field_.c_str(), nullptr, 10);
        r.kind = Request::Kind::NewGame;
        r.seed = static_cast<std::uint32_t>(std::min<unsigned long long>(seed, 0xffffffffull));
        return r;
    }
    dialog_ = Dialog::None;
    if (dialogChoice_ != 0 || !ctx.slots || dialogEntry_ < 0) return r;
    const SlotSummary& s = (*ctx.slots)[static_cast<std::size_t>(dialogEntry_)];
    r.slot = s.ref;
    if (d == Dialog::Save) {
        r.kind = Request::Kind::Save;
        std::string name = field_;
        while (!name.empty() && name.back() == ' ') name.pop_back();
        r.name = name.empty() ? ctx.autoName : name;
    } else if (d == Dialog::Load) {
        r.kind = Request::Kind::Load;
    }
    return r;
}

SaveScreen::Request SaveScreen::handleInput(const engine::Input& input, const Context& ctx) {
    const Layout l = layout(ctx.canvas, mode_);
    const engine::Vec2 m = ctx.mouse;
    const bool click = input.mousePressed(engine::MouseButton::Left);
    const bool moved = m.x != lastMouse_.x || m.y != lastMouse_.y;
    lastMouse_ = m;
    const std::vector<int> list = ctx.slots ? entries(mode_, *ctx.slots) : std::vector<int>{};
    const int count = static_cast<int>(list.size());
    if (focusRef_ && ctx.slots) {  // open() asked for a slot: focus its card once the list is known
        for (int i = 0; i < count; ++i) {
            if ((*ctx.slots)[static_cast<std::size_t>(list[static_cast<std::size_t>(i)])].ref == *focusRef_) focus_ = i;
        }
        focusRef_.reset();
        keepVisible(l, count);
    }

    // A question: its buttons, and its text field.
    if (dialog_ != Dialog::None) {
        const int kind = dialog_ == Dialog::Save ? 1 : dialog_ == Dialog::Load ? 2 : 3;
        const UiRect box = dialogBox(ctx.canvas, l, kind);
        const int buttons = shapeOf(kind).buttons;
        const menu::Nav nav = menu::readNav(input, typing());
        if (typing()) {
            // The suggestion starts selected: typing replaces it, Backspace clears it. Held,
            // Backspace repeats.
            const std::size_t limit = dialog_ == Dialog::Save ? kNameLength : kSeedLength;
            for (const char ch : ctx.typed) {
                const bool ok = dialog_ == Dialog::Save ? printable(ch) : (ch >= '0' && ch <= '9');
                if (!ok) continue;
                if (fieldFresh_) field_.clear();
                fieldFresh_ = false;
                if (field_.size() < limit) field_ += ch;
            }
            const bool held = input.down(engine::Key::Backspace) && ctx.time >= repeatAt_;
            if (nav.clear || held) {
                if (fieldFresh_) {
                    field_.clear();
                } else if (!field_.empty()) {
                    field_.pop_back();
                }
                fieldFresh_ = false;
                repeatAt_ = ctx.time + (nav.clear ? 0.45f : 0.05f);
            }
        }
        int hovered = -1;
        for (int i = 0; i < buttons; ++i) {
            if (dialogButton(ctx.canvas, box, i, buttons).contains(m.x, m.y)) hovered = i;
        }
        if (moved && hovered >= 0) dialogChoice_ = hovered;
        if (nav.dx != 0) dialogChoice_ = std::clamp(dialogChoice_ + nav.dx, 0, buttons - 1);
        if (nav.back) {
            dialog_ = Dialog::None;
            return {};
        }
        // The last button is Cancel (Save and Load: 1; New game: 2, after Random).
        if (click && hovered >= 0) {
            dialogChoice_ = hovered;
            return confirm(ctx);
        }
        if (nav.choose) return confirm(ctx);
        return {};
    }

    const menu::Nav nav = menu::readNav(input);
    if (nav.back) return {Request::Kind::Back, {}, {}, 0};
    const int buttons = buttonCount();
    // Keys: a grid of cards, then the buttons.
    if (nav.dy != 0 || nav.dx != 0) message_.clear();
    if (focus_ < count) {
        if (nav.dy > 0) focus_ = focus_ + l.columns < count ? focus_ + l.columns : count;
        if (nav.dy < 0) focus_ = std::max(0, focus_ - l.columns);
        if (nav.dx != 0 && l.columns > 1) focus_ = std::clamp(focus_ + nav.dx, 0, std::max(0, count - 1));
    } else {
        if (nav.dy < 0 && count > 0) focus_ = count - 1;
        if (nav.dx != 0) focus_ = std::clamp(focus_ + nav.dx, count, count + buttons - 1);
    }
    keepVisible(l, count);
    if (input.wheel() != 0.0f && l.grid.contains(m.x, m.y)) {
        const int rows = (count + l.columns - 1) / l.columns;
        scroll_ = std::clamp(scroll_ - static_cast<int>(std::round(input.wheel())), 0, std::max(0, rows - l.visibleRows));
    }
    // The pointer.
    int hovered = -1;
    for (int i = 0; i < count; ++i) {
        if (cardRect(l, ctx.canvas, i, scroll_).contains(m.x, m.y)) hovered = i;
    }
    const UiRect backRect = l.back, newRect = l.newGame;
    const int backIndex = count + buttons - 1;
    if (moved) {
        if (hovered >= 0) focus_ = hovered;
        if (backRect.contains(m.x, m.y)) focus_ = backIndex;
        if (mode_ == Mode::Load && newRect.contains(m.x, m.y)) focus_ = count;
    }
    const auto activate = [&](int f) -> Request {
        if (f == backIndex) return {Request::Kind::Back, {}, {}, 0};
        if (f >= count) {  // New game
            dialog_ = Dialog::NewGame;
            dialogChoice_ = 0;
            field_ = std::to_string(ctx.randomSeed);
            fieldFresh_ = true;
            return {};
        }
        choose(ctx, f);
        return {};
    };
    if (click) {
        if (backRect.contains(m.x, m.y)) return activate(backIndex);
        if (mode_ == Mode::Load && newRect.contains(m.x, m.y)) return activate(count);
        if (hovered >= 0) return activate(hovered);
    }
    if (nav.choose) return activate(std::min(focus_, backIndex));
    return {};
}

void SaveScreen::draw(engine::UiBatch& batch, const Context& ctx) const {
    const ui::Canvas& c = ctx.canvas;
    const Layout l = layout(c, mode_);
    const float u = c.px(1.0f);
    const std::vector<int> list = ctx.slots ? entries(mode_, *ctx.slots) : std::vector<int>{};
    const int count = static_cast<int>(list.size());

    ui::drawPanel(batch, c, l.panel);
    batch.text(l.panel.x + u * (ui::kPad + 1), l.panel.y + u * (ui::kPad - 1), mode_ == Mode::Save ? "Save game" : "Load game",
               c.scale, rgba(Pal::Black));
    if (ctx.slots && !ctx.slots->empty()) {
        // Pass 1: frames and thumbnails' borders.
        for (int i = 0; i < count; ++i) {
            const UiRect r = cardRect(l, c, i, scroll_);
            if (r.w <= 0.0f) continue;
            const SlotSummary& s = (*ctx.slots)[static_cast<std::size_t>(list[static_cast<std::size_t>(i)])];
            const bool focused = focus_ == i && dialog_ == Dialog::None;
            const bool usable = mode_ == Mode::Save || (s.exists && !s.damaged);
            const Pal fill = focused ? Pal::Butter : (usable ? Pal::Cream : Pal::StoneLight);
            batch.panel(r, rgba(fill), rgba(Pal::Black), u);
            if (focused) batch.border({r.x - u, r.y - u, r.w + 2 * u, r.h + 2 * u}, u, rgba(Pal::Black));
            const UiRect thumb{r.x + u * 2, r.y + u * 2, u * kThumbWidth, u * kThumbHeight};
            batch.rect({thumb.x - u, thumb.y - u, thumb.w + 2 * u, thumb.h + 2 * u}, rgba(Pal::Black));
            batch.rect(thumb, rgba(s.exists ? Pal::Sky : Pal::Sand));
        }
        // Pass 2: the thumbnails.
        if (ctx.thumbs && ctx.thumbs->layers() > 0) {
            const float v = static_cast<float>(kThumbHeight) / static_cast<float>(std::max(1, ctx.thumbs->size()));
            for (int i = 0; i < count; ++i) {
                const UiRect r = cardRect(l, c, i, scroll_);
                const SlotSummary& s = (*ctx.slots)[static_cast<std::size_t>(list[static_cast<std::size_t>(i)])];
                if (r.w <= 0.0f || s.thumbLayer < 0) continue;
                batch.image(ctx.thumbs, s.thumbLayer, {r.x + u * 2, r.y + u * 2, u * kThumbWidth, u * kThumbHeight},
                            {255, 255, 255, 255}, {0.0f, 0.0f, 1.0f, v});
            }
        }
        // Pass 3: text.
        for (int i = 0; i < count; ++i) {
            const UiRect r = cardRect(l, c, i, scroll_);
            if (r.w <= 0.0f) continue;
            const SlotSummary& s = (*ctx.slots)[static_cast<std::size_t>(list[static_cast<std::size_t>(i)])];
            const float tx = r.x + u * (2 + kThumbWidth + 5);
            const float tw = r.right() - u * 4 - tx;
            const std::string tag = slotTag(s.ref);
            const float tagW = batch.textWidth(tag, c.scale);
            batch.text(r.right() - u * 4 - tagW, r.y + u * 3, tag, c.scale, rgba(Pal::Violet));
            if (s.thumbLayer < 0) {  // no picture: an empty slot, or an older save
                const UiRect thumb{r.x + u * 2, r.y + u * 2, u * kThumbWidth, u * kThumbHeight};
                menu::drawRowText(batch, c, thumb, "?", s.exists ? Pal::Blue : Pal::Dirt, 1);
            }
            if (!s.exists) {
                batch.text(tx, r.y + u * 3, "Empty", c.scale, rgba(Pal::Slate));
                continue;
            }
            if (s.damaged) {
                batch.text(tx, r.y + u * 3, menu::fitText(batch, c, "Damaged save", tw - tagW - u * 4), c.scale, rgba(Pal::Rose));
                continue;
            }
            batch.text(tx, r.y + u * 3, menu::fitText(batch, c, s.name, tw - tagW - u * 4), c.scale, rgba(Pal::Black));
            batch.text(tx, r.y + u * 15, menu::fitText(batch, c, dayTimeText(s.hours) + "   World " + std::to_string(s.seed), tw),
                       c.scale, rgba(Pal::Umber));
            const std::string when = savedAtText(s.savedAt, ctx.now);
            const float whenW = when.empty() ? 0.0f : batch.textWidth(when, c.scale) + u * 4;
            std::string third = s.who;
            if (s.playSeconds > 0.0) third += (third.empty() ? "" : "  ") + playTimeText(s.playSeconds);
            batch.text(tx, r.y + u * 27, menu::fitText(batch, c, third, tw - whenW), c.scale, rgba(Pal::Umber));
            if (!when.empty()) batch.text(r.right() - u * 4 - batch.textWidth(when, c.scale), r.y + u * 27, when, c.scale, rgba(Pal::Slate));
        }
        // A scroll bar when the cards don't fit.
        const int rows = (count + l.columns - 1) / l.columns;
        if (rows > l.visibleRows) {
            const float track = l.grid.h;
            const float thumbH = std::max(u * 6, track * static_cast<float>(l.visibleRows) / static_cast<float>(rows));
            const float t = static_cast<float>(scroll_) / static_cast<float>(rows - l.visibleRows);
            const float x = l.grid.right() + u * 2;
            batch.rect({x, l.grid.y, u * 2, track}, rgba(Pal::Sand));
            batch.rect({x, menu::snap(c, l.grid.y + (track - thumbH) * t), u * 2, menu::snap(c, thumbH)}, rgba(Pal::Umber));
        }
    }

    // Help, buttons.
    std::string help = message_;
    Pal helpColor = Pal::Rose;
    if (help.empty()) {
        helpColor = Pal::Umber;
        if (!ctx.enabled) {
            help = "Saving is off in this test run (--save-dir turns it on).", helpColor = Pal::Rose;
        } else if (mode_ == Mode::Save) {
            help = "Choose a slot to save in.  Esc: back";
        } else {
            help = "Choose a save to load, or start a new game.  Esc: back";
        }
    }
    batch.text(l.help.x + u, l.help.y, menu::fitText(batch, c, help, l.help.w - u * 2), c.scale, rgba(helpColor));
    const int back = count + buttonCount() - 1;
    if (mode_ == Mode::Load) {
        menu::drawButtonFrame(batch, c, l.newGame, focus_ == count && dialog_ == Dialog::None ? Look::Focus : Look::Normal);
        menu::drawButtonLabel(batch, c, l.newGame, "New game", Look::Normal);
    }
    menu::drawButtonFrame(batch, c, l.back, focus_ == back && dialog_ == Dialog::None ? Look::Focus : Look::Normal);
    menu::drawButtonLabel(batch, c, l.back, "Back", Look::Normal);

    // The question.
    if (dialog_ == Dialog::None) return;
    const int kind = dialog_ == Dialog::Save ? 1 : dialog_ == Dialog::Load ? 2 : 3;
    const UiRect box = dialogBox(c, l, kind);
    batch.rect(l.panel, rgba(Pal::Black, 0.25f));
    ui::drawPanel(batch, c, box);
    const SlotSummary* s = ctx.slots && dialogEntry_ >= 0 && dialogEntry_ < static_cast<int>(ctx.slots->size())
                               ? &(*ctx.slots)[static_cast<std::size_t>(dialogEntry_)]
                               : nullptr;
    std::string title, line;
    std::vector<std::string_view> labels;
    if (dialog_ == Dialog::Save && s) {
        title = s->exists ? "Overwrite " + slotTag(s->ref) + "?" : "Save in " + slotTag(s->ref);
        line = s->exists ? "It holds \"" + s->name + "\", " + dayTimeText(s->hours) + "." : "Name this save:";
        labels = {"Save", "Cancel"};
    } else if (dialog_ == Dialog::Load && s) {
        title = "Load \"" + s->name + "\"?";
        line = "Progress since your last save is lost.";
        labels = {"Load", "Cancel"};
    } else {
        title = "New game";
        line = "World seed (one seed, one world):";
        labels = {"Start", "Random", "Cancel"};
    }
    batch.text(box.x + u * 6, box.y + u * 6, menu::fitText(batch, c, title, box.w - u * 12), c.scale, rgba(Pal::Black));
    batch.text(box.x + u * 6, box.y + u * 17, menu::fitText(batch, c, line, box.w - u * 12), c.scale, rgba(Pal::Umber));
    if (typing()) {
        const UiRect f = fieldBox(c, box);
        ui::drawSlot(batch, c, f, ui::SlotLook::Normal);
        const std::string shown = menu::fitText(batch, c, field_, f.w - u * 10);
        const float tw = batch.textWidth(shown, c.scale);
        if (fieldFresh_ && !shown.empty()) batch.rect({f.x + u * 3, f.y + u * 3, tw + u * 2, u * 10}, rgba(Pal::Lavender));  // selected
        batch.text(f.x + u * 4, f.y + u * 4, shown, c.scale, rgba(Pal::Black));
        if (std::fmod(ctx.time, 1.0f) < 0.6f) batch.rect({f.x + u * 5 + tw, f.y + u * 3, u, u * 9}, rgba(Pal::Black));  // the caret
    }
    for (int i = 0; i < static_cast<int>(labels.size()); ++i) {
        const UiRect b = dialogButton(c, box, i, static_cast<int>(labels.size()));
        menu::drawButtonFrame(batch, c, b, dialogChoice_ == i ? Look::Focus : Look::Normal);
        menu::drawButtonLabel(batch, c, b, labels[static_cast<std::size_t>(i)], Look::Normal);
    }
}

}  // namespace rpg
