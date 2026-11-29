#include "game/menu/options_screen.h"

#include <algorithm>
#include <cmath>

#include "engine/platform/input.h"
#include "engine/ui/font.h"
#include "game/menu/menu_style.h"

namespace rpg {
namespace {

using engine::UiRect;
using menu::Look;
using ui::rgba;

constexpr int kMaxWidth = 330;
constexpr int kMaxHeight = 232;
constexpr int kTabHeight = 14;
constexpr int kHelpLines = 2;
constexpr int kLine = 11;
constexpr int kValueWidth = 112;
constexpr int kCellWidth = 72;
constexpr int kTabs = static_cast<int>(OptionsTab::Count);

std::string slotWord(int slot) {
    return slot == 0 ? "first key" : "second key";
}

// The conflict question's Swap, Replace and Cancel buttons, centered under its text.
UiRect conflictButton(const ui::Canvas& c, const OptionsScreen::Layout& l, int i) {
    const float u = c.px(1.0f);
    const float bw = u * 64, gap = u * 6;
    const float bx = menu::snap(c, l.panel.x + (l.panel.w - (3 * bw + 2 * gap)) * 0.5f);
    return {bx + static_cast<float>(i) * (bw + gap), menu::snap(c, l.panel.y + l.panel.h * 0.5f + u * 10), bw,
            u * menu::kButtonHeight};
}

}  // namespace

// --- layout -----------------------------------------------------------------------------------------

OptionsScreen::Layout OptionsScreen::layout(const ui::Canvas& canvas) {
    Layout l;
    const int w = std::min(kMaxWidth, canvas.width() - 16);
    const int h = std::min(kMaxHeight, canvas.height() - 8);
    const int x = (canvas.width() - w) / 2, y = (canvas.height() - h) / 2;
    l.panel = canvas.rect(x, y, w, h);
    const int inner = w - 2 * ui::kPad;
    const int tabY = y + ui::kPad + 12;
    const int tabW = (inner - (kTabs - 1) * 2) / kTabs;
    for (int i = 0; i < kTabs; ++i) {
        l.tabs[static_cast<std::size_t>(i)] = canvas.rect(x + ui::kPad + i * (tabW + 2), tabY, tabW, kTabHeight);
    }
    const int bodyY = tabY + kTabHeight + 4;
    const int buttonsY = y + h - ui::kPad - menu::kButtonHeight;
    const int helpY = buttonsY - 4 - kHelpLines * kLine;
    const int bodyH = helpY - 4 - bodyY;
    l.visibleRows = std::max(1, bodyH / menu::kRowHeight);
    l.body = canvas.rect(x + ui::kPad, bodyY, inner, l.visibleRows * menu::kRowHeight);
    l.help = canvas.rect(x + ui::kPad, helpY, inner, kHelpLines * kLine);
    l.reset = canvas.rect(x + ui::kPad, buttonsY, 110, menu::kButtonHeight);
    l.back = canvas.rect(x + w - ui::kPad - 70, buttonsY, 70, menu::kButtonHeight);
    return l;
}

const std::vector<OptionsScreen::ControlRow>& OptionsScreen::controlRows() {
    static const std::vector<ControlRow> rows = [] {
        std::vector<ControlRow> out;
        std::string_view group;
        for (std::size_t i = 0; i < kActionCount; ++i) {
            const ActionInfo& info = actionInfo(static_cast<Action>(i));
            if (info.group != group) {
                group = info.group;
                out.push_back({true, info.group, Action::Count});
            }
            out.push_back({false, info.name, static_cast<Action>(i)});
        }
        return out;
    }();
    return rows;
}

UiRect OptionsScreen::valueBox(const ui::Canvas& canvas, UiRect row) {
    const float u = canvas.px(1.0f);
    return {row.right() - u * kValueWidth, row.y + u, u * kValueWidth, row.h - 2 * u};
}

UiRect OptionsScreen::cellBox(const ui::Canvas& canvas, UiRect row, int slot) {
    const float u = canvas.px(1.0f);
    const float x = row.right() - u * (kCellWidth * (2 - slot) + 4 * (1 - slot));
    return {x, row.y + u, u * kCellWidth, row.h - 2 * u};
}

// --- state ------------------------------------------------------------------------------------------

void OptionsScreen::open(OptionsTab tab) {
    tab_ = tab;
    focus_ = -1;
    column_ = 0;
    scroll_ = 0;
    capturing_ = false;
    conflict_.reset();
    message_.clear();
    lastMouse_ = {-1.0f, -1.0f};
}

int OptionsScreen::rowCount() const {
    return tab_ == OptionsTab::Controls ? static_cast<int>(controlRows().size())
                                        : static_cast<int>(settingsOn(tab_).size());
}

bool OptionsScreen::rowFocusable(int row) const {
    if (row < 0 || row >= rowCount()) return false;
    return tab_ != OptionsTab::Controls || !controlRows()[static_cast<std::size_t>(row)].heading;
}

void OptionsScreen::moveFocus(int dy) {
    const int rows = rowCount();
    int f = focus_;
    do {
        f += dy;
    } while (f >= 0 && f < rows && !rowFocusable(f));
    focus_ = std::clamp(f, -1, rows);
    if (focus_ == rows) column_ = std::min(column_, 1);
}

void OptionsScreen::keepVisible(const Layout& l) {
    if (focus_ < 0 || focus_ >= rowCount()) return;
    int top = focus_;
    if (tab_ == OptionsTab::Controls && top > 0 && controlRows()[static_cast<std::size_t>(top - 1)].heading) --top;
    if (top < scroll_) scroll_ = top;
    if (focus_ >= scroll_ + l.visibleRows) scroll_ = focus_ - l.visibleRows + 1;
    scroll_ = std::clamp(scroll_, 0, std::max(0, rowCount() - l.visibleRows));
}

UiRect OptionsScreen::rowRect(const Layout& l, int row) const {
    const int i = row - scroll_;
    if (i < 0 || i >= l.visibleRows) return {};
    const float h = l.body.h / static_cast<float>(l.visibleRows);
    return {l.body.x, l.body.y + h * static_cast<float>(i), l.body.w, h};
}

void OptionsScreen::say(std::string text, Pal color) {
    message_ = std::move(text);
    messageColor_ = color;
}

void OptionsScreen::beginCapture(Action action, int slot) {
    tab_ = OptionsTab::Controls;
    for (std::size_t i = 0; i < controlRows().size(); ++i) {
        if (!controlRows()[i].heading && controlRows()[i].action == action) focus_ = static_cast<int>(i);
    }
    column_ = slot;
    capturing_ = !Bindings::locked(action, slot);
    captureAction_ = action;
    captureSlot_ = slot;
    captureTicks_ = 0;
    message_.clear();
}

OptionsScreen::Result OptionsScreen::finishCapture(GameSettings& settings, Binding binding) {
    Bindings& b = settings.bindings;
    const std::string name = bindingName(binding);
    if (reservedBinding(binding)) {
        say(name + " is kept for the game's own keys: try another", Pal::Rose);
        return Result::None;
    }
    capturing_ = false;
    const std::string action(actionInfo(captureAction_).name);
    if (b.get(captureAction_, captureSlot_) == binding) {
        say(action + " keeps " + name, Pal::Umber);
        return Result::None;
    }
    const std::optional<Bindings::Use> other = b.find(binding, Bindings::Use{captureAction_, captureSlot_});
    if (other && other->action != captureAction_) {
        conflict_ = Conflict{captureAction_, captureSlot_, binding, *other, 0};
        message_.clear();
        return Result::None;
    }
    b.rebind(captureAction_, captureSlot_, binding, Bindings::Resolve::Swap);
    say(action + ": " + b.label(captureAction_), Pal::Forest);
    return Result::Changed;
}

// --- input ------------------------------------------------------------------------------------------

OptionsScreen::Result OptionsScreen::handleInput(const engine::Input& input, GameSettings& settings, const Context& ctx) {
    const Layout l = layout(ctx.canvas);
    const engine::Vec2 m = ctx.mouse;
    const bool click = input.mousePressed(engine::MouseButton::Left);

    // Waiting for a key: the first key or button pressed after the tick it started in.
    if (capturing_) {
        if (++captureTicks_ <= 1) return Result::None;
        if (input.pressed(engine::Key::Escape)) {
            capturing_ = false;
            say("Unchanged", Pal::Umber);
            return Result::None;
        }
        if (const std::optional<engine::Key> key = input.firstPressedKey()) return finishCapture(settings, Binding::key(*key));
        if (const std::optional<engine::MouseButton> button = input.firstPressedButton()) {
            return finishCapture(settings, Binding::mouse(*button));
        }
        return Result::None;
    }

    // A key another action has: swap, replace or cancel.
    if (conflict_) {
        const menu::Nav nav = menu::readNav(input);
        Conflict& c = *conflict_;
        int hovered = -1;
        for (int i = 0; i < 3; ++i) {
            if (conflictButton(ctx.canvas, l, i).contains(m.x, m.y)) hovered = i;
        }
        if ((m.x != lastMouse_.x || m.y != lastMouse_.y) && hovered >= 0) c.choice = hovered;
        lastMouse_ = m;
        if (nav.dx != 0) c.choice = std::clamp(c.choice + nav.dx, 0, 2);
        int chosen = -1;
        if (nav.back) chosen = 2;
        if (nav.choose) chosen = c.choice;
        if (click && hovered >= 0) chosen = hovered;
        if (chosen < 0) return Result::None;
        const Conflict done = c;
        conflict_.reset();
        if (chosen == 2) {
            say("Unchanged", Pal::Umber);
            return Result::None;
        }
        Bindings& b = settings.bindings;
        const std::string mine(actionInfo(done.action).name), theirs(actionInfo(done.other.action).name);
        b.rebind(done.action, done.slot, done.binding, chosen == 0 ? Bindings::Resolve::Swap : Bindings::Resolve::Clear);
        say(mine + ": " + b.label(done.action) + ".  " + theirs + ": " + b.label(done.other.action), Pal::Forest);
        return Result::Changed;
    }

    const menu::Nav nav = menu::readNav(input);
    if (nav.back) return Result::Back;
    const int rows = rowCount();
    Result result = Result::None;

    // Tabs: Tab cycles, Left/Right on the tab bar, clicks.
    const auto switchTab = [&](int to) {
        tab_ = static_cast<OptionsTab>((to + kTabs) % kTabs);
        scroll_ = 0;
        column_ = 0;
        message_.clear();
        if (focus_ >= 0) focus_ = 0;
        if (focus_ >= 0) moveFocus(0);
        if (focus_ >= 0 && !rowFocusable(focus_)) moveFocus(1);
    };
    if (nav.tab) switchTab(static_cast<int>(tab_) + (input.shiftDown() ? -1 : 1));
    for (int i = 0; i < kTabs; ++i) {
        if (click && l.tabs[static_cast<std::size_t>(i)].contains(m.x, m.y)) {
            switchTab(i);
            focus_ = -1;
        }
    }

    // The wheel scrolls the rows.
    if (input.wheel() != 0.0f && l.body.contains(m.x, m.y)) {
        scroll_ = std::clamp(scroll_ - static_cast<int>(std::round(input.wheel() * 2.0f)), 0,
                             std::max(0, rowCount() - l.visibleRows));
    }

    // The pointer: hovering a row (or a button) takes the focus when it moves.
    const bool moved = m.x != lastMouse_.x || m.y != lastMouse_.y;
    lastMouse_ = m;
    int hoveredRow = -1;
    for (int r = scroll_; r < std::min(rowCount(), scroll_ + l.visibleRows); ++r) {
        if (rowFocusable(r) && rowRect(l, r).contains(m.x, m.y)) hoveredRow = r;
    }
    const bool overReset = l.reset.contains(m.x, m.y), overBack = l.back.contains(m.x, m.y);
    if (moved) {
        if (hoveredRow >= 0) focus_ = hoveredRow;
        if (overReset || overBack) {
            focus_ = rows;
            column_ = overBack ? 1 : 0;
        }
        if (tab_ == OptionsTab::Controls && hoveredRow >= 0) {
            const UiRect row = rowRect(l, hoveredRow);
            for (int s = 0; s < kBindingSlots; ++s) {
                if (cellBox(ctx.canvas, row, s).contains(m.x, m.y)) column_ = s;
            }
        }
    }

    // Keys: move, change.
    if (nav.dy != 0) {
        const int before = focus_;
        moveFocus(nav.dy);
        if (focus_ != before) message_.clear();
        if (focus_ >= 0 && focus_ < rows && tab_ == OptionsTab::Controls) column_ = std::min(column_, 1);
        keepVisible(l);
    }
    if (nav.dx != 0) {
        if (focus_ < 0) {
            switchTab(static_cast<int>(tab_) + nav.dx);
            focus_ = -1;
        } else if (focus_ >= rows) {
            column_ = std::clamp(column_ + nav.dx, 0, 1);
        } else if (tab_ == OptionsTab::Controls) {
            column_ = std::clamp(column_ + nav.dx, 0, kBindingSlots - 1);
        } else if (stepSetting(settings, settingsOn(tab_)[static_cast<std::size_t>(focus_)], nav.dx, ctx.fitScale)) {
            result = Result::Changed;
        }
    }

    // Choosing: Enter / Space on the focus, or a click.
    const auto activateRow = [&](int row, int direction, std::optional<int> slot) {
        if (tab_ == OptionsTab::Controls) {
            const Action a = controlRows()[static_cast<std::size_t>(row)].action;
            const int s = slot.value_or(column_);
            if (Bindings::locked(a, s)) {
                say("Esc always opens the pause menu: give it a second key instead", Pal::Umber);
                return;
            }
            beginCapture(a, s);
            return;
        }
        if (stepSetting(settings, settingsOn(tab_)[static_cast<std::size_t>(row)], direction, ctx.fitScale)) {
            result = Result::Changed;
        }
    };
    if (nav.clear && tab_ == OptionsTab::Controls && focus_ >= 0 && focus_ < rows) {
        const Action a = controlRows()[static_cast<std::size_t>(focus_)].action;
        if (!Bindings::locked(a, column_) && !settings.bindings.get(a, column_).empty()) {
            settings.bindings.clear(a, column_);
            say(std::string(actionInfo(a).name) + ": " + settings.bindings.label(a), Pal::Forest);
            result = Result::Changed;
        }
    }
    const auto resetTabNow = [&] {
        resetTab(settings, tab_);
        say(std::string(tabName(tab_)) + " back to the defaults", Pal::Forest);
        result = Result::Changed;
    };
    if (nav.choose) {
        if (focus_ < 0) {
            focus_ = 0;
            if (!rowFocusable(focus_)) moveFocus(1);
        } else if (focus_ >= rows) {
            if (column_ == 1) return Result::Back;
            resetTabNow();
        } else {
            activateRow(focus_, 1, std::nullopt);
        }
    }
    if (click) {
        if (l.back.contains(m.x, m.y)) return Result::Back;
        if (l.reset.contains(m.x, m.y)) resetTabNow();
        if (hoveredRow >= 0) {
            focus_ = hoveredRow;
            const UiRect row = rowRect(l, hoveredRow);
            if (tab_ == OptionsTab::Controls) {
                for (int s = 0; s < kBindingSlots; ++s) {
                    if (cellBox(ctx.canvas, row, s).contains(m.x, m.y)) {
                        column_ = s;
                        activateRow(hoveredRow, 1, s);
                    }
                }
            } else {
                const UiRect box = valueBox(ctx.canvas, row);
                if (box.contains(m.x, m.y)) activateRow(hoveredRow, m.x < box.x + box.w * 0.5f ? -1 : 1, std::nullopt);
            }
        }
    }
    return result;
}

// --- drawing ----------------------------------------------------------------------------------------

void OptionsScreen::draw(engine::UiBatch& batch, const GameSettings& settings, const Context& ctx) const {
    const ui::Canvas& c = ctx.canvas;
    const Layout l = layout(c);
    const float u = c.px(1.0f);
    const int rows = rowCount();
    const bool blink = std::fmod(ctx.time, 0.8f) < 0.5f;

    ui::drawPanel(batch, c, l.panel);
    batch.text(l.panel.x + u * (ui::kPad + 1), l.panel.y + u * (ui::kPad - 1), "Options", c.scale, rgba(Pal::Black));
    // Tabs: the open one in Mint, the keyboard's in Butter.
    for (int i = 0; i < kTabs; ++i) {
        const bool open = static_cast<int>(tab_) == i;
        menu::drawButtonFrame(batch, c, l.tabs[static_cast<std::size_t>(i)],
                              open ? (focus_ < 0 ? Look::Focus : Look::Active) : Look::Normal);
        menu::drawButtonLabel(batch, c, l.tabs[static_cast<std::size_t>(i)], tabName(static_cast<OptionsTab>(i)), Look::Normal);
    }

    // Rows.
    const std::vector<std::pair<Bindings::Use, Bindings::Use>> clashes =
        tab_ == OptionsTab::Controls ? settings.bindings.conflicts() : std::vector<std::pair<Bindings::Use, Bindings::Use>>{};
    const auto clashing = [&](Action a, int s) {
        for (const auto& [x, y] : clashes) {
            if ((x.action == a && x.slot == s) || (y.action == a && y.slot == s)) return true;
        }
        return false;
    };
    for (int r = scroll_; r < std::min(rows, scroll_ + l.visibleRows); ++r) {
        const UiRect row = rowRect(l, r);
        const bool focused = r == focus_;
        if (tab_ == OptionsTab::Controls) {
            const ControlRow& cr = controlRows()[static_cast<std::size_t>(r)];
            if (cr.heading) {
                menu::drawRowText(batch, c, row, cr.text, Pal::Violet);
                batch.rect({row.x + batch.textWidth(cr.text, c.scale) + u * 6, row.y + row.h * 0.5f, row.w * 0.3f, u},
                           rgba(Pal::Sand));
                continue;
            }
            if (focused) batch.rect(row, rgba(Pal::PeachLight));
            menu::drawRowText(batch, c, row, cr.text, Pal::Black);
            for (int s = 0; s < kBindingSlots; ++s) {
                const UiRect cell = cellBox(c, row, s);
                const bool here = focused && column_ == s;
                const bool waiting = capturing_ && captureAction_ == cr.action && captureSlot_ == s;
                const bool locked = Bindings::locked(cr.action, s);
                Look look = locked ? Look::Disabled : Look::Normal;
                if (here) look = Look::Focus;
                if (waiting) look = blink ? Look::Focus : Look::Hover;
                menu::drawButtonFrame(batch, c, cell, look);
                const Binding b = settings.bindings.get(cr.action, s);
                std::string text = waiting ? std::string("Press a key") : bindingName(b);
                Pal color = locked ? Pal::Slate : (clashing(cr.action, s) ? Pal::Rose : Pal::Black);
                if (!waiting && text.empty()) text = "-", color = Pal::Stone;
                menu::drawRowText(batch, c, cell, menu::fitText(batch, c, text, cell.w - u * 4), waiting ? Pal::Violet : color, 1);
            }
        } else {
            const Setting s = settingsOn(tab_)[static_cast<std::size_t>(r)];
            if (focused) batch.rect(row, rgba(Pal::PeachLight));
            menu::drawRowText(batch, c, row, settingLabel(s), Pal::Black);
            const UiRect box = valueBox(c, row);
            menu::drawButtonFrame(batch, c, box, focused ? Look::Focus : Look::Normal);
            menu::drawRowText(batch, c, box, "<", Pal::Umber, 0);
            menu::drawRowText(batch, c, box, ">", Pal::Umber, 2);
            menu::drawRowText(batch, c, box, settingValue(settings, s, ctx.fitScale), Pal::Black, 1);
        }
    }
    // A scroll bar when the rows don't fit.
    if (rows > l.visibleRows) {
        const float track = l.body.h;
        const float thumb = std::max(u * 6, track * static_cast<float>(l.visibleRows) / static_cast<float>(rows));
        const float t = static_cast<float>(scroll_) / static_cast<float>(rows - l.visibleRows);
        const float x = l.body.right() + u * 2;
        batch.rect({x, l.body.y, u * 2, track}, rgba(Pal::Sand));
        batch.rect({x, menu::snap(c, l.body.y + (track - thumb) * t), u * 2, menu::snap(c, thumb)}, rgba(Pal::Umber));
    }

    // Help: what's waiting, what just happened, or what the focus is.
    batch.rect({l.help.x, l.help.y - u * 2, l.help.w, u}, rgba(Pal::Sand));
    std::string help;
    Pal helpColor = Pal::Umber;
    if (capturing_) {
        help = "Press a key or mouse button for " + std::string(actionInfo(captureAction_).name) + " (" +
               slotWord(captureSlot_) + "). Esc cancels.";
        helpColor = Pal::Violet;
        if (!message_.empty()) help = message_, helpColor = messageColor_;
    } else if (!message_.empty()) {
        help = message_;
        helpColor = messageColor_;
    } else if (focus_ < 0) {
        help = "Left / Right or Tab: switch tabs. Down: the settings. Esc: back.";
    } else if (focus_ >= rows) {
        help = column_ == 0 ? "Puts every " + std::string(tabName(tab_)) + " setting back to its default."
                            : "Back to the pause menu (changes are saved already).";
    } else if (tab_ == OptionsTab::Controls) {
        help = "Enter or click: change.  Backspace: clear.  A key in Rose is on two actions.";
    } else {
        help = settingHelp(settingsOn(tab_)[static_cast<std::size_t>(focus_)]);
    }
    float hy = l.help.y;
    for (const std::string& line : engine::wrapText(batch.font(), help, static_cast<int>(l.help.w / u) - 2)) {
        if (hy >= l.help.bottom()) break;
        batch.text(l.help.x + u, hy, line, c.scale, rgba(helpColor));
        hy += u * kLine;
    }

    // Buttons.
    menu::drawButtonFrame(batch, c, l.reset, focus_ >= rows && column_ == 0 ? Look::Focus : Look::Normal);
    menu::drawButtonFrame(batch, c, l.back, focus_ >= rows && column_ == 1 ? Look::Focus : Look::Normal);
    menu::drawButtonLabel(batch, c, l.reset, "Reset to defaults", Look::Normal);
    menu::drawButtonLabel(batch, c, l.back, "Back", Look::Normal);

    // The conflict question over everything.
    if (conflict_) {
        const Conflict& k = *conflict_;
        const float w = std::min(l.panel.w - u * 16, u * 290);
        const UiRect box{menu::snap(c, l.panel.x + (l.panel.w - w) * 0.5f), menu::snap(c, l.panel.y + l.panel.h * 0.5f - u * 34), w,
                         u * 70};
        batch.rect({l.panel.x, l.panel.y, l.panel.w, l.panel.h}, rgba(Pal::Black, 0.25f));
        ui::drawPanel(batch, c, box);
        const std::string key = bindingName(k.binding);
        const std::string theirs(actionInfo(k.other.action).name);
        const std::string old = bindingName(settings.bindings.get(k.action, k.slot));
        const std::string lines[] = {
            key + " is already " + theirs + "'s " + slotWord(k.other.slot) + ".",
            old.empty() ? "Swap: " + theirs + " is left without it." : "Swap: " + theirs + " gets " + old + " instead.",
            "Replace: " + theirs + " loses " + key + ".",
        };
        for (int i = 0; i < 3; ++i) {
            batch.text(box.x + u * 6, box.y + u * static_cast<float>(5 + 11 * i), menu::fitText(batch, c, lines[i], box.w - u * 12),
                       c.scale, rgba(i == 0 ? Pal::Black : Pal::Umber));
        }
        static constexpr std::string_view kChoices[] = {"Swap", "Replace", "Cancel"};
        for (int i = 0; i < 3; ++i) {
            const UiRect b = conflictButton(c, l, i);
            menu::drawButtonFrame(batch, c, b, k.choice == i ? Look::Focus : Look::Normal);
            menu::drawButtonLabel(batch, c, b, kChoices[i], Look::Normal);
        }
    }
}

}  // namespace rpg
