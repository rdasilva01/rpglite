#include "game/ui/hud.h"

#include <algorithm>
#include <cmath>

#include "engine/math/scalar.h"
#include "game/items/items.h"

namespace rpg {
namespace {

using engine::UiRect;
using ui::rgba;

constexpr int kMaxToasts = 5;
constexpr float kToastMergeSeconds = 2.0f;
constexpr float kToastFade = 0.5f;
constexpr float kHandNameSeconds = 2.0f;
constexpr float kTrailHoldSeconds = 0.5f;
constexpr float kTrailSpeed = 0.6f;  // of max health per second
constexpr int kHealthBarWidth = 72;
constexpr int kHealthBarHeight = 7;
constexpr int kSideBarWidth = 60;  // stamina and mana
constexpr int kSideBarHeight = 5;

float fadeFor(float age, float life) {
    return engine::clamp((life - age) / kToastFade, 0.0f, 1.0f);
}

}  // namespace

std::optional<engine::Vec2> projectToScreen(const engine::Mat4& viewProj, engine::Vec3 point, int pixelWidth,
                                            int pixelHeight) {
    const engine::Vec4 clip = viewProj * engine::Vec4{point.x, point.y, point.z, 1.0f};
    if (clip.w <= 0.05f) return std::nullopt;
    const float x = clip.x / clip.w, y = clip.y / clip.w;
    return engine::Vec2{(x * 0.5f + 0.5f) * static_cast<float>(pixelWidth),
                        (0.5f - y * 0.5f) * static_cast<float>(pixelHeight)};
}

void Hud::setHealth(float current, float max) {
    maxHealth_ = std::max(max, 1.0f);
    current = engine::clamp(current, 0.0f, maxHealth_);
    if (current < health_) {
        trail_ = std::max(trail_, health_);
        trailHold_ = kTrailHoldSeconds;
    }
    health_ = current;
    trail_ = std::max(trail_, health_);
}

void Hud::setStamina(float current, float max, bool exhausted) {
    maxStamina_ = std::max(max, 1.0f);
    stamina_ = engine::clamp(current, 0.0f, maxStamina_);
    exhausted_ = exhausted;
}

void Hud::setMana(float current, float max, bool manaInUse) {
    maxMana_ = std::max(max, 1.0f);
    mana_ = engine::clamp(current, 0.0f, maxMana_);
    manaInUse_ = manaInUse;
}

void Hud::toast(std::string text, std::string iconItem, Pal textColor) {
    toasts_.push_back({std::move(text), std::move(iconItem), textColor, {}, 0, 0.0f});
    if (toasts_.size() > kMaxToasts) toasts_.erase(toasts_.begin());
}

void Hud::itemToast(std::string_view item, int count, const ItemDb& db, int quality) {
    const std::string key = quality == 0 ? std::string(item) : std::string(item) + "@" + std::to_string(quality);
    const std::string name = db.displayName(item, quality);
    for (Toast& t : toasts_) {
        if (t.item == key && t.age < kToastMergeSeconds) {
            t.count += count;
            t.text = "+" + std::to_string(t.count) + " " + name;
            t.age = 0.0f;
            return;
        }
    }
    toast("+" + std::to_string(count) + " " + name, std::string(item),
          quality == 0 ? Pal::Black : db.quality(quality).color);
    toasts_.back().item = key;
    toasts_.back().count = count;
}

void Hud::xpToast(std::string_view skill, std::string_view name, float xp, std::string icon) {
    const std::string key = "xp:" + std::string(skill);
    const auto text = [&](float total) {
        return "+" + std::to_string(std::max(1, static_cast<int>(std::lround(total)))) + " " + std::string(name);
    };
    for (Toast& t : toasts_) {
        if (t.item == key && t.age < kToastMergeSeconds) {
            t.value += xp;
            t.text = text(t.value);
            t.age = 0.0f;
            return;
        }
    }
    toast(text(xp), std::move(icon), Pal::Violet);
    toasts_.back().item = key;
    toasts_.back().value = xp;
}

void Hud::coinToast(int delta) {
    if (delta == 0) return;
    coinGlint_ = 1.0f;
    const auto text = [](int total) {
        const int n = total < 0 ? -total : total;
        return (total < 0 ? "-" : "+") + std::to_string(n) + (n == 1 ? " coin" : " coins");
    };
    for (Toast& t : toasts_) {
        if (t.item == "coins" && t.age < kToastMergeSeconds) {
            t.count += delta;
            t.text = text(t.count);
            t.color = t.count < 0 ? Pal::Umber : Pal::Forest;
            t.age = 0.0f;
            return;
        }
    }
    toast(text(delta), "coin", delta < 0 ? Pal::Umber : Pal::Forest);
    toasts_.back().item = "coins";
    toasts_.back().count = delta;
}

void Hud::tick(float dt, const PlayerInventory& inventory) {
    coinGlint_ = std::max(0.0f, coinGlint_ - 2.0f * dt);
    for (Toast& t : toasts_) t.age += dt;
    std::erase_if(toasts_, [](const Toast& t) { return t.age >= kToastSeconds; });

    clock_ = std::fmod(clock_ + dt, 60.0f);
    const auto fade = [&](float& shown, bool show) {
        shown = engine::clamp(shown + (show ? 6.0f : -2.0f) * dt, 0.0f, 1.0f);
    };
    fade(staminaShown_, stamina_ < maxStamina_ - 0.01f || exhausted_);
    fade(manaShown_, mana_ < maxMana_ - 0.01f || manaInUse_);

    if (trailHold_ > 0.0f) {
        trailHold_ -= dt;
    } else {
        trail_ = std::max(health_, trail_ - kTrailSpeed * maxHealth_ * dt);
    }

    const ItemStack& hand = inventory.selectedStack();
    const std::string item = hand.empty() ? std::string() : hand.item;
    const int quality = hand.empty() ? 0 : hand.quality;
    if (inventory.selected != handSlot_ || item != handItem_ || quality != handQuality_) {
        handSlot_ = inventory.selected;
        handItem_ = item;
        handQuality_ = quality;
        handAge_ = 0.0f;
    } else {
        handAge_ += dt;
    }
}

void Hud::draw(engine::UiBatch& batch, const ui::Canvas& canvas, const View& view) const {
    const int s = canvas.scale;
    const float u = canvas.px(1.0f);
    const engine::BitmapFont& font = batch.font();
    const engine::TextureArray* icons = &view.items.icons();

    // Everything is added in three passes (frames, icons, text), so the whole HUD takes
    // only a few draw calls. Collect what each pass needs first.
    struct Label {
        float x, y;
        std::string text;
        engine::Rgba8 color;
        bool outlined;
    };
    struct Icon {
        UiRect r;
        int layer;
        float alpha;
    };
    std::vector<Label> labels;
    std::vector<Icon> iconList;
    std::optional<Label> finisherLabel;  // drawn at its own (popping) scale
    int finisherScale = s;

    // --- hotbar and health -------------------------------------------------------------
    if (view.showHotbar) {
        for (int i = 0; i < ui::kHotbarSlots; ++i) {
            const UiRect r = ui::hotbarSlot(canvas, i);
            ui::drawSlot(batch, canvas, r, i == view.inventory.selected ? ui::SlotLook::Selected : ui::SlotLook::Normal);
        }
        // Health: a heart and a bar above the hotbar's left end.
        const int hx = ui::hotbarX(canvas), hy = ui::hotbarY(canvas) - 6 - kHealthBarHeight;
        const UiRect bar = canvas.rect(hx + 10, hy, kHealthBarWidth, kHealthBarHeight);
        batch.panel(bar, rgba(Pal::PinkLight), rgba(Pal::Black), u);
        const UiRect inner = bar.inset(u);
        const float trailW = std::round(inner.w * trail_ / maxHealth_ / u) * u;
        const float healthW = std::round(inner.w * health_ / maxHealth_ / u) * u;
        batch.rect({inner.x, inner.y, trailW, inner.h}, rgba(Pal::Cream));
        batch.rect({inner.x, inner.y, healthW, inner.h}, rgba(Pal::Rose));
        batch.rect({inner.x, inner.y, healthW, u}, rgba(Pal::Pink));  // highlight
        labels.push_back({canvas.px(static_cast<float>(hx)), canvas.px(static_cast<float>(hy - 1)),
                          std::string(1, engine::kHeartChar), rgba(Pal::Rose), true});

        // Stamina and mana: thinner bars mirrored on the right, their icons outside them.
        const int rightEnd = hx + ui::hotbarWidth();
        int by = hy + 1;
        const auto sideBar = [&](float shown, float value, float max, Pal fill, Pal light, Pal back, char icon,
                             Pal iconColor) {
            if (shown <= 0.0f) return;
            const UiRect r = canvas.rect(rightEnd - 10 - kSideBarWidth, by, kSideBarWidth, kSideBarHeight);
            batch.panel(r, rgba(back, shown), rgba(Pal::Black, shown), u);
            const UiRect in = r.inset(u);
            const float w = std::round(in.w * value / max / u) * u;
            batch.rect({in.x, in.y, w, in.h}, rgba(fill, shown));
            batch.rect({in.x, in.y, w, u}, rgba(light, shown));
            labels.push_back({canvas.px(static_cast<float>(rightEnd - 8)), canvas.px(static_cast<float>(by - 1)),
                              std::string(1, icon), rgba(iconColor, shown), true});
            by -= kSideBarHeight + 4;
        };
        const bool blink = exhausted_ && std::fmod(clock_, 0.5f) < 0.25f;
        sideBar(staminaShown_, stamina_, maxStamina_, blink ? Pal::Rose : Pal::Grass, blink ? Pal::Pink : Pal::MintLight,
            Pal::Cream, engine::kStaminaChar, exhausted_ ? Pal::Rose : Pal::Grass);
        sideBar(manaShown_, mana_, maxMana_, Pal::Lavender, Pal::LavenderLight, Pal::Cream, engine::kManaChar,
            Pal::Lavender);

        // The combo indicator: three pips centered above the bars (light: a small Sky
        // square, heavy: a bigger Peach one, a finisher: all Yellow), and the finisher's name.
        const bool comboShown = !view.combo.empty() && view.comboOpen > 0.0f;
        const int pipY = hy - 10;  // the pips' middle row
        if (comboShown) {
            const float a = engine::clamp(view.comboOpen * 3.0f, 0.0f, 1.0f);
            const bool finished = view.combo.size() >= 3;
            const int cx = ui::hotbarX(canvas) + ui::hotbarWidth() / 2;
            for (int i = 0; i < 3; ++i) {
                const int px = cx + (i - 1) * 10;
                if (i >= static_cast<int>(view.combo.size())) {  // still open: a hollow pip
                    const UiRect r = canvas.rect(px - 2, pipY - 2, 5, 5);
                    batch.panel(r, rgba(Pal::Cream, 0.35f * a), rgba(Pal::Black, 0.6f * a), u);
                    continue;
                }
                const bool heavy = view.combo[static_cast<std::size_t>(i)] == 'H';
                const int half = heavy ? 3 : 2;
                const UiRect r = canvas.rect(px - half, pipY - half, 2 * half + 1, 2 * half + 1);
                const Pal fill = finished ? Pal::Yellow : (heavy ? Pal::Peach : Pal::Sky);
                const Pal light = finished ? Pal::Butter : (heavy ? Pal::PeachLight : Pal::SkyLight);
                batch.panel(r, rgba(fill, a), rgba(Pal::Black, a), u);
                const UiRect in = r.inset(u);
                batch.rect({in.x, in.y, in.w, u}, rgba(light, a));
            }
        }
        if (!view.finisher.empty() && view.finisherAge < kFinisherSeconds) {
            // Pops in a size bigger for a moment, rises a little and fades.
            const int ts = view.finisherAge < 0.08f ? s + 1 : s;
            const std::string text = view.finisher + "!";
            const float w = batch.textWidth(text, ts);
            const float rise = std::min(4.0f, std::floor(view.finisherAge * 10.0f));
            const float y = canvas.px(static_cast<float>(pipY - 15) - rise) - (ts > s ? u * 2 : 0.0f);
            const float alpha = engine::clamp((kFinisherSeconds - view.finisherAge) / 0.4f, 0.0f, 1.0f);
            const float x = std::round((static_cast<float>(canvas.pixelWidth) - w) / (2.0f * u)) * u;
            finisherLabel = Label{x, std::round(y / u) * u, text, rgba(Pal::Yellow, alpha), true};
            finisherScale = ts;
        }
        // The item's name and the hint go above the pips, and above a finisher's name.
        const int lift = finisherLabel ? 24 : (comboShown ? 10 : 0);

        // The item in hand, named for a moment after it changes.
        if (!handItem_.empty() && handAge_ < kHandNameSeconds && view.showItemName) {
            const std::string name = view.items.db().displayName(handItem_, handQuality_);
            const float w = batch.textWidth(name, s);
            const float alpha = fadeFor(handAge_, kHandNameSeconds);
            labels.push_back({std::round((static_cast<float>(canvas.pixelWidth) - w) / (2.0f * u)) * u,
                              canvas.px(static_cast<float>(hy - 14 - lift)), name, rgba(Pal::Cream, alpha), true});
        }
        // What the item in hand does now ("LMB place  RMB turn"), above its name.
        if (!view.hint.empty()) {
            const float w = batch.textWidth(view.hint, s);
            labels.push_back({std::round((static_cast<float>(canvas.pixelWidth) - w) / (2.0f * u)) * u,
                              canvas.px(static_cast<float>(hy - 26 - lift)), view.hint, rgba(view.hintColor), true});
        }
        // The wallet, left of the hotbar: the count and a coin, glinting when it changes.
        if (view.coins >= 0) {
            const std::string count = std::to_string(view.coins);
            const float coinX = canvas.px(static_cast<float>(hx - 4 - ui::kCoinSize));
            const float y = canvas.px(static_cast<float>(ui::hotbarY(canvas) + 7));
            ui::drawCoin(batch, canvas, coinX, y);
            labels.push_back({coinX - u * 3 - batch.textWidth(count, s), y, count,
                              rgba(coinGlint_ > 0.0f ? Pal::Yellow : Pal::Cream), true});
        }
        for (int i = 0; i < ui::kHotbarSlots; ++i) {
            const ItemStack& stack = view.inventory.slots[i];
            if (stack.empty()) continue;
            const UiRect r = ui::hotbarSlot(canvas, i);
            iconList.push_back({{r.x + u * ui::kIconInset, r.y + u * ui::kIconInset, u * kIconSize, u * kIconSize},
                                view.items.db().iconLayer(stack.item), 1.0f});
        }
    }

    // --- interaction prompt: [E|Pick up Stick] ------------------------------------------
    // Drawn one UI scale smaller than the rest (ui::Canvas::compact), so it reads at a
    // glance without covering what it's about: a slim Cream tag whose left end is the key,
    // and under it the hold action with how long E has been held, when there is one.
    std::vector<Label> small;  // drawn at the compact scale
    const ui::Canvas pc = view.largePrompt ? canvas : canvas.compact();
    if (view.showPrompt && view.target) {
        const Interactable& t = *view.target;
        const int ps = pc.scale;
        const float q = pc.px(1.0f);
        std::string text = t.verb + " " + t.name;
        if (t.count > 1) text += " x" + std::to_string(t.count);
        const std::string holdText = t.hold.empty() ? std::string() : "Hold " + view.interactKey + ": " + t.hold;
        const float textW = batch.textWidth(text, ps);
        const float keyW = std::max(q * 11, batch.textWidth(view.interactKey, ps) + q * 6);  // the key: 3 + its name + 3
        const float holdW = holdText.empty() ? 0.0f : batch.textWidth(holdText, ps) + q * 6;
        const float w = std::max(q * 1 + keyW + q * 1 + q * 3 + textW + q * 4, holdW);
        const float h = q * (t.hold.empty() ? 14 : 27);
        float x = 0.0f, y = 0.0f;
        const engine::Vec3 anchor = t.position + engine::Vec3{0.0f, t.promptHeight, 0.0f};
        const std::optional<engine::Vec2> at = projectToScreen(view.viewProj, anchor, canvas.pixelWidth, canvas.pixelHeight);
        if (at && at->x > 0.0f && at->x < static_cast<float>(canvas.pixelWidth) && at->y > 0.0f &&
            at->y < static_cast<float>(canvas.pixelHeight)) {
            x = at->x - 0.5f * w;
            y = at->y - h - q * 2;
        } else {  // off screen: above the hotbar
            x = 0.5f * (static_cast<float>(canvas.pixelWidth) - w);
            y = canvas.px(static_cast<float>(ui::hotbarY(canvas) - 36));
        }
        // Keep it on screen and on its pixel grid.
        const float maxX = static_cast<float>(canvas.pixelWidth) - w - q * 4;
        const float maxY = static_cast<float>(canvas.pixelHeight) - h - q * 4;
        x = std::round(engine::clamp(x, q * 4, std::max(q * 4, maxX)) / q) * q;
        y = std::round(engine::clamp(y, q * 4, std::max(q * 4, maxY)) / q) * q;
        batch.panel({x, y, w, h}, rgba(Pal::Cream, 0.94f), rgba(Pal::Black), q);
        // The key: a Butter cell at the left end with a darker lip, an ink line after it.
        const UiRect key{x + q, y + q, keyW, q * 12};
        batch.rect(key, rgba(Pal::Butter));
        batch.rect({key.x, key.bottom() - q, key.w, q}, rgba(Pal::Ochre));
        batch.rect({key.right(), y + q, q, q * 12}, rgba(Pal::Black));
        small.push_back({key.x + std::round((keyW - batch.textWidth(view.interactKey, ps)) / (2.0f * q)) * q, y + q * 3, view.interactKey,
                         rgba(Pal::Black), false});
        small.push_back({key.right() + q * 4, y + q * 3, text, rgba(Pal::Black), false});
        // A small tail pointing down at the target.
        const float tail = std::round((x + 0.5f * w) / q) * q;
        batch.rect({tail - q, y + h - q, 3 * q, q * 2}, rgba(Pal::Black));
        batch.rect({tail, y + h - q, q, q}, rgba(Pal::Cream, 0.94f));
        if (!t.hold.empty()) {  // the hold action, filling up while E is held
            const UiRect strip{x + q, y + q * 13, w - q * 2, q * 13};
            batch.rect({strip.x, strip.y, strip.w, q}, rgba(Pal::Black));
            const UiRect bar{strip.x, strip.y + q, strip.w, strip.h - q};
            batch.rect(bar, rgba(Pal::PeachLight));
            const float fill = std::round(bar.w * engine::clamp(view.holdProgress, 0.0f, 1.0f) / q) * q;
            if (fill > 0.0f) batch.rect({bar.x, bar.y, fill, bar.h}, rgba(Pal::Butter));
            small.push_back({bar.x + q * 2, bar.y + q * 2, holdText, rgba(Pal::Umber), false});
        }
    }

    // --- toasts, bottom right, newest at the bottom --------------------------------------
    if (view.showToasts) {
        float y = (view.toastBottom > 0.0f ? view.toastBottom : static_cast<float>(canvas.pixelHeight) - u * ui::kMargin) -
                  u * 20;
        for (auto it = toasts_.rbegin(); it != toasts_.rend(); ++it) {
            const Toast& t = *it;
            const float alpha = fadeFor(t.age, kToastSeconds);
            const float textW = batch.textWidth(t.text, s);
            const float w = u * (t.icon.empty() ? 6 : 24) + textW + u * 5;
            const float x = static_cast<float>(canvas.pixelWidth) - u * ui::kMargin - w;
            const UiRect box{x, y, w, u * 20};
            batch.panel(box, rgba(Pal::Cream, alpha * 0.92f), rgba(Pal::Black, alpha), u);
            if (!t.icon.empty()) {
                iconList.push_back({{x + u * 3, y + u * 2, u * kIconSize, u * kIconSize},
                                    view.items.db().iconLayer(t.icon), alpha});
            }
            engine::Rgba8 c = rgba(t.color, alpha);
            labels.push_back({x + u * (t.icon.empty() ? 6 : 22), y + u * 6, t.text, c, false});
            y -= u * 22;
        }
    }

    // --- cursor released: how to get back in, and the controls ------------------------
    if (view.cursorReleased) {
        const char* builtIn[] = {
            "Click to play",
            "",
            "WASD walk   Shift run   Space jump",
            "Caps Lock: always run (then Shift walks)",
            "LMB light attack   RMB heavy attack / aim / eat",
            "Chain three: some light/heavy mixes are combos",
            "F guard   C or Alt dodge   Mouse look   Wheel zoom",
            "E use, talk, trade (hold: pick up)   Q drop   1-8 hotbar",
            "Tab / I inventory and crafting   K skills",
            "Station in hand: LMB place, RMB turn   Esc release mouse",
            "F1 views   F2 lighting   F3 free camera",
            "F5 reload data   F6 save   F9 load save   F10 quit",
        };
        std::vector<std::string> lines = view.controls ? *view.controls : std::vector<std::string>{};
        if (lines.empty()) lines.assign(std::begin(builtIn), std::end(builtIn));
        float w = 0.0f;
        for (const std::string& line : lines) w = std::max(w, batch.textWidth(line, s));
        const float lineH = u * static_cast<float>(font.lineHeight);
        const float h = lineH * static_cast<float>(std::size(lines)) + u * 10;
        const float x = std::round((static_cast<float>(canvas.pixelWidth) - w - u * 16) / (2.0f * u)) * u;
        const float y = u * 24;
        ui::drawPanel(batch, canvas, {x, y, w + u * 16, h});
        float ly = y + u * 6;
        for (const std::string& line : lines) {
            const float lw = batch.textWidth(line, s);
            labels.push_back({std::round((x + u * 8 + 0.5f * (w - lw)) / u) * u, ly, line,
                              rgba(&line == &lines[0] ? Pal::Black : Pal::Umber), false});
            ly += lineH;
        }
    }

    for (const Icon& icon : iconList) {
        batch.image(icons, icon.layer, icon.r, {255, 255, 255, static_cast<std::uint8_t>(icon.alpha * 255.0f)});
    }
    if (view.showHotbar) {
        for (int i = 0; i < ui::kHotbarSlots; ++i) {
            ui::drawQualityMark(batch, canvas, view.items.db(), view.inventory.slots[i].empty() ? 0 : view.inventory.slots[i].quality,
                                ui::hotbarSlot(canvas, i));
        }
        for (int i = 0; i < ui::kHotbarSlots; ++i) {
            ui::drawStackCount(batch, canvas, view.inventory.slots[i], ui::hotbarSlot(canvas, i));
        }
    }
    for (const Label& label : labels) {
        if (label.outlined) {
            batch.textOutlined(label.x, label.y, label.text, s, label.color,
                               {color(Pal::Black).r, color(Pal::Black).g, color(Pal::Black).b, label.color.a});
        } else {
            batch.text(label.x, label.y, label.text, s, label.color);
        }
    }
    for (const Label& label : small) batch.text(label.x, label.y, label.text, pc.scale, label.color);
    if (finisherLabel) {
        const Label& f = *finisherLabel;
        batch.textOutlined(f.x, f.y, f.text, finisherScale, f.color,
                           {color(Pal::Black).r, color(Pal::Black).g, color(Pal::Black).b, f.color.a});
    }
}

}  // namespace rpg
