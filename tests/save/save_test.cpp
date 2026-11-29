#include <doctest/doctest.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "engine/app/app.h"
#include "engine/core/file.h"
#include "engine/math/hash.h"
#include "game/creatures/creatures.h"
#include "game/gathering/gathering.h"
#include "game/save/game_saves.h"
#include "game/save/save_format.h"
#include "game/save/save_game.h"
#include "game/start_options.h"
#include "game/world/chests.h"
#include "game/world/ground_items.h"
#include "game/world/props.h"
#include "game/world/world.h"

using namespace rpg;
using engine::Vec2;
using engine::Vec3;
namespace fs = std::filesystem;

namespace {

constexpr std::uint32_t kSeed = 4242;

// A forged piece's shape: a bar with a lump, bent a little at the end, beveled along.
ForgedShape sampleShape(int lump) {
    ForgedShape s;
    s.length = 37;
    for (int k = 0; k < kShapeColumns; ++k) {
        const auto i = static_cast<std::size_t>(k);
        s.thick[i] = static_cast<std::uint8_t>(k == lump ? 100 : 60 + k);
        s.center[i] = static_cast<std::uint8_t>(112 + (k > 18 ? k - 18 : 0));
        s.edge[i] = static_cast<std::uint8_t>(k * 10);
    }
    return s;
}

std::string utf8(const fs::path& p) {
    const std::u8string s = p.u8string();
    return {s.begin(), s.end()};
}

// A scratch directory for file tests, removed afterwards.
struct TempDir {
    fs::path path;
    explicit TempDir(const char* name) {
        const auto stamp = static_cast<std::uint32_t>(std::chrono::steady_clock::now().time_since_epoch().count());
        path = fs::temp_directory_path() / ("rpglite_" + std::string(name) + "_" + std::to_string(stamp));
        fs::remove_all(path);
        fs::create_directories(path);
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
    std::string dir() const { return utf8(path); }
    std::string file(const std::string& name) const { return utf8(path / name); }
};

std::string readAll(const std::string& path) {
    return engine::readTextFile(path).value_or("");
}

void writeRaw(const std::string& path, const std::string& text) {
    std::ofstream out(fs::path(std::u8string(path.begin(), path.end())), std::ios::binary | std::ios::trunc);
    out << text;
}

void checkVec(Vec3 a, Vec3 b) {
    CHECK(a.x == b.x);
    CHECK(a.y == b.y);
    CHECK(a.z == b.z);
}

// Every field of every section filled, with awkward values: negative coordinates, the
// biggest id, names with spaces, an empty loot table, unknown item and skill ids.
SaveGame sampleGame() {
    SaveGame g;
    g.seed = kSeed;
    g.clock = 58.712345678901234;
    SavedPlayer p;
    p.position = {154.25f, 12.8125f, -305.7f};
    p.facing = 2.1f;
    p.cameraYaw = -1.6f;
    p.cameraPitch = -0.2f;
    p.cameraDistance = 7.0f;
    p.health = 87.5f;
    p.stamina = 12.000001f;
    p.mana = 64.0f;
    p.look.race = "elf";
    p.look.outfit = "mage";
    p.look.hairStyle = "bun";
    p.look.hairColor = "hair_pink";
    p.look.skin = Pal::Peach;
    p.look.eyes = Pal::Violet;
    p.look.variation = 7;
    p.look.features = 0x80000005u;
    p.respawn = {1.5f, 2.25f, -3.0f};
    p.respawnFacing = 0.5f;
    p.settlement = Vec2{-320.0f, 512.5f};
    g.player = p;

    g.inventory.selected = 3;
    g.inventory.slots[0] = {"stone_axe", 1};
    g.inventory.slots[1] = {"iron_sword", 1, 2};      // a forged piece keeps its quality
    g.inventory.slots[2] = {"copper_axe", 1, -1};
    g.inventory.slots[3] = {"iron_sword", 1, 1, sampleShape(4)};  // a forged piece keeps its shape
    g.inventory.slots[4] = {"iron_hammer", 1, 0, sampleShape(9)};  // ...a Common one too
    g.inventory.slots[5] = {"log", 37};
    g.inventory.slots[31] = {"item_from_the_future", 2};  // unknown ids are kept
    g.skills = {{"woodcutting", 160.5f}, {"mining", 0.1f}, {"skill_from_the_future", 3.0f}};

    for (std::uint64_t i = 0; i < 21; ++i) g.removedProps.insert(0x1f00000a0001ull + i * 0x10001ull);
    g.removedProps.insert(0xffffffffffffffffull);
    g.harvestedProps[0x123] = {72.5, PropKind::Stump, 0, 0.8f};
    g.harvestedProps[0x456] = {100.25, PropKind::Count, 0, 1.0f};
    PropInstance bench;
    bench.id = makePropId({-3, 7}, World::kPlacedLayer * 4096);
    bench.kind = PropKind::Workbench;
    bench.position = {-150.5f, 3.25f, 470.125f};
    bench.yaw = 0.785398f;
    bench.scale = 1.0f;
    bench.up = {0.0f, 1.0f, 0.0f};
    g.placedProps[bench.id] = bench;
    PropInstance fire = bench;
    fire.id = bench.id + 1;
    fire.kind = PropKind::Campfire;
    fire.variant = 0;
    fire.up = {0.1f, 0.99f, 0.0f};
    g.placedProps[fire.id] = fire;
    g.gathered = {{0x123, 2}, {0x777, 1}};

    SavedChest opened;
    opened.placement.id = chestId("village", -2, 5, 1);
    opened.placement.position = {10.5f, 2.3f, -4.1f};
    opened.placement.yaw = 1.25f;
    opened.placement.lootTable = "village_chest";
    opened.placement.name = "Mara's Hut  Chest";
    opened.placement.slots = 24;
    opened.contents = Container(24);
    opened.contents[0] = {"log", 3};
    opened.contents[7] = {"gold_hammer", 1, 4};
    opened.contents[8] = {"gold_axe", 1, 3, sampleShape(20)};
    opened.contents[23] = {"apple", 1};
    opened.filled = true;
    g.chests.push_back(opened);
    SavedChest starter;
    starter.placement.id = chestId("starter", 0, 0, 0);
    starter.placement.position = {1.0f, 2.0f, 3.0f};
    starter.placement.lootTable = "";
    starter.placement.once = true;
    starter.contents = Container(24);
    g.chests.push_back(starter);

    GroundItem lying;
    lying.stack = {"log", 2};
    lying.position = {151.2f, 12.1f, -302.8f};
    lying.yaw = 1.2f;
    lying.up = {0.05f, 0.998f, -0.02f};
    lying.settled = true;
    g.groundItems.push_back(lying);
    GroundItem flying;
    flying.stack = {"apple", 1};
    flying.position = {150.0f, 14.0f, -300.0f};
    flying.velocity = {1.0f, 3.0f, -0.5f};
    flying.spin = 2.5f;
    flying.bounces = 1;
    flying.settled = false;
    g.groundItems.push_back(flying);
    GroundItem fine = lying;
    fine.stack = {"silver_dagger", 1, 1};
    g.groundItems.push_back(fine);
    GroundItem flawedFlying = flying;
    flawedFlying.stack = {"copper_spear", 1, -1};
    g.groundItems.push_back(flawedFlying);
    GroundItem forgedLying = lying;
    forgedLying.stack = {"iron_dagger", 1, 2, sampleShape(1)};
    g.groundItems.push_back(forgedLying);
    GroundItem forgedFlying = flying;
    forgedFlying.stack = {"iron_pickaxe", 1, 0, sampleShape(22)};
    g.groundItems.push_back(forgedFlying);

    g.kills = {{0x10, 270.5, 1}, {0x20, 0.0, 3}};

    g.trade.coins = 4321;
    VendorState mara;
    mara.day = 2;
    mara.coins = -38;
    mara.bought = {{"copper_sword", 1}, {"apple", 12}, {stockKey("iron_axe", 3), 1}};
    mara.sold = {{"iron_ore", 7}, {"item_from_the_future", 1}, {stockKey("iron_sword", 2), 2},
                 {stockKey("iron_sword", -1), 1}, {stockKey("iron_sword", 2, sampleShape(3)), 1},
                 {stockKey("iron_axe", 0, sampleShape(5)), 1}};
    mara.bought[stockKey("iron_spear", 4, sampleShape(6))] = 1;
    g.trade.vendors[0xfedcba9876543210ull] = mara;
    VendorState odo;
    odo.day = -1;  // before the first dawn
    odo.coins = 120;
    odo.bought = {{"log", 3}};
    g.trade.vendors[0x42] = odo;
    g.forgingKnown = {"folding", "clay_temper", "technique_from_the_future"};
    // What's worn ([equipment]): forged armor keeps its quality and shape, like the inventory's.
    g.equipment.at(EquipSlot::Chest) = {"iron_cuirass", 1, 2, sampleShape(11)};
    g.equipment.at(EquipSlot::Head) = {"iron_helmet", 1, 0, sampleShape(13)};  // a Common forged piece
    g.equipment.at(EquipSlot::Legs) = {"copper_greaves", 1, -1};
    g.equipment.at(EquipSlot::Ring) = {"silver_ring", 1};
    g.equipment.at(EquipSlot::Back) = {"cloak_from_the_future", 1};  // unknown ids are kept
    // The Guide ([guide]).
    g.guide.entries = {{"moving", true}, {"equipment", false}, {"entry_from_the_future", false}};
    g.guide.counts = {{"quality:0", 2}};
    return g;
}

void checkSame(const SaveGame& a, const SaveGame& b) {
    CHECK(a.seed == b.seed);
    REQUIRE(a.clock.has_value() == b.clock.has_value());
    if (a.clock) CHECK(*a.clock == *b.clock);
    REQUIRE(a.player.has_value() == b.player.has_value());
    if (a.player) {
        const SavedPlayer &p = *a.player, &q = *b.player;
        checkVec(p.position, q.position);
        CHECK(p.facing == q.facing);
        CHECK(p.cameraYaw == q.cameraYaw);
        CHECK(p.cameraPitch == q.cameraPitch);
        CHECK(p.cameraDistance == q.cameraDistance);
        CHECK(p.health == q.health);
        CHECK(p.stamina == q.stamina);
        CHECK(p.mana == q.mana);
        CHECK(p.look.race == q.look.race);
        CHECK(p.look.outfit == q.look.outfit);
        CHECK(p.look.hairStyle == q.look.hairStyle);
        CHECK(p.look.hairColor == q.look.hairColor);
        CHECK(p.look.skin == q.look.skin);
        CHECK(p.look.eyes == q.look.eyes);
        CHECK(p.look.variation == q.look.variation);
        CHECK(p.look.features == q.look.features);
        checkVec(p.respawn, q.respawn);
        CHECK(p.respawnFacing == q.respawnFacing);
        REQUIRE(p.settlement.has_value() == q.settlement.has_value());
        if (p.settlement) {
            CHECK(p.settlement->x == q.settlement->x);
            CHECK(p.settlement->y == q.settlement->y);
        }
    }
    CHECK(a.inventory.selected == b.inventory.selected);
    REQUIRE(a.inventory.slots.size() == b.inventory.slots.size());
    for (int i = 0; i < a.inventory.slots.size(); ++i) {
        CHECK(a.inventory.slots[i].item == b.inventory.slots[i].item);
        CHECK(a.inventory.slots[i].count == b.inventory.slots[i].count);
        CHECK(a.inventory.slots[i].quality == b.inventory.slots[i].quality);
        CHECK(a.inventory.slots[i].shape == b.inventory.slots[i].shape);
    }
    CHECK(a.skills == b.skills);
    CHECK(a.removedProps == b.removedProps);
    REQUIRE(a.harvestedProps.size() == b.harvestedProps.size());
    for (const auto& [id, h] : a.harvestedProps) {
        REQUIRE(b.harvestedProps.contains(id));
        const HarvestedProp& k = b.harvestedProps.at(id);
        CHECK(h.regrowAt == k.regrowAt);
        CHECK(h.standIn == k.standIn);
        CHECK(h.standInVariant == k.standInVariant);
        CHECK(h.standInScale == k.standInScale);
    }
    REQUIRE(a.placedProps.size() == b.placedProps.size());
    for (const auto& [id, p] : a.placedProps) {
        REQUIRE(b.placedProps.contains(id));
        const PropInstance& q = b.placedProps.at(id);
        CHECK(p.id == q.id);
        CHECK(p.kind == q.kind);
        CHECK(p.variant == q.variant);
        checkVec(p.position, q.position);
        checkVec(p.up, q.up);
        CHECK(p.yaw == q.yaw);
        CHECK(p.scale == q.scale);
    }
    CHECK(a.gathered == b.gathered);
    REQUIRE(a.chests.size() == b.chests.size());
    for (const SavedChest& c : a.chests) {
        const auto found = std::find_if(b.chests.begin(), b.chests.end(),
                                        [&](const SavedChest& d) { return d.placement.id == c.placement.id; });
        REQUIRE(found != b.chests.end());
        CHECK(c.placement.name == found->placement.name);
        CHECK(c.placement.lootTable == found->placement.lootTable);
        CHECK(c.placement.slots == found->placement.slots);
        CHECK(c.placement.yaw == found->placement.yaw);
        CHECK(c.placement.once == found->placement.once);
        checkVec(c.placement.position, found->placement.position);
        CHECK(c.filled == found->filled);
        REQUIRE(c.contents.size() == found->contents.size());
        for (int i = 0; i < c.contents.size(); ++i) {
            CHECK(c.contents[i].item == found->contents[i].item);
            CHECK(c.contents[i].count == found->contents[i].count);
            CHECK(c.contents[i].quality == found->contents[i].quality);
            CHECK(c.contents[i].shape == found->contents[i].shape);
        }
    }
    REQUIRE(a.groundItems.size() == b.groundItems.size());
    for (std::size_t i = 0; i < a.groundItems.size(); ++i) {
        const GroundItem &g = a.groundItems[i], &h = b.groundItems[i];
        CHECK(g.stack.item == h.stack.item);
        CHECK(g.stack.count == h.stack.count);
        CHECK(g.stack.quality == h.stack.quality);
        CHECK(g.stack.shape == h.stack.shape);
        checkVec(g.position, h.position);
        checkVec(g.up, h.up);
        CHECK(g.yaw == h.yaw);
        CHECK(g.settled == h.settled);
        if (!g.settled) {
            checkVec(g.velocity, h.velocity);
            CHECK(g.spin == h.spin);
            CHECK(g.bounces == h.bounces);
        }
    }
    REQUIRE(a.kills.size() == b.kills.size());
    for (std::size_t i = 0; i < a.kills.size(); ++i) {
        CHECK(a.kills[i].id == b.kills[i].id);
        CHECK(a.kills[i].respawnSeconds == b.kills[i].respawnSeconds);
        CHECK(a.kills[i].kills == b.kills[i].kills);
    }
    CHECK(a.trade.coins == b.trade.coins);
    REQUIRE(a.trade.vendors.size() == b.trade.vendors.size());
    for (const auto& [id, v] : a.trade.vendors) {
        REQUIRE(b.trade.vendors.contains(id));
        const VendorState& w = b.trade.vendors.at(id);
        CHECK(v.day == w.day);
        CHECK(v.coins == w.coins);
        CHECK(v.bought == w.bought);
        CHECK(v.sold == w.sold);
    }
    CHECK(a.forgingKnown == b.forgingKnown);
    for (int i = 0; i < kEquipSlots; ++i) {
        CAPTURE(i);
        CHECK(a.equipment.slots[i].item == b.equipment.slots[i].item);
        CHECK(a.equipment.slots[i].count == b.equipment.slots[i].count);
        CHECK(a.equipment.slots[i].quality == b.equipment.slots[i].quality);
        CHECK(a.equipment.slots[i].shape == b.equipment.slots[i].shape);
    }
    CHECK(a.guide == b.guide);
}

// A minimal valid file around some sections.
std::string fileWith(const std::string& sections) {
    return std::string(kSaveMagic) + " 1\n[game]\nseed 4242\n" + sections + "end\n";
}

}  // namespace

TEST_CASE("save: every section round-trips exactly, and equal games give equal files") {
    const SaveGame game = sampleGame();
    const std::string text = formatSave(game);
    SaveGame back;
    std::string error;
    REQUIRE_MESSAGE(parseSave(text, back, error), error);
    checkSame(game, back);
    CHECK(back.version == kSaveVersion);
    CHECK(formatSave(back) == text);
    // Every section is in the file, under its name.
    for (const SaveSectionDef& section : saveSections()) {
        CHECK(text.find("[" + std::string(section.name) + "]\n") != std::string::npos);
    }
    CHECK(text.rfind("end\n") == text.size() - 4);
}

TEST_CASE("save: numbers, ids and words read back exactly") {
    SaveWriter w(1);
    w.section("test");
    const float floats[] = {0.1f, 1e-30f, -3.4e38f, 16777217.0f, 2.0f / 3.0f, -0.0f};
    const double doubles[] = {0.1, 1e300, -123456789.123456789, 58.712345678901234};
    w.line("f");
    for (const float v : floats) w.f(v);
    w.line("d");
    for (const double v : doubles) w.d(v);
    w.line("ids").id(0).id(1).id(0xffffffffffffffffull).id(0x1234abcdull);
    w.line("words").word("plain").word("").word("two words").i(-42).u(4294967295u).flag(true).flag(false);
    w.line("rest").word("x").rest("Mara's  Hut");
    const std::string text = w.finish();

    SaveText file;
    std::string error;
    REQUIRE(splitSave(text, 1, file, error));
    const SaveSection* section = file.find("test");
    REQUIRE(section != nullptr);
    REQUIRE(section->lines.size() == 5);
    SaveLine f(section->lines[0].first, section->lines[0].second);
    CHECK(f.key() == "f");
    for (const float v : floats) CHECK(std::signbit(f.f()) == std::signbit(v));
    SaveLine f2(section->lines[0].first, section->lines[0].second);
    for (const float v : floats) CHECK(f2.f() == v);
    CHECK(f2.done());
    SaveLine d(section->lines[1].first, section->lines[1].second);
    for (const double v : doubles) CHECK(d.d() == v);
    SaveLine ids(section->lines[2].first, section->lines[2].second);
    CHECK(ids.id() == 0);
    CHECK(ids.id() == 1);
    CHECK(ids.id() == 0xffffffffffffffffull);
    CHECK(ids.id() == 0x1234abcdull);
    SaveLine words(section->lines[3].first, section->lines[3].second);
    CHECK(words.text() == "plain");
    CHECK(words.text().empty());
    CHECK(words.text() == "two_words");
    CHECK(words.i() == -42);
    CHECK(words.u32() == 4294967295u);
    CHECK(words.flag());
    CHECK_FALSE(words.flag());
    CHECK(words.ok());
    CHECK(words.done());
    CHECK(words.word().empty());  // reading past the end marks the line bad
    CHECK_FALSE(words.ok());
    SaveLine rest(section->lines[4].first, section->lines[4].second);
    CHECK(rest.text() == "x");
    CHECK(rest.rest() == "Mara's  Hut");
    CHECK(rest.ok());
}

TEST_CASE("save: unknown sections and keys are skipped, missing ones default (older and newer saves load)") {
    // An older save: only some sections. The rest default to a new game's.
    SaveGame older;
    std::string error;
    REQUIRE_MESSAGE(parseSave(fileWith("[inventory]\nhand 2\nslot 1 stick 4\n"), older, error), error);
    CHECK(older.seed == kSeed);
    CHECK_FALSE(older.clock.has_value());
    CHECK_FALSE(older.player.has_value());
    CHECK(older.inventory.selected == 2);
    CHECK(older.inventory.slots[1].item == "stick");
    CHECK(older.inventory.slots[1].count == 4);
    CHECK(older.removedProps.empty());
    CHECK(older.chests.empty());
    CHECK(older.kills.empty());

    // A newer save of the same format version: sections and keys this game doesn't know.
    SaveGame newer;
    const std::string text = fileWith(
        "[pets]\npet 1a fox 3 Biscuit\n"
        "[clock]\nhours 30.5\nmoon_override 3\n"
        "[player]\nposition 1 2 3 4 5\nmood happy\n"
        "[world]\nplaced 1 loom 0 1 2 3 0 1 0 1 0\nharvested 2 50 shrub_of_tomorrow 0 1\n");
    REQUIRE_MESSAGE(parseSave(text, newer, error), error);
    REQUIRE(newer.clock.has_value());
    CHECK(*newer.clock == 30.5);
    REQUIRE(newer.player.has_value());
    checkVec(newer.player->position, {1.0f, 2.0f, 3.0f});  // extra words on a line are a newer game's too
    CHECK(newer.placedProps.empty());                      // a prop kind this game doesn't have
    REQUIRE(newer.harvestedProps.contains(2));
    CHECK(newer.harvestedProps.at(2).standIn == PropKind::Count);  // nothing stands in
}

TEST_CASE("save: cut short, newer, damaged and garbage files fail cleanly") {
    const std::string text = formatSave(sampleGame());
    SaveGame out;
    out.seed = 77;  // untouched by a failed parse
    std::string error;

    // Every cut short version fails (the "end" line is missing or broken).
    for (std::size_t length = 0; length + 1 < text.size(); ++length) {
        REQUIRE_FALSE(parseSave(std::string_view(text).substr(0, length), out, error));
    }
    CHECK(out.seed == 77);
    CHECK(error.find("cut short") != std::string::npos);

    // A newer format version isn't read (nor misread).
    std::string newer = text;
    newer.replace(0, newer.find('\n'), std::string(kSaveMagic) + " 2");
    CHECK_FALSE(parseSave(newer, out, error));
    CHECK(error.find("newer") != std::string::npos);
    CHECK_FALSE(parseSave("hello\nend\n", out, error));
    CHECK(error == "not a save file");

    // Bad lines in known sections, text after the end, lines outside sections.
    CHECK_FALSE(parseSave(fileWith("[player]\nposition 1 2\n"), out, error));
    CHECK(error.find("[player]") != std::string::npos);
    CHECK_FALSE(parseSave(fileWith("[inventory]\nslot x log 3\n"), out, error));
    CHECK_FALSE(parseSave(fileWith("[chests]\nitem 0 log 3\n"), out, error));  // an item outside any chest
    CHECK_FALSE(parseSave(fileWith("[world]\nremoved 12 zz\n"), out, error));
    CHECK_FALSE(parseSave(std::string(kSaveMagic) + " 1\nseed 1\nend\n", out, error));
    CHECK_FALSE(parseSave(text + "more\n", out, error));
    CHECK(out.seed == 77);

    // Garbage never crashes: random bytes, and valid files with random bytes changed.
    std::uint32_t h = 12345;
    const auto next = [&] { return h = engine::hash32(h + 0x9e3779b9u); };
    for (int i = 0; i < 300; ++i) {
        std::string junk(next() % 400, '\0');
        for (char& c : junk) c = static_cast<char>(next() & 0xff);
        if (i % 3 == 0) junk = std::string(kSaveMagic) + " 1\n" + junk;
        (void)parseSave(junk, out, error);
    }
    int parsed = 0;
    for (int i = 0; i < 300; ++i) {
        std::string damaged = text;
        for (int k = 0; k < 1 + i % 4; ++k) damaged[next() % damaged.size()] = static_cast<char>(next() & 0xff);
        SaveGame g;
        parsed += parseSave(damaged, g, error) ? 1 : 0;
    }
    CHECK(parsed < 300);  // most damage is caught (some lands in a comment or a name)
}

TEST_CASE("save: atomic writes replace the file, keep a backup, and a failed write leaves it as it was") {
    TempDir dir("atomic");
    const std::string path = dir.file("world.sav");
    std::string error;
    REQUIRE(engine::writeFileAtomic(path, "first", true, &error));
    CHECK(readAll(path) == "first");
    CHECK_FALSE(engine::fileExists(path + ".bak"));  // nothing to back up yet
    REQUIRE(engine::writeFileAtomic(path, "second", true, &error));
    CHECK(readAll(path) == "second");
    CHECK(readAll(path + ".bak") == "first");
    CHECK_FALSE(engine::fileExists(path + ".tmp"));

    // The temporary file can't be written (a directory is in its way): the save stays.
    fs::create_directory(fs::path(std::u8string(path.begin(), path.end())).concat(".tmp"));
    CHECK_FALSE(engine::writeFileAtomic(path, "third, never written", true, &error));
    CHECK_FALSE(error.empty());
    CHECK(readAll(path) == "second");
    CHECK(readAll(path + ".bak") == "first");

    // Setting aside never deletes, and never overwrites what's already aside.
    const std::string aside = engine::moveAside(path, ".damaged");
    CHECK(aside == path + ".damaged");
    CHECK_FALSE(engine::fileExists(path));
    writeRaw(path, "again");
    CHECK(engine::moveAside(path, ".damaged") == path + ".damaged2");
    CHECK(readAll(path + ".damaged") == "second");
}

TEST_CASE("save: a world's save loads; a damaged one is set aside and its backup loads instead") {
    TempDir dir("saves");
    GameSaves saves;
    SaveGame out;
    CHECK(saves.load(out).status == GameSaves::Status::Off);
    saves.configure(dir.dir(), kSeed);
    REQUIRE(saves.enabled());
    CHECK(saves.path() == dir.file("world_4242.sav"));
    CHECK(saves.load(out).status == GameSaves::Status::None);

    // Saved in the background, then loaded.
    SaveGame first = sampleGame();
    first.clock = 10.0;
    saves.save(first);
    saves.flush();
    const std::optional<GameSaves::Written> written = saves.poll();
    REQUIRE(written.has_value());
    CHECK(written->ok);
    CHECK(written->bytes == readAll(saves.path()).size());
    CHECK_FALSE(saves.poll().has_value());
    GameSaves::LoadResult r = saves.load(out);
    REQUIRE(r.status == GameSaves::Status::Loaded);
    CHECK(r.file == saves.path());
    checkSame(first, out);

    // A second save keeps the first as the backup.
    SaveGame second = sampleGame();
    second.clock = 20.0;
    REQUIRE(GameSaves::write(saves.path(), second).ok);
    REQUIRE(saves.load(out).status == GameSaves::Status::Loaded);
    CHECK(*out.clock == 20.0);

    // Damaged: set aside (not deleted), and the backup loads.
    std::string damaged = readAll(saves.path());
    damaged.resize(damaged.size() / 2);
    writeRaw(saves.path(), damaged);
    r = saves.load(out);
    CHECK(r.status == GameSaves::Status::Recovered);
    CHECK(r.file == saves.path() + ".bak");
    CHECK(r.error.find("cut short") != std::string::npos);
    CHECK(r.asidePath == saves.path() + ".damaged");
    CHECK(readAll(r.asidePath) == damaged);
    CHECK(*out.clock == 10.0);

    // Another world's save under this name, and no good backup: a new game, the file kept.
    SaveGame other = sampleGame();
    other.seed = 1;
    REQUIRE(GameSaves::write(saves.path(), other).ok);
    writeRaw(saves.path() + ".bak", "garbage");
    r = saves.load(out);
    CHECK(r.status == GameSaves::Status::Damaged);
    CHECK(r.error.find("world 1") != std::string::npos);
    CHECK(r.asidePath == saves.path() + ".damaged2");
    CHECK_FALSE(engine::fileExists(saves.path()));
}

TEST_CASE("save: test runs never touch the real save; --save-dir and friends parse") {
    const auto parse = [](std::vector<const char*> args, RpgOptions& options) {
        args.insert(args.begin(), "rpglite");
        engine::AppConfig config;
        return parseStartOptions(static_cast<int>(args.size()), const_cast<char**>(args.data()), config, options);
    };
    RpgOptions play;
    REQUIRE(parse({"--seed", "7", "--no-vsync", "--day-minutes", "30", "--weather", "rain"}, play));
    CHECK_FALSE(play.testRun);
    for (const char* option : {"--quit-after", "--screenshot", "--freeze-after", "--give", "--place", "--spawn", "--time"}) {
        RpgOptions o;
        const bool flag = std::string_view(option) == "--quit-after" || std::string_view(option) == "--freeze-after" ||
                          std::string_view(option) == "--time";
        REQUIRE(parse({option, flag ? "5" : (std::string_view(option) == "--spawn" ? "1,2" : "x")}, o));
        CHECK_MESSAGE(o.testRun, option);
    }
    RpgOptions view;
    REQUIRE(parse({"--view", "characters"}, view));
    CHECK(view.testRun);
    RpgOptions saved;
    REQUIRE(parse({"--save-dir", "C:/tmp/saves", "--quit-after", "300", "--save-on-exit", "--new-game", "--autosave", "2",
                   "--reload-after", "1.5"},
                  saved));
    CHECK(saved.testRun);
    CHECK(saved.saveDir == "C:/tmp/saves");
    CHECK(saved.saveOnExit);
    CHECK(saved.newGame);
    CHECK(saved.autosaveSeconds == 2.0f);
    CHECK(saved.reloadAfter == 1.5f);
}

TEST_CASE("save: the world, chests, ground items, gathering and kill records take back what they gave") {
    const TerrainLayers layers{0, 1, 2, 3, 4, 5, 6, 7, 8};
    World world(false);
    world.reset(1337, layers, nullptr);
    world.preload({0.0f, 0.0f, 0.0f});
    std::vector<PropInstance> trees;
    world.propsNear({0.0f, 0.0f, 0.0f}, 380.0f, PropKind::RoundTree, trees);
    world.propsNear({0.0f, 0.0f, 0.0f}, 380.0f, PropKind::PineTree, trees);
    REQUIRE(trees.size() >= 2);
    REQUIRE(world.removeProp(trees[0].id));
    REQUIRE(world.harvestProp(trees[1].id, {1e9, PropKind::Stump, 0, 0.8f}));
    PropInstance bench;
    bench.kind = PropKind::Workbench;
    bench.position = {3.0f, world.surfaceHeight(3.0f, 4.0f), 4.0f};
    const std::uint64_t benchId = world.placeProp(bench);
    REQUIRE(benchId != 0);

    // A fresh world (a new run) given the saved maps comes back the same.
    World again(false);
    again.reset(1337, layers, nullptr);
    again.preload({0.0f, 0.0f, 0.0f});
    REQUIRE(again.findProp(trees[0].id) != nullptr);
    again.restore(world.removedProps(), world.harvestedProps(), world.placedProps());
    CHECK(again.loadedChunks() == 0);  // dropped, to regenerate with the changes
    again.preload({0.0f, 0.0f, 0.0f});
    CHECK(again.findProp(trees[0].id) == nullptr);
    REQUIRE(again.findProp(trees[1].id) != nullptr);
    CHECK(again.findProp(trees[1].id)->kind == PropKind::Stump);
    REQUIRE(again.findProp(benchId) != nullptr);
    CHECK(again.findProp(benchId)->kind == PropKind::Workbench);
    CHECK(again.isPlaced(benchId));
    CHECK(again.regrow(2e9, {1e6f, 0.0f, 1e6f}, 1.0f) == 1);  // the regrow clock came along
    CHECK(again.findProp(trees[1].id)->kind == trees[1].kind);

    // A saved chest keeps its contents when its chunk places it again (in either order).
    ChestPlacement placement;
    placement.id = chestId("treasure", 1, 2, 0);
    placement.lootTable = "treasure";
    Container contents(24);
    contents[4] = {"gold_ore", 2};
    Chests chests;
    chests.place(placement);
    chests.restore(placement, contents, true);
    chests.place(placement);
    REQUIRE(chests.find(placement.id) != nullptr);
    CHECK(chests.find(placement.id)->filled);
    CHECK(chests.find(placement.id)->contents[4].item == "gold_ore");
    chests.clear();
    CHECK(chests.size() == 0);

    // A settled ground item stays put; a flying one lands.
    GroundItems items;
    GroundItem lying;
    lying.stack = {"log", 2};
    lying.position = {1.0f, 2.0f, 3.0f};
    lying.settled = true;
    GroundItem flying = lying;
    flying.position = {5.0f, 9.0f, 5.0f};
    flying.settled = false;
    const std::uint32_t a = items.restore(lying);
    const std::uint32_t b = items.restore(flying);
    CHECK(a != b);
    const SurfaceFn flat = [](float, float) { return SurfacePoint{2.0f, {0.0f, 1.0f, 0.0f}}; };
    items.settleAll(1.0f / 60.0f, flat, {});
    checkVec(items.find(a)->position, lying.position);
    CHECK(items.find(b)->settled);
    CHECK(items.find(b)->position.y < 2.0f);

    // Gathering counts (they seed the loot rolls).
    Gathering gathering;
    gathering.restore({{7, 3}});
    CHECK(gathering.timesGathered(7) == 3);
    CHECK(gathering.pendingDrops().empty());

    // Kill records survive as seconds: still dead after a restart, with their kill counts.
    Creatures creatures;
    creatures.restoreKills(std::vector<KillRecord>{{0x10, 120.0, 2}, {0x20, 0.0, 5}});
    CHECK(creatures.waitingToRespawn(0x10));
    CHECK_FALSE(creatures.waitingToRespawn(0x20));
    CHECK(creatures.respawnTick(0x10) == creatures.ticks() + 120 * Creatures::kTicksPerSecond);
    const std::vector<KillRecord> records = creatures.killRecords();
    REQUIRE(records.size() == 2);
    CHECK(records[0].id == 0x10);
    CHECK(records[0].respawnSeconds == doctest::Approx(120.0));
    CHECK(records[0].kills == 2);
    CHECK(records[1].id == 0x20);
    CHECK(records[1].respawnSeconds == 0.0);
    CHECK(records[1].kills == 5);
}

// Run with: rpglite_tests -tc="save: timing" --no-skip (use a Release build). With
// RPGLITE_SAVE_DUMP=<dir> it also leaves the busy world's save there, as world_<seed>.sav,
// for the game to load (rpglite --seed 4242 --save-dir <dir>).
TEST_CASE("save: timing" * doctest::skip()) {
    SaveGame game = sampleGame();
    std::uint32_t h = 99;
    const auto next = [&] { return h = engine::hash32(h + 0x9e3779b9u); };
    const auto near = [&](float spread) {
        const float x = 154.0f + (engine::unitFloat(next()) - 0.5f) * spread;
        const float z = -305.0f + (engine::unitFloat(next()) - 0.5f) * spread;
        return Vec3{x, 12.0f, z};
    };
    for (int i = 0; i < 5000; ++i) game.removedProps.insert((static_cast<std::uint64_t>(next()) << 32) | next());
    for (int i = 0; i < 3000; ++i) {
        const std::uint64_t id = (static_cast<std::uint64_t>(next()) << 32) | next();
        game.harvestedProps[id] = {60.0 + i * 0.01, PropKind::Stump, 0, 0.8f};
        game.gathered[id] = 1 + static_cast<int>(next() % 3);
    }
    for (int i = 0; i < 200; ++i) {
        PropInstance p;
        p.id = makePropId({static_cast<int>(next() % 64) - 32, static_cast<int>(next() % 64) - 32},
                          World::kPlacedLayer * 4096 + static_cast<std::uint32_t>(i));
        p.kind = i % 2 ? PropKind::Campfire : PropKind::Workbench;
        p.position = near(4000.0f);
        game.placedProps[p.id] = p;
    }
    for (int i = 0; i < 1000; ++i) {
        SavedChest c;
        c.placement.id = chestId("village", static_cast<int>(next() % 100), static_cast<int>(next() % 100),
                                 static_cast<std::uint32_t>(i));
        c.placement.position = near(4000.0f);
        c.placement.lootTable = "village_chest";
        c.placement.name = "Chest";
        c.contents = Container(24);
        for (int s = 0; s < 8; ++s) c.contents[static_cast<int>(next() % 24)] = {"log", 1 + static_cast<int>(next() % 20)};
        c.filled = true;
        game.chests.push_back(std::move(c));
    }
    for (int i = 0; i < 1000; ++i) {
        GroundItem g;
        g.stack = {i % 3 ? "stick" : "log", 1 + i % 5};
        g.position = near(80.0f);
        g.settled = true;
        game.groundItems.push_back(g);
    }
    for (int i = 0; i < 500; ++i) game.kills.push_back({(static_cast<std::uint64_t>(next()) << 32) | next(), 100.0, 1});

    using Clock = std::chrono::steady_clock;
    const auto ms = [](Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); };
    const auto copyStart = Clock::now();
    SaveGame copy = game;  // what captureGame costs, about: copying the state
    const double copyMs = ms(copyStart);
    const auto formatStart = Clock::now();
    const std::string text = formatSave(copy);
    const double formatMs = ms(formatStart);
    const auto parseStart = Clock::now();
    SaveGame back;
    std::string error;
    REQUIRE(parseSave(text, back, error));
    const double parseMs = ms(parseStart);
    TempDir dir("timing");
    const auto writeStart = Clock::now();
    REQUIRE(engine::writeFileAtomic(dir.file("busy.sav"), text, true));
    const double writeMs = ms(writeStart);
    const auto readStart = Clock::now();
    const std::string read = readAll(dir.file("busy.sav"));
    const double readMs = ms(readStart);
    CHECK(read == text);
    const auto againStart = Clock::now();  // the first read of a new file may include a virus scan
    CHECK(readAll(dir.file("busy.sav")).size() == text.size());
    const double againMs = ms(againStart);
    std::printf("busy save: %zu removed, %zu harvested, %zu placed, %zu chests, %zu ground items, %zu kills\n"
                "  %.1f KB; copy %.3f ms, format %.3f ms, write %.3f ms; read %.3f ms (again: %.3f ms), parse %.3f ms\n",
                game.removedProps.size(), game.harvestedProps.size(), game.placedProps.size(), game.chests.size(),
                game.groundItems.size(), game.kills.size(), static_cast<double>(text.size()) / 1024.0, copyMs, formatMs,
                writeMs, readMs, againMs, parseMs);
    const SaveGame fresh = sampleGame();
    const auto freshStart = Clock::now();
    const std::string freshText = formatSave(fresh);
    const double freshFormat = ms(freshStart);
    std::printf("small save: %.1f KB, format %.3f ms\n", static_cast<double>(freshText.size()) / 1024.0, freshFormat);
    if (const char* dump = std::getenv("RPGLITE_SAVE_DUMP")) {
        REQUIRE(GameSaves::write(std::string(dump) + "/" + GameSaves::fileName(game.seed), game).ok);
        std::printf("left it in %s\n", dump);
    }
}

