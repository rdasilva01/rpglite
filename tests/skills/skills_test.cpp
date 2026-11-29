#include <doctest/doctest.h>

#include <optional>
#include <string>
#include <vector>

#include "engine/core/file.h"
#include "game/items/items.h"
#include "game/skills/skills.h"

using namespace rpg;

namespace {

const char* kTestSkills = R"(
curve 10 2 5
skill chopping
  name Chopping
  group Gathering
  icon log
  desc Trees.
  gather 0.05
skill hitting
  name Hitting
  group Combat
  weapons sword axe unarmed
  rate 0.5
  damage 0.02
  curve 100 1.5
)";

SkillDb testSkills() {
    SkillDb db;
    std::vector<std::string> errors;
    REQUIRE(SkillDb::parse(kTestSkills, db, errors));
    return db;
}

}  // namespace

TEST_CASE("skills: the XP curve") {
    const XpCurve c{10.0f, 2.0f, 5};
    CHECK(c.toNext(1) == 10);
    CHECK(c.toNext(2) == 20);
    CHECK(c.toNext(4) == 80);
    CHECK(c.toNext(5) == 0);  // the max level
    CHECK(c.total(1) == 0);
    CHECK(c.total(2) == 10);
    CHECK(c.total(3) == 30);
    CHECK(c.total(5) == 150);
    CHECK(c.levelFor(0.0f) == 1);
    CHECK(c.levelFor(9.9f) == 1);
    CHECK(c.levelFor(10.0f) == 2);
    CHECK(c.levelFor(29.0f) == 2);
    CHECK(c.levelFor(30.0f) == 3);
    CHECK(c.levelFor(1e9f) == 5);
    // Every level of a long curve: total and levelFor agree at the boundaries.
    const XpCurve game{50.0f, 1.1f, 50};
    for (int level = 1; level <= 50; ++level) {
        CHECK(game.levelFor(static_cast<float>(game.total(level))) == level);
        if (level > 1) CHECK(game.levelFor(static_cast<float>(game.total(level)) - 0.5f) == level - 1);
        if (level + 1 < 50) CHECK(game.toNext(level + 1) >= game.toNext(level));
    }
}

TEST_CASE("skills: the data format, with errors per line") {
    const SkillDb db = testSkills();
    REQUIRE(db.size() == 2);
    const SkillDef* chop = db.find("chopping");
    REQUIRE(chop);
    CHECK(chop->name == "Chopping");
    CHECK(chop->group == "Gathering");
    CHECK(chop->icon == "log");
    CHECK(chop->description == "Trees.");
    CHECK(chop->gatherPerLevel == doctest::Approx(0.05f));
    CHECK(chop->curve.base == 10.0f);  // the shared curve
    CHECK(chop->curve.maxLevel == 5);
    const SkillDef* hit = db.find("hitting");
    REQUIRE(hit);
    CHECK(hit->curve.base == 100.0f);  // its own
    CHECK(hit->curve.maxLevel == 50);
    CHECK(hit->xpPerDamage == 0.5f);
    CHECK(db.forWeapon(WeaponClass::Sword) == hit);
    CHECK(db.forWeapon(WeaponClass::None) == hit);  // unarmed
    CHECK(db.forWeapon(WeaponClass::Bow) == nullptr);

    SkillDb bad;
    std::vector<std::string> errors;
    CHECK_FALSE(SkillDb::parse("name Orphan\nskill a\n  weapons club\n  curve 0 1\n  colour red\nskill b\n  weapons sword\n"
                               "skill c\n  weapons sword\nskill a\n",
                               bad, errors));
    REQUIRE(errors.size() == 6);
    CHECK(errors[0].find("line 1:") == 0);   // a key before any skill
    CHECK(errors[1].find("line 3:") == 0);   // no such weapon class
    CHECK(errors[2].find("line 4:") == 0);   // a bad curve
    CHECK(errors[3].find("line 5:") == 0);   // an unknown key
    CHECK(errors[4].find("line 10:") == 0);  // defined twice
    CHECK(errors[5].find("sword") != std::string::npos);  // one class trains two skills
}

