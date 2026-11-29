#include <doctest/doctest.h>

#include <algorithm>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "engine/core/file.h"
#include "engine/math/hash.h"
#include "game/character/character_builder.h"
#include "game/combat/weapons.h"
#include "game/creatures/creature_db.h"
#include "game/crafting/recipes.h"
#include "game/forging/forge_data.h"
#include "game/gathering/resources.h"
#include "game/guide/character_edit.h"
#include "game/guide/character_editor.h"
#include "game/guide/guide.h"
#include "game/guide/guide_screen.h"
#include "game/items/items.h"
#include "game/save/save_game.h"
#include "game/skills/skills.h"

using namespace rpg;

namespace {

std::string fileText(const char* path) {
    const std::optional<std::string> text = engine::readTextFile(path);
    REQUIRE(text);
    return *text;
}

GuideDb parseGuide(std::string_view text) {
    GuideDb db;
    std::vector<std::string> errors;
    const bool ok = GuideDb::parse(text, db, errors);
    for (const std::string& e : errors) INFO(e);
    REQUIRE(ok);
    return db;
}

const GuideDb& realGuide() {
    static const GuideDb db = parseGuide(fileText(RPGLITE_ASSET_DIR "/data/guide.txt"));
    return db;
}

const CharacterDb& realCharacters() {
    static const CharacterDb db = [] {
        CharacterDb out;
        std::vector<std::string> errors;
        REQUIRE(CharacterDb::parse(fileText(RPGLITE_ASSET_DIR "/data/characters.txt"), out, errors));
        return out;
    }();
    return db;
}

std::vector<std::string> ids(const std::vector<const GuideEntry*>& entries) {
    std::vector<std::string> out;
    for (const GuideEntry* e : entries) out.push_back(e->id);
    return out;
}

constexpr std::string_view kSmallGuide = R"(
chapter basics Basics
entry walk
  title Walking
  start
  text Walk.
entry axe
  title Felling
  icon log
  unlock gather woodcutting
  unlock obtain log
  hint Hit a tree.
  text Trees fall.
  tip Charge it.
chapter later Later on
entry wolves
  title Wolves
  unlock kill wolf x3
  hint Beware.
entry miner
  title Miner
  unlock skill mining 10
entry legend
  title Legend
  unlock forge any 4
)";

}  // namespace

// --- the data -----------------------------------------------------------------------------------

TEST_CASE("guide: the format parses chapters, entries, conditions, text, tips and hints") {
    const GuideDb db = parseGuide(kSmallGuide);
    REQUIRE(db.chapters().size() == 2);
    CHECK(db.chapters()[0].name == "Basics");
    CHECK(db.chapters()[1].entries.size() == 3);
    const GuideEntry* axe = db.find("axe");
    REQUIRE(axe);
    CHECK(axe->title == "Felling");
    CHECK(axe->icon == "log");
    CHECK(axe->chapter == 0);
    REQUIRE(axe->unlocks.size() == 2);
    CHECK(axe->unlocks[0].kind == GuideEventKind::Gather);
    CHECK(axe->unlocks[0].subject == "woodcutting");
    CHECK(axe->text == std::vector<std::string>{"Trees fall."});
    CHECK(axe->tips == std::vector<std::string>{"Charge it."});
    CHECK(axe->hints == std::vector<std::string>{"Hit a tree."});
    const GuideEntry* wolves = db.find("wolves");
    REQUIRE(wolves);
    CHECK(wolves->unlocks[0].count == 3);
    const GuideEntry* legend = db.find("legend");
    REQUIRE(legend);
    CHECK(legend->unlocks[0].subject.empty());  // "any"
    CHECK(legend->unlocks[0].value == 4);
    CHECK(db.find("walk")->start);
}

TEST_CASE("guide: bad lines are reported one by one") {
    GuideDb db;
    std::vector<std::string> errors;
    const bool ok = GuideDb::parse(R"(
entry early
chapter c Chapter
entry a
  title A
  unlock sneeze
entry b
  title B
entry a
  colour red
entry c
  unlock kill wolf x0
  unlock kill wolf boar
)",
                                   db, errors);
    CHECK_FALSE(ok);
    for (const std::string& e : errors) INFO(e);
    const auto has = [&](std::string_view text) {
        return std::any_of(errors.begin(), errors.end(), [&](const std::string& e) { return e.find(text) != std::string::npos; });
    };
    CHECK(has("before any chapter"));
    CHECK(has("unknown event 'sneeze'"));
    CHECK(has("'b' never unlocks"));
    CHECK(has("'a' is defined twice"));
    CHECK(has("'colour' outside an entry"));  // the duplicate was dropped, so its keys have no entry
    CHECK(has("a count must be at least 1"));
    CHECK(has("two subjects"));
    CHECK(has("'c' has no title"));
}

