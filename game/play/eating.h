#pragma once

#include <string>
#include <string_view>

#include "game/combat/weapons.h"
#include "game/items/items.h"

namespace rpg {

// --- eating the food in hand --------------------------------------------------------------------
//
// RMB with food (an item with `food` in data/items.txt) in the hand slot starts a short
// eat: the "eat" attack of data/weapons.txt gives its timing and its pose (the hand up to
// the mouth, a nod or two). The bite lands at the end of its active phase: one of the food
// is used up and its FoodStats restored. Until then anything else interrupts it and the
// food is kept: getting hurt, a dodge, an attack, another hand slot or item, a window, a
// defeat. The player walks at kWalkScale meanwhile. Pure: the game applies what tick()
// says.
class Eating {
public:
    static constexpr float kWalkScale = 0.5f;

    enum class Event { None, Bite, Interrupted };

    bool active() const { return active_; }
    const std::string& item() const { return item_; }
    // Starts eating `food` (from hand slot `slot`) with the eat attack's timing. False if it
    // isn't food (or the attack is missing).
    bool start(const ItemDef& food, int slot, const AttackDef* eat);
    void cancel() { active_ = false; }

    // One tick. `handSlot`/`handItem`: what's in hand now; `interrupt`: something else
    // happened (a hit, a dodge, an attack, a window). Returns Bite on the tick the food is
    // eaten (the eat goes on to its end, then stops by itself).
    Event tick(float dt, int handSlot, std::string_view handItem, bool interrupt);

    // 0..1 through the whole eat (the pose's normalized time), blended between ticks.
    float normalized(float alpha) const;
    // How much the eat pose shows: eases in and out at both ends.
    float weight(float alpha) const;
    bool bitten() const { return bitten_; }

private:
    bool active_ = false;
    bool bitten_ = false;
    std::string item_;
    int slot_ = 0;
    float time_ = 0.0f, prevTime_ = 0.0f;
    float duration_ = 1.0f;
    float bite_ = 0.7f;  // seconds in: the end of the active phase
};

}  // namespace rpg
