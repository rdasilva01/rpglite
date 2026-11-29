#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "game/items/inventory.h"
#include "game/items/items.h"

namespace rpg {

// --- forging as data: data/forging.txt -----------------------------------------------------------
//
// The forging minigame at the anvil (game/forging/forge_session.h) reads everything it can
// tune from one file: the techniques (hammer strikes, actions, the quench, and tricks that
// are only rules over what was done), the instructions and target shape per weapon class,
// the metals, the timing meter, the heat, the scoring weights and the grades that turn a
// score into a quality. F5 reloads it.

// The piece on the anvil, seen from the side: kForgeColumns columns of pixel cells along
// its length, kForgeRows cells tall.
inline constexpr int kForgeColumns = 48;
inline constexpr int kForgeRows = 14;
inline constexpr float kMinThick = 0.35f;  // less metal than this in a column: none

// A shape as a thickness profile along the length: in each column, how many cells of metal
// (0: none), where their middle is (rows from the top: bending moves it) and how beveled
// the column's edge is (0..1). Pieces and their targets both.
struct ForgeProfile {
    std::array<float, kForgeColumns> thick{};
    std::array<float, kForgeColumns> center{};
    std::array<float, kForgeColumns> edge{};

    ForgeProfile();
    float mass() const;      // cells of metal in all
    int first() const;       // the first column with metal (-1: none)
    int last() const;        // the last one (-1: none)
    int length() const { return first() < 0 ? 0 : last() - first() + 1; }
    float middle() const;    // the mass's middle column (a float)
    // Is cell (column, row) metal? (Its rounded span covers the row.)
    bool filled(int column, int row) const;
};

// What a hammer strike does to the piece (a C++ vocabulary; data/forging.txt names them).
enum class StrikeEffect : std::uint8_t {
    None,
    Draw,   // thins the bar where struck and lengthens it both ways
    Upset,  // thickens the bar where struck and shortens it ("flatten": spreads it wide)
    Bevel,  // works the edge where struck (and thins it a little)
    Point,  // tapers the nearer end to a point, drawing the tip out
    Bend,   // bends the bar down from where struck toward the nearer end
    Fold,   // folds the bar in half onto itself: half as long, twice as thick
    Pack,   // light blows that pack the edge (no thinning)
};
std::string_view strikeEffectName(StrikeEffect effect);

// What kind of thing a technique is in the forging window.
enum class TechniqueKind : std::uint8_t {
    Strike,  // aimed along the bar and timed on the meter: reshapes the piece
    Action,  // a button: done at once (coating in clay)
    Quench,  // ends the work
    Rule,    // nothing to press: a trick, only rules over what was done
};

// A condition on what was done (the forging's event log). Event names are technique ids,
// or "reheat" (a reheat finished) and "cooled" (it cooled to a dark heat in the air).
struct ForgeRule {
    enum class Kind : std::uint8_t {
        Before,  // before <a> <b>: the first a comes before the first b (both happen)
        After,   // after <a> <b>: the last a comes after the last b (both happen)
        Count,   // count <a> <n>: a happens at least n times
        Heat,    // heat <a> <min> [<max>]: every a at a heat in [min, max] (at least one)
        Hour,    // hour <a> <from> <to>: every a between those hours of the day (wrapping midnight)
        Timing,  // timing <a> <min>: every a timed at least that well (0..1)
        Finish,  // finish <e1> <e2> ...: after the last hammer strike, these happen in this order
    };
    Kind kind = Kind::Count;
    std::vector<std::string> names;
    float min = 0.0f, max = 1.0f;
    int count = 1;
};

struct TechniqueDef {
    std::string id;           // stable: saves and books (`teaches`) refer to it
    std::string name;         // "Draw out"
    std::string desc;         // what it does, or (tricks) how it's done: the window's hint
    TechniqueKind kind = TechniqueKind::Rule;
    // Strikes: the effect, its strength at full power, how far along the bar it reaches
    // (columns), the meter's ideal power (the middle of its zone), the heat each blow
    // costs, and the heat below which a blow may crack the metal.
    StrikeEffect effect = StrikeEffect::None;
    float strength = 1.0f;
    float reach = 4.0f;
    float ideal = 0.6f;
    float heatCost = -1.0f;  // negative: the tuning's
    float cold = 0.25f;
    // 0: known from the start. 2: a trick (discovered when its rules are met, or read in
    // a book) that lifts a piece to Superior; 3 and 4: book techniques for Masterwork and
    // Legendary (they count only once learned).
    int rank = 0;
    std::vector<std::string> metals;  // the metals it works on (empty: all)
    std::vector<ForgeRule> rules;     // all met: it was applied (ranks 2-4)

