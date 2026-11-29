#include "game/ui/inventory_screen.h"

#include <algorithm>
#include <cmath>

#include "engine/platform/input.h"
#include "engine/ui/font.h"
#include "game/items/items.h"

namespace rpg {
namespace {

using engine::UiRect;
using ui::rgba;

constexpr int kColumns = 8;
constexpr int kHotbarSeparation = 6;  // extra space above the window's hotbar row
constexpr int kPanelGap = 8;          // between the chest and player panels
constexpr int kTooltipWidth = 132;    // text wraps at this many UI pixels
constexpr int kCraftingMaxWidth = 330;   // the crafting panel grows with the screen up to this
constexpr int kCraftingMaxHeight = 236;

int gridWidth() {
    return kColumns * ui::kSlot + (kColumns - 1) * ui::kSlotGap;
}

int panelWidth() {
    return 2 * ui::kPad + gridWidth();
}

int rowsFor(int slots) {
    return (slots + kColumns - 1) / kColumns;
}

int gridHeight(int rows) {
    return rows * ui::kSlot + (rows - 1) * ui::kSlotGap;
}

// A grid of slots in UI pixels, starting at (x, y).
void addGrid(InventoryScreen::Layout& layout, const ui::Canvas& canvas, InventoryScreen::Group group, int count,
             int x, int y) {
    for (int i = 0; i < count; ++i) {
        const int col = i % kColumns, row = i / kColumns;
        layout.slots.push_back({group, i,
                                canvas.rect(x + col * (ui::kSlot + ui::kSlotGap), y + row * (ui::kSlot + ui::kSlotGap),
                                            ui::kSlot, ui::kSlot)});
    }
}

std::string capitalized(std::string_view word) {
    std::string text(word);
    if (!text.empty() && text[0] >= 'a' && text[0] <= 'z') text[0] = static_cast<char>(text[0] - 'a' + 'A');
    return text;
}

Pal categoryColor(ItemCategory category) {
    switch (category) {
        case ItemCategory::Material: return Pal::Umber;
        case ItemCategory::Food: return Pal::Rose;
        case ItemCategory::Tool: return Pal::Denim;
        case ItemCategory::Weapon: return Pal::Violet;
        case ItemCategory::Misc: return Pal::Slate;
    }
    return Pal::Slate;
}

}  // namespace

InventoryScreen::Layout InventoryScreen::layout(Mode mode, const ui::Canvas& canvas, int chestSlots,
                                                const std::string& sideTitle) {
    Layout layout;
    if (mode == Mode::Closed) return layout;

    // The player's panel: title, backpack grid, then the hotbar row where the HUD's is.
    const int backpackRows = rowsFor(PlayerInventory::kBackpackSlots);
    const int playerHeight =
        2 * ui::kPad + ui::kTitle + gridHeight(backpackRows) + kHotbarSeparation + ui::kSlotGap + ui::kSlot;
    const int playerY = ui::hotbarY(canvas) - (ui::kPad + ui::kTitle + gridHeight(backpackRows) + kHotbarSeparation +
                                               ui::kSlotGap);
    int playerX = ui::hotbarX(canvas) - ui::kPad;

    if (mode == Mode::Chest) {
        const int rows = rowsFor(chestSlots);
        const int chestHeight = 2 * ui::kPad + ui::kTitle + gridHeight(rows);
        int chestX = 0, chestY = 0;
        if (canvas.width() >= 2 * panelWidth() + kPanelGap + 2 * ui::kMargin) {  // side by side
            chestX = (canvas.width() - (2 * panelWidth() + kPanelGap)) / 2;
            playerX = chestX + panelWidth() + kPanelGap;
            chestY = playerY + playerHeight - chestHeight;
        } else {  // stacked
            chestX = playerX;
            chestY = playerY - kPanelGap - chestHeight;
        }
        layout.panels.push_back({canvas.rect(chestX, chestY, panelWidth(), chestHeight), sideTitle});
        addGrid(layout, canvas, Group::Chest, chestSlots, chestX + ui::kPad, chestY + ui::kPad + ui::kTitle);
    } else {  // the crafting panel to the left, from near the top down to the backpack's bottom
        const int width = std::clamp(canvas.width() - panelWidth() - kPanelGap - 2 * ui::kMargin, panelWidth(),
                                     kCraftingMaxWidth);
        const int craftX = (canvas.width() - (width + kPanelGap + panelWidth())) / 2;
        playerX = craftX + width + kPanelGap;
        const int bottom = playerY + playerHeight;
        const int height = std::min(kCraftingMaxHeight, bottom - ui::kMargin);
        layout.crafting = canvas.rect(craftX, bottom - height, width, height);
        layout.panels.push_back({layout.crafting, sideTitle});
    }

    layout.panels.push_back({canvas.rect(playerX, playerY, panelWidth(), playerHeight), "Backpack"});
    addGrid(layout, canvas, Group::Backpack, PlayerInventory::kBackpackSlots, playerX + ui::kPad,
            playerY + ui::kPad + ui::kTitle);
    addGrid(layout, canvas, Group::Hotbar, PlayerInventory::kHotbarSlots, playerX + ui::kPad,
            playerY + ui::kPad + ui::kTitle + gridHeight(backpackRows) + kHotbarSeparation + ui::kSlotGap);
    return layout;
}

void InventoryScreen::openInventory() {
    mode_ = Mode::Inventory;
    chestId_ = 0;
    stationId_ = 0;
    crafting_.open(Station::Hand);
}

void InventoryScreen::openCrafting(Station station, std::uint64_t stationId) {
    mode_ = Mode::Crafting;
    chestId_ = 0;
    stationId_ = stationId;
    crafting_.open(station);
}

std::string InventoryScreen::sideTitle() const {
    if (mode_ == Mode::Chest) return chestTitle_;
    return std::string(stationName(crafting_.station()));
}

std::optional<CraftingPanel::Context> InventoryScreen::craftingContext(const Context& ctx) const {
    if (!ctx.recipes || !ctx.skills || !ctx.playerSkills) return std::nullopt;
    return CraftingPanel::Context{*ctx.recipes, ctx.items, *ctx.skills, *ctx.playerSkills, ctx.inventory.slots,
                                  ctx.canvas, ctx.mouse, ctx.shift};
}

void InventoryScreen::openChest(std::uint64_t chestId, std::string title) {
    mode_ = Mode::Chest;
    chestId_ = chestId;
    chestTitle_ = std::move(title);
}

void InventoryScreen::close(PlayerInventory& inventory, const Items& items, std::vector<ItemStack>& drops) {
    if (!held_.empty()) {
        const int left = inventory.add(items.db(), held_.item, held_.count);
        if (left > 0) drops.push_back({held_.item, left});
        held_.clear();
    }
    mode_ = Mode::Closed;
    chestId_ = 0;
    stationId_ = 0;
}

InventoryScreen::Layout InventoryScreen::currentLayout(const Context& ctx) const {
    return layout(mode_, ctx.canvas, ctx.chest ? ctx.chest->size() : 0, sideTitle());
}

ItemStack* InventoryScreen::slotStack(const SlotView& view, Context& ctx) const {
    switch (view.group) {
        case Group::Hotbar: return &ctx.inventory.hotbar(view.index);
        case Group::Backpack: return &ctx.inventory.backpack(view.index);
        case Group::Chest: return ctx.chest && view.index < ctx.chest->size() ? &(*ctx.chest)[view.index] : nullptr;
    }
    return nullptr;
}

const ItemStack* InventoryScreen::slotStack(const SlotView& view, const Context& ctx) const {
    return slotStack(view, const_cast<Context&>(ctx));
}

void InventoryScreen::handleInput(const engine::Input& input, Context& ctx, std::vector<ItemStack>& drops,
                                  CraftingPanel::Request& craft) {
    if (!isOpen()) return;
    const Layout layout = currentLayout(ctx);
    if (layout.crafting.w > 0.0f) {
        if (const std::optional<CraftingPanel::Context> c = craftingContext(ctx)) {
            if (held_.empty() || !layout.crafting.contains(ctx.mouse.x, ctx.mouse.y)) {
                craft = crafting_.handleInput(input, *c, layout.crafting);
            }
        }
    }
    const bool left = input.mousePressed(engine::MouseButton::Left);
    const bool right = input.mousePressed(engine::MouseButton::Right);
    if (!left && !right) return;
    const ItemDb& db = ctx.items.db();

    for (const SlotView& view : layout.slots) {
        if (!view.rect.contains(ctx.mouse.x, ctx.mouse.y)) continue;
        ItemStack* slot = slotStack(view, ctx);
        if (!slot) return;
        if (left && input.shiftDown() && held_.empty()) {
            constexpr int kBackpack = PlayerInventory::kBackpackBegin;
            if (view.group == Group::Chest) {
                quickMove(*slot, ctx.inventory.slots, db);
            } else if (ctx.chest) {
                quickMove(*slot, *ctx.chest, db);
            } else if (view.group == Group::Hotbar) {
                quickMove(*slot, ctx.inventory.slots, db, kBackpack);
            } else {
                quickMove(*slot, ctx.inventory.slots, db, 0, kBackpack);
            }
        } else if (left) {
            leftClickSlot(held_, *slot, db);
        } else {
            rightClickSlot(held_, *slot, db);
        }
        return;
    }
    for (const PanelView& panel : layout.panels) {
        if (panel.rect.contains(ctx.mouse.x, ctx.mouse.y)) return;  // a click on the window itself
    }
    // Outside the windows: drop what's held.
    if (held_.empty()) return;
    if (left) {
        drops.push_back(held_);
        held_.clear();
    } else {
        drops.push_back({held_.item, 1});
        if (--held_.count <= 0) held_.clear();
    }
}

float InventoryScreen::top(const Context& ctx) const {
    float y = static_cast<float>(ctx.canvas.pixelHeight);
    const Layout layout = currentLayout(ctx);
    for (const PanelView& panel : layout.panels) {
        if (layout.crafting.w <= 0.0f || panel.rect.x != layout.crafting.x) y = std::min(y, panel.rect.y);
    }
    return y;
}

void InventoryScreen::draw(engine::UiBatch& batch, const Context& ctx) const {
    if (!isOpen()) return;
    const ui::Canvas& canvas = ctx.canvas;
    const int s = canvas.scale;
    const float u = canvas.px(1.0f);
    const Layout layout = currentLayout(ctx);
    const ItemDb& db = ctx.items.db();

    // The crafting panel draws itself (its own passes), first.
    const auto isCrafting = [&](const PanelView& panel) {
        return layout.crafting.w > 0.0f && panel.rect.x == layout.crafting.x && panel.rect.y == layout.crafting.y;
    };
    if (layout.crafting.w > 0.0f) {
        if (const std::optional<CraftingPanel::Context> c = craftingContext(ctx)) {
            crafting_.draw(batch, *c, layout.crafting, sideTitle());
        }
    }
    // Pass 1: panels and slot frames.
    const SlotView* hovered = nullptr;
    for (const PanelView& panel : layout.panels) {
        if (!isCrafting(panel)) ui::drawPanel(batch, canvas, panel.rect);
    }
    for (const PanelView& panel : layout.panels) {  // a rule under each title
        if (isCrafting(panel)) continue;
        batch.rect({panel.rect.x + u * ui::kPad, panel.rect.y + u * (ui::kPad + ui::kTitle - 3),
                    panel.rect.w - u * 2 * ui::kPad, u},
                   rgba(Pal::Sand));
    }
    for (const SlotView& view : layout.slots) {
        const bool hover = view.rect.contains(ctx.mouse.x, ctx.mouse.y);
        if (hover) hovered = &view;
        const bool hand = view.group == Group::Hotbar && view.index == ctx.inventory.selected;
        ui::drawSlot(batch, canvas, view.rect,
                     hand ? ui::SlotLook::Selected : (hover ? ui::SlotLook::Hover : ui::SlotLook::Normal));
    }
    // Pass 2: icons.
    for (const SlotView& view : layout.slots) {
        if (const ItemStack* stack = slotStack(view, ctx)) ui::drawStackIcon(batch, canvas, ctx.items, *stack, view.rect);
    }
    // Pass 3: titles and counts.
    for (const PanelView& panel : layout.panels) {
        if (isCrafting(panel)) continue;
        batch.text(panel.rect.x + u * (ui::kPad + 1), panel.rect.y + u * (ui::kPad - 1), panel.title, s,
                   rgba(Pal::Black));
    }
    for (const SlotView& view : layout.slots) {
        if (const ItemStack* stack = slotStack(view, ctx)) ui::drawStackCount(batch, canvas, *stack, view.rect);
    }

    // Tooltip for the hovered item.
    const ItemStack* hoveredStack = hovered ? slotStack(*hovered, ctx) : nullptr;
    if (held_.empty() && hoveredStack && !hoveredStack->empty()) {
        const ItemDef* def = db.find(hoveredStack->item);
        const std::string name = def ? def->name : hoveredStack->item;
        std::string kind = def ? capitalized(categoryName(def->category)) : "Unknown item";
        if (def && def->weapon != WeaponClass::None) kind += " - " + capitalized(weaponClassName(def->weapon));
        if (def && def->tier > 0 && (def->weapon != WeaponClass::None || !def->tool.empty())) {
            kind += ", tier " + std::to_string(def->tier);
        }
        if (def && def->food.edible()) kind += " - heals " + std::to_string(static_cast<int>(std::lround(def->food.heal)));
        const std::vector<std::string> lines =
            def ? engine::wrapText(batch.font(), def->description, kTooltipWidth) : std::vector<std::string>{};
        float w = std::max(batch.textWidth(name, s), batch.textWidth(kind, s));
        for (const std::string& line : lines) w = std::max(w, batch.textWidth(line, s));
        const float lineH = u * static_cast<float>(batch.font().lineHeight);
        const float h = u * 8 + lineH * 2 + (lines.empty() ? 0.0f : u * 3 + lineH * static_cast<float>(lines.size()));
        // Beside the window holding the slot (right, else left), level with the slot, so it
        // never hides other slots; above the window if neither side has room.
        const float boxW = w + u * 12;
        const auto screenW = static_cast<float>(canvas.pixelWidth), screenH = static_cast<float>(canvas.pixelHeight);
        UiRect panel = hovered->rect;
        for (const PanelView& p : layout.panels) {
            if (p.rect.contains(hovered->rect.x, hovered->rect.y)) panel = p.rect;
        }
        float y = hovered->rect.y - u * 2;
        const auto fits = [&](float x) {
            if (x < u * 2 || x + boxW > screenW - u * 2) return false;
            const UiRect box{x, y, boxW, h};
            return std::none_of(layout.panels.begin(), layout.panels.end(), [&](const PanelView& p) {
                return box.x < p.rect.right() && p.rect.x < box.right() && box.y < p.rect.bottom() &&
                       p.rect.y < box.bottom();
            });
        };
        float x = panel.right() + u * 4;
        if (!fits(x)) x = panel.x - u * 4 - boxW;
        if (!fits(x)) {
            x = std::min(hovered->rect.x, screenW - boxW - u * 2);
            y = panel.y - h - u * 4;
        }
        x = std::round(std::max(x, 0.0f) / u) * u;
        y = std::round(std::clamp(y, u * 2, std::max(u * 2, screenH - h - u * 2)) / u) * u;
        ui::drawPanel(batch, canvas, {x, y, boxW, h}, Pal::PeachLight);
        float ty = y + u * 5;
        batch.text(x + u * 6, ty, name, s, rgba(Pal::Black));
        ty += lineH;
        batch.text(x + u * 6, ty, kind, s, rgba(def ? categoryColor(def->category) : Pal::Slate));
        ty += lineH + u * 3;
        for (const std::string& line : lines) {
            batch.text(x + u * 6, ty, line, s, rgba(Pal::Umber));
            ty += lineH;
        }
    }

    // The held stack follows the mouse, on top of everything.
    if (!held_.empty()) {
        const float size = u * kIconSize;
        const UiRect slot{std::round((ctx.mouse.x - 0.5f * size) / u) * u - u * ui::kIconInset,
                          std::round((ctx.mouse.y - 0.5f * size) / u) * u - u * ui::kIconInset, u * ui::kSlot,
                          u * ui::kSlot};
        ui::drawStackIcon(batch, canvas, ctx.items, held_, slot);
        ui::drawStackCount(batch, canvas, held_, slot);
    }
}

}  // namespace rpg