TEST_CASE("guide: data/guide.txt parses, and every icon and subject is something the game has") {
    const GuideDb& db = realGuide();
    CHECK(db.chapters().size() >= 8);
    CHECK(db.entries().size() >= 40);
    std::vector<std::string> errors;
    ItemDb items;
    REQUIRE(ItemDb::parse(fileText(RPGLITE_ASSET_DIR "/data/items.txt"), items, errors));
    SkillDb skills;
    REQUIRE(SkillDb::parse(fileText(RPGLITE_ASSET_DIR "/data/skills.txt"), skills, errors));
    ResourceDb resources;
    REQUIRE(ResourceDb::parse(fileText(RPGLITE_ASSET_DIR "/data/resources.txt"), resources, errors));
    CreatureDb creatures;
    REQUIRE(CreatureDb::parse(fileText(RPGLITE_ASSET_DIR "/data/creatures.txt"), creatures, errors));
    WeaponDb weapons;
    REQUIRE(WeaponDb::parse(fileText(RPGLITE_ASSET_DIR "/data/weapons.txt"), weapons, errors));
    ForgeDb forge;
    REQUIRE(ForgeDb::parse(fileText(RPGLITE_ASSET_DIR "/data/forging.txt"), forge, errors));
    const CharacterDb& characters = realCharacters();

    std::set<std::string> classes, finishers, groups, roles, categories;
    for (int c = 1; c <= static_cast<int>(kLastWeaponClass); ++c) classes.insert(std::string(weaponClassName(static_cast<WeaponClass>(c))));
    for (const Moveset& m : weapons.movesets()) {
        for (const AttackDef& a : m.attacks) {
            if (!a.finisher.empty()) finishers.insert(guideSubject(a.finisher));
        }
    }
    for (const SkillDef& s : skills.skills()) groups.insert(guideSubject(s.group));
    for (const OutfitDef* r : characters.roles()) roles.insert(r->id);
    for (int c = 0; c <= static_cast<int>(kLastCategory); ++c) categories.insert(std::string(categoryName(static_cast<ItemCategory>(c))));
    std::set<std::string> slots;  // equipment slots (game/equipment)
    for (int i = 0; i < kEquipSlots; ++i) slots.insert(std::string(equipSlotName(static_cast<EquipSlot>(i))));
    const std::set<std::string> stations = {"hand", "workbench", "campfire", "furnace", "anvil"};
    const auto known = [&](const GuideCondition& c) -> bool {
        const std::string& s = c.subject;
        if (s.empty()) return true;
        const bool item = items.find(s) != nullptr;
        switch (c.kind) {
            case GuideEventKind::Obtain: return item || categories.contains(s) || classes.contains(s);
            case GuideEventKind::Hold: return item || categories.contains(s) || classes.contains(s);
            case GuideEventKind::Gather: return resources.find(s) || skills.find(s);
            case GuideEventKind::Skill: return skills.find(s) || groups.contains(s);
            case GuideEventKind::Craft: return item || stations.contains(s);
            case GuideEventKind::Forge: return item || classes.contains(s) || slots.contains(s) || categories.contains(s);
            case GuideEventKind::Equip: return (item && items.find(s)->equip.wearable()) || slots.contains(s) || s == "armor" || s == "accessory";
            case GuideEventKind::Learn: return forge.technique(s) || s == "trick" || s == "book";
            case GuideEventKind::Place: return stations.contains(s) && s != "hand";
            case GuideEventKind::Finisher: return finishers.contains(s) || classes.contains(s) || s == "unarmed";
            case GuideEventKind::Kill: return creatures.find(s) || s == "animal" || s == "monster";
            case GuideEventKind::Enter: return s == "hut" || s == "village" || s == "town";
            case GuideEventKind::Talk: return roles.contains(s);
            case GuideEventKind::Trade: return s == "buy" || s == "sell";
            case GuideEventKind::Eat: return item && items.find(s)->food.edible();
            case GuideEventKind::Open:
                return s == "inventory" || s == "skills" || s == "chest" || s == "crafting" || s == "trade" || s == "forge";
            default: return false;  // the rest take no subject
        }
    };
    for (const GuideChapter& chapter : db.chapters()) {
        INFO(chapter.id);
        CHECK_FALSE(chapter.entries.empty());
    }
    for (const GuideEntry& e : db.entries()) {
        INFO(e.id);
        if (!e.icon.empty()) CHECK(items.find(e.icon));
        CHECK_FALSE(e.text.empty());
        if (!e.start) CHECK_FALSE(e.hints.empty());  // a locked entry always says how to find it
        for (const GuideCondition& c : e.unlocks) {
            INFO(guideEventName(c.kind), " ", c.subject);
            CHECK(known(c));
        }
    }
}

