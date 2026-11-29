#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "game/items/items.h"
#include "game/palette.h"
#include "game/skills/skills.h"
#include "game/world/world.h"

namespace rpg {

// --- what can be gathered: data/resources.txt ----------------------------------------------

// How a resource goes when it's gathered.
enum class ResourceFall : std::uint8_t {
    Topple,   // trees: fall over around their base, then sink away; drops land where it falls
    Shatter,  // rocks, ore, logs: burst into chips and dust; drops fly out of it
    Vanish,   // picked things: just gone
};

// One kind of gatherable thing: which props it covers, what gathers it, what it gives.
struct ResourceDef {
    std::string id;
    std::string name;  // shown above it while it's being worked
    std::vector<std::pair<PropKind, int>> props;  // kind and variant (-1: every variant)
    std::string tool = "hand";  // the tool kind that gathers it (items.txt `tool`); "hand": picked with E
    int tier = 1;               // the lowest tool tier that can
    std::string skill;          // the skill it trains (data/skills.txt)
    int level = 1;              // the skill level it needs
    float health = 10.0f;       // tool power it takes
    float xp = 0.0f;            // skill XP when it's gathered
    std::string loot;           // its loot table (data/loot.txt); empty: the prop's own item
    PropKind leaves = PropKind::Count;  // what stands in its place until it's back (Count: nothing)
    int leavesVariant = 0;
    float leavesScale = 1.0f;
    float regrowDays = 2.0f;    // game days until it's back (0: never)
    ResourceFall fall = ResourceFall::Shatter;
    std::vector<Pal> chips;     // colors of the chips each hit knocks off
    float top = 1.2f;           // its progress bar's height above its base (meters, times the prop's scale)

    bool byHand() const { return tool == "hand"; }
};

// Every resource, from data/resources.txt (format in its header).
class ResourceDb {
public:
    // Each bad line adds one "line N: ..." message to `errors`; false if there were any.
    static bool parse(std::string_view text, ResourceDb& out, std::vector<std::string>& errors);
    // Adds an error for every loot table, skill or tool kind that doesn't exist.
    bool validate(const ItemDb& items, const LootTables& loot, const SkillDb& skills,
                  std::vector<std::string>& errors) const;

    // The resource a prop is (null: none).
    const ResourceDef* find(PropKind kind, int variant) const;
    const ResourceDef* find(std::string_view id) const;
    std::span<const ResourceDef> resources() const { return defs_; }
    bool empty() const { return defs_.empty(); }
    // The prop kinds that are resources gathered with tools (or by hand).
    const PropKindSet& toolKinds() const { return toolKinds_; }
    const PropKindSet& handKinds() const { return handKinds_; }

private:
    static constexpr std::size_t kMaxVariants = 8;
    void index();

    std::vector<ResourceDef> defs_;
    // [kind][variant] -> index into defs_ + 1 (0: none)
    std::array<std::array<std::uint16_t, kMaxVariants>, kPropKindCount> lookup_{};
    PropKindSet toolKinds_, handKinds_;
};

// --- tools and gates ---------------------------------------------------------------------------

// What a held item gathers with (bare hands: nothing).
struct ToolStats {
    std::string kind;   // "axe", "pickaxe"... empty: not a tool
    int tier = 0;
    float power = 0.0f;
};
ToolStats toolStats(const ItemDef* item);

// Whether a tool and a skill level can gather a resource, and if not, why: the wrong kind
// of tool (or none), too low a tier, too low a skill.
enum class Gate : std::uint8_t { Ok, WrongTool, LowTier, LowSkill };
Gate checkGate(const ResourceDef& resource, const ToolStats& tool, int skillLevel);
// What the player is told: "Needs an axe", "Needs a tier 3 pickaxe", "Needs Mining 12".
std::string gateMessage(Gate gate, const ResourceDef& resource, const SkillDb& skills);

// How much one hit gathers: the tool's power, times the attack's damage multiplier and
// charge, times the skill's gathering bonus.
inline float gatherPower(const ToolStats& tool, float attackDamage, float charge, float skillScale) {
    return tool.power * attackDamage * charge * skillScale;
}

// The game's resource data: loads data/resources.txt; on errors logs them and keeps the
// old data.
class Resources {
public:
    bool load(const std::string& path, const ItemDb& items, const LootTables& loot, const SkillDb& skills);
    const ResourceDb& db() const { return db_; }

private:
    ResourceDb db_;
};

}  // namespace rpg