TEST_CASE("save: a forged piece's quality is an optional last word; older lines read as Common") {
    SaveGame g;
    std::string error;
    const std::string text = fileWith(
        "[inventory]\nslot 0 iron_sword 1 2\nslot 1 iron_sword 1\nslot 2 copper_axe 1 -1\nslot 3 gold_axe 1 9\n"
        "[chests]\nchest 1 0 0 0 0 4 1 0 - Chest\nitem 0 iron_axe 1 3\nitem 1 log 5\n"
        "[ground_items]\nitem iron_spear 1 0 0 0 0 0 1 0 4\nitem log 2 0 0 0 0 0 1 0\n"
        "[vendors]\nvendor 2a 3 10 1 apple 2 0\nvendor_quality 2a 0 2 iron_sword 2 1 iron_sword -1 3\n");
    REQUIRE_MESSAGE(parseSave(text, g, error), error);
    CHECK(g.inventory.slots[0].quality == 2);
    CHECK(g.inventory.slots[1].quality == 0);  // an older line
    CHECK(g.inventory.slots[2].quality == -1);
    CHECK(g.inventory.slots[3].quality == kMaxQuality);  // clamped
    REQUIRE(g.chests.size() == 1);
    CHECK(g.chests[0].contents[0].quality == 3);
    CHECK(g.chests[0].contents[1].quality == 0);
    REQUIRE(g.groundItems.size() == 2);
    CHECK(g.groundItems[0].stack.quality == 4);
    CHECK(g.groundItems[1].stack.quality == 0);
    REQUIRE(g.trade.vendors.contains(0x2a));
    const VendorState& v = g.trade.vendors.at(0x2a);
    CHECK(v.bought.at("apple") == 2);
    CHECK(v.sold.at(stockKey("iron_sword", 2)) == 1);
    CHECK(v.sold.at(stockKey("iron_sword", -1)) == 3);
    // Common pieces write exactly what older games wrote (no extra word), so they read them.
    SaveGame plain;
    plain.inventory.slots[0] = {"iron_sword", 1};
    CHECK(formatSave(plain).find("slot 0 iron_sword 1\n") != std::string::npos);
    plain.inventory.slots[0].quality = 1;
    CHECK(formatSave(plain).find("slot 0 iron_sword 1 1\n") != std::string::npos);
}

