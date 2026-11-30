#pragma once

#include <cstddef>
#include <cstdint>
#include <future>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "engine/gfx/image.h"
#include "game/save/save_game.h"

namespace rpg {

// --- save slots: the files in the saves directory ------------------------------------------------
//
//   slot_1.sav .. slot_6.sav   the manual slots (Save in the pause menu)
//   autosave.sav               every few minutes of play, and on quitting
//   quicksave.sav              the quick save key (F6); quick load (F9) loads it
//   world_<seed>.sav           saves of older versions (one per world): listed and loaded, never written
//
// Each slot's thumbnail is a PNG beside it (slot_1.png: 64x36, taken when it was saved), and
// its header ([game]'s name, saved and played keys, [clock], [player]) is what the Save and
// Load screens show: parseSaveHeader reads only that. Writes go through a worker thread like
// GameSaves (atomic, the old file kept as .bak); a slot that doesn't load is set aside
// (.damaged) and its backup tried.

enum class SlotKind : std::uint8_t { Manual, Auto, Quick, Legacy };
inline constexpr int kManualSlots = 6;
inline constexpr int kThumbWidth = 64, kThumbHeight = 36;

struct SlotRef {
    SlotKind kind = SlotKind::Manual;
    int index = 1;           // a manual slot's number, 1..kManualSlots
    std::uint32_t seed = 0;  // a legacy save's world
    bool operator==(const SlotRef&) const = default;

    static SlotRef manual(int n) { return {SlotKind::Manual, n, 0}; }
    static SlotRef autosave() { return {SlotKind::Auto, 0, 0}; }
    static SlotRef quicksave() { return {SlotKind::Quick, 0, 0}; }
    static SlotRef legacy(std::uint32_t seed) { return {SlotKind::Legacy, 0, seed}; }
};

// "slot_3", "autosave", "quicksave", "world_1337" (the file name without .sav / .png).
std::string slotStem(SlotRef ref);
// The slot a file name is ("world_42.sav": a legacy save of world 42), if any.
std::optional<SlotRef> slotOfFile(std::string_view fileName);
// "Slot 3", "Autosave", "Quicksave", "Old save".
std::string slotTag(SlotRef ref);

// What the Save and Load screens show about one slot.
struct SlotSummary {
    SlotRef ref;
    bool exists = false;
    bool damaged = false;  // it's there but doesn't read
    std::string name;      // the save's name (a legacy save: "World 1337")
    std::uint32_t seed = 0;
    double hours = 0.0;    // the clock's total hours (day and time)
    double playSeconds = 0.0;
    std::int64_t savedAt = 0;
    std::string race, outfit;  // ids
    std::string who;           // "Elf Mage" (filled in by the game, which knows the names)
    int thumbLayer = -1;       // its thumbnail's layer in the screen's texture array (-1: none)
};
SlotSummary summarize(SlotRef ref, const SaveGame& header);

// A slot's thumbnail from a frame: its middle at 16:9, shrunk to kThumbWidth x kThumbHeight.
engine::Image thumbnailOf(const engine::Image& frame);

// "Day 3, 14:20" for the clock's total hours.
std::string dayTimeText(double hours);
// "1h 23m", "12m", "<1m".
std::string playTimeText(double seconds);
// When it was saved, by the local clock: "Today 14:05", "Yesterday 09:10", "Nov 28 14:05",
// "Nov 28 2025" (another year); "" if unknown.
std::string savedAtText(std::int64_t savedAt, std::int64_t now);
// The save that a start without --seed continues: the newest slot (by savedAt); among
// those with `seed` only, if given. Legacy saves only when there's no slot save at all (the
// one of `fallbackSeed`). Null: none.
const SlotSummary* newestSave(const std::vector<SlotSummary>& slots, std::optional<std::uint32_t> seed,
                              std::uint32_t fallbackSeed);

class SlotStore {
public:
    SlotStore() = default;
    SlotStore(const SlotStore&) = delete;
    SlotStore& operator=(const SlotStore&) = delete;
    ~SlotStore();  // waits for a write in flight

    // Saves go to `dir` (created on the first write). Empty: saving is off.
    void configure(const std::string& dir);
    bool enabled() const { return !dir_.empty(); }
    const std::string& dir() const { return dir_; }
    std::string path(SlotRef ref) const;           // the .sav
    std::string thumbnailPath(SlotRef ref) const;  // the .png

    // Every slot: the manual ones, the autosave and the quicksave (empty ones too), then the
    // legacy saves found in the directory. Reads only headers (waits for a write first).
    std::vector<SlotSummary> list();
    bool exists(SlotRef ref) const;

    enum class Status { Off, None, Loaded, Recovered, Damaged };
    struct LoadResult {
        Status status = Status::Off;
        std::string file;
        std::string error;
        std::string asidePath;
        std::size_t bytes = 0;
        double readMs = 0.0, parseMs = 0.0;
    };
    // Reads a slot's save (whatever its world). A damaged one is set aside, then its backup tried.
    LoadResult load(SlotRef ref, SaveGame& out);

    struct Written {
        SlotRef ref;
        bool ok = false;
        std::string error;
        std::size_t bytes = 0;
        double formatMs = 0.0, writeMs = 0.0;
    };
    // Formats and writes `game` (and its thumbnail, if any) on a worker thread; a write in
    // flight is waited for first.
    void save(SlotRef ref, SaveGame game, engine::Image thumbnail);
    void flush();
    std::optional<Written> poll();
    bool busy() const { return inFlight_.valid(); }

private:
    std::string dir_;
    std::future<Written> inFlight_;
    std::optional<Written> finished_;
};

}  // namespace rpg