// --- unlocking ----------------------------------------------------------------------------------

TEST_CASE("guide: events unlock what they answer, once") {
    const GuideDb db = parseGuide(kSmallGuide);
    Guide guide;
    CHECK(ids(guide.notify(db, {GuideEventKind::Start})) == std::vector<std::string>{"walk"});
    CHECK(guide.notify(db, {GuideEventKind::Start}).empty());  // already unlocked
    CHECK(guide.unlocked("walk"));
    CHECK(guide.unread("walk"));

    // The alt answers too: a resource's skill.
    CHECK(guide.notify(db, {GuideEventKind::Gather, "pine", "mining"}).empty());
    CHECK(ids(guide.notify(db, {GuideEventKind::Gather, "pine", "woodcutting"})) == std::vector<std::string>{"axe"});
    CHECK(guide.notify(db, {GuideEventKind::Obtain, "log", "material"}).empty());  // its other condition: no repeat

    // Values must be reached.
    CHECK(guide.notify(db, {GuideEventKind::Skill, "mining", "gathering", 9}).empty());
    CHECK(ids(guide.notify(db, {GuideEventKind::Skill, "mining", "gathering", 12})) == std::vector<std::string>{"miner"});
    CHECK(guide.notify(db, {GuideEventKind::Forge, "iron_sword", "sword", 3}).empty());
    CHECK(ids(guide.notify(db, {GuideEventKind::Forge, "iron_sword", "sword", 4})) == std::vector<std::string>{"legend"});
}

TEST_CASE("guide: putting armor on and forging it (game/equipment)") {
    const GuideDb db = parseGuide(R"(
chapter armor Armor
entry chest
  title Chest armor
  unlock equip chest
entry trinket
  title Trinkets
  unlock equip accessory
entry plate
  title Forged plate
  unlock forge armor
entry fine_helm
  title A fine helm
  unlock forge head 1
)");
    Guide guide;
    // Equip: the item, alt its slot, also armor or accessory.
    GuideEvent helmet{GuideEventKind::Equip, "iron_helmet", "head"};
    helmet.also = "armor";
    CHECK(guide.notify(db, helmet).empty());
    GuideEvent cuirass{GuideEventKind::Equip, "iron_cuirass", "chest"};
    cuirass.also = "armor";
    CHECK(ids(guide.notify(db, cuirass)) == std::vector<std::string>{"chest"});
    GuideEvent ring{GuideEventKind::Equip, "silver_ring", "ring"};
    ring.also = "accessory";
    CHECK(ids(guide.notify(db, ring)) == std::vector<std::string>{"trinket"});
    // Forge: armor answers to its slot and its category, weapons don't.
    GuideEvent sword{GuideEventKind::Forge, "iron_sword", "sword", 2};
    sword.also = "weapon";
    CHECK(guide.notify(db, sword).empty());
    GuideEvent common{GuideEventKind::Forge, "iron_helmet", "head", 0};
    common.also = "armor";
    CHECK(ids(guide.notify(db, common)) == std::vector<std::string>{"plate"});
    GuideEvent fine = common;
    fine.value = 1;
    CHECK(ids(guide.notify(db, fine)) == std::vector<std::string>{"fine_helm"});
    CHECK(parseGuideEvent("equip") == GuideEventKind::Equip);
    CHECK(guideEventName(GuideEventKind::Equip) == "equip");
}

