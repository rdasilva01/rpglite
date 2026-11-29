#pragma once

namespace rpg {

class SaveWriter;
class SaveLine;
struct SaveGame;

// The [equipment] section of a save (game/save/save_game.cpp lists it): one line per worn
// piece, `slot <slot name> <item> <count> [<quality>]` (the quality only when it isn't
// Common, as in [inventory]). Older saves have no section: nothing worn.
void writeEquipment(const SaveGame& game, SaveWriter& w);
bool readEquipment(SaveLine& line, SaveGame& game);

}  // namespace rpg
