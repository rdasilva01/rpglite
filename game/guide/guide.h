#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace rpg {

// --- the Guide: a journal that fills in as the player does things --------------------------------
//
// data/guide.txt (format in its header; F5 reloads it) lists chapters of entries. Each
// entry has a title, its text and tips, the hints shown while it's still locked, and what
// unlocks it: a condition on a small vocabulary of game events (an item obtained, a
// resource gathered, a skill level reached, a finisher landed, a species killed, a town
// entered...). The game reports events (RpgApp::noteGuide, game/guide/journal.cpp); Guide
// keeps what's unlocked, read and counted so far. Everything here is pure.

// What happened. Each event has a subject (an id), sometimes other names it also answers to
// (`alt`, `also`: an item's category and weapon class, a resource's skill, a species' kind...),
// a value (a level, a quality, coins) and an amount (how many: items obtained, times crafted).
enum class GuideEventKind : std::uint8_t {
    Start,     // the game runs (entries unlocked from the start)
    Obtain,    // an item came into the inventory: the item, alt its category, also its weapon class; amount how many
    Hold,      // an item taken in hand: the item, alt its category, also its weapon class
    Gather,    // a resource gathered (felled, mined, picked): its id, alt its skill
    Skill,     // a skill reached a level: the skill, value the level
    Craft,     // something crafted: the item, alt the station (hand, workbench...); amount times
    Forge,     // a piece forged: the item, alt its weapon class (armor: its slot), also its category, value its quality
    Learn,     // a forging technique known: its id, alt "trick" (discovered) or "book" (read)
    Place,     // a crafting station set down: the station
    Finisher,  // a combo finisher struck: its name (lowercase_with_underscores), alt the weapon class
    Dodge,     // a dodge roll
    Guard,     // a guard raised
    Kill,      // a creature killed: the species, alt "animal" or "monster"
    Enter,     // a settlement entered: its kind (hut, village, town)
    Talk,      // a villager talked to: their role
    Trade,     // a trade: "buy" or "sell"
    Eat,       // a bite of food: the food
    Open,      // a window opened: inventory, skills, chest, crafting, trade, forge
    Coins,     // the wallet changed: value the coins in it
    Night,     // night came (21:00)
    Dawn,      // the sun came up (6:00)
    Rain,      // rain began
    Defeat,    // the player was knocked out
    Equip,     // something put on (game/equipment): the item, alt its slot, also "armor" or "accessory"; value its quality
    Count
};
std::string_view guideEventName(GuideEventKind kind);
std::optional<GuideEventKind> parseGuideEvent(std::string_view word);

struct GuideEvent {
    GuideEventKind kind = GuideEventKind::Start;
    std::string subject;
    std::string alt;
    int value = 0;
    int amount = 1;
    std::string also;

    GuideEvent() = default;
    GuideEvent(GuideEventKind k, std::string s = {}, std::string a = {}, int v = 0, int n = 1)
        : kind(k), subject(std::move(s)), alt(std::move(a)), value(v), amount(n) {}
};

// "Cyclone Slash" -> "cyclone_slash": how names (finishers) are written as subjects.
std::string guideSubject(std::string_view name);

// One way to unlock an entry: `unlock <event> [<subject>] [<value>] [x<count>]`.
struct GuideCondition {
    GuideEventKind kind = GuideEventKind::Start;
    std::string subject;  // "" (written "any"): any subject
    int value = 0;        // the event's value must reach this (a level, a quality, coins)
    int count = 1;        // this many matching events (their amounts added up)
    // The event answers it: same kind, the subject (or alt, or also) if one is asked for, the value.
    bool matches(const GuideEvent& event) const;
};

struct GuideEntry {
    std::string id;
    std::string title;
    std::string icon;   // an item id (drawn beside the title, and on the unlock toast); may be empty
    int chapter = 0;    // index into GuideDb::chapters()
    bool start = false;  // unlocked from the start
    std::vector<GuideCondition> unlocks;  // any one of them unlocks it
    std::vector<std::string> text;   // paragraphs: how it works
    std::vector<std::string> tips;   // shown after the text, as tips
    std::vector<std::string> hints;  // shown while it's locked
};

struct GuideChapter {
    std::string id;
    std::string name;
    std::vector<int> entries;  // indices into GuideDb::entries(), in file order
};

class GuideDb {
public:
    // Parses the format documented at the top of data/guide.txt. Each bad line adds one
    // message to `errors` ("line 12: ..."); false if there were any (`out` is then
    // incomplete).
    static bool parse(std::string_view text, GuideDb& out, std::vector<std::string>& errors);

    std::span<const GuideChapter> chapters() const { return chapters_; }
    std::span<const GuideEntry> entries() const { return entries_; }
    const GuideEntry* find(std::string_view id) const;
    int indexOf(std::string_view id) const;  // -1: none
    bool empty() const { return entries_.empty(); }

private:
    friend class GuideParser;
    std::vector<GuideChapter> chapters_;
    std::vector<GuideEntry> entries_;
};

// The game's guide data: data/guide.txt. F5 reloads it.
class GuideData {
public:
    // On any error it logs every problem, keeps the previous data and returns false.
    bool load(const std::string& path);
    const GuideDb& db() const { return db_; }

private:
    GuideDb db_;
};

// What a save keeps of the Guide ([guide]): the entries unlocked (and whether they were
// read) and, for entries still locked, how far their counted conditions have come.
// Entries the data no longer has are kept (a later version may have them back).
struct GuideState {
    std::map<std::string, bool> entries;  // unlocked entry id -> read
    std::map<std::string, int> counts;    // "<entry>:<condition index>" -> matching events so far
    bool operator==(const GuideState&) const = default;
};

// The player's Guide: what's unlocked, read, and counted so far. Pure.
class Guide {
public:
    // Hears an event: every locked entry with a condition it answers counts it, and those
    // whose condition is met unlock. Returns the entries unlocked now, in data order (they
    // start unread).
    std::vector<const GuideEntry*> notify(const GuideDb& db, const GuideEvent& event);
    // Unlocks one entry right away (unread). False if it was unlocked already.
    bool unlock(std::string_view id);

    bool unlocked(std::string_view id) const;
    bool unread(std::string_view id) const;
    void markRead(std::string_view id);
    // Matching events counted so far toward an entry's condition (counted conditions only).
    int counted(std::string_view entry, int condition) const;

    struct Progress {
        int unlocked = 0;
        int total = 0;
        int unread = 0;
    };
    Progress progress(const GuideDb& db, int chapter) const;  // one chapter's entries
    Progress progress(const GuideDb& db) const;               // every entry in the data
    bool anyUnread(const GuideDb& db) const { return progress(db).unread > 0; }

    const GuideState& state() const { return state_; }
    void restore(GuideState state) { state_ = std::move(state); }

private:
    GuideState state_;
};

}  // namespace rpg
