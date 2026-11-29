#include "game/character/appearance.h"

#include <vector>

#include "engine/math/hash.h"

namespace rpg {
namespace {

// Option `salt` of `count`: the first when variation is 0.
std::size_t pickIndex(std::uint32_t variation, std::uint32_t salt, std::size_t count) {
    if (count <= 1 || variation == 0) return 0;
    return engine::hashCombine(variation, salt) % count;
}

float roll(std::uint32_t variation, std::uint32_t salt) {
    return engine::unitFloat(engine::hashCombine(engine::hash32(variation), salt));
}

Dye pickDye(const std::vector<Dye>& options, std::uint32_t variation, std::uint32_t salt, Dye fallback) {
    if (options.empty()) return fallback;
    return options[pickIndex(variation, salt, options.size())];
}

WornPiece wear(const OutfitPiece& piece, std::uint32_t variation, std::uint32_t salt) {
    WornPiece w;
    w.kind = piece.kind;
    w.main = pickDye(piece.main, variation, salt + 1, w.main);
    w.trim = pickDye(piece.trim, variation, salt + 2, w.trim);
    w.accent = pickDye(piece.accent, variation, salt + 3, w.accent);
    w.length = piece.length;
    return w;
}

template <typename T>
const T& pickFrom(const std::vector<T>& list, std::uint32_t seed, std::uint32_t salt) {
    return list[engine::hashCombine(seed, salt) % list.size()];
}

}  // namespace

Outfit resolveOutfit(const CharacterDb& db, const Appearance& a) {
    Outfit out;
    const OutfitDef* def = db.outfit(a.outfit);
    for (std::size_t slot = 0; slot < kSlotCount; ++slot) {
        const auto salt = static_cast<std::uint32_t>(slot * 16);
        if (a.equipment[slot]) {
            out[slot] = wear(*a.equipment[slot], 0, salt);
            continue;
        }
        if (!def || def->slots[slot].empty()) continue;
        const std::vector<OutfitPiece>& options = def->slots[slot];
        const OutfitPiece& piece = options[pickIndex(a.variation, salt, options.size())];
        // Optional pieces: the player (variation 0) wears anything likelier than not.
        const bool worn = a.variation == 0 ? piece.chance >= 0.5f : roll(a.variation, salt + 5) < piece.chance;
        if (worn) out[slot] = wear(piece, a.variation, salt);
    }
    return out;
}

Appearance defaultAppearance(const CharacterDb& db, std::string_view raceId, std::string_view outfit) {
    Appearance a;
    a.outfit = std::string(outfit);
    const RaceDef* race = db.race(raceId);
    if (!race && !db.races().empty()) race = &db.races().front();
    if (!race) return a;
    a.race = race->id;
    if (!race->skins.empty()) a.skin = race->skins.front();
    if (!race->eyes.empty()) a.eyes = race->eyes.front();
    if (!race->hairColors.empty()) a.hairColor = race->hairColors.front();
    if (!race->hairStyles.empty()) {
        a.hairStyle = race->hairStyles.front();
    } else if (!db.hairStyles().empty()) {
        a.hairStyle = db.hairStyles().front().id;
    }
    a.features = 0;
    for (std::size_t i = 0; i < race->features.size() && i < 32; ++i) {
        if (race->features[i].chance >= 0.5f) a.features |= 1u << i;
    }
    return a;
}

Appearance randomAppearance(const CharacterDb& db, std::uint32_t seed, std::string_view outfit, std::string_view raceId) {
    const std::uint32_t h = engine::hash32(seed ^ 0x5bd1e995u);
    const RaceDef* race = raceId.empty() ? nullptr : db.race(raceId);
    if (!race) {
        float total = 0.0f;
        for (const RaceDef& r : db.races()) total += r.weight;
        float pick = engine::unitFloat(engine::hashCombine(h, 1)) * total;
        for (const RaceDef& r : db.races()) {
            race = &r;
            pick -= r.weight;
            if (pick < 0.0f && r.weight > 0.0f) break;
        }
    }
    Appearance a = defaultAppearance(db, race ? std::string_view(race->id) : raceId, outfit);
    if (!race) return a;
    if (!race->skins.empty()) a.skin = pickFrom(race->skins, h, 2);
    if (!race->eyes.empty()) a.eyes = pickFrom(race->eyes, h, 3);
    if (!race->hairColors.empty()) a.hairColor = pickFrom(race->hairColors, h, 4);
    if (!race->hairStyles.empty()) {
        a.hairStyle = pickFrom(race->hairStyles, h, 5);
    } else if (!db.hairStyles().empty()) {
        a.hairStyle = db.hairStyles()[engine::hashCombine(h, 5) % db.hairStyles().size()].id;
    }
    a.features = 0;
    for (std::size_t i = 0; i < race->features.size() && i < 32; ++i) {
        if (engine::unitFloat(engine::hashCombine(h, 100 + static_cast<std::uint32_t>(i))) < race->features[i].chance) {
            a.features |= 1u << i;
        }
    }
    a.variation = engine::hashCombine(h, 6) | 1u;  // never 0: villagers vary
    return a;
}

}  // namespace rpg
