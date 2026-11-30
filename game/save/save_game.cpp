#include "game/save/save_game.h"

#include <algorithm>
#include <array>

#include "game/equipment/equipment_save.h"
#include "game/palette.h"
#include "game/world/props.h"

namespace rpg {
namespace {

// --- helpers ------------------------------------------------------------------------------------

template <typename Map>
std::vector<typename Map::key_type> sortedKeys(const Map& map) {
    std::vector<typename Map::key_type> keys;
    keys.reserve(map.size());
    for (const auto& entry : map) {
        if constexpr (requires { entry.first; }) {
            keys.push_back(entry.first);
        } else {
            keys.push_back(entry);  // a set
        }
    }
    std::sort(keys.begin(), keys.end());
    return keys;
}

std::string_view palName(Pal entry) {
    return kPalette[static_cast<std::size_t>(entry)].name;
}

Pal palNamed(std::string_view name, Pal fallback) {
    for (std::size_t i = 0; i < kPalette.size(); ++i) {
        if (kPalette[i].name == name) return static_cast<Pal>(i);
    }
    return fallback;
}

std::string_view kindName(PropKind kind) {
    return kind == PropKind::Count ? std::string_view() : propInfo(kind).name;
}

// Count for a name this game doesn't know (a newer game's prop) or "-".
PropKind kindNamed(std::string_view name) {
    for (std::size_t k = 0; k < kPropKindCount; ++k) {
        if (propInfo(static_cast<PropKind>(k)).name == name) return static_cast<PropKind>(k);
    }
    return PropKind::Count;
}

void writeVec3(SaveWriter& w, engine::Vec3 v) {
    w.f(v.x).f(v.y).f(v.z);
}

engine::Vec3 readVec3(SaveLine& l) {
    const float x = l.f(), y = l.f(), z = l.f();
    return {x, y, z};
}

// --- [game] -------------------------------------------------------------------------------------

void writeGame(const SaveGame& g, SaveWriter& w) {
    w.line("seed").u(g.seed);
    if (g.info.savedAt != 0) w.line("saved").i(g.info.savedAt);
    if (g.info.playSeconds > 0.0) w.line("played").d(g.info.playSeconds);
    if (!g.info.name.empty()) w.line("name").rest(g.info.name);
}

bool readGame(SaveLine& l, SaveGame& g) {
    if (l.key() == "seed") g.seed = l.u32();
    if (l.key() == "saved") g.info.savedAt = l.i();
    if (l.key() == "played") g.info.playSeconds = l.d();
    if (l.key() == "name") g.info.name = std::string(l.rest());
    return true;
}

// --- [clock] ------------------------------------------------------------------------------------

void writeClock(const SaveGame& g, SaveWriter& w) {
    if (g.clock) w.line("hours").d(*g.clock);
}

bool readClock(SaveLine& l, SaveGame& g) {
    if (l.key() == "hours") g.clock = l.d();
    return true;
}

// --- [player] -----------------------------------------------------------------------------------

void writePlayer(const SaveGame& g, SaveWriter& w) {
    if (!g.player) return;
    const SavedPlayer& p = *g.player;
    writeVec3(w.line("position"), p.position);
    w.line("facing").f(p.facing);
    w.line("camera").f(p.cameraYaw).f(p.cameraPitch).f(p.cameraDistance);
    w.line("vitals").f(p.health).f(p.stamina).f(p.mana);
    const Appearance& a = p.look;
    w.line("look").word(a.race).word(a.outfit).word(a.hairStyle).word(a.hairColor).word(palName(a.skin));
    w.word(palName(a.eyes)).u(a.variation).id(a.features);
    writeVec3(w.line("respawn"), p.respawn);
    w.f(p.respawnFacing);
    if (p.settlement) w.line("settlement").f(p.settlement->x).f(p.settlement->y);
}

bool readPlayer(SaveLine& l, SaveGame& g) {
    SavedPlayer& p = g.player ? *g.player : g.player.emplace();
    const std::string_view key = l.key();
    if (key == "position") {
        p.position = readVec3(l);
    } else if (key == "facing") {
        p.facing = l.f();
    } else if (key == "camera") {
        p.cameraYaw = l.f();
        p.cameraPitch = l.f();
        p.cameraDistance = l.f();
    } else if (key == "vitals") {
        p.health = l.f();
        p.stamina = l.f();
        p.mana = l.f();
    } else if (key == "look") {
        Appearance& a = p.look;
        a.race = l.text();
        a.outfit = l.text();
        a.hairStyle = l.text();
        a.hairColor = l.text();
        a.skin = palNamed(l.word(), a.skin);
        a.eyes = palNamed(l.word(), a.eyes);
        a.variation = l.u32();
        a.features = static_cast<std::uint32_t>(l.id());
    } else if (key == "respawn") {
        p.respawn = readVec3(l);
        p.respawnFacing = l.f();
    } else if (key == "settlement") {
        const float x = l.f(), z = l.f();
        p.settlement = engine::Vec2{x, z};
    }
    return true;
}

// --- [inventory] --------------------------------------------------------------------------------

// What a stack is beyond its item and count, last on its line, only when it isn't plain: its
// quality, then a forged piece's shape (encodeShape). Older games read the quality and skip
// the shape; older saves have neither.
void writeKind(SaveWriter& w, const ItemStack& s) {
    if (s.quality == 0 && s.shape.empty()) return;
    w.i(s.quality);
    if (!s.shape.empty()) w.word(encodeShape(s.shape));
}

void writeInventory(const SaveGame& g, SaveWriter& w) {
    w.line("hand").i(g.inventory.selected);
    const Container& slots = g.inventory.slots;
    for (int i = 0; i < slots.size(); ++i) {
        if (slots[i].empty()) continue;
        w.line("slot").i(i).word(slots[i].item).i(slots[i].count);
        writeKind(w, slots[i]);  // optional: older saves are all Common
    }
}

// An optional quality at the end of an item's line (missing: Common).
int readQuality(SaveLine& l) {
    return l.done() ? 0 : clampQuality(l.i32());
}

// An optional forged shape after it (missing, or one this game can't read: the designed shape).
ForgedShape readShape(SaveLine& l) {
    return l.done() ? ForgedShape{} : decodeShape(l.word()).value_or(ForgedShape{});
}

bool readInventory(SaveLine& l, SaveGame& g) {
    if (l.key() == "hand") {
        g.inventory.selected = std::clamp(l.i32(), 0, PlayerInventory::kHotbarSlots - 1);
    } else if (l.key() == "slot") {
        const int slot = l.i32();
        std::string item = l.text();
        const int count = l.i32();
        const int quality = readQuality(l);
        const ForgedShape shape = readShape(l);
        // A slot this game doesn't have (a bigger backpack, later) is left out.
        if (slot >= 0 && slot < g.inventory.slots.size() && count > 0 && !item.empty()) {
            g.inventory.slots[slot] = {std::move(item), count, quality, shape};
        }
    }
    return true;
}

// --- [skills] -----------------------------------------------------------------------------------

void writeSkills(const SaveGame& g, SaveWriter& w) {
    for (const std::string& skill : sortedKeys(g.skills)) w.line("xp").word(skill).f(g.skills.at(skill));
}

bool readSkills(SaveLine& l, SaveGame& g) {
    if (l.key() == "xp") {
        std::string skill = l.text();
        const float xp = l.f();
        if (!skill.empty()) g.skills[std::move(skill)] = xp;
    }
    return true;
}

// --- [world]: removed, harvested and placed props -----------------------------------------------

void writeWorld(const SaveGame& g, SaveWriter& w) {
    constexpr std::size_t kIdsPerLine = 8;
    const std::vector<std::uint64_t> removed = sortedKeys(g.removedProps);
    for (std::size_t i = 0; i < removed.size(); ++i) {
        if (i % kIdsPerLine == 0) w.line("removed");
        w.id(removed[i]);
    }
    for (const std::uint64_t id : sortedKeys(g.harvestedProps)) {
        const HarvestedProp& h = g.harvestedProps.at(id);
        w.line("harvested").id(id).d(h.regrowAt).word(kindName(h.standIn)).u(h.standInVariant).f(h.standInScale);
    }
    for (const std::uint64_t id : sortedKeys(g.placedProps)) {
        const PropInstance& p = g.placedProps.at(id);
        w.line("placed").id(id).word(kindName(p.kind)).u(p.variant);
        writeVec3(w, p.position);
        w.f(p.yaw).f(p.scale);
        writeVec3(w, p.up);
    }
}

bool readWorld(SaveLine& l, SaveGame& g) {
    const std::string_view key = l.key();
    if (key == "removed") {
        while (!l.done()) {
            const std::uint64_t id = l.id();
            if (!l.ok()) break;
            g.removedProps.insert(id);
        }
    } else if (key == "harvested") {
        const std::uint64_t id = l.id();
        HarvestedProp h;
        h.regrowAt = l.d();
        h.standIn = kindNamed(l.word());  // unknown or "-": nothing stands in
        h.standInVariant = static_cast<std::uint8_t>(std::min<std::uint32_t>(l.u32(), 255));
        h.standInScale = l.f();
        g.harvestedProps[id] = h;
    } else if (key == "placed") {
        PropInstance p;
        p.id = l.id();
        p.kind = kindNamed(l.word());
        p.variant = static_cast<std::uint8_t>(std::min<std::uint32_t>(l.u32(), 255));
        p.position = readVec3(l);
        p.yaw = l.f();
        p.scale = l.f();
        p.up = readVec3(l);
        if (p.kind != PropKind::Count) g.placedProps[p.id] = p;  // a kind this game doesn't know: left out
    }
    return true;
}

// --- [gathering] --------------------------------------------------------------------------------

void writeGathering(const SaveGame& g, SaveWriter& w) {
    for (const std::uint64_t id : sortedKeys(g.gathered)) w.line("gathered").id(id).i(g.gathered.at(id));
}

bool readGathering(SaveLine& l, SaveGame& g) {
    if (l.key() == "gathered") {
        const std::uint64_t id = l.id();
        g.gathered[id] = l.i32();
    }
    return true;
}

// --- [chests] -----------------------------------------------------------------------------------
// A "chest" line, then an "item" line per stack in it. The name goes last: it may hold spaces.

void writeChests(const SaveGame& g, SaveWriter& w) {
    std::vector<const SavedChest*> chests;
    for (const SavedChest& c : g.chests) chests.push_back(&c);
    std::sort(chests.begin(), chests.end(),
              [](const SavedChest* a, const SavedChest* b) { return a->placement.id < b->placement.id; });
    for (const SavedChest* c : chests) {
        const ChestPlacement& p = c->placement;
        w.line("chest").id(p.id);
        writeVec3(w, p.position);
        w.f(p.yaw).i(p.slots).flag(c->filled).flag(p.once).word(p.lootTable).rest(p.name);
        for (int i = 0; i < c->contents.size(); ++i) {
            const ItemStack& s = c->contents[i];
            if (s.empty()) continue;
            w.line("item").i(i).word(s.item).i(s.count);
            writeKind(w, s);
        }
    }
}

bool readChests(SaveLine& l, SaveGame& g) {
    if (l.key() == "chest") {
        SavedChest c;
        ChestPlacement& p = c.placement;
        p.id = l.id();
        p.position = readVec3(l);
        p.yaw = l.f();
        p.slots = std::clamp(l.i32(), 1, 256);
        c.filled = l.flag();
        p.once = l.flag();
        p.lootTable = l.text();
        p.name = std::string(l.rest());
        if (p.name.empty()) p.name = "Chest";
        c.contents = Container(p.slots);
        g.chests.push_back(std::move(c));
    } else if (l.key() == "item") {
        if (g.chests.empty()) return false;  // an item outside any chest
        Container& contents = g.chests.back().contents;
        const int slot = l.i32();
        std::string item = l.text();
        const int count = l.i32();
        const int quality = readQuality(l);
        const ForgedShape shape = readShape(l);
        if (slot >= 0 && slot < contents.size() && count > 0 && !item.empty()) {
            contents[slot] = {std::move(item), count, quality, shape};
        }
    }
    return true;
}

// --- [ground_items] -----------------------------------------------------------------------------
// "item" for a settled stack, "flying" for one still in the air (with its motion).

void writeGroundItems(const SaveGame& g, SaveWriter& w) {
    for (const GroundItem& item : g.groundItems) {
        if (item.stack.empty()) continue;
        w.line(item.settled ? "item" : "flying").word(item.stack.item).i(item.stack.count);
        writeVec3(w, item.position);
        w.f(item.yaw);
        writeVec3(w, item.up);
        if (!item.settled) {
            writeVec3(w, item.velocity);
            w.f(item.spin).i(item.bounces);
        }
        writeKind(w, item.stack);  // last, optional
    }
}

bool readGroundItems(SaveLine& l, SaveGame& g) {
    const bool settled = l.key() == "item";
    if (!settled && l.key() != "flying") return true;
    GroundItem item;
    item.stack.item = l.text();
    item.stack.count = l.i32();
    item.position = readVec3(l);
    item.yaw = l.f();
    item.up = readVec3(l);
    item.settled = settled;
    if (!settled) {
        item.velocity = readVec3(l);
        item.spin = l.f();
        item.bounces = l.i32();
    }
    item.stack.quality = readQuality(l);
    item.stack.shape = readShape(l);
    if (!item.stack.empty() && !item.stack.item.empty()) g.groundItems.push_back(std::move(item));
    return true;
}

// --- [creatures] --------------------------------------------------------------------------------

void writeCreatures(const SaveGame& g, SaveWriter& w) {
    std::vector<KillRecord> kills = g.kills;
    std::sort(kills.begin(), kills.end(), [](const KillRecord& a, const KillRecord& b) { return a.id < b.id; });
    for (const KillRecord& k : kills) w.line("kill").id(k.id).d(k.respawnSeconds).u(k.kills);
}

bool readCreatures(SaveLine& l, SaveGame& g) {
    if (l.key() == "kill") {
        KillRecord k;
        k.id = l.id();
        k.respawnSeconds = std::max(0.0, l.d());
        k.kills = l.u32();
        g.kills.push_back(k);
    }
    return true;
}

// --- [wallet] -----------------------------------------------------------------------------------

void writeWallet(const SaveGame& g, SaveWriter& w) {
    w.line("coins").i(g.trade.coins);
}

bool readWallet(SaveLine& l, SaveGame& g) {
    if (l.key() == "coins") g.trade.coins = std::clamp(l.i32(), 0, kMaxCoins);
    return true;
}

// --- [vendors] ----------------------------------------------------------------------------------
// One line per trader: its id, the trade day, the coins that changed hands, then how many
// items the player bought (and each item and count), then how many sold (the same).

// What the player bought or sold of items that aren't Common goes on a second line,
// "vendor_quality", right after: its id, then the same two lists of item, quality and count
// (older games skip it; their stock keys hold "@"). Forged pieces (with a shape) go on a
// third, "vendor_forged": item, quality, count and shape (encodeShape).
void writeVendors(const SaveGame& g, SaveWriter& w) {
    enum Kind { Common, Quality, Forged, Kinds };
    const auto kindOf = [](const ItemStack& s) { return !s.shape.empty() ? Forged : (s.quality != 0 ? Quality : Common); };
    for (const auto& [id, v] : g.trade.vendors) {  // a std::map: in id order
        std::vector<ItemStack> lists[2];
        std::size_t counts[2][Kinds] = {};
        const std::map<std::string, int>* maps[2] = {&v.bought, &v.sold};
        for (int m = 0; m < 2; ++m) {
            for (const auto& [key, count] : *maps[m]) {
                const ItemStack s = stockEntry(key, count);
                ++counts[m][kindOf(s)];
                lists[m].push_back(s);
            }
        }
        w.line("vendor").id(id).i(v.day).i(v.coins);
        for (int m = 0; m < 2; ++m) {
            w.u(counts[m][Common]);
            for (const ItemStack& s : lists[m]) {
                if (kindOf(s) == Common) w.word(s.item).i(s.count);
            }
        }
        for (const Kind kind : {Quality, Forged}) {
            if (counts[0][kind] == 0 && counts[1][kind] == 0) continue;
            w.line(kind == Quality ? "vendor_quality" : "vendor_forged").id(id);
            for (int m = 0; m < 2; ++m) {
                w.u(counts[m][kind]);
                for (const ItemStack& s : lists[m]) {
                    if (kindOf(s) != kind) continue;
                    w.word(s.item).i(s.quality).i(s.count);
                    if (kind == Forged) w.word(encodeShape(s.shape));
                }
            }
        }
    }
}

bool readVendors(SaveLine& l, SaveGame& g) {
    if (l.key() == "vendor_quality" || l.key() == "vendor_forged") {
        const bool forged = l.key() == "vendor_forged";
        VendorState& v = g.trade.vendors[l.id()];
        for (std::map<std::string, int>* items : {&v.bought, &v.sold}) {
            const std::uint32_t count = l.u32();
            if (count > 100000) return false;
            for (std::uint32_t i = 0; i < count && l.ok(); ++i) {
                std::string item = l.text();
                const int quality = clampQuality(l.i32());
                const int n = l.i32();
                const ForgedShape shape = forged ? decodeShape(l.word()).value_or(ForgedShape{}) : ForgedShape{};
                if (!item.empty() && n > 0) (*items)[stockKey(item, quality, shape)] += n;
            }
        }
        return true;
    }
    if (l.key() != "vendor") return true;
    const std::uint64_t id = l.id();
    VendorState v;
    v.day = l.i();
    v.coins = l.i32();
    for (std::map<std::string, int>* items : {&v.bought, &v.sold}) {
        const std::uint32_t count = l.u32();
        if (count > 100000) return false;
        for (std::uint32_t i = 0; i < count && l.ok(); ++i) {
            std::string item = l.text();
            const int n = l.i32();
            if (!item.empty() && n > 0) (*items)[std::move(item)] += n;
        }
    }
    VendorState& slot = g.trade.vendors[id];  // a vendor_quality line may have come first
    for (const auto& [key, n] : slot.bought) v.bought[key] += n;
    for (const auto& [key, n] : slot.sold) v.sold[key] += n;
    slot = std::move(v);
    return true;
}

// --- [forging] ----------------------------------------------------------------------------------

void writeForging(const SaveGame& g, SaveWriter& w) {
    for (const std::string& id : g.forgingKnown) w.line("known").word(id);  // a std::set: sorted
}

bool readForging(SaveLine& l, SaveGame& g) {
    if (l.key() == "known") {
        std::string id = l.text();
        if (!id.empty()) g.forgingKnown.insert(std::move(id));  // unknown ids are kept
    }
    return true;
}

// --- [guide] ------------------------------------------------------------------------------------

void writeGuide(const SaveGame& g, SaveWriter& w) {
    for (const auto& [id, read] : g.guide.entries) w.line("entry").word(id).flag(read);  // std::map: sorted
    for (const auto& [key, n] : g.guide.counts) w.line("count").word(key).i(n);
}

bool readGuide(SaveLine& l, SaveGame& g) {
    if (l.key() == "entry") {
        std::string id = l.text();
        const bool read = l.flag();
        if (!id.empty()) g.guide.entries[std::move(id)] = read;  // unknown ids are kept
    } else if (l.key() == "count") {
        std::string key = l.text();
        const int n = l.i32();
        if (!key.empty() && n > 0) g.guide.counts[std::move(key)] = n;
    }
    return true;
}

// The sections in file order. New ones go anywhere (readers don't care about the order).
constexpr std::array<SaveSectionDef, 15> kSections = {{
    {"game", writeGame, readGame},
    {"clock", writeClock, readClock},
    {"player", writePlayer, readPlayer},
    {"inventory", writeInventory, readInventory},
    {"skills", writeSkills, readSkills},
    {"world", writeWorld, readWorld},
    {"gathering", writeGathering, readGathering},
    {"chests", writeChests, readChests},
    {"ground_items", writeGroundItems, readGroundItems},
    {"creatures", writeCreatures, readCreatures},
    {"wallet", writeWallet, readWallet},
    {"vendors", writeVendors, readVendors},
    {"forging", writeForging, readForging},
    {"guide", writeGuide, readGuide},
    {"equipment", writeEquipment, readEquipment},  // game/equipment/equipment_save.cpp
}};

}  // namespace

void writeStackKind(SaveWriter& w, const ItemStack& stack) {
    writeKind(w, stack);
}

void readStackKind(SaveLine& l, ItemStack& stack) {
    stack.quality = readQuality(l);
    stack.shape = readShape(l);
}

std::span<const SaveSectionDef> saveSections() {
    return kSections;
}

std::string formatSave(const SaveGame& game) {
    SaveWriter w(kSaveVersion);
    w.comment("rpglite save of world seed " + std::to_string(game.seed) +
              ". One [section] per system; unknown sections and keys are skipped.");
    for (const SaveSectionDef& section : kSections) {
        w.section(section.name);
        section.write(game, w);
    }
    return w.finish();
}

bool parseSave(std::string_view text, SaveGame& out, std::string& error) {
    SaveText file;
    if (!splitSave(text, kSaveVersion, file, error)) return false;
    SaveGame game;
    game.version = file.version;
    for (const SaveSection& section : file.sections) {
        const auto def = std::find_if(kSections.begin(), kSections.end(),
                                      [&](const SaveSectionDef& d) { return d.name == section.name; });
        if (def == kSections.end()) continue;  // a newer game's section
        for (const auto& [number, content] : section.lines) {
            SaveLine line(number, content);
            if (!def->read(line, game) || !line.ok()) {
                error = "line " + std::to_string(number) + ": bad '" + std::string(line.key()) + "' in [" +
                        std::string(section.name) + "]";
                return false;
            }
        }
    }
    out = std::move(game);
    return true;
}

bool parseSaveHeader(std::string_view text, SaveGame& out, std::string& error) {
    SaveText file;
    if (!splitSave(text, kSaveVersion, file, error)) return false;
    SaveGame game;
    game.version = file.version;
    for (const std::string_view name : {"game", "clock", "player"}) {
        const SaveSection* section = file.find(name);
        const auto def = std::find_if(kSections.begin(), kSections.end(), [&](const SaveSectionDef& d) { return d.name == name; });
        if (!section || def == kSections.end()) continue;
        for (const auto& [number, content] : section->lines) {
            SaveLine line(number, content);
            if (!def->read(line, game) || !line.ok()) {
                error = "line " + std::to_string(number) + ": bad '" + std::string(line.key()) + "' in [" +
                        std::string(name) + "]";
                return false;
            }
        }
    }
    out = std::move(game);
    return true;
}

}  // namespace rpg