TEST_CASE("guide: counted conditions count matching events and their amounts") {
    const GuideDb db = parseGuide(kSmallGuide);
    Guide guide;
    CHECK(guide.notify(db, {GuideEventKind::Kill, "wolf", "animal"}).empty());
    CHECK(guide.notify(db, {GuideEventKind::Kill, "boar", "animal"}).empty());  // not a wolf
    CHECK(guide.counted("wolves", 0) == 1);
    CHECK(guide.notify(db, {GuideEventKind::Kill, "wolf", "animal"}).empty());
    CHECK(ids(guide.notify(db, {GuideEventKind::Kill, "wolf", "animal"})) == std::vector<std::string>{"wolves"});
    CHECK(guide.counted("wolves", 0) == 0);  // done: the count goes
    CHECK(guide.state().counts.empty());

    // Amounts add up (items obtained in a stack).
    const GuideDb logs = parseGuide("chapter c C\nentry pile\n  title Pile\n  unlock obtain log x10\n");
    Guide g2;
    CHECK(g2.notify(logs, {GuideEventKind::Obtain, "log", "material", 0, 6}).empty());
    CHECK(ids(g2.notify(logs, {GuideEventKind::Obtain, "log", "material", 0, 5})) == std::vector<std::string>{"pile"});
}

TEST_CASE("guide: reading, progress and the unread dot") {
    const GuideDb db = parseGuide(kSmallGuide);
    Guide guide;
    CHECK_FALSE(guide.anyUnread(db));
    guide.notify(db, {GuideEventKind::Start});
    guide.notify(db, {GuideEventKind::Obtain, "log", "material", 0, 1});
    CHECK(guide.anyUnread(db));
    CHECK(guide.progress(db, 0).unlocked == 2);
    CHECK(guide.progress(db, 0).total == 2);
    CHECK(guide.progress(db, 1).unlocked == 0);
    CHECK(guide.progress(db).unread == 2);
    guide.markRead("walk");
    guide.markRead("axe");
    CHECK_FALSE(guide.anyUnread(db));
    CHECK(guide.unlocked("axe"));
    guide.markRead("wolves");  // locked: nothing happens
    CHECK_FALSE(guide.unlocked("wolves"));
    CHECK(guide.unlock("wolves"));
    CHECK_FALSE(guide.unlock("wolves"));
    CHECK(guide.unread("wolves"));
}

TEST_CASE("guide: finisher names become subjects") {
    CHECK(guideSubject("Cyclone Slash") == "cyclone_slash");
    CHECK(guideSubject("Home Run") == "home_run");
    CHECK(guideSubject("  Odd -  Name ") == "odd_name");
}

// --- saving -------------------------------------------------------------------------------------

TEST_CASE("guide: the [guide] section round-trips, and older saves load with an empty guide") {
    SaveGame game;
    game.seed = 7;
    game.guide.entries = {{"moving", true}, {"felling", false}, {"entry_from_the_future", true}};
    game.guide.counts = {{"wolves:0", 2}, {"regrowth:0", 17}};
    const std::string text = formatSave(game);
    CHECK(text.find("[guide]") != std::string::npos);
    SaveGame back;
    std::string error;
    REQUIRE(parseSave(text, back, error));
    CHECK(back.guide == game.guide);

    // A save from before the guide: no section, nothing unlocked.
    std::string old = text.substr(0, text.find("[guide]")) + "end\n";
    SaveGame older;
    REQUIRE(parseSave(old, older, error));
    CHECK(older.guide.entries.empty());
}

TEST_CASE("character: every race's look round-trips through a save, equipment aside") {
    const CharacterDb& db = realCharacters();
    std::uint32_t seed = 3;
    for (const RaceDef& race : db.races()) {
        Appearance look = defaultAppearance(db, race.id, "adventurer");
        look = randomLook(db, look, seed++);
        INFO(look.race);
        SaveGame game;
        game.seed = 1;
        SavedPlayer p;
        p.look = look;
        game.player = p;
        SaveGame back;
        std::string error;
        REQUIRE(parseSave(formatSave(game), back, error));
        REQUIRE(back.player);
        const Appearance& b = back.player->look;
        CHECK(b.race == look.race);
        CHECK(b.outfit == look.outfit);
        CHECK(b.hairStyle == look.hairStyle);
        CHECK(b.hairColor == look.hairColor);
        CHECK(b.skin == look.skin);
        CHECK(b.eyes == look.eyes);
        CHECK(b.variation == look.variation);
        CHECK(b.features == look.features);
    }
}

