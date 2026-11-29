#include "game/crafting/recipes.h"

#include <algorithm>
#include <array>

#include "engine/core/file.h"
#include "engine/core/log.h"
#include "engine/core/text.h"

namespace rpg {
namespace {

struct StationInfo {
    std::string_view id;
    std::string_view name;
    PropKind prop;
};

constexpr std::array<StationInfo, kStationCount> kStations = {{
    {"hand", "Crafting", PropKind::Count},
    {"workbench", "Workbench", PropKind::Workbench},
    {"campfire", "Campfire", PropKind::Campfire},
    {"furnace", "Furnace", PropKind::Furnace},
    {"anvil", "Anvil", PropKind::Anvil},
}};

const StationInfo& info(Station station) {
    return kStations[static_cast<std::size_t>(station) % kStations.size()];
}

}  // namespace

std::string_view stationId(Station station) {
    return info(station).id;
}

std::string_view stationName(Station station) {
    return info(station).name;
}

std::optional<Station> parseStation(std::string_view id) {
    for (int i = 0; i < kStationCount; ++i) {
        if (kStations[static_cast<std::size_t>(i)].id == id) return static_cast<Station>(i);
    }
    return std::nullopt;
}

PropKind stationProp(Station station) {
    return info(station).prop;
}

std::optional<Station> stationOfProp(PropKind kind) {
    for (int i = 1; i < kStationCount; ++i) {
        if (kStations[static_cast<std::size_t>(i)].prop == kind) return static_cast<Station>(i);
    }
    return std::nullopt;
}

bool RecipeDb::parse(std::string_view text, RecipeDb& out, std::vector<std::string>& errors) {
    out = RecipeDb{};
    const std::size_t before = errors.size();
    RecipeDef* current = nullptr;
    std::vector<int> lines;  // where each recipe starts, for errors found at the end
    engine::forEachLine(text, [&](int line, std::string_view raw) {
        const auto error = [&](const std::string& message) {
            errors.push_back("line " + std::to_string(line) + ": " + message);
        };
        const std::string_view stripped = engine::trim(engine::stripComment(raw));
        const std::vector<std::string_view> words = engine::splitWords(stripped);
        if (words.empty()) return;
        const std::string_view key = words[0];
        const std::string_view rest = engine::trim(stripped.substr(key.size()));
        if (key == "recipe") {
            current = nullptr;
            if (words.size() != 2) return error("expected 'recipe <id>'");
            if (out.find(words[1])) return error("recipe '" + std::string(words[1]) + "' is defined twice");
            RecipeDef def;
            def.id = std::string(words[1]);
            out.recipes_.push_back(std::move(def));
            lines.push_back(line);
            current = &out.recipes_.back();
            return;
        }
        if (!current) return error("expected 'recipe <id>', got '" + std::string(key) + "'");
        // <item> [<count>]
        const auto stack = [&](const char* what) -> std::optional<ItemStack> {
            const std::optional<int> count = words.size() == 3 ? engine::parseInt(words[2]) : std::optional<int>(1);
            if (words.size() < 2 || words.size() > 3 || !count || *count < 1 || *count > 999) {
                error(std::string("expected '") + what + " <item> [<count 1..999>]'");
                return std::nullopt;
            }
            return ItemStack{std::string(words[1]), *count};
        };
        if (key == "makes") {
            if (const std::optional<ItemStack> s = stack("makes")) current->output = *s;
        } else if (key == "needs") {
            const std::optional<ItemStack> s = stack("needs");
            if (!s) return;
            for (ItemStack& in : current->inputs) {
                if (in.item == s->item) return error("'" + s->item + "' is needed twice: give one count");
            }
            current->inputs.push_back(*s);
        } else if (key == "station") {
            const std::optional<Station> station = words.size() == 2 ? parseStation(words[1]) : std::nullopt;
            if (!station) return error("expected 'station hand|workbench|campfire|furnace|anvil'");
            current->station = *station;
        } else if (key == "skill") {
            const std::optional<int> level = words.size() == 3 ? engine::parseInt(words[2]) : std::optional<int>(1);
            if (words.size() < 2 || words.size() > 3 || !level || *level < 1 || *level > 999) {
                return error("expected 'skill <id> [<level 1..999>]'");
            }
            current->skill = std::string(words[1]);
            current->level = *level;
        } else if (key == "xp") {
            const std::optional<float> xp = words.size() == 2 ? engine::parseFloat(words[1]) : std::nullopt;
            if (!xp || *xp < 0.0f || *xp > 100000.0f) return error("expected 'xp <number>'");
            current->xp = *xp;
        } else if (key == "group") {
            if (rest.empty()) return error("expected 'group <heading>'");
            current->group = std::string(rest);
        } else {
            error("unknown key '" + std::string(key) + "' (keys: recipe makes needs station skill xp group)");
        }
    });
    for (std::size_t i = 0; i < out.recipes_.size(); ++i) {
        RecipeDef& r = out.recipes_[i];
        if (r.output.empty()) r.output = {r.id, 1};  // makes the item it's named after
        if (r.inputs.empty()) {
            errors.push_back("line " + std::to_string(lines[i]) + ": recipe '" + r.id + "' needs nothing (add 'needs <item>')");
        }
        if (std::find(out.groups_.begin(), out.groups_.end(), r.group) == out.groups_.end()) out.groups_.push_back(r.group);
    }
    return errors.size() == before;
}

bool RecipeDb::validate(const ItemDb& items, const SkillDb& skills, std::vector<std::string>& errors) const {
    const std::size_t before = errors.size();
    for (const RecipeDef& r : recipes_) {
        if (!items.find(r.output.item)) {
            errors.push_back("recipe '" + r.id + "' makes '" + r.output.item + "', which isn't in data/items.txt");
        }
        for (const ItemStack& in : r.inputs) {
            if (!items.find(in.item)) {
                errors.push_back("recipe '" + r.id + "' needs '" + in.item + "', which isn't in data/items.txt");
            }
        }
        if (!r.skill.empty() && !skills.find(r.skill)) {
            errors.push_back("recipe '" + r.id + "': skill '" + r.skill + "' isn't in data/skills.txt");
        }
    }
    for (const ItemDef& item : items.items()) {
        if (item.places.empty()) continue;
        const std::optional<Station> s = parseStation(item.places);
        if (!s || *s == Station::Hand) {
            errors.push_back("item '" + item.id + "' places '" + item.places +
                             "', which isn't a station (workbench campfire furnace anvil)");
        }
    }
    return errors.size() == before;
}

const RecipeDef* RecipeDb::find(std::string_view id) const {
    for (const RecipeDef& r : recipes_) {
        if (r.id == id) return &r;
    }
    return nullptr;
}

std::vector<const RecipeDef*> RecipeDb::at(Station station, const ItemDb& items) const {
    std::vector<const RecipeDef*> out;
    for (const RecipeDef& r : recipes_) {
        if (r.station == station) out.push_back(&r);
    }
    const auto group = [&](const RecipeDef* r) {
        return std::find(groups_.begin(), groups_.end(), r->group) - groups_.begin();
    };
    const auto tier = [&](const RecipeDef* r) {
        const ItemDef* def = items.find(r->output.item);
        return def ? def->tier : 0;
    };
    std::stable_sort(out.begin(), out.end(), [&](const RecipeDef* a, const RecipeDef* b) {
        if (group(a) != group(b)) return group(a) < group(b);
        return tier(a) < tier(b);
    });
    return out;
}

bool Recipes::load(const std::string& path, const ItemDb& items, const SkillDb& skills) {
    const std::optional<std::string> text = engine::readTextFile(path);
    if (!text) {
        engine::logError("%s: can't read the file", path.c_str());
        return false;
    }
    RecipeDb db;
    std::vector<std::string> errors;
    if (!RecipeDb::parse(*text, db, errors) || !db.validate(items, skills, errors)) {
        for (const std::string& e : errors) engine::logError("%s %s", path.c_str(), e.c_str());
        engine::logError("recipes not reloaded: fix the errors above and press F5");
        return false;
    }
    engine::logInfo("recipes: %d recipes", static_cast<int>(db.size()));
    db_ = std::move(db);
    return true;
}

}  // namespace rpg
