#include "game/npc/residents.h"

#include <algorithm>
#include <array>

#include "engine/math/hash.h"

namespace rpg {
namespace {

constexpr std::string_view kStarts[] = {
    "Al",  "Bel",  "Bram", "Cal",  "Dor", "El",  "Fen", "Gwen", "Hal", "Iv",  "Jas", "Kel", "Lin", "Mar",
    "Nel", "Od",   "Per",  "Quin", "Ros", "Sel", "Tam", "Ul",   "Ves", "Wil", "Ys",  "Zan", "Brin", "Cor",
    "Dal", "Ett",  "Fal",  "Gil",  "Hen", "Isa", "Lor", "Mae",  "Nor", "Pip", "Ren", "Sol", "Tib", "Vin",
};
constexpr std::string_view kMiddles[] = {"a", "e", "i", "o", "an", "el"};
constexpr std::string_view kEnds[] = {
    "a",   "o",   "ie",  "an",  "en",   "in",  "ric", "da",  "wyn", "mer",  "ton", "bert", "ley", "ra",
    "sa",  "dor", "ith", "na",  "rin",  "ly",  "win", "my",  "ette", "wick", "ia",  "us",   "ka",  "lo",
};

// Hut owners' trades (settlementName's), and the role each one lives as.
struct Trade {
    std::string_view prefix;
    std::string_view role;
};
constexpr Trade kTrades[] = {
    {"Woodcutter's", "woodcutter"}, {"Forester's", "woodcutter"},  {"Charcoal Burner's", "woodcutter"},
    {"Hunter's", "woodcutter"},     {"Trapper's", "woodcutter"},   {"Hermit's", "hermit"},
    {"Herbalist's", "hermit"},      {"Beekeeper's", "hermit"},     {"Basket Weaver's", "hermit"},
    {"Shepherd's", "farmer"},
};

struct Dice {
    std::uint32_t state;
    float next() {
        state = engine::hash32(state + 0x9e3779b9U);
        return engine::unitFloat(state);
    }
    int pick(int count) { return std::min(static_cast<int>(next() * static_cast<float>(count)), count - 1); }
    bool chance(float p) { return next() < p; }
};

std::uint32_t low(std::uint64_t v) {
    return static_cast<std::uint32_t>(v);
}
std::uint32_t high(std::uint64_t v) {
    return static_cast<std::uint32_t>(v >> 32);
}

int doorSpotOf(const Settlement& s, int building) {
    for (std::size_t i = 0; i < s.spots.size(); ++i) {
        if (s.spots[i].kind == SpotKind::Door && s.spots[i].building == building) return static_cast<int>(i);
    }
    return -1;
}

}  // namespace

std::string villagerName(std::uint32_t hash) {
    Dice dice{engine::hash32(hash ^ 0x6e4a1u)};
    std::string name(kStarts[static_cast<std::size_t>(dice.pick(static_cast<int>(std::size(kStarts))))]);
    if (dice.chance(0.2f)) name += kMiddles[static_cast<std::size_t>(dice.pick(static_cast<int>(std::size(kMiddles))))];
    std::string_view end = kEnds[static_cast<std::size_t>(dice.pick(static_cast<int>(std::size(kEnds))))];
    // Avoid doubled letters across the join ("Bell" + "ley" is fine, "Ala" + "a" isn't).
    if (!end.empty() && name.back() == end.front() && end.size() == 1) end = "na";
    name += end;
    return name;
}

std::string_view stallGoods(int variant) {
    switch (((variant % 4) + 4) % 4) {
        case 0: return "apples and pears";
        case 1: return "cabbages and carrots";
        case 2: return "bread and cheese";
        default: return "pots and jugs";
    }
}

std::vector<Resident> residentsOf(std::uint32_t seed, const Settlement& s, const CharacterDb& db) {
    std::vector<Resident> out;
    const std::uint32_t base = engine::hashCombine(engine::hashCombine(engine::hash32(seed), low(s.id)), high(s.id));
    Dice dice{base};

    // The role, if the data has it; else a plain villager, else whatever role exists.
    const auto roleOr = [&](std::string_view role) -> std::string {
        if (db.outfit(role)) return std::string(role);
        if (db.outfit("villager")) return "villager";
        const std::vector<const OutfitDef*> roles = db.roles();
        if (!roles.empty()) return roles.front()->id;
        return db.outfits().empty() ? std::string(role) : db.outfits().front().id;
    };
    const auto add = [&](std::string_view role, int building, int stall = -1, float leash = 0.0f) -> Resident& {
        Resident r;
        r.id = s.id ^ (static_cast<std::uint64_t>(out.size() + 1) * 0x9E3779B97F4A7C15ULL);
        const std::uint32_t h = engine::hashCombine(engine::hashCombine(base, low(r.id)), high(r.id));
        r.role = roleOr(role);
        r.name = villagerName(h);
        r.appearance = randomAppearance(db, h, r.role);
        r.building = building;
        r.home = building >= 0 ? doorSpotOf(s, building) : -1;
        r.stall = stall;
        r.leash = leash;
        out.push_back(std::move(r));
        return out.back();
    };

    switch (s.kind) {
        case SettlementKind::Hut: {
            // "Woodcutter's Hut" is a woodcutter's; "Mara's Hut" is Mara's.
            std::string_view role = dice.chance(0.6f) ? "woodcutter" : "hermit";
            std::string owner;
            for (const Trade& t : kTrades) {
                if (s.name.rfind(t.prefix, 0) == 0) role = t.role;
            }
            const std::size_t apostrophe = s.name.find("'s ");
            const bool trade = std::any_of(std::begin(kTrades), std::end(kTrades),
                                           [&](const Trade& t) { return s.name.rfind(t.prefix, 0) == 0; });
            if (apostrophe != std::string::npos && !trade) owner = s.name.substr(0, apostrophe);
            Resident& r = add(role, s.buildings.empty() ? -1 : 0, -1, 14.0f);
            if (!owner.empty()) r.name = owner;
            break;
        }
        case SettlementKind::Village:
            for (std::size_t i = 0; i < s.buildings.size(); ++i) {
                const int count = dice.chance(0.45f) ? 2 : 1;
                for (int k = 0; k < count; ++k) add(dice.chance(0.35f) ? "farmer" : "villager", static_cast<int>(i));
            }
            break;
        case SettlementKind::Town:
            for (std::size_t i = 0; i < s.buildings.size(); ++i) {
                const auto b = static_cast<int>(i);
                switch (s.buildings[i].kind) {
                    case BuildingKind::Shop: add("vendor", b, -1, 12.0f); break;
                    case BuildingKind::Tavern:
                        add("innkeeper", b, -1, 9.0f);
                        add("villager", b);
                        break;
                    case BuildingKind::MarketHall: add("vendor", b, -1, 14.0f); break;
                    default:
                        add("villager", b);
                        if (dice.chance(0.2f)) add(dice.chance(0.3f) ? "farmer" : "villager", b);
                        break;
                }
            }
            for (std::size_t i = 0; i < s.stalls.size(); ++i) add("vendor", -1, static_cast<int>(i));
            for (int g = 2 + dice.pick(3); g > 0; --g) add("guard", -1);
            break;
    }
    return out;
}

}  // namespace rpg
