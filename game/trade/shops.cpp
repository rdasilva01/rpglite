#include "game/trade/shops.h"

#include <algorithm>
#include <cmath>

#include "engine/core/file.h"
#include "engine/core/log.h"
#include "engine/core/text.h"
#include "engine/math/hash.h"

namespace rpg {
namespace {

constexpr std::uint32_t kTradeSalt = 0x7ad3c0f1u;  // traders' own dice: residents never see them
constexpr std::string_view kPosts[] = {"stall", "shop", "hall", "tavern", "village", "farm", "hut"};
constexpr std::string_view kWhere[] = {"hut", "village", "town"};

std::uint32_t low(std::uint64_t v) {
    return static_cast<std::uint32_t>(v);
}
std::uint32_t high(std::uint64_t v) {
    return static_cast<std::uint32_t>(v >> 32);
}

std::optional<int> whereIndex(std::string_view word) {
    for (int i = 0; i < kSettlementKinds; ++i) {
        if (kWhere[i] == word) return i;
    }
    return std::nullopt;
}

// "key=value" -> (key, value); value empty without '='.
std::pair<std::string_view, std::string_view> setting(std::string_view word) {
    const std::size_t eq = word.find('=');
    if (eq == std::string_view::npos) return {word, {}};
    return {word.substr(0, eq), word.substr(eq + 1)};
}

}  // namespace

// --- selectors ---------------------------------------------------------------------------------

std::optional<ItemSelector> ItemSelector::parse(std::string_view word) {
    ItemSelector s;
    const std::size_t colon = word.find(':');
    if (colon == std::string_view::npos) {
        if (word.empty()) return std::nullopt;
        s.kind = Kind::Item;
        s.id = std::string(word);
        return s;
    }
    const std::string_view what = word.substr(0, colon), value = word.substr(colon + 1);
    if (value.empty()) return std::nullopt;
    if (what == "category") {
        for (int i = 0; i <= static_cast<int>(ItemCategory::Misc); ++i) {
            if (categoryName(static_cast<ItemCategory>(i)) == value) {
                s.kind = Kind::Category;
                s.category = static_cast<ItemCategory>(i);
                return s;
            }
        }
        return std::nullopt;
    }
    if (what == "weapon") {
        for (int i = 1; i <= static_cast<int>(kLastWeaponClass); ++i) {
            if (weaponClassName(static_cast<WeaponClass>(i)) == value) {
                s.kind = Kind::Weapon;
                s.weapon = static_cast<WeaponClass>(i);
                return s;
            }
        }
        return std::nullopt;
    }
    if (what == "tool") {
        s.kind = Kind::Tool;
        s.id = std::string(value);
        return s;
    }
    return std::nullopt;
}

bool ItemSelector::matches(const ItemDef& item) const {
    switch (kind) {
        case Kind::Item: return item.id == id;
        case Kind::Category: return item.category == category;
        case Kind::Weapon: return item.weapon == weapon;
        case Kind::Tool: return item.tool == id;
    }
    return false;
}

std::string ItemSelector::text() const {
    switch (kind) {
        case Kind::Item: return id;
        case Kind::Category: return "category:" + std::string(categoryName(category));
        case Kind::Weapon: return "weapon:" + std::string(weaponClassName(weapon));
        case Kind::Tool: return "tool:" + id;
    }
    return id;
}

// --- shops ----------------------------------------------------------------------------------------

bool ShopDef::buysItem(const ItemDef& item) const {
    return std::any_of(buys.begin(), buys.end(), [&](const ItemSelector& s) { return s.matches(item); });
}

bool ShopDef::runsAt(std::string_view post) const {
    return std::any_of(runs.begin(), runs.end(), [&](const std::string& p) { return postMatches(p, post); });
}

bool knownPost(std::string_view pattern) {
    const std::string_view base = pattern.substr(0, pattern.find(':'));
    if (std::find(std::begin(kPosts), std::end(kPosts), base) == std::end(kPosts)) return false;
    if (pattern.size() == base.size()) return true;
    const std::string_view qualifiers = pattern.substr(base.size() + 1);
    return !qualifiers.empty() && qualifiers.front() != ',' && qualifiers.back() != ',';
}

bool postMatches(std::string_view pattern, std::string_view post) {
    const std::size_t colon = pattern.find(':');
    const std::string_view base = pattern.substr(0, colon);
    const std::string_view postBase = post.substr(0, post.find(':'));
    if (base != postBase) return false;
    if (colon == std::string_view::npos) return true;  // "stall" fits every stall
    const std::string_view qualifier = post.size() > postBase.size() ? post.substr(postBase.size() + 1) : std::string_view();
    std::string_view options = pattern.substr(colon + 1);
    while (!options.empty()) {  // "stall:0,1": one of these
        const std::size_t comma = options.find(',');
        if (options.substr(0, comma) == qualifier) return true;
        if (comma == std::string_view::npos) break;
        options = options.substr(comma + 1);
    }
    return false;
}

bool ShopDb::parse(std::string_view text, ShopDb& out, std::vector<std::string>& errors) {
    out = ShopDb{};
    const std::size_t before = errors.size();
    ShopDef* current = nullptr;
    engine::forEachLine(text, [&](int line, std::string_view raw) {
        const auto error = [&](const std::string& message) {
            errors.push_back("line " + std::to_string(line) + ": " + message);
        };
        const std::string_view stripped = engine::trim(engine::stripComment(raw));
        const std::vector<std::string_view> words = engine::splitWords(stripped);
        if (words.empty()) return;
        const std::string_view key = words[0];
        const std::string_view rest = engine::trim(stripped.substr(key.size()));

        if (key == "values") {  // values craft=1.3 labor=0.5 level=0.2
            for (std::size_t i = 1; i < words.size(); ++i) {
                const auto [name, value] = setting(words[i]);
                const std::optional<float> v = engine::parseFloat(value);
                if (!v || *v < 0.0f || *v > 100.0f) return error("values: expected 'craft=N labor=N level=N'");
                if (name == "craft") {
                    out.values_.craft = *v;
                } else if (name == "labor") {
                    out.values_.labor = *v;
                } else if (name == "level") {
                    out.values_.level = *v;
                } else {
                    return error("values: unknown setting '" + std::string(name) + "' (craft labor level)");
                }
            }
            return;
        }
        if (key == "shop") {
            current = nullptr;
            if (words.size() != 2) return error("expected 'shop <id>'");
            if (out.find(words[1])) return error("shop '" + std::string(words[1]) + "' is defined twice");
            ShopDef def;
            def.id = std::string(words[1]);
            def.name = def.id;
            out.shops_.push_back(std::move(def));
            current = &out.shops_.back();
            return;
        }
        if (!current) return error("expected 'shop <id>' or 'values', got '" + std::string(key) + "'");
        ShopDef& shop = *current;
        if (key == "name") {
            if (rest.empty()) return error("expected 'name <display name>'");
            shop.name = std::string(rest);
        } else if (key == "named") {  // named <hut|village|town> <display name>
            const std::optional<int> at = words.size() >= 3 ? whereIndex(words[1]) : std::nullopt;
            if (!at) return error("expected 'named hut|village|town <display name>'");
            shop.named[static_cast<std::size_t>(*at)] = std::string(engine::trim(rest.substr(words[1].size())));
        } else if (key == "goods") {
            if (rest.empty()) return error("expected 'goods <what they sell>'");
            shop.goods = std::string(rest);
        } else if (key == "runs") {
            if (words.size() < 2) return error("expected 'runs <post> ...'");
            for (std::size_t i = 1; i < words.size(); ++i) {
                if (!knownPost(words[i])) {
                    return error("runs: unknown post '" + std::string(words[i]) +
                                 "' (stall[:<variants>] shop hall tavern village farm hut[:<roles>])");
                }
                shop.runs.emplace_back(words[i]);
            }
        } else if (key == "weight" || key == "markup" || key == "pays") {
            const std::optional<float> v = words.size() == 2 ? engine::parseFloat(words[1]) : std::nullopt;
            if (!v || *v <= 0.0f || *v > 100.0f) return error("expected '" + std::string(key) + " <positive number>'");
            if (key == "weight") shop.weight = *v;
            if (key == "markup") shop.markup = *v;
            if (key == "pays") shop.pays = *v;
        } else if (key == "purse" || key == "tiers") {  // purse hut=N village=N town=N
            if (words.size() < 2) return error("expected '" + std::string(key) + " hut=N village=N town=N'");
            PerSettlement& numbers = key == "purse" ? shop.purse : shop.tiers;
            for (std::size_t i = 1; i < words.size(); ++i) {
                const auto [where, value] = setting(words[i]);
                const std::optional<int> at = whereIndex(where);
                const std::optional<int> n = engine::parseInt(value);
                if (!at || !n || *n < 0 || *n > 1000000) {
                    return error(std::string(key) + ": expected 'hut=N village=N town=N', got '" + std::string(words[i]) + "'");
                }
                numbers[static_cast<std::size_t>(*at)] = *n;
            }
        } else if (key == "sells") {  // sells <what> <n|min-max> [<chance>%] [hut|village|town ...]
            if (words.size() < 3) return error("expected 'sells <item|category:c|weapon:w|tool:t> <n|min-max> [<chance>%]'");
            StockLine stock;
            const std::optional<ItemSelector> what = ItemSelector::parse(words[1]);
            if (!what) return error("sells: can't read '" + std::string(words[1]) + "' (an item, category:c, weapon:w, tool:t)");
            stock.what = *what;
            const std::optional<std::pair<int, int>> range = engine::parseRange(words[2]);
            if (!range || range->second < 1 || range->second > 999) return error("sells: expected a count or min-max, got '" + std::string(words[2]) + "'");
            stock.min = std::max(range->first, 0);
            stock.max = range->second;
            std::uint8_t where = 0;
            for (std::size_t i = 3; i < words.size(); ++i) {
                if (words[i].ends_with('%')) {
                    const std::optional<float> chance = engine::parseFloat(words[i].substr(0, words[i].size() - 1));
                    if (!chance || *chance <= 0.0f || *chance > 100.0f) return error("sells: expected a chance like 40%");
                    stock.chance = *chance / 100.0f;
                } else if (const std::optional<int> at = whereIndex(words[i])) {
                    where = static_cast<std::uint8_t>(where | (1u << *at));
                } else {
                    return error("sells: unknown word '" + std::string(words[i]) + "' (a chance like 40%, or hut village town)");
                }
            }
            if (where != 0) stock.where = where;
            shop.sells.push_back(std::move(stock));
        } else if (key == "buys") {
            if (words.size() < 2) return error("expected 'buys <item|category:c|weapon:w|tool:t> ...'");
            for (std::size_t i = 1; i < words.size(); ++i) {
                const std::optional<ItemSelector> what = ItemSelector::parse(words[i]);
                if (!what) return error("buys: can't read '" + std::string(words[i]) + "' (an item, category:c, weapon:w, tool:t)");
                shop.buys.push_back(*what);
            }
        } else {
            error("unknown key '" + std::string(key) +
                  "' (shop name named goods runs weight markup pays purse tiers sells buys values)");
        }
    });
    for (const ShopDef& shop : out.shops_) {
        if (shop.runs.empty()) errors.push_back("shop '" + shop.id + "': no 'runs' line, so nobody runs it");
        if (shop.pays >= shop.markup) {
            errors.push_back("shop '" + shop.id + "': it pays as much as it charges (pays >= markup), so trading in a circle would pay");
        }
    }
    return errors.size() == before;
}

bool ShopDb::validate(const ItemDb& items, std::vector<std::string>& errors) const {
    const std::size_t before = errors.size();
    const auto check = [&](const ShopDef& shop, const ItemSelector& s, const char* where) {
        if (s.kind == ItemSelector::Kind::Item) {
            if (!items.find(s.id)) errors.push_back("shop '" + shop.id + "' " + where + " '" + s.id + "', which isn't in data/items.txt");
            return;
        }
        const auto all = items.items();
        if (std::none_of(all.begin(), all.end(), [&](const ItemDef& item) { return s.matches(item); })) {
            errors.push_back("shop '" + shop.id + "' " + where + " '" + s.text() + "', which matches no item");
        }
    };
    for (const ShopDef& shop : shops_) {
        for (const StockLine& line : shop.sells) check(shop, line.what, "sells");
        for (const ItemSelector& s : shop.buys) check(shop, s, "buys");
    }
    return errors.size() == before;
}

const ShopDef* ShopDb::find(std::string_view id) const {
    for (const ShopDef& shop : shops_) {
        if (shop.id == id) return &shop;
    }
    return nullptr;
}

const ShopDef* ShopDb::pick(std::string_view post, float roll) const {
    float total = 0.0f;
    for (const ShopDef& shop : shops_) {
        if (shop.runsAt(post)) total += shop.weight;
    }
    if (total <= 0.0f) return nullptr;
    float at = std::clamp(roll, 0.0f, 0.999999f) * total;
    const ShopDef* last = nullptr;
    for (const ShopDef& shop : shops_) {
        if (!shop.runsAt(post)) continue;
        last = &shop;
        if (at < shop.weight) return &shop;
        at -= shop.weight;
    }
    return last;
}

bool Shops::load(const std::string& path, const ItemDb& items) {
    const std::optional<std::string> text = engine::readTextFile(path);
    if (!text) {
        engine::logError("%s: can't read the file", path.c_str());
        return false;
    }
    ShopDb db;
    std::vector<std::string> errors;
    if (!ShopDb::parse(*text, db, errors) || !db.validate(items, errors)) {
        for (const std::string& e : errors) engine::logError("%s %s", path.c_str(), e.c_str());
        engine::logError("shops not reloaded: fix the errors above and press F5");
        return false;
    }
    engine::logInfo("shops: %d kinds", static_cast<int>(db.shops().size()));
    db_ = std::move(db);
    return true;
}

// --- who trades -----------------------------------------------------------------------------------

std::vector<Trader> tradersOf(std::uint32_t seed, const Settlement& s, std::span<const Resident* const> residents,
                              const ShopDb& shops) {
    const std::uint32_t base =
        engine::hashCombine(engine::hashCombine(engine::hash32(seed ^ kTradeSalt), low(s.id)), high(s.id));
    const auto dice = [&](const Resident& r, std::uint32_t salt) {
        return engine::hashCombine(engine::hashCombine(engine::hashCombine(base, low(r.id)), high(r.id)), salt);
    };
    // Each resident's post ("" for none).
    std::vector<std::string> posts(residents.size());
    switch (s.kind) {
        case SettlementKind::Hut:
            for (std::size_t i = 0; i < residents.size(); ++i) posts[i] = "hut:" + residents[i]->role;
            break;
        case SettlementKind::Village: {
            // One trader per village: the resident with the lowest dice; half the other farmers sell produce.
            std::size_t chosen = residents.size();
            for (std::size_t i = 0; i < residents.size(); ++i) {
                if (chosen == residents.size() || dice(*residents[i], 1) < dice(*residents[chosen], 1)) chosen = i;
            }
            for (std::size_t i = 0; i < residents.size(); ++i) {
                if (i == chosen) {
                    posts[i] = "village";
                } else if (residents[i]->role == "farmer" && engine::unitFloat(dice(*residents[i], 2)) < 0.5f) {
                    posts[i] = "farm";
                }
            }
            break;
        }
        case SettlementKind::Town:
            for (std::size_t i = 0; i < residents.size(); ++i) {
                const Resident& r = *residents[i];
                if (r.role == "innkeeper") {
                    posts[i] = "tavern";
                } else if (r.role == "vendor" && r.stall >= 0 && r.stall < static_cast<int>(s.stalls.size())) {
                    posts[i] = "stall:" + std::to_string(((s.stalls[static_cast<std::size_t>(r.stall)].variant % 4) + 4) % 4);
                } else if (r.role == "vendor" && r.building >= 0 && r.building < static_cast<int>(s.buildings.size())) {
                    const BuildingKind kind = s.buildings[static_cast<std::size_t>(r.building)].kind;
                    if (kind == BuildingKind::Shop) posts[i] = "shop";
                    if (kind == BuildingKind::MarketHall) posts[i] = "hall";
                }
            }
            break;
    }
    std::vector<Trader> out;
    for (std::size_t i = 0; i < residents.size(); ++i) {
        if (posts[i].empty()) continue;
        if (const ShopDef* shop = shops.pick(posts[i], engine::unitFloat(dice(*residents[i], 3)))) {
            out.push_back({residents[i]->id, posts[i], shop});
        }
    }
    return out;
}

}  // namespace rpg