TEST_CASE("save: a forged piece's shape is an optional word after its quality; older games skip it") {
    const ForgedShape shape = sampleShape(7);
    const std::string word = encodeShape(shape);
    SaveGame g;
    std::string error;
    const std::string text = fileWith(
        "[inventory]\nslot 0 iron_sword 1 2 " + word + "\nslot 1 iron_sword 1 2\nslot 2 iron_axe 1 0 " + word +
        "\nslot 3 iron_axe 1 1 shape_from_the_future\n"
        "[chests]\nchest 1 0 0 0 0 4 1 0 - Chest\nitem 0 iron_axe 1 3 " + word + "\n"
        "[ground_items]\nitem iron_spear 1 0 0 0 0 0 1 0 4 " + word + "\nflying log 2 0 0 0 0 0 1 0 0 1 0 0 0\n"
        "[vendors]\nvendor 2a 3 10 0 0\nvendor_forged 2a 0 1 iron_sword 2 1 " + word + "\n"
        "[equipment]\nslot chest iron_cuirass 1 3 " + word + "\nslot head iron_helmet 1 2\nslot legs iron_greaves 1 0 " +
        word + "\nslot feet iron_boots 1 1 shape_from_the_future\n");
    REQUIRE_MESSAGE(parseSave(text, g, error), error);
    CHECK(g.inventory.slots[0].shape == shape);
    CHECK(g.inventory.slots[1].shape.empty());  // an older line
    CHECK(g.inventory.slots[2].quality == 0);   // a Common forged piece
    CHECK(g.inventory.slots[2].shape == shape);
    CHECK(g.inventory.slots[3].quality == 1);  // a shape this game can't read: the designed one
    CHECK(g.inventory.slots[3].shape.empty());
    REQUIRE(g.chests.size() == 1);
    CHECK(g.chests[0].contents[0].shape == shape);
    REQUIRE(g.groundItems.size() == 2);
    CHECK(g.groundItems[0].stack.shape == shape);
    CHECK(g.groundItems[1].stack.shape.empty());
    const VendorState& v = g.trade.vendors.at(0x2a);
    CHECK(v.sold.at(stockKey("iron_sword", 2, shape)) == 1);
    // Worn pieces: the same words after the same quality (game/equipment/equipment_save.cpp).
    CHECK(g.equipment.at(EquipSlot::Chest).quality == 3);
    CHECK(g.equipment.at(EquipSlot::Chest).shape == shape);
    CHECK(g.equipment.at(EquipSlot::Head).quality == 2);  // an older line
    CHECK(g.equipment.at(EquipSlot::Head).shape.empty());
    CHECK(g.equipment.at(EquipSlot::Legs).quality == 0);  // a Common forged piece
    CHECK(g.equipment.at(EquipSlot::Legs).shape == shape);
    CHECK(g.equipment.at(EquipSlot::Feet).quality == 1);  // a shape this game can't read: the designed one
    CHECK(g.equipment.at(EquipSlot::Feet).shape.empty());
    // Plain pieces write no shape; forged ones put it after their quality, even Common.
    SaveGame forged;
    forged.inventory.slots[0] = {"iron_sword", 1, 0, shape};
    CHECK(formatSave(forged).find("slot 0 iron_sword 1 0 " + word + "\n") != std::string::npos);
    forged.equipment.at(EquipSlot::Chest) = {"iron_cuirass", 1, 0, shape};
    forged.equipment.at(EquipSlot::Head) = {"iron_helmet", 1, 1};
    forged.equipment.at(EquipSlot::Ring) = {"silver_ring", 1};
    const std::string worn = formatSave(forged);
    CHECK(worn.find("slot chest iron_cuirass 1 0 " + word + "\n") != std::string::npos);
    CHECK(worn.find("slot head iron_helmet 1 1\n") != std::string::npos);
    CHECK(worn.find("slot ring silver_ring 1\n") != std::string::npos);
    // An older game reads the quality and ignores the word after it; the vendor_forged line
    // is a key it doesn't know (the trader's stock loses those pieces, the save still loads).
}
