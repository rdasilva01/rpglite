#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "engine/math/vec.h"
#include "game/character/appearance.h"
#include "game/creatures/creatures.h"
#include "game/equipment/equipment.h"
#include "game/guide/guide.h"
#include "game/items/inventory.h"
#include "game/save/save_format.h"
#include "game/trade/trade.h"
#include "game/world/chests.h"
#include "game/world/ground_items.h"
#include "game/world/world.h"

namespace rpg {

// --- what a save keeps -------------------------------------------------------------------------
//
// SaveGame is plain data: RpgApp::captureGame copies it out of the running game (cheap, on
// the main thread), formatSave turns it into the file's text (on the save thread), and
// parseSave / RpgApp::restoreGame bring it back. Each system has one section, written and
// read by a pair of small functions in save_game.cpp (saveSections() lists them).
//
// Adding a section (shops, a skill tree, pets...):
//   1. a field here for the system's plain state (defaulting to "nothing yet");
//   2. a write and a read function and a row in kSections (save_game.cpp);
//   3. a line each in RpgApp::captureGame and restoreGame (game/save/game_state.cpp).
// Older saves lack the section and load with the default; older games skip it.

// Version 1: the first. Bump only for changes older readers would misread (a field whose
// meaning changes); new sections and new keys don't need it.
inline constexpr int kSaveVersion = 1;

// The player as a save keeps them.
struct SavedPlayer {
    engine::Vec3 position;
    float facing = 0.0f;
    float cameraYaw = 0.0f, cameraPitch = -0.45f, cameraDistance = 4.5f;  // the follow camera
    float health = 100.0f, stamina = 100.0f, mana = 100.0f;
    Appearance look;  // race, class, hair and colors (what's worn is SaveGame::equipment)
    // Where a defeat brings them back when they haven't entered a settlement (where the
    // game started), and the last settlement entered (a point inside it: its center).
    engine::Vec3 respawn;
    float respawnFacing = 0.0f;
    std::optional<engine::Vec2> settlement;
};

// A chest whose contents were rolled (opened) or that nothing would place again.
struct SavedChest {
    ChestPlacement placement;
    Container contents;
    bool filled = false;
};

// About the save itself, for the Save and Load screens ([game] keys name, saved, played).
struct SaveInfo {
    std::string name;          // the player's name for it, or where it was made ("Brindlemoor")
    std::int64_t savedAt = 0;  // when, in seconds since 1970 (0: unknown, an older save)
    double playSeconds = 0.0;  // how long the game had been played
};

struct SaveGame {
    int version = kSaveVersion;  // of the file it was read from (readers may branch on it)
    std::uint32_t seed = 0;
    SaveInfo info;
    std::optional<double> clock;        // TimeOfDay::totalHours (the weather follows from it)
    std::optional<SavedPlayer> player;  // missing: a new game's player
    PlayerInventory inventory;          // all 32 slots and the hand slot
    std::unordered_map<std::string, float> skills;  // XP per skill id (PlayerSkills::all)
    // The world's changes (World): removed for good, harvested (regrowing), placed by the player.
    std::unordered_set<std::uint64_t> removedProps;
    std::unordered_map<std::uint64_t, HarvestedProp> harvestedProps;
    std::unordered_map<std::uint64_t, PropInstance> placedProps;
    std::unordered_map<std::uint64_t, int> gathered;  // times each prop was gathered (loot seeds)
    std::vector<SavedChest> chests;
    std::vector<GroundItem> groundItems;
    std::vector<KillRecord> kills;  // creatures waiting to respawn, and kill counts (loot seeds)
    // Trading: the wallet ([wallet]) and every trader's changes today ([vendors]: what the
    // player bought and sold, and the coins that changed hands).
    TradeState trade;
    // Forging ([forging]): the tricks discovered and techniques read in books.
    std::set<std::string> forgingKnown;
    // The Guide ([guide]): the entries unlocked (read or not), and counted conditions' progress.
    GuideState guide;
    // Equipment ([equipment], game/equipment/equipment_save.cpp): what the player wears.
    PlayerEquipment equipment;
};

// One section of the file: its name, and how to write it and read one of its lines (false:
// a bad line). Readers skip keys they don't know.
struct SaveSectionDef {
    std::string_view name;
    void (*write)(const SaveGame& game, SaveWriter& w);
    bool (*read)(SaveLine& line, SaveGame& game);
};
std::span<const SaveSectionDef> saveSections();

// What a stack is beyond its item and count, last on its line ([inventory] and [equipment]
// slots, chest and ground items): its quality, then a forged piece's shape (encodeShape),
// written only when it isn't plain (the quality then even when Common). Read back: missing
// is Common, a shape this game can't read the designed one.
void writeStackKind(SaveWriter& w, const ItemStack& stack);
void readStackKind(SaveLine& l, ItemStack& stack);

// The file's text. Deterministic: maps are written sorted, so equal games give equal files.
std::string formatSave(const SaveGame& game);
// Reads a save. False, with `error`, if it isn't one, is damaged or cut short, or comes
// from a newer version; `out` is then untouched. Unknown sections and keys are skipped,
// unknown item ids kept.
bool parseSave(std::string_view text, SaveGame& out, std::string& error);
// Only what a list of saves shows ([game] with the info, [clock], [player]): fast even for a
// big save. False as parseSave.
bool parseSaveHeader(std::string_view text, SaveGame& out, std::string& error);

}  // namespace rpg
