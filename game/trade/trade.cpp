#include "game/trade/trade.h"

#include <algorithm>
#include <cmath>

#include "engine/core/text.h"
#include "engine/math/hash.h"

namespace rpg {
namespace {

constexpr std::uint32_t kStockSalt = 0x5f0c4b2du;
constexpr float kEpsilon = 1e-4f;  // float slack in lot sizes (0.25 x 4 is a whole coin)

std::uint32_t low(std::uint64_t v) {
    return static_cast<std::uint32_t>(v);
}
std::uint32_t high(std::uint64_t v) {
    return static_cast<std::uint32_t>(v >> 32);
}

int countIn(const std::map<std::string, int>& map, std::string_view item) {
    const auto found = map.find(std::string(item));
    return found == map.end() ? 0 : found->second;
}

}  // namespace

std::string stockKey(std::string_view item, int quality, const ForgedShape& shape) {
    if (!shape.empty()) return std::string(item) + "@" + std::to_string(quality) + "#" + encodeShape(shape);
    if (quality == 0) return std::string(item);
    return std::string(item) + "@" + std::to_string(quality);
}

std::string stockKey(const ItemStack& stack) {
    return stockKey(stack.item, stack.quality, stack.shape);
}

ItemStack stockEntry(std::string_view key, int count) {
    ForgedShape shape;
    if (const std::size_t hash = key.rfind('#'); hash != std::string_view::npos) {
        shape = decodeShape(key.substr(hash + 1)).value_or(ForgedShape{});
        key = key.substr(0, hash);
    }
    const std::size_t at = key.rfind('@');
    if (at == std::string_view::npos) return {std::string(key), count, 0, shape};
    const std::optional<int> quality = engine::parseInt(key.substr(at + 1));
    return {std::string(key.substr(0, at)), count, quality ? clampQuality(*quality) : 0, shape};
}

std::int64_t tradeDay(double totalHours) {
    return static_cast<std::int64_t>(std::floor((totalHours - kRestockHour) / 24.0));
}

std::vector<ItemStack> dailyStock(const ShopDef& shop, SettlementKind where, const ItemDb& items,
                                  const ItemValues& values, std::uint32_t seed, std::uint64_t trader, std::int64_t day) {
    const auto dayBits = static_cast<std::uint64_t>(day);
    std::uint32_t base = engine::hashCombine(engine::hash32(seed ^ kStockSalt), low(trader));
    base = engine::hashCombine(engine::hashCombine(base, high(trader)), low(dayBits));
    base = engine::hashCombine(base, high(dayBits));
    const int tier = shop.tierAt(where);
    const auto bit = static_cast<std::uint8_t>(1u << static_cast<unsigned>(where));
    std::vector<ItemStack> out;
    for (std::size_t l = 0; l < shop.sells.size(); ++l) {
        const StockLine& line = shop.sells[l];
        if ((line.where & bit) == 0) continue;
        for (const ItemDef& item : items.items()) {
            if (!line.what.matches(item) || item.tier > tier || values.of(item.id) <= 0.0f) continue;
            const std::uint32_t h =
                engine::hashCombine(engine::hashCombine(base, static_cast<std::uint32_t>(l)), engine::hashString(item.id));
            if (engine::unitFloat(h) >= line.chance) continue;
            const int span = line.max - line.min + 1;
            const int count =
                line.min + std::min(static_cast<int>(engine::unitFloat(engine::hash32(h)) * static_cast<float>(span)), span - 1);
            if (count <= 0) continue;
            const auto same = std::find_if(out.begin(), out.end(), [&](const ItemStack& s) { return s.item == item.id; });
            if (same != out.end()) {
                same->count += count;
            } else {
                out.push_back({item.id, count});
            }
        }
    }
    return out;
}

std::string tradeBlockText(TradeBlock block, std::string_view trader) {
    switch (block) {
        case TradeBlock::None: return {};
        case TradeBlock::NoCoins: return "Not enough coins";
        case TradeBlock::Broke: return std::string(trader) + " can't afford that";
        case TradeBlock::WontBuy: return std::string(trader) + " doesn't buy that";
        case TradeBlock::SoldOut: return "Sold out";
        case TradeBlock::NoRoom: return "Inventory full";
        case TradeBlock::TooFew: return "Not worth a coin";
    }
    return {};
}

TradeDesk::TradeDesk(const ShopDef& shop, SettlementKind where, const ItemDb& items, const ItemValues& values,
                     std::vector<ItemStack> dayStock, VendorState& state)
    : shop_(&shop), where_(where), items_(&items), values_(&values), dayStock_(std::move(dayStock)), state_(&state) {}

std::vector<ItemStack> TradeDesk::stock() const {
    std::vector<ItemStack> out;
    for (const ItemStack& s : dayStock_) {  // the day's stock is all Common: its keys are item ids
        const int n = s.count + countIn(state_->sold, s.item) - countIn(state_->bought, s.item);
        if (n > 0) out.push_back({s.item, n, 0});
    }
    for (const auto& [key, sold] : state_->sold) {
        const bool listed = std::any_of(dayStock_.begin(), dayStock_.end(), [&](const ItemStack& s) { return s.item == key; });
        const int n = sold - countIn(state_->bought, key);
        if (!listed && n > 0) out.push_back(stockEntry(key, n));
    }
    return out;
}

int TradeDesk::stockOf(std::string_view item, int quality, const ForgedShape& shape) const {
    const std::string key = stockKey(item, quality, shape);
    int n = countIn(state_->sold, key) - countIn(state_->bought, key);
    if (quality == 0 && shape.empty()) {
        for (const ItemStack& s : dayStock_) {
            if (s.item == item) n += s.count;
        }
    }
    return std::max(n, 0);
}

float TradeDesk::worth(std::string_view item, int quality) const {
    return values_->of(item) * items_->quality(quality).value;
}

int TradeDesk::buyPrice(std::string_view item, int quality) const {
    return std::max(1, static_cast<int>(std::lround(worth(item, quality) * shop_->markup)));
}

float TradeDesk::sellRate(std::string_view item, int quality) const {
    const ItemDef* def = items_->find(item);
    if (!def || item == kCoinItem || !shop_->buysItem(*def)) return 0.0f;
    return worth(item, quality) * shop_->pays;
}

int TradeDesk::sellLot(std::string_view item, int quality) const {
    const float rate = sellRate(item, quality);
    if (rate <= 0.0f) return 0;
    return std::max(1, static_cast<int>(std::ceil(1.0f / rate - kEpsilon)));
}

int TradeDesk::sellTotal(std::string_view item, int count, int quality) const {
    return std::max(0, static_cast<int>(std::floor(static_cast<float>(count) * sellRate(item, quality) + kEpsilon)));
}

int TradeDesk::purse() const {
    return std::max(0, shop_->purseAt(where_) + state_->coins);
}

TradeResult TradeDesk::buy(std::string_view item, int count, int& wallet, Container& inventory, int quality,
                           const ForgedShape& shape) {
    TradeResult r;
    r.item = std::string(item);
    r.quality = quality;
    const ItemStack kind{r.item, 1, quality, shape};
    const int have = stockOf(item, quality, shape);
    const int price = buyPrice(item, quality);
    const int affordable = std::max(wallet, 0) / price;
    const int room = inventory.room(*items_, kind, 0, -1);
    // Whatever runs out first says why it stopped there.
    int n = std::max(count, 0);
    const auto limit = [&](int most, TradeBlock why) {
        if (most < n) {
            n = most;
            r.block = why;
        }
    };
    limit(have, TradeBlock::SoldOut);
    limit(affordable, TradeBlock::NoCoins);
    limit(room, TradeBlock::NoRoom);
    if (n <= 0) return r;
    ItemStack bought = kind;
    bought.count = n;
    inventory.add(*items_, bought);
    wallet -= n * price;
    state_->bought[stockKey(kind)] += n;
    state_->coins += n * price;
    r.count = n;
    r.coins = n * price;
    return r;
}

TradeResult TradeDesk::sell(ItemStack& slot, bool many, int& wallet) {
    TradeResult r;
    if (slot.empty()) return r;
    r.item = slot.item;
    r.quality = slot.quality;
    const int q = slot.quality;
    if (sellRate(slot.item, q) <= 0.0f) {
        r.block = TradeBlock::WontBuy;
        return r;
    }
    int n = many ? slot.count : std::min(sellLot(slot.item, q), slot.count);
    if (sellTotal(slot.item, n, q) < 1) {
        r.block = TradeBlock::TooFew;
        return r;
    }
    const int purse = this->purse();
    if (sellTotal(slot.item, n, q) > purse) {  // as many as the purse covers
        r.block = TradeBlock::Broke;
        while (n > 0 && sellTotal(slot.item, n, q) > purse) --n;
        if (n <= 0 || sellTotal(slot.item, n, q) < 1) return r;
    }
    // Whole lots only: items that wouldn't add a coin stay with the player.
    while (n > 1 && sellTotal(slot.item, n - 1, q) == sellTotal(slot.item, n, q)) --n;
    const int coins = sellTotal(slot.item, n, q);
    wallet = std::min(kMaxCoins, wallet + coins);
    state_->sold[stockKey(slot)] += n;  // a forged piece with its shape: they sell on that piece
    state_->coins -= coins;
    slot.count -= n;
    if (slot.count <= 0) slot.clear();
    r.count = n;
    r.coins = coins;
    return r;
}

}  // namespace rpg
