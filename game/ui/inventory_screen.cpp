#include "game/ui/inventory_screen.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "engine/platform/input.h"
#include "engine/ui/font.h"
#include "game/equipment/equipment_panel.h"
#include "game/items/items.h"
#include "game/skills/skills.h"
#include "game/ui/forged_silhouette.h"
#include "game/trade/values.h"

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
// The trade window's trader panel: their line over the stock, a price under each stock
// slot, the purse at the bottom.
constexpr int kQuoteLines = 3;
constexpr int kPriceRow = 9;
constexpr int kFooter = 14;
constexpr std::uint8_t kGreyAlpha = 100;  // items the trader won't buy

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

int quoteHeight() {
    return kQuoteLines * engine::builtinFont().lineHeight;
}

// The trader panel's height for some rows of stock.
int tradeHeight(int rows) {
    return 2 * ui::kPad + ui::kTitle + quoteHeight() + 3 + rows * (ui::kSlot + kPriceRow + ui::kSlotGap) - ui::kSlotGap +
           kFooter;
}

// A grid of slots in UI pixels, starting at (x, y), `rowGap` between rows.
void addGrid(InventoryScreen::Layout& layout, const ui::Canvas& canvas, InventoryScreen::Group group, int count,
             int x, int y, int rowGap = ui::kSlotGap) {
    for (int i = 0; i < count; ++i) {
        const int col = i % kColumns, row = i / kColumns;
        layout.slots.push_back({group, i,
                                canvas.rect(x + col * (ui::kSlot + ui::kSlotGap), y + row * (ui::kSlot + rowGap),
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
        case ItemCategory::Armor: return Pal::Forest;
    }
    return Pal::Slate;
}

bool playerGroup(InventoryScreen::Group group) {
    return group == InventoryScreen::Group::Hotbar || group == InventoryScreen::Group::Backpack;
}

int playerSlot(const InventoryScreen::SlotView& view) {
    return view.group == InventoryScreen::Group::Hotbar ? view.index : PlayerInventory::kBackpackBegin + view.index;
}

std::string coins(int n) {
    return std::to_string(n) + (n == 1 ? " coin" : " coins");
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
    const bool sideBySide = canvas.width() >= 2 * panelWidth() + kPanelGap + 2 * ui::kMargin;

    if (mode == Mode::Chest) {
        const int rows = rowsFor(chestSlots);
        const int chestHeight = 2 * ui::kPad + ui::kTitle + gridHeight(rows);
        int chestX = 0, chestY = 0;
        if (sideBySide) {
            chestX = (canvas.width() - (2 * panelWidth() + kPanelGap)) / 2;
            playerX = chestX + panelWidth() + kPanelGap;
            chestY = playerY + playerHeight - chestHeight;
        } else {  // stacked
            chestX = playerX;
            chestY = playerY - kPanelGap - chestHeight;
        }
        layout.panels.push_back({canvas.rect(chestX, chestY, panelWidth(), chestHeight), sideTitle});
        addGrid(layout, canvas, Group::Chest, chestSlots, chestX + ui::kPad, chestY + ui::kPad + ui::kTitle);
    } else if (mode == Mode::Trade) {
        // Beside the backpack, bottoms level; above it on narrow windows, with as many rows
        // as fit there.
        int rows = std::clamp(rowsFor(chestSlots), 1, kStockRows);
        int x = 0, y = 0;
        if (sideBySide) {
            x = (canvas.width() - (2 * panelWidth() + kPanelGap)) / 2;
            playerX = x + panelWidth() + kPanelGap;
            y = playerY + playerHeight - tradeHeight(rows);
        } else {
            while (rows > 1 && playerY - kPanelGap - tradeHeight(rows) < ui::kMargin / 2) --rows;
            x = playerX;
            y = playerY - kPanelGap - tradeHeight(rows);
        }
        layout.stockRows = rows;
        layout.panels.push_back({canvas.rect(x, y, panelWidth(), tradeHeight(rows)), sideTitle});
        const int quoteY = y + ui::kPad + ui::kTitle;
        layout.quote = canvas.rect(x + ui::kPad, quoteY, gridWidth(), quoteHeight());
        const int gridY = quoteY + quoteHeight() + 3;
        addGrid(layout, canvas, Group::Stock, rows * kColumns, x + ui::kPad, gridY, kPriceRow + ui::kSlotGap);
        layout.footer = canvas.rect(x + ui::kPad, y + tradeHeight(rows) - ui::kPad - kFooter + 3, gridWidth(),
                                    kFooter - 3);
    } else if (mode == Mode::Inventory) {
        // The Equipment panel (game/equipment) at the top left, over the backpack; the hand
        // crafting to the right of both, from near the top down to the backpack's bottom.
        const int width = std::clamp(canvas.width() - panelWidth() - kPanelGap - 2 * ui::kMargin, panelWidth(),
                                     kCraftingMaxWidth);
        playerX = (canvas.width() - (panelWidth() + kPanelGap + width)) / 2;
        const int bottom = playerY + playerHeight;
        const int height = std::min(kCraftingMaxHeight, bottom - ui::kMargin);
        layout.crafting = canvas.rect(playerX + panelWidth() + kPanelGap, bottom - height, width, height);
        layout.panels.push_back({layout.crafting, sideTitle});
        const equipui::PanelLayout equip =
            equipui::panelLayout(canvas, playerX, playerY - kPanelGap - equipui::panelHeight(), panelWidth());
        layout.panels.push_back({equip.panel, "Equipment"});
        for (int i = 0; i < kEquipSlots; ++i) layout.slots.push_back({Group::Equipment, i, equip.slots[static_cast<std::size_t>(i)]});
        layout.equipStats = equip.stats;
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
    layout.wallet = canvas.rect(playerX + ui::kPad, playerY + ui::kPad - 1, gridWidth(), ui::kTitle - 2);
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

void InventoryScreen::openTrade(std::string title) {
    mode_ = Mode::Trade;
    chestId_ = 0;
    stationId_ = 0;
    chestTitle_ = std::move(title);
    stockScroll_ = 0;
    stockRows_ = kMinStockRows;
}

std::string InventoryScreen::sideTitle() const {
    if (mode_ == Mode::Chest || mode_ == Mode::Trade) return chestTitle_;
    return std::string(stationName(crafting_.station()));
}

std::optional<CraftingPanel::Context> InventoryScreen::craftingContext(const Context& ctx) const {
    if (!ctx.recipes || !ctx.skills || !ctx.playerSkills) return std::nullopt;
    return CraftingPanel::Context{*ctx.recipes, ctx.items, *ctx.skills,  *ctx.playerSkills, ctx.inventory.slots,
                                  ctx.canvas,   ctx.mouse, ctx.shift,    ctx.forgeable};
}

void InventoryScreen::openChest(std::uint64_t chestId, std::string title) {
    mode_ = Mode::Chest;
    chestId_ = chestId;
    chestTitle_ = std::move(title);
}

void InventoryScreen::close(PlayerInventory& inventory, const Items& items, std::vector<ItemStack>& drops) {
    if (!held_.empty()) {
        const int left = inventory.add(items.db(), held_);
        if (left > 0) {
            ItemStack rest = held_;
            rest.count = left;
            drops.push_back(std::move(rest));
        }
        held_.clear();
    }
    mode_ = Mode::Closed;
    chestId_ = 0;
    stationId_ = 0;
    stock_.clear();
}

InventoryScreen::Layout InventoryScreen::currentLayout(const Context& ctx) const {
    syncStock(ctx);
    const int side = mode_ == Mode::Trade ? stockRows_ * kColumns : (ctx.chest ? ctx.chest->size() : 0);
    return layout(mode_, ctx.canvas, side, sideTitle());
}

// The trader's stock as the slots show it (they point into it). The grid grows to show it
// (up to kStockRows, then the wheel scrolls), and never shrinks while the window is open.
void InventoryScreen::syncStock(const Context& ctx) const {
    if (mode_ == Mode::Trade && ctx.trade) {
        stock_ = ctx.trade->stock();
        stockRows_ = std::clamp(rowsFor(static_cast<int>(stock_.size())), stockRows_, kStockRows);
    } else {
        stock_.clear();
    }
}

ItemStack* InventoryScreen::slotStack(const SlotView& view, Context& ctx) const {
    switch (view.group) {
        case Group::Hotbar: return &ctx.inventory.hotbar(view.index);
        case Group::Backpack: return &ctx.inventory.backpack(view.index);
        case Group::Chest: return ctx.chest && view.index < ctx.chest->size() ? &(*ctx.chest)[view.index] : nullptr;
        case Group::Stock: {
            const std::size_t entry = static_cast<std::size_t>(stockScroll_ * kColumns + view.index);
            return entry < stock_.size() ? &stock_[entry] : nullptr;
        }
        case Group::Equipment: return ctx.equipment ? &ctx.equipment->slots[view.index] : nullptr;
    }
    return nullptr;
}

const ItemStack* InventoryScreen::slotStack(const SlotView& view, const Context& ctx) const {
    return slotStack(view, const_cast<Context&>(ctx));
}

void InventoryScreen::handleInput(const engine::Input& input, Context& ctx, std::vector<ItemStack>& drops,
                                  CraftingPanel::Request& craft, TradeRequest& trade) {
    if (!isOpen()) return;
    const Layout layout = currentLayout(ctx);
    if (layout.crafting.w > 0.0f) {
        if (const std::optional<CraftingPanel::Context> c = craftingContext(ctx)) {
            if (held_.empty() || !layout.crafting.contains(ctx.mouse.x, ctx.mouse.y)) {
                craft = crafting_.handleInput(input, *c, layout.crafting);
            }
        }
    }
    if (mode_ == Mode::Trade) {
        // The wheel scrolls the stock; clicks buy and sell, nothing is picked up.
        const int maxScroll = std::max(0, rowsFor(static_cast<int>(stock_.size())) - layout.stockRows);
        if (input.wheel() != 0.0f && !layout.panels.empty() && layout.panels.front().rect.contains(ctx.mouse.x, ctx.mouse.y)) {
            stockScroll_ -= static_cast<int>(std::round(input.wheel()));
        }
        stockScroll_ = std::clamp(stockScroll_, 0, maxScroll);
        if (!input.mousePressed(engine::MouseButton::Left) || !ctx.trade) return;
        for (const SlotView& view : layout.slots) {
            if (!view.rect.contains(ctx.mouse.x, ctx.mouse.y)) continue;
            const ItemStack* stack = slotStack(view, ctx);
            if (!stack || stack->empty()) return;
            if (view.group == Group::Stock) {
                trade = {TradeRequest::Kind::Buy, stack->item, -1, input.shiftDown(), stack->quality, stack->shape};
            } else {
                trade = {TradeRequest::Kind::Sell, stack->item, playerSlot(view), input.shiftDown(), stack->quality};
            }
            return;
        }
        return;
    }
    const bool left = input.mousePressed(engine::MouseButton::Left);
    const bool right = input.mousePressed(engine::MouseButton::Right);
    if (!left && !right) return;
    const ItemDb& db = ctx.items.db();

    for (const SlotView& view : layout.slots) {
        if (!view.rect.contains(ctx.mouse.x, ctx.mouse.y)) continue;
        ItemStack* slot = slotStack(view, ctx);
        if (!slot) return;
        if (view.group == Group::Equipment) {  // worn things (game/equipment): only what fits goes on
            if (left && input.shiftDown() && held_.empty()) {
                unequipInto(*slot, ctx.inventory.slots, db, PlayerInventory::kBackpackBegin);
            } else {
                clickEquipSlot(held_, *slot, static_cast<EquipSlot>(view.index), db);
            }
            return;
        }
        if (view.group == Group::Chest && ctx.wallet && held_.empty() && !slot->empty() && slot->item == ctx.walletItem) {
            *ctx.wallet += slot->count;  // coins go straight into the wallet
            slot->clear();
            return;
        }
        if (left && input.shiftDown() && held_.empty()) {
            constexpr int kBackpack = PlayerInventory::kBackpackBegin;
            if (view.group == Group::Chest) {
                quickMove(*slot, ctx.inventory.slots, db);
            } else if (ctx.chest) {
                quickMove(*slot, *ctx.chest, db);
            } else if (mode_ == Mode::Inventory && ctx.equipment && equipFrom(*slot, *ctx.equipment, ctx.inventory.slots, db)) {
                // something wearable: put on (what was worn takes its place)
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
        ItemStack one = held_;
        one.count = 1;
        drops.push_back(std::move(one));
        if (--held_.count <= 0) held_.clear();
    }
}

float InventoryScreen::top(const Context& ctx) const {
    float y = static_cast<float>(ctx.canvas.pixelHeight);
    const Layout layout = currentLayout(ctx);
    for (const PanelView& panel : layout.panels) {
        // (The inventory window's crafting panel is at the right, under the toasts: it counts.)
        if (mode_ == Mode::Inventory || layout.crafting.w <= 0.0f || panel.rect.x != layout.crafting.x) {
            y = std::min(y, panel.rect.y);
        }
    }
    return y;
}

void InventoryScreen::draw(engine::UiBatch& batch, const Context& ctx) const {
    if (!isOpen()) return;
    const ui::Canvas& canvas = ctx.canvas;
    const int s = canvas.scale;
    const float u = canvas.px(1.0f);
    const Layout layout = currentLayout(ctx);  // (with the trader's stock as it is now)
    const ItemDb& db = ctx.items.db();
    const TradeDesk* trade = mode_ == Mode::Trade ? ctx.trade : nullptr;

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
    if (layout.footer.w > 0.0f) batch.rect({layout.footer.x, layout.footer.y - u * 2, layout.footer.w, u}, rgba(Pal::Sand));
    for (const SlotView& view : layout.slots) {
        const bool hover = view.rect.contains(ctx.mouse.x, ctx.mouse.y);
        if (hover) hovered = &view;
        const bool hand = view.group == Group::Hotbar && view.index == ctx.inventory.selected;
        ui::drawSlot(batch, canvas, view.rect,
                     hand ? ui::SlotLook::Selected : (hover ? ui::SlotLook::Hover : ui::SlotLook::Normal));
    }
    // Pass 2: icons (the trade window greys what the trader won't buy).
    for (const SlotView& view : layout.slots) {
        const ItemStack* stack = slotStack(view, ctx);
        if (!stack || stack->empty()) {
            if (view.group == Group::Equipment) equipui::drawSilhouette(batch, canvas, static_cast<EquipSlot>(view.index), view.rect);
            continue;
        }
        if (trade && playerGroup(view.group) && !trade->buys(stack->item)) {
            batch.image(&ctx.items.icons(), db.iconLayer(stack->item),
                        {view.rect.x + u * ui::kIconInset, view.rect.y + u * ui::kIconInset, u * kIconSize, u * kIconSize},
                        {255, 255, 255, kGreyAlpha});
            ui::drawQualityMark(batch, canvas, db, stack->quality, view.rect);
        } else {
            ui::drawStackIcon(batch, canvas, ctx.items, *stack, view.rect);
        }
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
    // The wallet, at the right of the backpack's title.
    if (ctx.coins >= 0 && layout.wallet.w > 0.0f) {
        const float w = ui::coinsWidth(batch, canvas, ctx.coins);
        ui::drawCoins(batch, canvas, layout.wallet.right() - w - u, layout.wallet.y, ctx.coins,
                      ctx.coinFlash > 0.0f ? Pal::Ochre : Pal::Black);
    }
    if (trade) drawTrade(batch, ctx, layout);
    if (layout.equipStats.w > 0.0f) {  // under the worn things: what they give (over an empty slot: what goes there)
        const ItemStack* over = hovered && hovered->group == Group::Equipment ? slotStack(*hovered, ctx) : nullptr;
        equipui::drawStats(batch, canvas, layout.equipStats, ctx.equipStats,
                           over && over->empty() ? std::optional<EquipSlot>(static_cast<EquipSlot>(hovered->index)) : std::nullopt);
    }

    // Tooltip for the hovered item.
    const ItemStack* hoveredStack = hovered ? slotStack(*hovered, ctx) : nullptr;
    if (held_.empty() && hoveredStack && !hoveredStack->empty()) drawTooltip(batch, ctx, *hovered, *hoveredStack);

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

// The trader's line over the stock, a price under each stock slot (Rose when the wallet
// can't pay it), the purse and a scroll mark at the bottom.
void InventoryScreen::drawTrade(engine::UiBatch& batch, const Context& ctx, const Layout& layout) const {
    const ui::Canvas& canvas = ctx.canvas;
    const int s = canvas.scale;
    const float u = canvas.px(1.0f);
    const TradeDesk& trade = *ctx.trade;
    const engine::BitmapFont& font = batch.font();

    if (!ctx.traderLine.empty() && layout.quote.w > 0.0f) {
        const std::string quoted = "\"" + std::string(ctx.traderLine) + "\"";
        const std::vector<std::string> lines = engine::wrapText(font, quoted, static_cast<int>(layout.quote.w / u));
        float y = layout.quote.y;
        for (std::size_t i = 0; i < lines.size() && i < static_cast<std::size_t>(kQuoteLines); ++i) {
            std::string line = lines[i];
            if (i + 1 == static_cast<std::size_t>(kQuoteLines) && lines.size() > i + 1) line += "...";
            batch.text(layout.quote.x + u, y, line, s, rgba(Pal::Umber));
            y += u * static_cast<float>(font.lineHeight);
        }
    }
    for (const SlotView& view : layout.slots) {
        if (view.group != Group::Stock) continue;
        const ItemStack* stack = slotStack(view, ctx);
        if (!stack || stack->empty()) continue;
        const int price = trade.buyPrice(stack->item, stack->quality);
        const std::string text = std::to_string(price);
        const float w = batch.textWidth(text, s);
        const float x = std::round((view.rect.x + 0.5f * (view.rect.w - w)) / u) * u;
        batch.text(x, view.rect.bottom() + u, text, s, rgba(ctx.coins >= 0 && price > ctx.coins ? Pal::Rose : Pal::Umber));
    }
    // The purse, and where the stock goes on when it doesn't fit.
    const std::string purse = std::string(ctx.traderName) + "'s purse ";
    const Pal purseColor = trade.purse() > 0 ? Pal::Umber : Pal::Rose;
    const float pw = batch.text(layout.footer.x + u, layout.footer.y, purse, s, rgba(purseColor));
    ui::drawCoins(batch, canvas, layout.footer.x + u + pw, layout.footer.y, trade.purse(), purseColor);
    const int rows = rowsFor(static_cast<int>(stock_.size()));
    std::string right = "Shift: x" + std::to_string(TradeDesk::kManyBuy);
    if (rows > layout.stockRows) {
        right = "Wheel: " + std::to_string(stockScroll_ + 1) + "-" +
                std::to_string(std::min(rows, stockScroll_ + layout.stockRows)) + "/" + std::to_string(rows);
    } else if (stock_.empty()) {
        right = "Sold out";
    }
    batch.text(layout.footer.right() - batch.textWidth(right, s) - u, layout.footer.y, right, s, rgba(Pal::Slate));
}

void InventoryScreen::drawTooltip(engine::UiBatch& batch, const Context& ctx, const SlotView& hovered,
                                  const ItemStack& stack) const {
    const ui::Canvas& canvas = ctx.canvas;
    const int s = canvas.scale;
    const float u = canvas.px(1.0f);
    const ItemDb& db = ctx.items.db();
    const ItemDef* def = db.find(stack.item);
    const std::string name = db.displayName(stack);
    const QualityDef& quality = db.quality(stack.quality);
    std::string kind = def ? capitalized(categoryName(def->category)) : "Unknown item";
    if (def && !def->teaches.empty()) kind = "Book of the smith's craft";
    if (def && def->weapon != WeaponClass::None) kind += " - " + capitalized(weaponClassName(def->weapon));
    if (def && def->tier > 0 && (def->weapon != WeaponClass::None || !def->tool.empty())) {
        kind += ", tier " + std::to_string(def->tier);
    }
    if (def && def->food.edible()) kind += " - heals " + std::to_string(static_cast<int>(std::lround(def->food.heal)));
    if (def && def->equip.wearable()) kind = equipKind(*def);  // "Armor - Chest, tier 3" (game/equipment)
    // In the trade window: what it costs, or what the trader pays for it.
    struct Extra {
        std::string text;
        Pal color;
        bool silhouette = false;  // the forged shape's picture goes under this line
    };
    std::vector<Extra> extras;
    // A forged piece's quality and what it does: "Fine: damage +8%, worth x1.5".
    std::string qualityLine;
    if (stack.quality != 0) {
        const auto percent = [](float scale) {
            const int p = static_cast<int>(std::lround((scale - 1.0f) * 100.0f));
            return (p >= 0 ? "+" : "") + std::to_string(p) + "%";
        };
        const auto times = [](float scale) {
            char text[16];
            std::snprintf(text, sizeof(text), "%g", static_cast<double>(std::round(scale * 10.0f) / 10.0f));
            return std::string("x") + text;
        };
        qualityLine = quality.name + ":";
        if (def && def->weapon != WeaponClass::None) qualityLine += " damage " + percent(quality.damage) + ",";
        if (def && !def->tool.empty() && def->weapon == WeaponClass::None) qualityLine += " power " + percent(quality.power) + ",";
        if (def && def->equip.stats.defense > 0.0f) qualityLine += " defense " + percent(quality.defense) + ",";
        qualityLine += " worth " + times(quality.value);
    }
    if (mode_ == Mode::Trade && ctx.trade) {
        const TradeDesk& trade = *ctx.trade;
        const std::string trader(ctx.traderName);
        const int q = stack.quality;
        if (hovered.group == Group::Stock) {
            const int price = trade.buyPrice(stack.item, q);
            extras.push_back({"Price: " + coins(price) + "   (" + std::to_string(stack.count) + " left)",
                              ctx.coins >= 0 && price > ctx.coins ? Pal::Rose : Pal::Forest});
            extras.push_back({"Click: buy 1   Shift: " + std::to_string(TradeDesk::kManyBuy), Pal::Slate});
        } else if (!trade.buys(stack.item)) {
            extras.push_back({trader + " doesn't buy this", Pal::Rose});
        } else {
            const int lot = trade.sellLot(stack.item, q);
            const int each = trade.sellTotal(stack.item, lot, q);
            extras.push_back({lot <= 1 ? "Sells for " + coins(each)
                                       : "Sells: " + std::to_string(lot) + " for " + coins(each),
                              stack.count < lot ? Pal::Umber : Pal::Forest});
            int all = stack.count;  // whole lots
            while (all > 1 && trade.sellTotal(stack.item, all - 1, q) == trade.sellTotal(stack.item, all, q)) --all;
            if (stack.count > lot) {
                extras.push_back({"Shift: " + std::to_string(all) + " for " + coins(trade.sellTotal(stack.item, all, q)),
                                  Pal::Slate});
            }
        }
    }
    if (def && !def->teaches.empty()) {
        extras.insert(extras.begin(), {"RMB in hand: read it", Pal::Violet});
    }
    // The details (held Shift): what it really does with this quality and the player's skill,
    // and a forged piece's shape as the anvil left it.
    std::vector<Extra> details;
    const ui::Silhouette silhouette = ctx.shift ? ui::silhouetteOf(stack.shape) : ui::Silhouette{};
    const engine::Vec2 silhouetteBox = ui::silhouetteBox(canvas, silhouette);
    if (!silhouette.empty()) details.push_back({"Forged shape:", Pal::Slate, true});
    if (def) {
        const auto num = [](float v) {
            char text[24];
            std::snprintf(text, sizeof(text), "%.1f", static_cast<double>(v));
            std::string out = text;
            if (out.size() > 2 && out.compare(out.size() - 2, 2, ".0") == 0) out.resize(out.size() - 2);
            return out;
        };
        const auto percent = [](float scale) {
            const int p = static_cast<int>(std::lround((scale - 1.0f) * 100.0f));
            return (p >= 0 ? "+" : "") + std::to_string(p) + "%";
        };
        if (def->weapon != WeaponClass::None && def->damage > 0.0f) {
            float skillScale = 1.0f;
            std::string why = "base " + num(def->damage);
            if (stack.quality != 0) why += ", " + quality.name + " " + percent(quality.damage);
            if (ctx.skills && ctx.playerSkills) {
                if (const SkillDef* skill = ctx.skills->forWeapon(def->weapon)) {
                    skillScale = ctx.playerSkills->damageScale(*ctx.skills, skill);
                    if (std::fabs(skillScale - 1.0f) > 0.004f) {
                        why += ", " + skill->name + " " + std::to_string(ctx.playerSkills->level(*ctx.skills, skill->id)) +
                               " " + percent(skillScale);
                    }
                }
            }
            details.push_back({"Damage per hit: " + num(def->damage * quality.damage * skillScale), Pal::Black});
            if (why != "base " + num(def->damage)) details.push_back({"  " + why, Pal::Slate});
            details.push_back({"Speed " + num(def->attackSpeed) + "x   Reach " + num(def->reach) + "x", Pal::Black});
        }
        if (!def->tool.empty()) {
            details.push_back({"Tool: " + def->tool + ", tier " + std::to_string(def->toolTier) + ", power " +
                                   num(def->toolPower * quality.power),
                               Pal::Black});
        }
        if (def->food.edible()) {
            std::string food = "Restores " + num(def->food.heal) + " health";
            if (def->food.stamina > 0.0f) food += ", " + num(def->food.stamina) + " stamina";
            if (def->food.mana > 0.0f) food += ", " + num(def->food.mana) + " mana";
            details.push_back({food, Pal::Black});
        }
        for (const EquipLine& line : equipDetails(db, stack, ctx.equipment)) details.push_back({line.text, line.color});
        if (ctx.values) {
            const float each = ctx.values->of(stack.item) * quality.value;
            if (each > 0.0f) {
                details.push_back({"Worth about " + num(each) + (stack.count > 1 ? " coins each" : " coins"), Pal::Umber});
            }
        }
        if (def->maxStack > 1) {
            details.push_back({"Stack " + std::to_string(stack.count) + " / " + std::to_string(def->maxStack), Pal::Slate});
        }
    }
    if (!details.empty()) {
        if (ctx.shift) {
            extras.insert(extras.begin(), details.begin(), details.end());
        } else if (ctx.shiftHint) {
            extras.insert(extras.begin(), {"Hold Shift: details", Pal::Slate});
        }
    }
    const std::vector<std::string> lines =
        def ? engine::wrapText(batch.font(), def->description, kTooltipWidth) : std::vector<std::string>{};
    float w = std::max(batch.textWidth(name, s), batch.textWidth(kind, s));
    w = std::max(w, batch.textWidth(qualityLine, s));
    for (const std::string& line : lines) w = std::max(w, batch.textWidth(line, s));
    for (const Extra& e : extras) w = std::max(w, batch.textWidth(e.text, s));
    if (!silhouette.empty()) w = std::max(w, silhouetteBox.x);
    const float lineH = u * static_cast<float>(batch.font().lineHeight);
    const float pictureH = silhouette.empty() ? 0.0f : silhouetteBox.y + u * 2;
    const float h = u * 8 + lineH * (qualityLine.empty() ? 2.0f : 3.0f) +
                    (lines.empty() ? 0.0f : u * 3 + lineH * static_cast<float>(lines.size())) +
                    (extras.empty() ? 0.0f : u * 3 + lineH * static_cast<float>(extras.size())) + pictureH;
    // At the mouse, up and left of the cursor's tip, following it (flipped where the screen
    // ends): the space up and right of the pointer stays clear.
    const UiRect box = ui::tooltipRect(canvas, ctx.mouse, w + u * 12, h);
    const float x = box.x, y = box.y, boxW = box.w;
    ui::drawPanel(batch, canvas, box, Pal::PeachLight);
    if (stack.quality != 0) {  // a forged piece: the tooltip framed in its quality's color
        batch.border({x + u, y + u, boxW - 2 * u, h - 2 * u}, u, rgba(quality.color));
    }
    float ty = y + u * 5;
    batch.text(x + u * 6, ty, name, s, rgba(stack.quality != 0 ? quality.color : Pal::Black));
    ty += lineH;
    batch.text(x + u * 6, ty, kind, s, rgba(def ? categoryColor(def->category) : Pal::Slate));
    ty += lineH;
    if (!qualityLine.empty()) {
        batch.text(x + u * 6, ty, qualityLine, s, rgba(quality.color));
        ty += lineH;
    }
    ty += u * 3;
    for (const std::string& line : lines) {
        batch.text(x + u * 6, ty, line, s, rgba(Pal::Umber));
        ty += lineH;
    }
    if (!extras.empty() && !lines.empty()) ty += u * 3;
    for (const Extra& e : extras) {
        batch.text(x + u * 6, ty, e.text, s, rgba(e.color));
        ty += lineH;
        if (e.silhouette) {
            // In its metal's colors: a weapon's `look metal`, else (forged armor) its tier's metal.
            const ItemDef* item = db.find(stack.item);
            const std::string_view metal = !item ? std::string_view{}
                                           : !item->look.metal.empty() ? std::string_view(item->look.metal)
                                                                       : ui::tierMetal(item->tier);
            ui::drawSilhouette(batch, canvas, silhouette, ui::metalTones(metal), x + u * 6, ty);
            ty += pictureH;
        }
    }
}

}  // namespace rpg
