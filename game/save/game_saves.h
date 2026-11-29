#pragma once

#include <cstddef>
#include <cstdint>
#include <future>
#include <optional>
#include <string>

#include "game/save/save_game.h"

namespace rpg {

// The save file of one world ("world_<seed>.sav" in a directory, so the seed picks the
// world) and writing it without stalling the game: save() hands a captured SaveGame to a
// worker thread, which formats it and writes it atomically (engine::writeFileAtomic: a
// temporary file replaces the save in one rename, and the previous save stays as
// "<file>.bak"). Loading sets a damaged save aside ("<file>.damaged") instead of deleting
// it, and falls back to the backup. No GL and no game state: RpgApp captures and restores.
class GameSaves {
public:
    GameSaves() = default;
    GameSaves(const GameSaves&) = delete;
    GameSaves& operator=(const GameSaves&) = delete;
    ~GameSaves();  // waits for a write in flight

    static std::string fileName(std::uint32_t seed);  // "world_1337.sav"

    // Saves of world `seed` go to `dir` (created on the first write). Empty: saving is off.
    void configure(const std::string& dir, std::uint32_t seed);
    bool enabled() const { return !path_.empty(); }
    const std::string& path() const { return path_; }

    enum class Status {
        Off,        // saving is off
        None,       // no save yet: a new game
        Loaded,
        Recovered,  // the save was damaged (set aside): its backup loaded instead
        Damaged,    // the save was damaged (set aside) and there's no good backup: a new game
    };
    struct LoadResult {
        Status status = Status::Off;
        std::string file;       // the file loaded: the save, or its backup (Recovered)
        std::string error;      // why the save didn't load (Recovered, Damaged)
        std::string asidePath;  // where the damaged save went
        std::size_t bytes = 0;
        double readMs = 0.0, parseMs = 0.0;
    };
    // Reads this world's save into `out` (waiting for a write in flight first).
    LoadResult load(SaveGame& out);

    struct Written {
        bool ok = false;
        std::string error;
        std::size_t bytes = 0;
        double formatMs = 0.0, writeMs = 0.0;
    };
    // Formats and writes `game` on a worker thread, and returns at once. A write still in
    // flight is waited for first, so writes never overlap.
    void save(SaveGame game);
    // Waits for the write in flight, if any (its result still comes from poll()).
    void flush();
    // The write that finished since the last poll, if any.
    std::optional<Written> poll();

    // Formats `game` and writes it to `path` on this thread, creating the directory.
    static Written write(const std::string& path, const SaveGame& game);

private:
    std::string path_;
    std::uint32_t seed_ = 0;
    std::future<Written> inFlight_;
    std::optional<Written> finished_;
};

}  // namespace rpg
