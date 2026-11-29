#include "game/combat/attack.h"

#include <algorithm>

#include "engine/math/scalar.h"

namespace rpg {

ActionPhase ActionRunner::phase() const {
    if (attack_ < 0) return ActionPhase::Idle;
    if (charging_) return ActionPhase::Charge;
    if (holding_) return ActionPhase::Active;
    if (time_ < windup_) return ActionPhase::Windup;
    if (time_ < windup_ + active_) return ActionPhase::Active;
    return ActionPhase::Recovery;
}

const AttackDef* ActionRunner::current(const Moveset& set, const Moveset* dodge) const {
    if (attack_ < 0) return nullptr;
    const Moveset* from = dodge_ ? dodge : &set;
    if (!from || attack_ >= static_cast<int>(from->attacks.size())) return nullptr;
    return &from->attacks[static_cast<std::size_t>(attack_)];
}

float ActionRunner::normalized() const {
    const float t = total();
    return t > 0.0f ? engine::clamp(time_ / t, 0.0f, 1.0f) : 1.0f;
}

bool ActionRunner::begin(int attack, bool dodge, const Moveset& set, const Moveset* dodgeSet, float speed,
                         const ActionGate& gate, std::vector<ActionEvent>& events) {
    const Moveset* from = dodge ? dodgeSet : &set;
    if (!from || attack < 0 || attack >= static_cast<int>(from->attacks.size())) return false;
    const AttackDef& def = from->attacks[static_cast<std::size_t>(attack)];
    if (gate && !gate(def, dodge)) return false;
    if (attack_ >= 0) events.push_back({ActionEvent::Kind::Cancel, attack_, dodge_, charge_, swing_});
    attack_ = attack;
    dodge_ = dodge;
    speed_ = dodge ? 1.0f : std::max(0.1f, speed);
    windup_ = def.windup / speed_;
    active_ = def.active / speed_;
    recovery_ = def.recovery / speed_;
    link_ = def.link / speed_;
    chargeTime_ = def.chargeTime / speed_;
    time_ = 0.0f;
    charge_ = chargeHeld_ = holdTime_ = 0.0f;
    charging_ = holding_ = released_ = frozen_ = false;
    held_ = true;
    queued_ = -1;
    comboNext_ = -1;
    comboTimer_ = 0.0f;
    ++swing_;
    events.push_back({ActionEvent::Kind::Start, attack_, dodge_, 0.0f, swing_});
    return true;
}

void ActionRunner::finish(const AttackDef& def, std::vector<ActionEvent>& events) {
    events.push_back({ActionEvent::Kind::End, attack_, dodge_, charge_, swing_});
    comboNext_ = dodge_ ? -1 : def.next;
    comboTimer_ = comboNext_ >= 0 ? def.comboWindow / speed_ : 0.0f;
    attack_ = -1;
    dodge_ = false;
    charging_ = holding_ = released_ = false;
    queued_ = -1;
}

void ActionRunner::cancel(std::vector<ActionEvent>* events) {
    if (attack_ >= 0 && events) events->push_back({ActionEvent::Kind::Cancel, attack_, dodge_, charge_, swing_});
    attack_ = -1;
    dodge_ = false;
    charging_ = holding_ = released_ = frozen_ = false;
    queued_ = comboNext_ = -1;
    comboTimer_ = 0.0f;
}

void ActionRunner::start(int attack, bool dodge, float speed, const Moveset& set, const Moveset* dodgeSet) {
    std::vector<ActionEvent> ignored;
    begin(attack, dodge, set, dodgeSet, speed, {}, ignored);
}

void ActionRunner::freezeAt(float t) {
    if (attack_ < 0) return;
    time_ = engine::clamp(t, 0.0f, 1.0f) * total();
    released_ = time_ >= windup_;
    charging_ = holding_ = false;
    frozen_ = true;
}

void ActionRunner::tick(float dt, const ActionButtons& in, const Moveset& set, const Moveset* dodgeSet, float speed,
                        const ActionGate& gate, std::vector<ActionEvent>& events) {
    if (frozen_) return;
    const int dodgeAttack = dodgeSet ? dodgeSet->first(AttackInput::Primary) : -1;

    if (attack_ < 0) {
        if (comboTimer_ > 0.0f) {
            comboTimer_ -= dt;
            if (comboTimer_ <= 0.0f) {
                comboTimer_ = 0.0f;
                comboNext_ = -1;
            }
        }
        if (in.dodgePressed && dodgeAttack >= 0) {
            begin(dodgeAttack, true, set, dodgeSet, 1.0f, gate, events);
        } else if (in.primaryPressed) {
            const int next = comboNext_ >= 0 ? comboNext_ : set.first(AttackInput::Primary);
            begin(next, false, set, dodgeSet, speed, gate, events);
        } else if (in.secondaryPressed && !set.aim) {
            begin(set.first(AttackInput::Secondary), false, set, dodgeSet, speed, gate, events);
        }
        return;
    }

    const AttackDef* def = current(set, dodgeSet);
    if (!def) {  // the data changed under it
        cancel(&events);
        return;
    }
    // The dodge cuts into anything but a strike in progress.
    const ActionPhase now = phase();
    if (in.dodgePressed && !dodge_ && dodgeAttack >= 0 && (now != ActionPhase::Active || holding_)) {
        if (begin(dodgeAttack, true, set, dodgeSet, 1.0f, gate, events)) return;
    }

    const bool down = dodge_ ? false : (def->input == AttackInput::Primary ? in.primaryDown : in.secondaryDown);
    if (!down) held_ = false;
    // Buffer the next click from the start of the active phase on.
    if (released_ || now == ActionPhase::Active || now == ActionPhase::Recovery) {
        if (in.primaryPressed) {
            queued_ = !dodge_ && def->next >= 0 && def->input == AttackInput::Primary ? def->next
                                                                                       : set.first(AttackInput::Primary);
        } else if (in.secondaryPressed && !set.aim && (dodge_ || def->input == AttackInput::Primary || !def->hold)) {
            queued_ = set.first(AttackInput::Secondary);
        }
    }

    if (charging_) {
        if (held_) {
            chargeHeld_ += dt;
            charge_ = chargeTime_ > 0.0f ? std::min(1.0f, chargeHeld_ / chargeTime_) : 1.0f;
            return;
        }
        charging_ = false;
        released_ = true;
        events.push_back({ActionEvent::Kind::Release, attack_, dodge_, charge_, swing_});
        return;
    }
    if (holding_) {
        if (held_) {
            holdTime_ += dt;
            return;
        }
        holding_ = false;
        holdTime_ = 0.0f;
    }

    time_ += dt;
    if (!released_ && time_ >= windup_) {
        if (def->chargeTime > 0.0f && held_) {
            charging_ = true;
            time_ = windup_;
            return;
        }
        released_ = true;
        events.push_back({ActionEvent::Kind::Release, attack_, dodge_, charge_, swing_});
        if (def->hold && held_) {
            holding_ = true;
            holdTime_ = 0.0f;
            time_ = windup_;
            return;
        }
    }
    if (queued_ >= 0 && time_ >= windup_ + active_ + link_) {
        const int next = queued_;
        finish(*def, events);
        begin(next, false, set, dodgeSet, speed, gate, events);
        return;
    }
    if (time_ >= total()) finish(*def, events);
}

}  // namespace rpg
