#include "game/guide/character_edit.h"

#include <algorithm>
#include <cctype>

#include "engine/math/hash.h"

namespace rpg {
namespace {

constexpr int kMaxFeatures = 32;  // Appearance::features is a 32-bit mask

std::string capitalized(std::string_view text) {
    std::string out(text);
    if (!out.empty()) out[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(out[0])));
    return out;
}

std::string_view palId(Pal color) {
    return kPalette[static_cast<std::size_t>(color)].name;
}

const RaceDef* raceOf(const CharacterDb& db, const Appearance& look) {
    const RaceDef* race = db.race(look.race);
    if (!race && !db.races().empty()) race = &db.races().front();
    return race;
}

// The hair styles a race allows: its list, or every style.
std::vector<std::string> stylesOf(const CharacterDb& db, const RaceDef* race) {
    std::vector<std::string> out;
    if (race && !race->hairStyles.empty()) {
        for (const std::string& s : race->hairStyles) {
            if (db.hairStyle(s)) out.push_back(s);
        }
    }
    if (out.empty()) {
        for (const HairStyleDef& s : db.hairStyles()) out.push_back(s.id);
    }
    return out;
}

std::vector<std::string> palIds(const std::vector<Pal>& colors) {
    std::vector<std::string> out;
    for (const Pal c : colors) out.emplace_back(palId(c));
    return out;
}

// The race's features the player may have or not (the rest always come).
bool optionalFeature(const Feature& f) {
    return f.chance < 1.0f;
}

std::uint32_t defaultFeatures(const RaceDef& race) {
    std::uint32_t bits = 0;
    for (std::size_t i = 0; i < race.features.size() && i < kMaxFeatures; ++i) {
        if (race.features[i].chance >= 0.5f) bits |= 1u << i;
    }
    return bits;
}

template <typename T>
bool contains(const std::vector<T>& list, const T& value) {
    return std::find(list.begin(), list.end(), value) != list.end();
}

}  // namespace

std::string hairColorName(std::string_view material) {
    std::string_view name = material;
    if (name.starts_with("hair_")) name.remove_prefix(5);
    std::string out = capitalized(name);
    std::replace(out.begin(), out.end(), '_', ' ');
    return out;
}

std::string colorName(Pal color) {
    const std::string_view id = palId(color);
    std::string out;
    for (std::size_t i = 0; i < id.size(); ++i) {
        const char c = id[i];
        if (i > 0 && std::isupper(static_cast<unsigned char>(c))) {
            out += ' ';
            out += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        } else {
            out += c;
        }
    }
    return out;
}

std::vector<LookRow> lookRows(const CharacterDb& db, const Appearance& look) {
    std::vector<LookRow> rows = {
        {LookField::Race, -1, "Race"},        {LookField::Class, -1, "Class"}, {LookField::HairStyle, -1, "Hair"},
        {LookField::HairColor, -1, "Hair color"}, {LookField::Skin, -1, "Skin"},  {LookField::Eyes, -1, "Eyes"},
    };
    if (const RaceDef* race = raceOf(db, look)) {
        for (std::size_t i = 0; i < race->features.size() && i < kMaxFeatures; ++i) {
            if (!optionalFeature(race->features[i])) continue;
            rows.push_back({LookField::Feature, static_cast<int>(i), capitalized(featureKindName(race->features[i].kind))});
        }
    }
    return rows;
}

std::vector<std::string> lookChoices(const CharacterDb& db, const Appearance& look, const LookRow& row) {
    const RaceDef* race = raceOf(db, look);
    std::vector<std::string> out;
    switch (row.field) {
        case LookField::Race:
            for (const RaceDef& r : db.races()) out.push_back(r.id);
            break;
        case LookField::Class:
            for (const OutfitDef* c : db.classes()) out.push_back(c->id);
            break;
        case LookField::HairStyle: out = stylesOf(db, race); break;
        case LookField::HairColor:
            if (race) out = race->hairColors;
            break;
        case LookField::Skin:
            if (race) out = palIds(race->skins);
            break;
        case LookField::Eyes:
            if (race) out = palIds(race->eyes);
            break;
        case LookField::Feature: out = {"on", "off"}; break;
    }
    return out;
}

int lookChoice(const CharacterDb& db, const Appearance& look, const LookRow& row) {
    std::string current;
    switch (row.field) {
        case LookField::Race: current = look.race; break;
        case LookField::Class: current = look.outfit; break;
        case LookField::HairStyle: current = look.hairStyle; break;
        case LookField::HairColor: current = look.hairColor; break;
        case LookField::Skin: current = std::string(palId(look.skin)); break;
        case LookField::Eyes: current = std::string(palId(look.eyes)); break;
        case LookField::Feature:
            if (row.feature < 0 || row.feature >= kMaxFeatures) return -1;
            current = (look.features >> row.feature) & 1u ? "on" : "off";
            break;
    }
    const std::vector<std::string> choices = lookChoices(db, look, row);
    const auto it = std::find(choices.begin(), choices.end(), current);
    return it == choices.end() ? -1 : static_cast<int>(it - choices.begin());
}

