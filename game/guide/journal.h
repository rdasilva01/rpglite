#pragma once

#include <cstdint>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "game/guide/character_editor.h"
#include "game/guide/guide.h"
#include "game/guide/guide_screen.h"

namespace rpg {

// The game as of the last tick, as far as the Guide cares: comparing it with the game now
// tells what happened (an item obtained, a creature killed, a town entered, night...).
// Systems that can't be watched this way report to RpgApp::noteGuide themselves (gathering,
// crafting).
struct GuideWatch {
    bool synced = false;  // false: the next look takes a snapshot, unlocking quietly what it shows
    std::unordered_map<std::string, int> items;  // inventory counts per item
    std::string hand;
    std::vector<std::string> worn;  // what's in each equipment slot (game/equipment)
    std::unordered_map<std::string, int> skills;  // levels
    std::set<std::string> known;                  // forging techniques
    std::unordered_map<std::uint64_t, int> alive;  // living creatures: id -> species
    std::unordered_set<std::uint64_t> talking;     // villagers talking
    std::unordered_set<std::uint64_t> placed;      // stations the player placed
    std::uint64_t settlement = 0;
    float finisherAge = 1e9f;
    std::uint32_t meals = 0;
    int coins = 0;
    int windows = 0;  // bits: which windows were open
    bool forged = false;
    bool dodging = false, guarding = false, alive_ = true, raining = false;
    double hours = 0.0;
    std::uint32_t ticks = 0;
    // Scratch for the next look (kept to reuse their memory).
    std::unordered_map<std::string, int> nextItems;
    std::unordered_map<std::uint64_t, int> nextAlive;
    std::unordered_set<std::uint64_t> nextTalking;
};

// Everything the Guide and the character editor keep in RpgApp. The RpgApp members that run
// them (openGuide, openCharacterEditor, the watch, the pause) are in game/guide/journal.cpp.
struct Journal {
    GuideData data;
    Guide guide;
    GuideScreen screen;
    CharacterEditor editor;
    GuideWatch watch;
    float alpha = 1.0f;       // render's blend while the world is paused (the preview turns smoothly)
    float cycleTimer = 0.0f;  // --ui character:cycle: seconds to the next race
    bool started = false;     // the start options (--guide-unlock, --ui character:<race>) applied
    double watchNs = 0.0;     // the watch's cost, for the exit log
    int watchTicks = 0;
    bool open() const { return screen.isOpen() || editor.isOpen(); }
};

}  // namespace rpg
