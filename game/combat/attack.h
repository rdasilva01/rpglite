#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "game/combat/weapons.h"

namespace rpg {

// --- the attack timeline -------------------------------------------------------------------
//
// An attack runs windup -> active -> recovery (times divided by the weapon's speed).
// Charge attacks wait at the end of the windup while their button is held (Charge), and
// strike when it's let go; hold attacks (guards) stay at the start of the active phase
// while it's held.
//
// Chains: LMB is a light input (L), RMB a heavy one (H). The first input starts the
// moveset's "L" or "H" step; each next one the step at the chain so far plus that input
// ("L" then H: "LH"), up to three. A third input that isn't one of the moveset's combos,
// or an input after a finisher, starts a new chain instead. An input from the start of
// the active phase on is buffered and starts its step `link` seconds into the recovery;
// after an attack ends, an input within its combo window still continues the chain, later
// ones start over. The guard (F) and the dodge (its own moveset) cut into any phase but an
// active strike, and end the chain. Pure: no input or GL.

enum class ActionPhase : std::uint8_t { Idle, Windup, Charge, Active, Recovery };

// The buttons, as read for one tick.
struct ActionButtons {
    bool primaryPressed = false, primaryDown = false;      // LMB: light
    bool secondaryPressed = false, secondaryDown = false;  // RMB: heavy (bows: aim)
    bool guardPressed = false, guardDown = false;          // F
    bool dodgePressed = false;
};

struct ActionEvent {
    enum class Kind : std::uint8_t {
        Start,    // an attack began (pay for it, turn toward the target)
        Release,  // its active phase began: strike, shoot, raise the guard
        End,      // it finished
        Cancel,   // it was cut short (stagger, dodge, weapon swap)
    };
    Kind kind = Kind::Start;
    int attack = -1;     // index in its moveset
    bool dodge = false;  // from the dodge moveset
    float charge = 0.0f;
    std::uint32_t swing = 0;
};

// Whether an attack may start, and pays for it (stamina, mana, ammo). Null: always.
using ActionGate = std::function<bool(const AttackDef& attack, bool dodge)>;

class ActionRunner {
public:
    // One tick. `set` is the held weapon's moveset, `dodge` the shared one (may be null);
    // `speed` the weapon's attack speed. Events of the tick are appended to `events`.
    void tick(float dt, const ActionButtons& in, const Moveset& set, const Moveset* dodge, float speed,
              const ActionGate& gate, std::vector<ActionEvent>& events);
    // Stops the current attack and forgets the combo (stagger, death, weapon swap).
    void cancel(std::vector<ActionEvent>* events = nullptr);
    // Starts an attack now, ignoring buttons and costs (screenshots, tests).
    void start(int attack, bool dodge, float speed, const Moveset& set, const Moveset* dodgeSet);
    // Freezes the current attack at normalized time t (screenshots).
    void freezeAt(float t);

    bool busy() const { return attack_ >= 0; }
    ActionPhase phase() const;
    int attack() const { return attack_; }
    bool dodging() const { return dodge_; }
    const AttackDef* current(const Moveset& set, const Moveset* dodge) const;
    // Seconds into the attack, not counting time spent charging or holding.
    float time() const { return time_; }
    // 0..1 through the whole attack (what pose keys are timed by).
    float normalized() const;
    float charge() const { return charge_; }
    float speed() const { return speed_; }
    std::uint32_t swing() const { return swing_; }
    int queued() const { return queued_; }
    // The chain so far: the current attack's place ("LH"), or the last one's while its
    // combo window is open; empty otherwise.
    const std::string& chain() const { return chain_; }
    float comboTimer() const { return comboTimer_; }
    // 0..1 how much of the combo window is left (1 while a chain step is running).
    float comboLeft() const;
    // The attack the input would start now (or buffer): the chain's next step, or a new
    // chain's first. -1 if the moveset has none.
    int nextStep(char input, const Moveset& set) const;
    // True on ticks the attack's button is still down (charging, holding a guard).
    bool held() const { return held_; }
    // Seconds since the hold phase began (guards: since raised), 0 when not holding.
    float holdTime() const { return holdTime_; }
    bool holding() const { return holding_; }
    bool frozen() const { return frozen_; }

    // The attack's timings at the speed it started with.
    float windup() const { return windup_; }
    float activeEnd() const { return windup_ + active_; }
    float total() const { return windup_ + active_ + recovery_; }

private:
    bool begin(int attack, bool dodge, const Moveset& set, const Moveset* dodgeSet, float speed, const ActionGate& gate,
               std::vector<ActionEvent>& events);
    void finish(const AttackDef& def, std::vector<ActionEvent>& events);

    int attack_ = -1;
    bool dodge_ = false;
    float time_ = 0.0f;
    float windup_ = 0.0f, active_ = 0.0f, recovery_ = 0.0f, link_ = 0.0f, chargeTime_ = 0.0f;
    float speed_ = 1.0f;
    float charge_ = 0.0f;
    float chargeHeld_ = 0.0f;
    bool charging_ = false;
    bool holding_ = false;
    float holdTime_ = 0.0f;
    bool released_ = false;  // the active phase has begun
    bool held_ = false;      // the starting button is still down
    bool frozen_ = false;
    int queued_ = -1;
    std::string chain_;
    float comboTimer_ = 0.0f, comboWindow_ = 0.0f;
    std::uint32_t swing_ = 0;
};

}  // namespace rpg
