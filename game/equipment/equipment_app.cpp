// RpgApp's side of equipment (members declared in game/rpg_app.h, like start_options.cpp):
// the worn look, defense and bonuses each tick, and the --equip start options.

#include <algorithm>
#include <cstdlib>

#include "engine/core/log.h"
#include "game/equipment/equipment.h"
#include "game/rpg_app.h"

namespace rpg {

EquipStats RpgApp::equipmentStats() const {
    return totalStats(items_.db(), equipment_);
}

// The player's look with what they wear (buildPlayerModel builds this).
Appearance RpgApp::wornAppearance() {
    Appearance a = playerAppearance_;
    dress(a, items_.db(), equipment_);
    dressedAs_ = lookKey(items_.db(), equipment_);
    return a;
}

void RpgApp::tickEquipment(float dt) {
    tickEquipOptions(dt);
    if (lookKey(items_.db(), equipment_) != dressedAs_) buildPlayerModel();  // worn means shown
    // Max health with the gear's bonus (taking it off can't leave more than the max).
    PlayerVitals& vitals = player_.vitals();
    const float maxHealth = PlayerVitals{}.maxHealth + equipmentStats().health;
    if (vitals.maxHealth != maxHealth) {
        vitals.maxHealth = maxHealth;
        vitals.health = std::min(vitals.health, maxHealth);
        hud_.setHealth(vitals.health, vitals.maxHealth);
    }
}

// --equip <item>[@<quality>],...|-<slot>: worn from the start, or one every --equip-every
// seconds (a slot with '-' is taken off).
bool RpgApp::equipOne(const std::string& spec) {
    if (spec.size() > 1 && spec[0] == '-') {
        const std::optional<EquipSlot> slot = parseEquipSlot(spec.substr(1));
        if (!slot) {
            engine::logError("--equip: no slot '%s'", spec.c_str() + 1);
            return false;
        }
        equipment_.at(*slot).clear();
        return true;
    }
    const std::size_t at = spec.find('@');
    const std::string item = spec.substr(0, at);
    const int quality = at == std::string::npos ? 0 : clampQuality(std::atoi(spec.c_str() + at + 1));
    const EquipDef* def = equipOf(items_.db(), item);
    if (!def) {
        engine::logError("--equip: '%s' isn't something to wear (data/items.txt: equip <slot>)", item.c_str());
        return false;
    }
    equipment_.at(*def->slot) = {item, 1, quality};
    return true;
}

void RpgApp::applyEquipOptions() {
    equipQueue_.clear();
    std::string_view rest = options_.equip;
    while (!rest.empty()) {
        const std::size_t comma = rest.find(',');
        const std::string spec(rest.substr(0, comma));
        rest = comma == std::string_view::npos ? std::string_view{} : rest.substr(comma + 1);
        if (spec.empty()) continue;
        if (options_.equipEvery > 0.0f) {
            equipQueue_.push_back(spec);
        } else {
            equipOne(spec);
        }
    }
    equipWait_ = options_.equipEvery;
}

void RpgApp::tickEquipOptions(float dt) {
    if (equipQueue_.empty()) return;
    equipWait_ -= dt;
    if (equipWait_ > 0.0f) return;
    equipOne(equipQueue_.front());
    equipQueue_.erase(equipQueue_.begin());
    equipWait_ = options_.equipEvery;
}

}  // namespace rpg
