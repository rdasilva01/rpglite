#include "game/trade/trading.h"

#include <algorithm>
#include <cmath>

#include "engine/math/hash.h"

namespace rpg {
namespace {

using engine::Vec2;
using engine::Vec3;

constexpr std::size_t kMaxRememberedSettlements = 64;  // trader assignments kept (cheap to redo)

Vec2 xz(Vec3 v) {
    return {v.x, v.z};
}

std::uint32_t idHash(std::uint64_t id) {
    return engine::hashCombine(static_cast<std::uint32_t>(id), static_cast<std::uint32_t>(id >> 32));
}

}  // namespace

bool Trading::load(const std::string& path, const ItemDb& items, const RecipeDb& recipes) {
    const bool ok = shops_.load(path, items);
    revalue(items, recipes);  // shops may have moved: assignments and the open counter follow
    return ok;
}

void Trading::revalue(const ItemDb& items, const RecipeDb& recipes) {
    values_ = ItemValues::compute(items, recipes, shops_.db().valueRules());
    traders_.clear();
    if (!desk_) return;
    if (!shops().find(shopId_)) {
        close();
        return;
    }
    openDesk(items, seed_, day_);
}

int Trading::addCoins(int coins) {
    const int before = coins_;
    coins_ = static_cast<int>(std::clamp<std::int64_t>(static_cast<std::int64_t>(coins_) + coins, 0, kMaxCoins));
    return coins_ - before;
}

const ShopDef* Trading::shopOf(const Villager& v, const Villagers& villagers, std::uint32_t seed) {
    const Trader* trader = traderOf(v, villagers, seed);
    return trader ? trader->shop : nullptr;
}

const Trader* Trading::traderOf(const Villager& v, const Villagers& villagers, std::uint32_t seed) {
    if (!v.settlement) return nullptr;
    const std::uint64_t settlement = v.settlement->id;
    auto found = traders_.find(settlement);
    if (found == traders_.end()) {
        // Everyone living there (a settlement's villagers come and go together).
        std::vector<const Resident*> residents;
        for (const auto& other : villagers.all()) {
            if (other->settlement && other->settlement->id == settlement) residents.push_back(&other->resident);
        }
        if (traders_.size() >= kMaxRememberedSettlements) traders_.clear();
        auto& traders = traders_[settlement];
        for (Trader& t : tradersOf(seed, *v.settlement, residents, shops())) traders[t.resident] = std::move(t);
        found = traders_.find(settlement);
    }
    const auto trader = found->second.find(v.resident.id);
    return trader == found->second.end() ? nullptr : &trader->second;
}

Trading::Closed Trading::closed(const Villager& v, float hour) {
    if (v.indoors || v.mode == Villager::Mode::Home || v.asleepAt(hour)) return Closed::Night;
    if (v.mode == Villager::Mode::Shelter) return Closed::Danger;
    return Closed::Open;
}

std::string Trading::closedText(Closed why, const Villager& v) {
    const std::string& name = v.resident.name;
    switch (why) {
        case Closed::Open: return {};
        case Closed::Night:
            return name + (v.resident.stall >= 0 ? " has gone home for the night" : " has closed up for the night");
        case Closed::Danger: return name + " is hiding from danger";
    }
    return {};
}

void Trading::gather(const Villagers& villagers, std::uint32_t seed, Vec3 center, float radius, std::vector<Interactable>& out,
                     std::size_t first) {
    for (std::size_t i = first; i < out.size(); ++i) {
        const Villager* v = villagers.find(out[i].id);
        if (v && shopOf(*v, villagers, seed)) {
            out[i].verb = "Trade with";
            out[i].icon = std::string(kCoinItem);
        }
    }
    // Gone in for the night: their stall (or door) says so.
    for (const auto& ptr : villagers.all()) {
        const Villager& v = *ptr;
        if (!v.indoors || !v.settlement) continue;
        const Settlement& s = *v.settlement;
        const bool stall = v.resident.stall >= 0 && v.resident.stall < static_cast<int>(s.stalls.size());
        const Vec2 at = stall ? s.stalls[static_cast<std::size_t>(v.resident.stall)].position : v.door;
        if (engine::length(at - xz(center)) > radius || !shopOf(v, villagers, seed)) continue;
        Interactable it;
        it.id = v.resident.id;
        it.position = {at.x, v.body.position.y, at.y};
        it.promptHeight = stall ? 2.1f : 2.3f;
        it.verb = stall ? "Trade at" : "Knock at";
        it.name = v.resident.name + (stall ? "'s stall" : "'s door");
        it.icon = std::string(kCoinItem);
        out.push_back(std::move(it));
    }
}

VendorState& Trading::vendor(std::uint64_t id, std::int64_t day) {
    VendorState& state = vendors_[id];
    if (state.day != day) {  // a new day: what happened before is forgotten
        state = VendorState{};
        state.day = day;
    }
    return state;
}

void Trading::openDesk(const ItemDb& items, std::uint32_t seed, std::int64_t day) {
    const ShopDef* shop = shops().find(shopId_);
    if (!shop) {
        close();
        return;
    }
    day_ = day;
    seed_ = seed;
    VendorState& state = vendor(trader_, day);
    desk_.emplace(*shop, where_, items, values_, dailyStock(*shop, where_, items, values_, seed, trader_, day), state);
}

bool Trading::open(const Villager& v, Villagers& villagers, std::uint32_t seed, double hours, const ItemDb& items,
                   std::string greeting) {
    const ShopDef* shop = shopOf(v, villagers, seed);
    if (!shop || !v.settlement) return false;
    trader_ = v.resident.id;
    shopId_ = shop->id;
    where_ = v.settlement->kind;
    traderName_ = v.resident.name;
    settlementName_ = v.settlement->name;
    role_ = v.resident.role;
    title_ = traderName_ + " - " + shop->nameAt(where_);
    line_ = std::move(greeting);
    traderAt_ = v.body.position + Vec3{0.0f, v.height * 0.55f, 0.0f};
    flash_ = 0.0f;
    openDesk(items, seed, tradeDay(hours));
    return desk_.has_value();
}

void Trading::close() {
    desk_.reset();
    trader_ = 0;
}

void Trading::trade(const TradeRequest& request, TradeWorld& w) {
    if (!desk_ || request.kind == TradeRequest::Kind::None || !w.inventory) return;
    const ShopDef& shop = desk_->shop();
    const DialogueVars vars{traderName_, settlementName_, settlementKindName(where_), role_, shop.goods};
    const auto react = [&](std::string_view role) {
        if (!w.dialogue) return;
        std::string said = w.dialogue->pick(role, engine::hashCombine(idHash(trader_), ++trades_), vars);
        if (!said.empty()) line_ = std::move(said);
    };
    TradeResult r;
    if (request.kind == TradeRequest::Kind::Buy) {
        r = desk_->buy(request.item, request.many ? TradeDesk::kManyBuy : 1, coins_, *w.inventory, request.quality,
                       request.shape);
        if (r.ok()) {
            if (w.coinToast) w.coinToast(-r.coins);
            if (w.itemToast) w.itemToast(r.item, r.count, r.quality);
            react("trade_buy");
        } else if (r.block == TradeBlock::NoCoins) {
            react("trade_short");
        }
    } else {
        if (request.slot < 0 || request.slot >= w.inventory->size()) return;
        r = desk_->sell((*w.inventory)[request.slot], request.many, coins_);
        if (r.ok()) {
            if (w.coinToast) w.coinToast(r.coins);
            react("trade_sell");
        } else if (r.block == TradeBlock::Broke) {
            react("trade_broke");
        } else if (r.block == TradeBlock::WontBuy) {
            react("trade_refuse");
        }
    }
    // Why it didn't go through, or stopped short (a stock that ran out isn't worth a word).
    if (r.block != TradeBlock::None && (!r.ok() || r.block != TradeBlock::SoldOut) && w.toast) {
        w.toast(tradeBlockText(r.block, traderName_), Pal::Rose);
    }
    if (!r.ok()) return;
    flash_ = 1.0f;
    // Coins glinting between the trader's hands and the player's.
    if (w.particles) {
        engine::Particle p;
        p.position = traderAt_;
        p.size = 0.06f;
        p.endSize = 0.02f;
        p.life = 0.75f;
        p.gravity = 4.0f;
        p.drag = 1.5f;
        p.fadeOut = 0.4f;
        const std::uint32_t seed = engine::hashCombine(w.seed ^ idHash(trader_), trades_ * 2u + 1u);
        p.color = engine::toRgba8(color(Pal::Yellow));
        w.particles->burst(p, 7, {0.0f, 1.0f, 0.0f}, 0.8f, 1.0f, 2.2f, seed);
        p.color = engine::toRgba8(color(Pal::Butter));
        p.size = 0.045f;
        w.particles->burst(p, 5, {0.0f, 1.0f, 0.0f}, 0.9f, 0.8f, 1.8f, engine::hash32(seed));
    }
}

std::optional<std::string> Trading::tick(float dt, Villagers& villagers, Vec3 player, float hour, double hours,
                                         std::uint32_t seed, const ItemDb& items) {
    flash_ = std::max(0.0f, flash_ - 2.5f * dt);
    if (!desk_) return std::nullopt;
    const Villager* v = villagers.find(trader_);
    if (!v) return traderName_ + " has gone";
    if (const Closed why = closed(*v, hour); why != Closed::Open) return closedText(why, *v);
    if (engine::length(xz(v->body.position - player)) > kUseRange) return std::string();  // walked away
    villagers.attend(trader_, 1.0f);
    traderAt_ = v->body.position + Vec3{0.0f, v->height * 0.55f, 0.0f};
    if (tradeDay(hours) != day_) openDesk(items, seed, tradeDay(hours));  // dawn while trading: new stock
    return std::nullopt;
}

TradeState Trading::state(double hours) const {
    TradeState out;
    out.coins = coins_;
    const std::int64_t day = tradeDay(hours);
    for (const auto& [id, vendor] : vendors_) {
        if (vendor.day == day && !vendor.empty()) out.vendors[id] = vendor;
    }
    return out;
}

void Trading::restore(const TradeState& state) {
    close();
    coins_ = std::clamp(state.coins, 0, kMaxCoins);
    vendors_.clear();
    for (const auto& [id, vendor] : state.vendors) vendors_[id] = vendor;
}

}  // namespace rpg
