#include "game/skills/skills.h"

#include <algorithm>
#include <cmath>
#include <optional>

#include "engine/core/file.h"
#include "engine/core/log.h"
#include "engine/core/text.h"

namespace rpg {
namespace {

constexpr int kMaxLevelCap = 999;

// "curve <base> <growth> [<max>]" from words[1] on.
std::optional<XpCurve> parseCurve(const std::vector<std::string_view>& words) {
    if (words.size() < 3 || words.size() > 4) return std::nullopt;
    const std::optional<float> base = engine::parseFloat(words[1]);
    const std::optional<float> growth = engine::parseFloat(words[2]);
    const std::optional<int> max = words.size() == 4 ? engine::parseInt(words[3]) : std::optional<int>(50);
    if (!base || !growth || !max || *base < 1.0f || *growth < 1.0f || *growth > 3.0f || *max < 2 || *max > kMaxLevelCap) {
        return std::nullopt;
    }
    return XpCurve{*base, *growth, *max};
}

}  // namespace

// --- the curve ----------------------------------------------------------------------------------

int XpCurve::toNext(int level) const {
    if (level >= maxLevel || level < 1) return 0;
    return std::max(1, static_cast<int>(std::lround(base * std::pow(growth, static_cast<float>(level - 1)))));
}

int XpCurve::total(int level) const {
    int sum = 0;
    for (int l = 1; l < std::min(level, maxLevel); ++l) sum += toNext(l);
    return sum;
}

int XpCurve::levelFor(float xp) const {
    int level = 1;
    float reached = 0.0f;
    while (level < maxLevel) {
        reached += static_cast<float>(toNext(level));
        if (xp < reached) break;
        ++level;
    }
    return level;
}

// --- the data -----------------------------------------------------------------------------------

bool SkillDb::parse(std::string_view text, SkillDb& out, std::vector<std::string>& errors) {
    out = SkillDb{};
    const std::size_t before = errors.size();
    XpCurve shared;
    SkillDef* current = nullptr;
    engine::forEachLine(text, [&](int line, std::string_view raw) {
        const auto error = [&](const std::string& message) {
            errors.push_back("line " + std::to_string(line) + ": " + message);
        };
        const std::string_view stripped = engine::trim(engine::stripComment(raw));
        const std::vector<std::string_view> words = engine::splitWords(stripped);
        if (words.empty()) return;
        const std::string_view key = words[0];
        const std::string_view rest = engine::trim(stripped.substr(key.size()));
        if (key == "skill") {
            current = nullptr;
            if (words.size() != 2) return error("expected 'skill <id>'");
            if (out.find(words[1])) return error("skill '" + std::string(words[1]) + "' is defined twice");
            SkillDef def;
            def.id = std::string(words[1]);
            def.name = def.id;
            def.curve = shared;
            out.skills_.push_back(std::move(def));
            current = &out.skills_.back();
            return;
        }
        if (key == "curve") {
            const std::optional<XpCurve> curve = parseCurve(words);
            if (!curve) return error("expected 'curve <base >= 1> <growth 1..3> [<max level 2..999>]'");
            (current ? current->curve : shared) = *curve;
            return;
        }
        if (!current) return error("expected 'skill <id>' or 'curve', got '" + std::string(key) + "'");
        if (key == "name" || key == "group" || key == "icon" || key == "desc") {
            if (rest.empty()) return error("expected '" + std::string(key) + " <text>'");
            if (key == "icon" && words.size() != 2) return error("expected 'icon <item id>'");
            std::string& field = key == "name" ? current->name : key == "group" ? current->group
                                                             : key == "icon"    ? current->icon
                                                                                : current->description;
            field = std::string(rest);
        } else if (key == "weapons") {
            if (words.size() < 2) return error("expected 'weapons <class> ...'");
            for (std::size_t i = 1; i < words.size(); ++i) {
                bool known = words[i] == "unarmed";
                for (int w = 1; w <= static_cast<int>(kLastWeaponClass); ++w) {
                    known = known || weaponClassName(static_cast<WeaponClass>(w)) == words[i];
                }
                if (!known) {
                    return error("unknown weapon class '" + std::string(words[i]) +
                                 "' (sword axe spear dagger hammer bow staff pickaxe unarmed)");
                }
                current->weapons.emplace_back(words[i]);
            }
        } else if (key == "rate" || key == "damage" || key == "gather") {
            const std::optional<float> v = words.size() == 2 ? engine::parseFloat(words[1]) : std::nullopt;
            if (!v || *v < 0.0f || *v > 10.0f) return error("expected '" + std::string(key) + " <number 0..10>'");
            (key == "rate" ? current->xpPerDamage : key == "damage" ? current->damagePerLevel : current->gatherPerLevel) = *v;
        } else {
            error("unknown key '" + std::string(key) + "' (keys: skill name group icon desc curve weapons rate damage gather)");
        }
    });
    // A weapon class trains one skill at most.
    for (std::size_t i = 0; i < out.skills_.size(); ++i) {
        for (std::size_t j = 0; j < i; ++j) {
            for (const std::string& w : out.skills_[i].weapons) {
                if (std::find(out.skills_[j].weapons.begin(), out.skills_[j].weapons.end(), w) != out.skills_[j].weapons.end()) {
                    errors.push_back("weapon class '" + w + "' trains both '" + out.skills_[j].id + "' and '" +
                                     out.skills_[i].id + "'");
                }
            }
        }
    }
    return errors.size() == before;
}

bool SkillDb::validate(const ItemDb& items, std::vector<std::string>& errors) const {
    const std::size_t before = errors.size();
    for (const SkillDef& s : skills_) {
        if (!s.icon.empty() && !items.find(s.icon)) {
            errors.push_back("skill '" + s.id + "': icon item '" + s.icon + "' isn't in data/items.txt");
        }
    }
    return errors.size() == before;
}

const SkillDef* SkillDb::find(std::string_view id) const {
    for (const SkillDef& s : skills_) {
        if (s.id == id) return &s;
    }
    return nullptr;
}

const SkillDef* SkillDb::forWeapon(WeaponClass weapon) const {
    const std::string_view name = weapon == WeaponClass::None ? std::string_view("unarmed") : weaponClassName(weapon);
    for (const SkillDef& s : skills_) {
        if (std::find(s.weapons.begin(), s.weapons.end(), name) != s.weapons.end()) return &s;
    }
    return nullptr;
}

// --- the player's skills ------------------------------------------------------------------------

SkillGain PlayerSkills::addXp(const SkillDb& db, std::string_view skill, float xp) {
    SkillGain gain;
    gain.skill = std::string(skill);
    const SkillDef* def = db.find(skill);
    if (!def || !(xp > 0.0f)) {
        gain.before = gain.after = level(db, skill);
        return gain;
    }
    float& total = xp_[gain.skill];
    gain.before = def->curve.levelFor(total);
    total += xp;
    gain.after = def->curve.levelFor(total);
    gain.xp = xp;
    return gain;
}

void PlayerSkills::setLevel(const SkillDb& db, std::string_view skill, int level, float fraction) {
    const SkillDef* def = db.find(skill);
    if (!def) return;
    level = std::clamp(level, 1, def->curve.maxLevel);
    xp_[std::string(skill)] = static_cast<float>(def->curve.total(level)) +
                              std::clamp(fraction, 0.0f, 0.999f) * static_cast<float>(def->curve.toNext(level));
}

float PlayerSkills::xp(std::string_view skill) const {
    const auto found = xp_.find(std::string(skill));
    return found == xp_.end() ? 0.0f : found->second;
}

int PlayerSkills::level(const SkillDb& db, std::string_view skill) const {
    const SkillDef* def = db.find(skill);
    return def ? def->curve.levelFor(xp(skill)) : 1;
}

PlayerSkills::Progress PlayerSkills::progress(const SkillDb& db, std::string_view skill) const {
    Progress p;
    const SkillDef* def = db.find(skill);
    if (!def) return p;
    const float total = xp(skill);
    p.level = def->curve.levelFor(total);
    p.needed = def->curve.toNext(p.level);
    p.into = std::clamp(static_cast<int>(std::floor(total)) - def->curve.total(p.level), 0, std::max(0, p.needed));
    return p;
}

float PlayerSkills::damageScale(const SkillDb& db, const SkillDef* skill) const {
    if (!skill) return 1.0f;
    return 1.0f + skill->damagePerLevel * static_cast<float>(level(db, skill->id) - 1);
}

float PlayerSkills::gatherScale(const SkillDb& db, std::string_view skill) const {
    const SkillDef* def = db.find(skill);
    if (!def) return 1.0f;
    return 1.0f + def->gatherPerLevel * static_cast<float>(level(db, skill) - 1);
}

// --- loading ------------------------------------------------------------------------------------

bool Skills::load(const std::string& path, const ItemDb& items) {
    const std::optional<std::string> text = engine::readTextFile(path);
    if (!text) {
        engine::logError("%s: can't read the file", path.c_str());
        return false;
    }
    SkillDb db;
    std::vector<std::string> errors;
    if (!SkillDb::parse(*text, db, errors) || !db.validate(items, errors)) {
        for (const std::string& e : errors) engine::logError("%s %s", path.c_str(), e.c_str());
        engine::logError("skills not reloaded: fix the errors above and press F5");
        return false;
    }
    if (db.empty()) {
        engine::logError("%s defines no skills", path.c_str());
        return false;
    }
    db_ = std::move(db);
    return true;
}

}  // namespace rpg