    bool forMetal(std::string_view metal) const;
    bool hasButton() const { return kind != TechniqueKind::Rule; }
};

struct ForgeStep {
    std::string technique;
    int count = 1;
};

// A weapon class's forging: its instructions and the shape to aim for.
struct ForgeClass {
    WeaponClass weapon = WeaponClass::None;
    std::optional<EquipSlot> armor;  // an armor piece's class instead (`class head`...; game/equipment)
    std::string name;               // "Sword"
    std::vector<ForgeStep> steps;   // the instructions: "Draw out x3, Bevel x2, Point, Quench"
    ForgeProfile target;            // the shape (from its drawing)
    float billet = 8.0f;            // the starting bar's thickness (its length follows from the target's mass)
    std::vector<std::string> expanded() const;  // the steps one by one: draw_out, draw_out, ...
};

struct ForgeMetal {
    std::string id;    // "copper"
    std::string name;  // "Copper"
    int tier = 0;      // the item tier its pieces have (data/items.txt)
};

// The numbers the minigame runs on.
struct ForgeTuning {
    // The meter: the needle swings 0..1..0 over `period` seconds; a technique's zone is its
    // ideal power +- `zone`, widened by `widen` per Smithing level above the recipe's (up
    // to x`widenMax`).
    float period = 1.4f;
    float zone = 0.085f;
    float widen = 0.03f;
    float widenMax = 1.7f;
    // Heat (1 white-hot .. 0 cold): it cools by `cool` x (0.4 + heat) a second and `strike`
    // a blow; a reheat takes `furnace` seconds with a furnace within `range` meters, else
    // `wait`; below `cooled` it has cooled dark (the "cooled" event); a quench below
    // `quench` leaves it soft (the step doesn't count); `crack` scales the crack risk of
    // blows on cold metal.
    float cool = 0.035f;
    float strike = 0.03f;
    float furnace = 1.0f;
    float wait = 4.5f;
    float range = 7.0f;
    float cooled = 0.3f;
    float quench = 0.45f;
    float crack = 1.0f;
    // The score: shape, timing and steps weighted (they sum to 1); the shape's fit is
    // mapped from [fitLow, fitHigh] to 0..1.
    float shapeWeight = 0.45f;
    float timingWeight = 0.25f;
    float stepsWeight = 0.30f;
    float fitLow = 0.35f;
    float fitHigh = 0.85f;
};

// The quality a score earns: the best grade whose `score` it reaches, and for rank grades
// (2..4) a technique of every rank from 2 up to it applied.
struct ForgeGrade {
    int quality = 0;
    float score = 0.0f;
    int rank = 0;
};

class ForgeDb {
public:
    // Each bad line adds one "line N: ..." message to `errors`; false if there were any.
    static bool parse(std::string_view text, ForgeDb& out, std::vector<std::string>& errors);
    // Adds an error for every book that teaches a technique that isn't here, and every
    // class without a weapon class of data/items.txt's.
    bool validate(const ItemDb& items, std::vector<std::string>& errors) const;

    std::span<const TechniqueDef> techniques() const { return techniques_; }
    std::span<const ForgeClass> classes() const { return classes_; }
    std::span<const ForgeMetal> metals() const { return metals_; }
    std::span<const ForgeGrade> grades() const { return grades_; }
    const ForgeTuning& tuning() const { return tuning_; }
    const TechniqueDef* technique(std::string_view id) const;
    const ForgeClass* forClass(WeaponClass weapon) const;
    const ForgeClass* forArmor(EquipSlot slot) const;  // armor pieces (game/equipment)
    const ForgeClass* forItem(const ItemDef& item) const;  // by its weapon class, else its armor slot
    const ForgeMetal* metalOfTier(int tier) const;
    const ForgeMetal* metal(std::string_view id) const;
    // The XP a forged piece gives, as a share of its recipe's, by its quality.
    float xpScale(int quality) const { return xp_[static_cast<std::size_t>(clampQuality(quality) - kMinQuality)]; }
    bool empty() const { return classes_.empty(); }

private:
    friend class ForgeParser;
    std::vector<TechniqueDef> techniques_;
    std::vector<ForgeClass> classes_;
    std::vector<ForgeMetal> metals_;
    std::vector<ForgeGrade> grades_;  // by quality, best last
    ForgeTuning tuning_;
    std::array<float, kQualityCount> xp_{0.5f, 1.0f, 1.3f, 1.7f, 2.2f, 3.0f};
};

}  // namespace rpg