std::string lookValueName(const CharacterDb& db, const Appearance& look, const LookRow& row) {
    switch (row.field) {
        case LookField::Race: {
            const RaceDef* race = db.race(look.race);
            return race ? race->name : look.race;
        }
        case LookField::Class: {
            const OutfitDef* outfit = db.outfit(look.outfit);
            return outfit ? outfit->name : look.outfit;
        }
        case LookField::HairStyle: {
            const HairStyleDef* style = db.hairStyle(look.hairStyle);
            return style ? style->name : look.hairStyle;
        }
        case LookField::HairColor: return hairColorName(look.hairColor);
        case LookField::Skin: return colorName(look.skin);
        case LookField::Eyes: return colorName(look.eyes);
        case LookField::Feature: return lookChoice(db, look, row) == 0 ? "Yes" : "No";
    }
    return {};
}

Appearance conformLook(const CharacterDb& db, Appearance look, bool resetFeatures) {
    const RaceDef* race = raceOf(db, look);
    if (!race) return look;
    look.race = race->id;
    if (const std::vector<std::string> styles = stylesOf(db, race); !styles.empty() && !contains(styles, look.hairStyle)) {
        look.hairStyle = styles.front();
    }
    if (!race->hairColors.empty() && !contains(race->hairColors, look.hairColor)) look.hairColor = race->hairColors.front();
    if (!race->skins.empty() && !contains(race->skins, look.skin)) look.skin = race->skins.front();
    if (!race->eyes.empty() && !contains(race->eyes, look.eyes)) look.eyes = race->eyes.front();
    if (resetFeatures) {
        look.features = defaultFeatures(*race);
    } else {  // the features the race always has stay on
        for (std::size_t i = 0; i < race->features.size() && i < kMaxFeatures; ++i) {
            if (!optionalFeature(race->features[i])) look.features |= 1u << i;
        }
    }
    return look;
}

Appearance stepLook(const CharacterDb& db, const Appearance& look, const LookRow& row, int step) {
    const std::vector<std::string> choices = lookChoices(db, look, row);
    if (choices.empty() || step == 0) return look;
    const int n = static_cast<int>(choices.size());
    const int current = lookChoice(db, look, row);
    // From none of them, a step forward lands on the first and back on the last.
    const int next = current < 0 ? (step > 0 ? step - 1 : n + step) : current + step;
    const std::string& pick = choices[static_cast<std::size_t>(((next % n) + n) % n)];
    Appearance out = look;
    switch (row.field) {
        case LookField::Race:
            out.race = pick;
            return conformLook(db, out, true);
        case LookField::Class: out.outfit = pick; break;
        case LookField::HairStyle: out.hairStyle = pick; break;
        case LookField::HairColor: out.hairColor = pick; break;
        case LookField::Skin:
            if (const std::optional<Pal> c = findPal(pick)) out.skin = *c;
            break;
        case LookField::Eyes:
            if (const std::optional<Pal> c = findPal(pick)) out.eyes = *c;
            break;
        case LookField::Feature:
            if (row.feature >= 0 && row.feature < kMaxFeatures) {
                const std::uint32_t bit = 1u << row.feature;
                out.features = pick == "on" ? (out.features | bit) : (out.features & ~bit);
            }
            break;
    }
    return out;
}

Appearance randomLook(const CharacterDb& db, const Appearance& look, std::uint32_t seed) {
    Appearance out = look;
    if (db.races().empty()) return out;
    std::uint32_t roll = 0;
    const auto pick = [&](std::size_t n) {
        return static_cast<std::size_t>(engine::hashCombine(seed, ++roll) % static_cast<std::uint32_t>(std::max<std::size_t>(n, 1)));
    };
    const RaceDef& race = db.races()[pick(db.races().size())];
    out.race = race.id;
    out = conformLook(db, out, true);
    if (const std::vector<std::string> styles = stylesOf(db, &race); !styles.empty()) out.hairStyle = styles[pick(styles.size())];
    if (!race.hairColors.empty()) out.hairColor = race.hairColors[pick(race.hairColors.size())];
    if (!race.skins.empty()) out.skin = race.skins[pick(race.skins.size())];
    if (!race.eyes.empty()) out.eyes = race.eyes[pick(race.eyes.size())];
    for (std::size_t i = 0; i < race.features.size() && i < kMaxFeatures; ++i) {
        if (optionalFeature(race.features[i]) && pick(2) == 0) out.features ^= 1u << i;
    }
    return out;
}

}  // namespace rpg