// --- the character editor's rules ---------------------------------------------------------------

TEST_CASE("character: the rows follow the race, and every choice is one the race allows") {
    const CharacterDb& db = realCharacters();
    for (const RaceDef& race : db.races()) {
        INFO(race.id);
        const Appearance look = defaultAppearance(db, race.id, "adventurer");
        const std::vector<LookRow> rows = lookRows(db, look);
        REQUIRE(rows.size() >= 6);
        CHECK(rows[0].field == LookField::Race);
        for (const LookRow& row : rows) {
            INFO(row.label);
            const std::vector<std::string> choices = lookChoices(db, look, row);
            CHECK_FALSE(choices.empty());
            CHECK(lookChoice(db, look, row) >= 0);  // the default look is one of them
            CHECK_FALSE(lookValueName(db, look, row).empty());
        }
        CHECK(lookChoices(db, look, rows[2]).size() == (race.hairStyles.empty() ? db.hairStyles().size() : race.hairStyles.size()));
    }
    // Dwarves may go without their beard: an optional feature gets a row.
    const Appearance dwarf = defaultAppearance(db, "dwarf", "warrior");
    const std::vector<LookRow> rows = lookRows(db, dwarf);
    REQUIRE(rows.size() == 7);
    CHECK(rows[6].label == "Beard");
    CHECK(lookValueName(db, dwarf, rows[6]) == "Yes");
    const Appearance shaved = stepLook(db, dwarf, rows[6], 1);
    CHECK(lookValueName(db, shaved, rows[6]) == "No");
    CHECK(shaved.features != dwarf.features);
}

TEST_CASE("character: stepping wraps around, and changing the race keeps what the new race allows") {
    const CharacterDb& db = realCharacters();
    Appearance look = defaultAppearance(db, "human", "mage");
    look.equipment[static_cast<std::size_t>(Slot::Head)] = OutfitPiece{PieceKind::Helmet, {}, {}, {}, 1.0f, 1.0f};
    look.variation = 0;
    const std::vector<LookRow> rows = lookRows(db, look);
    // Wrapping: back from the first race is the last.
    CHECK(stepLook(db, look, rows[0], -1).race == db.races().back().id);
    Appearance around = look;
    for (std::size_t i = 0; i < db.races().size(); ++i) around = stepLook(db, around, lookRows(db, around)[0], 1);
    CHECK(around.race == look.race);

    // Human with braids and silver hair -> dwarf (braids and silver allowed) keeps them.
    look.hairStyle = "braids";
    look.hairColor = "hair_silver";
    Appearance dwarf = look;
    dwarf.race = "dwarf";
    dwarf = conformLook(db, dwarf, true);
    CHECK(dwarf.hairStyle == "braids");
    CHECK(dwarf.hairColor == "hair_silver");
    CHECK(dwarf.outfit == "mage");  // the class stays
    CHECK(dwarf.equipment[static_cast<std::size_t>(Slot::Head)].has_value());  // equipment untouched
    // ...and an elf (no silver-free list issue, but no 'short' hair) takes its first allowed.
    Appearance elf = look;
    elf.hairStyle = "short";
    elf.race = "elf";
    elf = conformLook(db, elf, true);
    const RaceDef* elfDef = db.race("elf");
    REQUIRE(elfDef);
    CHECK(elf.hairStyle == elfDef->hairStyles.front());
    CHECK(std::find(elfDef->skins.begin(), elfDef->skins.end(), elf.skin) != elfDef->skins.end());
    CHECK(std::find(elfDef->eyes.begin(), elfDef->eyes.end(), elf.eyes) != elfDef->eyes.end());

    // A villager role as the outfit isn't a class choice: a step lands on the first class.
    Appearance role = defaultAppearance(db, "human", "farmer");
    const LookRow outfitRow = lookRows(db, role)[1];
    CHECK(lookChoice(db, role, outfitRow) == -1);
    CHECK(stepLook(db, role, outfitRow, 1).outfit == db.classes().front()->id);
}