TEST_CASE("skills: XP turns into levels, level-ups are reported, bonuses grow") {
    const SkillDb db = testSkills();
    PlayerSkills skills;
    CHECK(skills.level(db, "chopping") == 1);
    SkillGain g = skills.addXp(db, "chopping", 5.0f);
    CHECK_FALSE(g.leveledUp());
    CHECK(g.before == 1);
    CHECK(g.after == 1);
    g = skills.addXp(db, "chopping", 30.0f);  // 35 in all: past level 2 (10) and 3 (30)
    CHECK(g.leveledUp());
    CHECK(g.before == 1);
    CHECK(g.after == 3);
    CHECK(skills.xp("chopping") == 35.0f);
    const PlayerSkills::Progress p = skills.progress(db, "chopping");
    CHECK(p.level == 3);
    CHECK(p.into == 5);
    CHECK(p.needed == 40);
    CHECK(p.fraction() == doctest::Approx(0.125f));
    CHECK(skills.gatherScale(db, "chopping") == doctest::Approx(1.1f));  // 2 levels above 1, 5% each

    // Unknown skills and nothing at all change nothing.
    CHECK(skills.addXp(db, "juggling", 100.0f).xp == 0.0f);
    CHECK(skills.addXp(db, "chopping", 0.0f).xp == 0.0f);
    CHECK(skills.all().size() == 1);

    // The max level stops it, and its progress shows full.
    skills.addXp(db, "chopping", 1e6f);
    CHECK(skills.level(db, "chopping") == 5);
    CHECK(skills.progress(db, "chopping").needed == 0);
    CHECK(skills.progress(db, "chopping").fraction() == 1.0f);

    skills.setLevel(db, "hitting", 3);
    CHECK(skills.level(db, "hitting") == 3);
    CHECK(skills.progress(db, "hitting").into == 0);
    skills.setLevel(db, "hitting", 2, 0.5f);  // halfway through level 2 (150 to go)
    CHECK(skills.level(db, "hitting") == 2);
    CHECK(skills.progress(db, "hitting").into == 75);
    CHECK(skills.addXp(db, "hitting", 80.0f).leveledUp());
    skills.setLevel(db, "hitting", 3);
    CHECK(skills.damageScale(db, db.find("hitting")) == doctest::Approx(1.04f));
    CHECK(skills.damageScale(db, nullptr) == 1.0f);
}

TEST_CASE("skills: data/skills.txt parses, trains every weapon class, and its icons exist") {
    const std::optional<std::string> text = engine::readTextFile(RPGLITE_ASSET_DIR "/data/skills.txt");
    const std::optional<std::string> itemsText = engine::readTextFile(RPGLITE_ASSET_DIR "/data/items.txt");
    REQUIRE(text);
    REQUIRE(itemsText);
    SkillDb db;
    std::vector<std::string> errors;
    const bool ok = SkillDb::parse(*text, db, errors);
    for (const std::string& e : errors) INFO(e);
    REQUIRE(ok);
    ItemDb items;
    REQUIRE(ItemDb::parse(*itemsText, items, errors));
    CHECK(db.validate(items, errors));
    for (const char* id : {"woodcutting", "mining", "foraging", "melee", "archery", "magic"}) {
        INFO(id);
        REQUIRE(db.find(id));
        CHECK_FALSE(db.find(id)->name.empty());
        CHECK_FALSE(db.find(id)->group.empty());
        CHECK_FALSE(db.find(id)->icon.empty());
    }
    for (int w = 0; w <= static_cast<int>(kLastWeaponClass); ++w) {
        INFO(weaponClassName(static_cast<WeaponClass>(w)));
        CHECK(db.forWeapon(static_cast<WeaponClass>(w)) != nullptr);
    }
    CHECK(db.forWeapon(WeaponClass::Bow)->id == "archery");
    CHECK(db.forWeapon(WeaponClass::Staff)->id == "magic");
    CHECK(db.forWeapon(WeaponClass::Hammer)->id == "melee");
    // Bonuses stay small: at most a few percent a level.
    for (const SkillDef& s : db.skills()) {
        CHECK(s.damagePerLevel <= 0.05f);
        CHECK(s.gatherPerLevel <= 0.05f);
    }
}
