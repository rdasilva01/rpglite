#pragma once

#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "game/items/items.h"

namespace rpg {

// --- skills as data: data/skills.txt ------------------------------------------------------

// How XP turns into levels: going from level L to L + 1 takes base * growth^(L - 1) XP
// (rounded), up to maxLevel.
struct XpCurve {
    float base = 50.0f;
    float growth = 1.1f;
    int maxLevel = 50;

    // XP to go from `level` to level + 1 (0 at the max level).
    int toNext(int level) const;
    // Total XP from level 1 to reach `level`.
    int total(int level) const;
    // The level `xp` total XP reaches (1..maxLevel).
    int levelFor(float xp) const;
};

struct SkillDef {
    std::string id;     // stable: resources, saves and code refer to it
    std::string name;   // display name
    std::string group;  // the heading it's listed under in the Skills window
    std::string icon;   // an item id (data/items.txt) whose icon stands for it
    std::string description;
    XpCurve curve;
    // Combat: damage dealt with these weapon classes trains it ("unarmed": bare hands).
    std::vector<std::string> weapons;
    float xpPerDamage = 0.5f;
    // Per level above 1: damage with its weapons, and gathering power on its resources,
    // grow by these shares (0.01: 1% a level).
    float damagePerLevel = 0.0f;
    float gatherPerLevel = 0.0f;
};

// Every skill, from data/skills.txt (format in its header).
class SkillDb {
public:
    // Each bad line adds one "line N: ..." message to `errors`; false if there were any.
    static bool parse(std::string_view text, SkillDb& out, std::vector<std::string>& errors);
    // Adds an error for every icon that isn't an item.
    bool validate(const ItemDb& items, std::vector<std::string>& errors) const;

    const SkillDef* find(std::string_view id) const;
    std::span<const SkillDef> skills() const { return skills_; }
    std::size_t size() const { return skills_.size(); }
    bool empty() const { return skills_.empty(); }
    // The skill damage dealt with a weapon class trains (None: "unarmed"), or null.
    const SkillDef* forWeapon(WeaponClass weapon) const;
    void add(SkillDef def) { skills_.push_back(std::move(def)); }

private:
    std::vector<SkillDef> skills_;
};

// A skill getting XP: how much, and the levels before and after.
struct SkillGain {
    std::string skill;
    float xp = 0.0f;
    int before = 1;
    int after = 1;
    bool leveledUp() const { return after > before; }
};

// The player's skills: total XP per skill id, the one plain map a save needs. Levels come
// from the XP through each skill's curve. Pure: no GL, no I/O.
class PlayerSkills {
public:
    // Adds XP (ignored for unknown skills or amounts <= 0) and says what changed.
    SkillGain addXp(const SkillDb& db, std::string_view skill, float xp);
    // Sets a skill to a level, `fraction` (0..1) of the way to the next (start options, tests).
    void setLevel(const SkillDb& db, std::string_view skill, int level, float fraction = 0.0f);

    float xp(std::string_view skill) const;
    int level(const SkillDb& db, std::string_view skill) const;
    // Progress through the current level: XP into it, and XP it takes (0 at the max).
    struct Progress {
        int level = 1;
        int into = 0;
        int needed = 0;
        float fraction() const { return needed > 0 ? static_cast<float>(into) / static_cast<float>(needed) : 1.0f; }
    };
    Progress progress(const SkillDb& db, std::string_view skill) const;
    // Multipliers from levels: 1 + perLevel * (level - 1).
    float damageScale(const SkillDb& db, const SkillDef* skill) const;
    float gatherScale(const SkillDb& db, std::string_view skill) const;

    const std::unordered_map<std::string, float>& all() const { return xp_; }
    // Replaces every skill's XP (a loaded save's all()). Unknown skills are kept.
    void restore(std::unordered_map<std::string, float> xp) { xp_ = std::move(xp); }

private:
    std::unordered_map<std::string, float> xp_;
};

// The game's skill data: loads data/skills.txt; on errors logs them and keeps the old data.
class Skills {
public:
    bool load(const std::string& path, const ItemDb& items);
    const SkillDb& db() const { return db_; }

private:
    SkillDb db_;
};

}  // namespace rpg