TEST_CASE("character: random looks stay within the race and class, and every race's look builds") {
    const CharacterDb& db = realCharacters();
    const Appearance base = defaultAppearance(db, "human", "ranger");
    std::set<std::string> races;
    for (std::uint32_t seed = 0; seed < 60; ++seed) {
        const Appearance look = randomLook(db, base, engine::hash32(seed));
        races.insert(look.race);
        CHECK(look.outfit == "ranger");
        for (const LookRow& row : lookRows(db, look)) {
            INFO(look.race, " ", row.label);
            CHECK(lookChoice(db, look, row) >= 0);
        }
        CHECK(randomLook(db, base, engine::hash32(seed)).hairColor == look.hairColor);  // pure
    }
    CHECK(races.size() >= db.races().size() - 2);
    for (const RaceDef& race : db.races()) {
        INFO(race.id);
        const CharacterBuild build = buildCharacter(db, randomLook(db, defaultAppearance(db, race.id, "adventurer"), 99u), {});
        CHECK_FALSE(build.mesh.vertices.empty());
    }
}

TEST_CASE("character: display names") {
    CHECK(hairColorName("hair_silver") == "Silver");
    CHECK(colorName(Pal::PeachLight) == "Peach light");
    CHECK(colorName(Pal::Black) == "Black");
}

// --- the windows' layouts -----------------------------------------------------------------------

TEST_CASE("guide window: the layout fits the screen, and the page wraps and scrolls") {
    const GuideDb& db = realGuide();
    for (const auto& [w, h] : {std::pair{1600, 900}, std::pair{1920, 1080}, std::pair{1280, 720}, std::pair{1024, 640}}) {
        INFO(w, "x", h);
        const ui::Canvas canvas = ui::Canvas::forWindow(w, h);
        const GuideScreen::Layout l = GuideScreen::layout(canvas, db);
        CHECK(l.panel.x >= 0.0f);
        CHECK(l.panel.y >= 0.0f);
        CHECK(l.panel.right() <= static_cast<float>(w));
        CHECK(l.panel.bottom() <= static_cast<float>(h));
        CHECK(l.page.w >= canvas.px(120.0f));
        REQUIRE(l.chapterRows.size() == db.chapters().size());
        CHECK(l.chapterRows.back().bottom() <= l.chapters.bottom() + 0.5f);
        CHECK(l.entries.right() <= l.page.x);
    }
    // A locked entry's page: the hints; unlocked: the text and tips.
    const GuideEntry* felling = db.find("felling");
    REQUIRE(felling);
    Guide guide;
    std::vector<GuideScreen::PageLine> lines = GuideScreen::pageLines(db, guide, *felling, 200);
    REQUIRE(lines.size() >= 2);
    CHECK(lines.front().text.find("haven't found") != std::string::npos);
    guide.unlock("felling");
    lines = GuideScreen::pageLines(db, guide, *felling, 200);
    CHECK(std::any_of(lines.begin(), lines.end(), [](const auto& l) { return l.text.starts_with("Tip:"); }));
    for (const GuideScreen::PageLine& line : lines) CHECK(engine::lineWidth(engine::builtinFont(), line.text) <= 200);
    // Scrolling: nothing when it fits, the rest when it doesn't.
    CHECK(GuideScreen::maxPageScroll(lines, 1000) == 0);
    const int tight = GuideScreen::maxPageScroll(lines, 3 * engine::builtinFont().lineHeight);
    CHECK(tight > 0);
    CHECK(tight < static_cast<int>(lines.size()));
}

TEST_CASE("character editor: the layout fits, rows and buttons don't overlap the stage") {
    for (const auto& [w, h] : {std::pair{1600, 900}, std::pair{1920, 1080}, std::pair{1280, 720}}) {
        INFO(w, "x", h);
        const ui::Canvas canvas = ui::Canvas::forWindow(w, h);
        const CharacterEditor::Layout l = CharacterEditor::layout(canvas, 7);
        CHECK(l.panel.right() <= static_cast<float>(w));
        CHECK(l.panel.bottom() <= static_cast<float>(h));
        CHECK(l.stage.w >= canvas.px(140.0f));
        REQUIRE(l.rows.size() == 7);
        CHECK(l.rows.back().rect.bottom() < l.random.y);
        CHECK(l.apply.right() < l.stage.x);
        CHECK(l.rows.back().right.right() < l.stage.x);
        CHECK(l.stage.bottom() <= l.panel.bottom());
    }
}
