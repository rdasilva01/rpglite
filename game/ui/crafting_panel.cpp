#include "game/ui/crafting_panel.h"

#include <algorithm>
#include <cmath>

#include "engine/platform/input.h"
#include "engine/ui/font.h"
#include "game/items/items.h"

namespace rpg {
namespace {

using engine::UiRect;
using ui::rgba;

constexpr int kButtonW = 48, kButtonH = 14;
constexpr int kHeader = 22;  // the output's slot and its two lines
constexpr int kSkillLine = 13;  // the skill it needs or trains, over the button
constexpr int kScrollbar = 4;

int entryHeight(const CraftingPanel::Entry& e) {
    return e.recipe >= 0 ? CraftingPanel::kRow : CraftingPanel::kHeading;
}

std::string capitalized(std::string_view word) {
    std::string text(word);
    if (!text.empty() && text[0] >= 'a' && text[0] <= 'z') text[0] = static_cast<char>(text[0] - 'a' + 'A');
    return text;
}

std::string number(float v) {
    return std::to_string(static_cast<int>(std::lround(v)));
}

// The line under the output's name: what kind of thing it is.
std::string kindLine(const ItemDef* def) {
    if (!def) return "Unknown item";
    if (def->food.edible()) {
        std::string text = "Food: +" + number(def->food.heal) + " health";
        if (def->food.stamina > 0.0f) text += ", +" + number(def->food.stamina) + " stamina";
        return text;
    }
    if (!def->places.empty()) return "Crafting station";
    std::string text = def->weapon != WeaponClass::None ? capitalized(weaponClassName(def->weapon))
                                                        : capitalized(categoryName(def->category));
    if (def->tier > 0) text += ", tier " + std::to_string(def->tier);
    return text;
}

}  // namespace

CraftingPanel::Layout CraftingPanel::layout(const ui::Canvas& canvas, UiRect panel, const std::vector<const RecipeDef*>& recipes,
                                            const ItemDb& items, int scroll) {
    Layout l;
    l.panel = panel;
    const float u = canvas.px(1.0f);
    const float x = panel.x + u * ui::kPad, w = panel.w - u * 2 * ui::kPad;
    const float top = panel.y + u * (ui::kPad + ui::kTitle), bottom = panel.bottom() - u * ui::kPad;
    std::size_t inputs = 3;
    for (const RecipeDef* r : recipes) inputs = std::max(inputs, r->inputs.size());
    const float detailsH = u * static_cast<float>(kHeader + 6 + kIngredient * static_cast<int>(inputs) + kSkillLine + kButtonH);
    l.wide = panel.w >= u * kWide;
    if (l.wide) {
        const float listW = std::round(w * 0.5f / u) * u;
        l.list = {x, top, listW, bottom - top};
        l.details = {x + listW + u * 8, top, w - listW - u * 8, std::min(bottom - top, detailsH)};
    } else {
        l.list = {x, top, w, std::max(u * kRow, bottom - top - detailsH - u * 6)};
        l.details = {x, l.list.bottom() + u * 6, w, detailsH};
    }
    l.button = {l.details.right() - u * kButtonW, l.details.bottom() - u * kButtonH, u * kButtonW, u * kButtonH};
    l.quick = {l.button.x - u * (kButtonW + 4), l.button.y, u * kButtonW, u * kButtonH};

    // Group headings, and tier lines inside groups that span tiers.
    const auto groupOf = [&](std::size_t i) { return recipes[i]->group.empty() ? std::string("Other") : recipes[i]->group; };
    const auto tierOf = [&](std::size_t i) {
        const ItemDef* def = items.find(recipes[i]->output.item);
        return def ? def->tier : 0;
    };
    for (std::size_t i = 0; i < recipes.size(); ++i) {
        const bool newGroup = i == 0 || groupOf(i) != groupOf(i - 1);
        if (newGroup) l.entries.push_back({groupOf(i), -1, false});
        bool spans = false;  // does this recipe's group hold more than one tier?
        for (std::size_t j = 0; j < recipes.size(); ++j) spans = spans || (groupOf(j) == groupOf(i) && tierOf(j) != tierOf(i));
        if (spans && (newGroup || tierOf(i) != tierOf(i - 1))) {
            l.entries.push_back({tierOf(i) > 0 ? "Tier " + std::to_string(tierOf(i)) : std::string("Basic"), -1, true});
        }
        l.entries.push_back({"", static_cast<int>(i), false});
    }

    // From the bottom up: the furthest the list scrolls with its end still in view.
    float fit = 0.0f;
    l.maxScroll = static_cast<int>(l.entries.size());
    for (int i = static_cast<int>(l.entries.size()) - 1; i >= 0; --i) {
        fit += u * static_cast<float>(entryHeight(l.entries[static_cast<std::size_t>(i)]));
        if (fit > l.list.h) break;
        l.maxScroll = i;
    }
    const int first = std::clamp(scroll, 0, l.maxScroll);
    const float rowW = l.list.w - (l.maxScroll > 0 ? u * kScrollbar : 0.0f);
    float y = l.list.y;
    for (int i = first; i < static_cast<int>(l.entries.size()); ++i) {
        const float h = u * static_cast<float>(entryHeight(l.entries[static_cast<std::size_t>(i)]));
        if (y + h > l.list.bottom() + 0.5f) break;
        l.visible.push_back({i, {l.list.x, y, rowW, h}});
        y += h;
    }
    return l;
}

void CraftingPanel::open(Station station) {
    station_ = station;
    selected_.clear();
    scroll_ = 0;
}

const RecipeDef* CraftingPanel::current(const std::vector<const RecipeDef*>& list) const {
    for (const RecipeDef* r : list) {
        if (r->id == selected_) return r;
    }
    return list.empty() ? nullptr : list.front();
}

void CraftingPanel::select(std::string_view recipe, const Context& ctx, UiRect panel) {
    const std::vector<const RecipeDef*> list = recipes(ctx);
    for (std::size_t i = 0; i < list.size(); ++i) {
        if (list[i]->id != recipe) continue;
        selected_ = list[i]->id;
        // Scroll so it's in view, with its heading if it fits.
        const Layout all = layout(ctx.canvas, panel, list, ctx.items.db(), 0);
        for (std::size_t e = 0; e < all.entries.size(); ++e) {
            if (all.entries[e].recipe != static_cast<int>(i)) continue;
            scroll_ = std::clamp(static_cast<int>(e) - 2, 0, all.maxScroll);
        }
        return;
    }
}

CraftingPanel::Request CraftingPanel::handleInput(const engine::Input& input, const Context& ctx, UiRect panel) {
    const std::vector<const RecipeDef*> list = recipes(ctx);
    Layout l = layout(ctx.canvas, panel, list, ctx.items.db(), scroll_);
    if (input.wheel() != 0.0f && l.list.contains(ctx.mouse.x, ctx.mouse.y)) {
        scroll_ = std::clamp(scroll_ - static_cast<int>(std::round(input.wheel() * 2.0f)), 0, l.maxScroll);
        l = layout(ctx.canvas, panel, list, ctx.items.db(), scroll_);
    }
    scroll_ = std::clamp(scroll_, 0, l.maxScroll);
    if (!input.mousePressed(engine::MouseButton::Left)) return {};
    for (const Line& line : l.visible) {
        const Entry& e = l.entries[static_cast<std::size_t>(line.entry)];
        if (e.recipe >= 0 && line.rect.contains(ctx.mouse.x, ctx.mouse.y)) {
            selected_ = list[static_cast<std::size_t>(e.recipe)]->id;
            return {};
        }
    }
    const RecipeDef* recipe = current(list);
    if (!recipe) return {};
    const bool forgeable = ctx.forgeable && ctx.forgeable(*recipe);
    if (forgeable && l.button.contains(ctx.mouse.x, ctx.mouse.y)) return {recipe, 1, true};
    if (l.button.contains(ctx.mouse.x, ctx.mouse.y) || (forgeable && l.quick.contains(ctx.mouse.x, ctx.mouse.y))) {
        const int level = ctx.playerSkills.level(ctx.skills, recipe->skill);
        const CraftCheck check = checkCraft(*recipe, ctx.inventory, level);
        const int times = input.shiftDown() ? std::max(1, std::min(kShiftCraft, check.times)) : 1;
        return {recipe, times};
    }
    return {};
}

void CraftingPanel::draw(engine::UiBatch& batch, const Context& ctx, UiRect panel, const std::string& title) const {
    const ui::Canvas& canvas = ctx.canvas;
    const int s = canvas.scale;
    const float u = canvas.px(1.0f);
    const std::vector<const RecipeDef*> list = recipes(ctx);
    const ItemDb& db = ctx.items.db();
    const Layout l = layout(canvas, panel, list, db, scroll_);
    const RecipeDef* chosen = current(list);
    const auto levelOf = [&](const RecipeDef& r) { return ctx.playerSkills.level(ctx.skills, r.skill); };

    // Pass 1: the panel, rules, row highlights, slots, the button, the scrollbar.
    ui::drawPanel(batch, canvas, panel);
    batch.rect({panel.x + u * ui::kPad, panel.y + u * (ui::kPad + ui::kTitle - 3), panel.w - u * 2 * ui::kPad, u}, rgba(Pal::Sand));
    if (l.wide) {
        batch.rect({l.details.x - u * 4, l.list.y, u, l.list.h}, rgba(Pal::Sand));
    } else {
        batch.rect({l.details.x, l.details.y - u * 3, l.details.w, u}, rgba(Pal::Sand));
    }
    for (const Line& line : l.visible) {
        const Entry& e = l.entries[static_cast<std::size_t>(line.entry)];
        if (e.recipe < 0) continue;
        const RecipeDef& r = *list[static_cast<std::size_t>(e.recipe)];
        const bool hover = line.rect.contains(ctx.mouse.x, ctx.mouse.y);
        if (&r == chosen) {
            batch.panel(line.rect, rgba(Pal::Butter), rgba(Pal::Ochre), u);
        } else if (hover) {
            batch.rect(line.rect, rgba(Pal::PeachLight));
        }
    }
    if (l.maxScroll > 0) {
        const UiRect track{l.list.right() - u * (kScrollbar - 1), l.list.y, u * 2, l.list.h};
        batch.rect(track, rgba(Pal::Sand));
        const float total = static_cast<float>(l.entries.size());
        const float shown = static_cast<float>(l.visible.size());
        const float start = static_cast<float>(l.visible.empty() ? 0 : l.visible.front().entry);
        const float h = std::max(u * 6, std::round(track.h * shown / total / u) * u);
        const float y = track.y + std::round((track.h - h) * start / std::max(1.0f, total - shown) / u) * u;
        batch.rect({track.x, std::min(y, track.bottom() - h), track.w, h}, rgba(Pal::Umber));
    }
    CraftCheck check;
    const bool forgeable = chosen && ctx.forgeable && ctx.forgeable(*chosen);
    if (chosen) {
        check = checkCraft(*chosen, ctx.inventory, levelOf(*chosen));
        ui::drawSlot(batch, canvas, {l.details.x, l.details.y, u * ui::kSlot, u * ui::kSlot}, ui::SlotLook::Normal);
        const bool ready = check.block == CraftBlock::None;
        const bool hover = l.button.contains(ctx.mouse.x, ctx.mouse.y);
        Pal fill = !ready ? Pal::Sand : (hover ? Pal::Yellow : Pal::Butter);
        if (forgeable && ready) fill = hover ? Pal::LavenderLight : Pal::Lavender;  // Forge
        batch.panel(l.button, rgba(fill), rgba(Pal::Black), u);
        if (ready) batch.rect({l.button.x + u, l.button.bottom() - u * 2, l.button.w - u * 2, u}, rgba(forgeable ? Pal::Violet : Pal::Ochre));
        if (forgeable) {  // Quick: crafted at once, Common
            const bool hoverQuick = l.quick.contains(ctx.mouse.x, ctx.mouse.y);
            batch.panel(l.quick, rgba(!ready ? Pal::Sand : (hoverQuick ? Pal::Yellow : Pal::Butter)), rgba(Pal::Black), u);
            if (ready) batch.rect({l.quick.x + u, l.quick.bottom() - u * 2, l.quick.w - u * 2, u}, rgba(Pal::Ochre));
        }
    }

    // Pass 2: icons.
    for (const Line& line : l.visible) {
        const Entry& e = l.entries[static_cast<std::size_t>(line.entry)];
        if (e.recipe < 0) continue;
        const RecipeDef& r = *list[static_cast<std::size_t>(e.recipe)];
        const bool locked = !r.skill.empty() && levelOf(r) < r.level;
        batch.image(&ctx.items.icons(), db.iconLayer(r.output.item),
                    {line.rect.x + u, line.rect.y + u, u * kIconSize, u * kIconSize},
                    locked ? engine::Rgba8{255, 255, 255, 110} : engine::Rgba8{255, 255, 255, 255});
    }
    if (chosen) {
        ui::drawStackIcon(batch, canvas, ctx.items, chosen->output, {l.details.x, l.details.y, u * ui::kSlot, u * ui::kSlot});
        float y = l.details.y + u * (kHeader + 3);
        for (const ItemStack& in : chosen->inputs) {
            batch.image(&ctx.items.icons(), db.iconLayer(in.item), {l.details.x, y, u * kIconSize, u * kIconSize});
            y += u * kIngredient;
        }
    }

    // Pass 3: text.
    batch.text(panel.x + u * (ui::kPad + 1), panel.y + u * (ui::kPad - 1), title, s, rgba(Pal::Black));
    for (const Line& line : l.visible) {
        const Entry& e = l.entries[static_cast<std::size_t>(line.entry)];
        if (e.recipe < 0) {
            batch.text(line.rect.x + u * (e.tier ? 4 : 1), line.rect.y + u * 2, e.heading, s,
                       rgba(e.tier ? Pal::Umber : Pal::Violet));
            continue;
        }
        const RecipeDef& r = *list[static_cast<std::size_t>(e.recipe)];
        const int level = levelOf(r);
        const CraftCheck c = checkCraft(r, ctx.inventory, level);
        std::string name(db.name(r.output.item));
        if (r.output.count > 1) name += " x" + std::to_string(r.output.count);
        const Pal color = c.block == CraftBlock::Skill ? Pal::Stone : (c.block == CraftBlock::Missing ? Pal::Umber : Pal::Black);
        batch.text(line.rect.x + u * 20, line.rect.y + u * 5, name, s, rgba(color));
        if (c.block == CraftBlock::Skill) {
            const std::string lv = "Lv " + std::to_string(r.level);
            batch.text(line.rect.right() - u * 2 - batch.textWidth(lv, s), line.rect.y + u * 5, lv, s, rgba(Pal::Rose));
        }
    }
    if (!chosen) {
        batch.text(l.list.x + u, l.list.y + u * 2, "Nothing to make here.", s, rgba(Pal::Umber));
        return;
    }
    const ItemDef* out = db.find(chosen->output.item);
    const float tx = l.details.x + u * (ui::kSlot + 4);
    batch.text(tx, l.details.y + u * 1, out ? out->name : chosen->output.item, s, rgba(Pal::Black));
    batch.text(tx, l.details.y + u * 11, kindLine(out), s, rgba(Pal::Umber));
    if (chosen->output.count > 1) ui::drawStackCount(batch, canvas, chosen->output, {l.details.x, l.details.y, u * ui::kSlot, u * ui::kSlot});
    float y = l.details.y + u * (kHeader + 3);
    for (const ItemStack& in : chosen->inputs) {
        const int have = ctx.inventory.count(in.item);
        const bool shortOf = have < in.count;
        const std::string counts = std::to_string(have) + "/" + std::to_string(in.count);
        const float cw = batch.textWidth(counts, s);
        batch.text(l.details.x + u * 19, y + u * 4, std::string(db.name(in.item)), s, rgba(shortOf ? Pal::Rose : Pal::Black));
        batch.text(l.details.right() - u * 2 - cw, y + u * 4, counts, s, rgba(shortOf ? Pal::Rose : Pal::Forest));
        y += u * kIngredient;
    }
    // The skill it needs (or what it trains) beside the button.
    std::string skillText;
    Pal skillColor = Pal::Violet;
    if (!chosen->skill.empty()) {
        if (check.block == CraftBlock::Skill) {
            skillText = craftNeedsText(*chosen, ctx.skills);
            skillColor = Pal::Rose;
        } else {
            const SkillDef* skill = ctx.skills.find(chosen->skill);
            skillText = (skill ? skill->name : chosen->skill) + " +" + number(chosen->xp) + " XP";
        }
    }
    batch.text(l.details.x + u, l.button.y - u * kSkillLine + u * 2, skillText, s, rgba(skillColor));
    if (check.block == CraftBlock::None && check.times > 1 && !forgeable) {
        batch.text(l.details.x + u, l.button.y + u * 3, "Shift: x" + std::to_string(std::min(kShiftCraft, check.times)), s,
                   rgba(Pal::Umber));
    }
    // With room under it (the wide layout), what the output is.
    if (out && !out->description.empty()) {
        float ty = l.button.bottom() + u * 8;
        for (const std::string& line : engine::wrapText(batch.font(), out->description, static_cast<int>(l.details.w / u) - 4)) {
            if (ty + u * batch.font().lineHeight > panel.bottom() - u * ui::kPad) break;
            batch.text(l.details.x + u, ty, line, s, rgba(Pal::Umber));
            ty += u * static_cast<float>(batch.font().lineHeight);
        }
    }
    const std::string shiftCount = std::to_string(std::min(kShiftCraft, check.times));
    std::string label = ctx.shift && check.times > 1 ? "Craft x" + shiftCount : std::string("Craft");
    if (forgeable) {
        label = "Forge";
        const std::string quick = ctx.shift && check.times > 1 ? "Quick x" + shiftCount : std::string("Quick");
        const float qw = batch.textWidth(quick, s);
        batch.text(l.quick.x + std::round((l.quick.w - qw) / (2.0f * u)) * u, l.quick.y + u * 3, quick, s,
                   rgba(check.block == CraftBlock::None ? Pal::Black : Pal::Stone));
    }
    const float lw = batch.textWidth(label, s);
    batch.text(l.button.x + std::round((l.button.w - lw) / (2.0f * u)) * u, l.button.y + u * 3, label, s,
               rgba(check.block == CraftBlock::None ? Pal::Black : Pal::Stone));
}

}  // namespace rpg
