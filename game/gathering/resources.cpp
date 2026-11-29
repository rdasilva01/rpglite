#include "game/gathering/resources.h"

#include <algorithm>
#include <optional>

#include "engine/core/file.h"
#include "engine/core/log.h"
#include "engine/core/text.h"

namespace rpg {
namespace {

std::optional<PropKind> parsePropKind(std::string_view name) {
    for (std::size_t k = 0; k < kPropKindCount; ++k) {
        if (propInfo(static_cast<PropKind>(k)).name == name) return static_cast<PropKind>(k);
    }
    return std::nullopt;
}

// "<kind>" or "<kind>:<variant>"; variant -1 when there's none.
std::optional<std::pair<PropKind, int>> parseProp(std::string_view word) {
    const std::size_t colon = word.find(':');
    const std::optional<PropKind> kind = parsePropKind(word.substr(0, colon));
    if (!kind) return std::nullopt;
    if (colon == std::string_view::npos) return std::pair{*kind, -1};
    const std::optional<int> variant = engine::parseInt(word.substr(colon + 1));
    if (!variant || *variant < 0 || *variant >= propInfo(*kind).variants) return std::nullopt;
    return std::pair{*kind, *variant};
}

std::string propNames() {
    std::string names;
    for (std::size_t k = 0; k < kPropKindCount; ++k) {
        const PropInfo& info = propInfo(static_cast<PropKind>(k));
        if (info.settlement) continue;
        names += (names.empty() ? "" : " ") + std::string(info.name);
    }
    return names;
}

}  // namespace

bool ResourceDb::parse(std::string_view text, ResourceDb& out, std::vector<std::string>& errors) {
    out = ResourceDb{};
    const std::size_t before = errors.size();
    ResourceDef* current = nullptr;
    engine::forEachLine(text, [&](int line, std::string_view raw) {
        const auto error = [&](const std::string& message) {
            errors.push_back("line " + std::to_string(line) + ": " + message);
        };
        const std::string_view stripped = engine::trim(engine::stripComment(raw));
        const std::vector<std::string_view> words = engine::splitWords(stripped);
        if (words.empty()) return;
        const std::string_view key = words[0];
        const std::string_view rest = engine::trim(stripped.substr(key.size()));
        if (key == "resource") {
            current = nullptr;
            if (words.size() != 2) return error("expected 'resource <id>'");
            if (out.find(words[1])) return error("resource '" + std::string(words[1]) + "' is defined twice");
            ResourceDef def;
            def.id = std::string(words[1]);
            def.name = def.id;
            out.defs_.push_back(std::move(def));
            current = &out.defs_.back();
            return;
        }
        if (!current) return error("expected 'resource <id>', got '" + std::string(key) + "'");
        ResourceDef& r = *current;
        const auto number = [&](float lo, float hi) -> std::optional<float> {
            const std::optional<float> v = words.size() == 2 ? engine::parseFloat(words[1]) : std::nullopt;
            if (!v || *v < lo || *v > hi) {
                error("expected '" + std::string(key) + " <number " + std::to_string(static_cast<int>(lo)) + ".." +
                      std::to_string(static_cast<int>(hi)) + ">'");
                return std::nullopt;
            }
            return v;
        };
        if (key == "name") {
            if (rest.empty()) return error("expected 'name <display name>'");
            r.name = std::string(rest);
        } else if (key == "prop") {
            if (words.size() < 2) return error("expected 'prop <kind>[:<variant>] ...'");
            for (std::size_t i = 1; i < words.size(); ++i) {
                const auto prop = parseProp(words[i]);
                if (!prop) return error("unknown prop '" + std::string(words[i]) + "' (kinds: " + propNames() + ")");
                r.props.push_back(*prop);
            }
        } else if (key == "tool") {
            const std::optional<int> tier = words.size() == 3 ? engine::parseInt(words[2]) : std::optional<int>(1);
            if (words.size() < 2 || words.size() > 3 || !tier || *tier < 1 || *tier > 99) {
                return error("expected 'tool <kind> [<tier 1..99>]' or 'tool hand'");
            }
            r.tool = std::string(words[1]);
            r.tier = *tier;
        } else if (key == "skill") {
            const std::optional<int> level = words.size() == 3 ? engine::parseInt(words[2]) : std::optional<int>(1);
            if (words.size() < 2 || words.size() > 3 || !level || *level < 1 || *level > 999) {
                return error("expected 'skill <id> [<level>]'");
            }
            r.skill = std::string(words[1]);
            r.level = *level;
        } else if (key == "health") {
            if (const auto v = number(0.1f, 100000.0f)) r.health = *v;
        } else if (key == "xp") {
            if (const auto v = number(0.0f, 100000.0f)) r.xp = *v;
        } else if (key == "regrow") {
            if (const auto v = number(0.0f, 1000.0f)) r.regrowDays = *v;
        } else if (key == "top") {
            if (const auto v = number(0.0f, 20.0f)) r.top = *v;
        } else if (key == "loot") {
            if (words.size() != 2) return error("expected 'loot <table>'");
            r.loot = std::string(words[1]);
        } else if (key == "leaves") {
            const std::optional<float> scale = words.size() == 3 ? engine::parseFloat(words[2]) : std::optional<float>(1.0f);
            const auto prop = words.size() >= 2 ? parseProp(words[1]) : std::nullopt;
            if (words.size() < 2 || words.size() > 3 || !prop || !scale || *scale <= 0.0f || *scale > 10.0f) {
                return error("expected 'leaves <kind>[:<variant>] [<scale>]'");
            }
            r.leaves = prop->first;
            r.leavesVariant = std::max(0, prop->second);
            r.leavesScale = *scale;
        } else if (key == "fall") {
            if (words.size() != 2) return error("expected 'fall topple|shatter|vanish'");
            if (words[1] == "topple") {
                r.fall = ResourceFall::Topple;
            } else if (words[1] == "shatter") {
                r.fall = ResourceFall::Shatter;
            } else if (words[1] == "vanish") {
                r.fall = ResourceFall::Vanish;
            } else {
                return error("expected 'fall topple|shatter|vanish'");
            }
        } else if (key == "chips") {
            if (words.size() < 2) return error("expected 'chips <color> ...'");
            r.chips.clear();
            for (std::size_t i = 1; i < words.size(); ++i) {
                bool found = false;
                for (std::size_t c = 0; c < kPalette.size() && !found; ++c) {
                    if (kPalette[c].name == words[i]) {
                        r.chips.push_back(static_cast<Pal>(c));
                        found = true;
                    }
                }
                if (!found) return error("unknown color '" + std::string(words[i]) + "' (see game/palette.h)");
            }
        } else {
            error("unknown key '" + std::string(key) +
                  "' (keys: resource name prop tool skill health xp loot leaves regrow fall chips top)");
        }
    });
    for (const ResourceDef& r : out.defs_) {
        if (r.props.empty()) errors.push_back("resource '" + r.id + "' has no 'prop'");
        if (r.skill.empty()) errors.push_back("resource '" + r.id + "' has no 'skill'");
    }
    out.index();
    return errors.size() == before;
}

void ResourceDb::index() {
    lookup_ = {};
    toolKinds_.reset();
    handKinds_.reset();
    for (std::size_t i = 0; i < defs_.size(); ++i) {
        for (const auto& [kind, variant] : defs_[i].props) {
            const auto k = static_cast<std::size_t>(kind);
            const int variants = std::min(propInfo(kind).variants, static_cast<int>(kMaxVariants));
            for (int v = 0; v < variants; ++v) {
                if (variant < 0 || variant == v) lookup_[k][static_cast<std::size_t>(v)] = static_cast<std::uint16_t>(i + 1);
            }
            (defs_[i].byHand() ? handKinds_ : toolKinds_).set(k);
        }
    }
}

bool ResourceDb::validate(const ItemDb& items, const LootTables& loot, const SkillDb& skills,
                          std::vector<std::string>& errors) const {
    const std::size_t before = errors.size();
    for (const ResourceDef& r : defs_) {
        if (!skills.find(r.skill)) errors.push_back("resource '" + r.id + "': no skill '" + r.skill + "' in data/skills.txt");
        if (!r.loot.empty() && !loot.find(r.loot)) {
            errors.push_back("resource '" + r.id + "': no loot table '" + r.loot + "' in data/loot.txt");
        }
        if (!r.byHand()) {
            bool tool = false;
            for (const ItemDef& item : items.items()) tool = tool || item.tool == r.tool;
            if (!tool) errors.push_back("resource '" + r.id + "': no item in data/items.txt is a '" + r.tool + "' tool");
        }
        if (r.loot.empty()) {
            for (const auto& [kind, variant] : r.props) {
                if (propInfo(kind).item.empty()) {
                    errors.push_back("resource '" + r.id + "': prop '" + std::string(propInfo(kind).name) +
                                     "' gives no item of its own, so it needs a 'loot' table");
                }
            }
        }
    }
    return errors.size() == before;
}

const ResourceDef* ResourceDb::find(PropKind kind, int variant) const {
    const auto k = static_cast<std::size_t>(kind);
    if (k >= kPropKindCount || variant < 0 || variant >= static_cast<int>(kMaxVariants)) return nullptr;
    const std::uint16_t i = lookup_[k][static_cast<std::size_t>(variant)];
    return i == 0 ? nullptr : &defs_[i - 1u];
}

const ResourceDef* ResourceDb::find(std::string_view id) const {
    for (const ResourceDef& r : defs_) {
        if (r.id == id) return &r;
    }
    return nullptr;
}

// --- tools and gates -----------------------------------------------------------------------------

ToolStats toolStats(const ItemDef* item) {
    ToolStats t;
    if (!item || item->tool.empty()) return t;
    t.kind = item->tool;
    t.tier = item->toolTier;
    t.power = item->toolPower;
    return t;
}

Gate checkGate(const ResourceDef& resource, const ToolStats& tool, int skillLevel) {
    if (!resource.byHand()) {
        if (tool.kind != resource.tool) return Gate::WrongTool;
        if (tool.tier < resource.tier) return Gate::LowTier;
    }
    if (skillLevel < resource.level) return Gate::LowSkill;
    return Gate::Ok;
}

std::string gateMessage(Gate gate, const ResourceDef& resource, const SkillDb& skills) {
    const auto article = [](std::string_view word) {
        const char c = word.empty() ? 'x' : word[0];
        return std::string(c == 'a' || c == 'e' || c == 'i' || c == 'o' || c == 'u' ? "an " : "a ") + std::string(word);
    };
    switch (gate) {
        case Gate::Ok: return {};
        case Gate::WrongTool: return "Needs " + article(resource.tool);
        case Gate::LowTier: return "Needs a tier " + std::to_string(resource.tier) + " " + resource.tool;
        case Gate::LowSkill: {
            const SkillDef* skill = skills.find(resource.skill);
            return "Needs " + (skill ? skill->name : resource.skill) + " " + std::to_string(resource.level);
        }
    }
    return {};
}

bool Resources::load(const std::string& path, const ItemDb& items, const LootTables& loot, const SkillDb& skills) {
    const std::optional<std::string> text = engine::readTextFile(path);
    if (!text) {
        engine::logError("%s: can't read the file", path.c_str());
        return false;
    }
    ResourceDb db;
    std::vector<std::string> errors;
    if (!ResourceDb::parse(*text, db, errors) || !db.validate(items, loot, skills, errors)) {
        for (const std::string& e : errors) engine::logError("%s %s", path.c_str(), e.c_str());
        engine::logError("resources not reloaded: fix the errors above and press F5");
        return false;
    }
    db_ = std::move(db);
    return true;
}

}  // namespace rpg
