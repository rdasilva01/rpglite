#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "engine/math/vec.h"
#include "game/character/appearance.h"
#include "game/character/character_db.h"
#include "game/world/settlements.h"

namespace rpg {

// The people who live in a settlement, a pure function of (world seed, settlement):
//   huts     1: a woodcutter or a hermit (the hut's owner when it's "Mara's Hut")
//   villages 1-2 per house, villagers and farmers
//   towns    about one per building, a vendor per market stall and per shop, an
//            innkeeper at the tavern, and 2-4 guards
struct Resident {
    std::uint64_t id = 0;    // stable and unique in the world
    std::string name;        // "Tilda", "Odo"...
    std::string role;        // a role in data/characters.txt: villager, farmer, vendor, guard...
    Appearance appearance;   // randomAppearance from the id
    int building = -1;       // home building (index into Settlement::buildings), -1 for none
    int home = -1;           // its Door spot (index into Settlement::spots), -1 for none
    int stall = -1;          // vendors: their market stall (index into Settlement::stalls)
    float leash = 0.0f;      // how far from home they wander (0: anywhere in the settlement)
};

std::vector<Resident> residentsOf(std::uint32_t seed, const Settlement& settlement, const CharacterDb& db);

// A pleasant syllable-built first name: "Bellamy", "Odette", "Fenwick". Pure.
std::string villagerName(std::uint32_t hash);

// What a market stall's variant sells ("apples and pears"...), for vendors' lines.
std::string_view stallGoods(int variant);

}  // namespace rpg
