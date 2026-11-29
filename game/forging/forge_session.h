#pragma once

#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "game/forging/forge_data.h"
#include "game/forging/forge_piece.h"

namespace rpg {

// --- one piece being forged (pure) ----------------------------------------------------------------
//
// The hot metal on the anvil, its heat, the meter's needle, the technique picked and where
// the blow is aimed, and the log of everything done. The window (ForgeScreen) and the
// --forge-script driver call it; the game ticks it.

// One thing done to the piece, for the rules and the score.
struct ForgeEvent {
    std::string what;  // a technique id, or "reheat" / "cooled"
    TechniqueKind kind = TechniqueKind::Rule;  // Strike, Action, Quench; Rule for reheat and cooled
    float x = 0.0f;         // strikes: where along the bar
    float power = 0.0f;     // strikes: the needle (0..1)
    float accuracy = 0.0f;  // strikes: how well it was timed (1: the middle of the zone)
    float heat = 0.0f;      // the heat when it happened
    float hour = 0.0f;      // the hour of the day
    bool cracked = false;
};

// Can these rules be said to be met by this log? (ForgeRule's kinds.)
bool ruleMet(const ForgeRule& rule, const std::vector<ForgeEvent>& log);
bool techniqueApplied(const TechniqueDef& technique, const std::vector<ForgeEvent>& log);

// The longest common subsequence of two lists (the instructions against what was done).
int commonSteps(const std::vector<std::string>& a, const std::vector<std::string>& b);

// How the meter's needle stands `t` seconds into a swing (0 at t = 0, 1 at half a period).
float needleAt(float t, float period);
// How well a needle position hits a zone (its middle `ideal`, half-width `zone`): 1 in the
// middle, 2/3 at its edges, 0 three half-widths away.
float timingAccuracy(float needle, float ideal, float zone);
// The zone's half-width for a Smithing level against the recipe's: wider with practice.
float zoneHalfWidth(const ForgeTuning& tuning, int smithing, int recipeLevel);

// What a finished piece scored, and the quality it earned.
struct ForgeScore {
    float fit = 0.0f;     // the shape's raw fit (0..1)
    float shape = 0.0f;   // ...mapped by the tuning's fit range
    float timing = 0.0f;  // the strikes' mean accuracy
    float steps = 0.0f;   // the instructions followed (0..1)
    float total = 0.0f;
    int cracks = 0;
    bool softQuench = false;  // quenched too cold: the step didn't count, and it's Common at best
    int base = 0;             // the grade before cracks
    int quality = 0;          // the result
    std::vector<std::string> applied;     // ranked techniques (2..4) applied, best first
    std::vector<std::string> discovered;  // tricks applied that weren't known: now they are
};
// Scores a finished piece. `known`: the techniques the smith knows (rank 3 and 4 ones count
// only when known; rank 2 tricks count anyway, and are discovered).
ForgeScore scoreForge(const ForgeDb& db, const ForgeClass& cls, std::string_view metal, const ForgePiece& piece,
                      const std::vector<ForgeEvent>& log, const std::set<std::string>& known);

struct ForgeSetup {
    std::string item;          // what it makes (data/items.txt)
    std::string recipe;        // the recipe it came from
    std::string metal;         // ForgeMetal id
    WeaponClass weapon = WeaponClass::None;
    std::optional<EquipSlot> armor;  // an armor piece: its class by slot instead (game/equipment)
    int smithing = 1;          // the smith's level
    int recipeLevel = 1;       // the level the recipe needs
    std::uint32_t seed = 0;    // cracks are rolled from it
};

class ForgeSession {
public:
    ForgeSession(const ForgeDb& db, ForgeSetup setup);

    const ForgeSetup& setup() const { return setup_; }
    const ForgeClass& forgeClass() const { return cls_; }
    const ForgePiece& piece() const { return piece_; }
    const std::vector<ForgeEvent>& log() const { return log_; }
    int strikes() const { return strikes_; }

    // --- time -------------------------------------------------------------------------------
    // Cools the piece (or reheats it), swings the needle, notes when it has cooled dark.
    void tick(float dt, float hour);
    float heat() const { return heat_; }
    bool reheating() const { return reheating_; }
    float reheatLeft() const { return reheatLeft_; }  // seconds
    float needle() const { return needleAt(meter_, db_->tuning().period); }
    float zone() const;  // the half-width of the timing zone

    // --- the technique and the aim -----------------------------------------------------------
    // Picks a strike technique (others are done with do*). False if it isn't one, isn't
    // known (`known`) or doesn't work on this metal.
    bool select(const std::string& technique, const std::set<std::string>& known);
    const TechniqueDef* selected() const;
    // Aims the next blow at x (columns) and starts the needle swinging from 0.
    void aim(float x);
    void cancelAim() { aimed_ = false; }
    bool aimed() const { return aimed_; }
    float aimX() const { return aimX_; }
    bool available(const TechniqueDef& t, const std::set<std::string>& known) const;

    // --- doing things -------------------------------------------------------------------------
    struct Strike {
        bool done = false;
        float amount = 0.0f;
        float accuracy = 0.0f;
        bool cracked = false;
        bool hit = false;  // landed on metal
        bool tooThick = false;  // a fold on a bar too thick to fold
    };
    // A blow of the selected technique at the aim, with the needle where it is now (or a
    // given power: scripts). Not while reheating or after the quench.
    Strike strike(float hour, std::optional<float> power = std::nullopt);
    // The same with any strike technique at any x (scripts and tests).
    Strike strikeWith(const TechniqueDef& t, float x, float power, float hour);
    // An action technique (a button). False when it can't be done now.
    bool act(const TechniqueDef& t, float hour);
    // Puts it back in the fire: with a furnace near it's quick.
    void reheat(bool furnace);
    // Ends the work. The score follows from the log (scoreForge).
    void quench(float hour);
    bool done() const { return done_; }

private:
    void cool(float amount);
    void addEvent(ForgeEvent e);

    const ForgeDb* db_;
    ForgeSetup setup_;
    ForgeClass cls_;
    ForgePiece piece_;
    std::vector<ForgeEvent> log_;
    float heat_ = 1.0f;
    bool reheating_ = false;
    float reheatLeft_ = 0.0f, reheatRate_ = 0.0f;
    bool coolArmed_ = true;  // "cooled" fires once per heat
    float meter_ = 0.0f;
    std::string selected_;
    bool aimed_ = false;
    float aimX_ = 0.0f;
    int strikes_ = 0;
    bool done_ = false;
    float hour_ = 12.0f;
};

}  // namespace rpg
