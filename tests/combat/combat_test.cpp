#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>
#include <optional>
#include <string>
#include <vector>

#include "engine/core/file.h"
#include "engine/gfx/particles.h"
#include "engine/math/scalar.h"
#include "game/combat/attack.h"
#include "game/combat/combat.h"
#include "game/combat/damage.h"
#include "game/combat/projectiles.h"
#include "game/combat/weapon_models.h"
#include "game/combat/weapons.h"
#include "game/creatures/creatures.h"
#include "game/forging/forge_data.h"
#include "game/forging/forge_piece.h"
#include "game/items/items.h"
#include "game/player/player_controller.h"
#include "game/player/vitals.h"

using namespace rpg;
using engine::Vec2;
using engine::Vec3;

namespace {

constexpr float kDt = 1.0f / 60.0f;

// Small movesets for the rules, so tuning the game's data doesn't break these tests. The
// sword's combos are LLL, LLH and HHH; HHL and LHL aren't.
const char* kTestWeapons = R"(
moveset sword
  grip -90 0 0
attack a
  chain L
  timing 100 100 200
  combo 50 300
  arc 60 2
  stamina 10
  knockback 0.5
  key 0 arm_r 0 0 0
  key 0.5 arm_r 90 0 0
attack b
  chain LL
  timing 100 100 200
  combo 50 300
  thrust 3 0.3 2
  damage 2
  knockback 0.5
attack guard
  input guard
  timing 50 0 100
  hold
  guard 0.75 200
attack c
  chain H
  timing 150 100 250
  combo 50 300
  arc 90 2
  damage 1.5
  stamina 15
attack hh
  chain HH
  timing 150 100 250
  combo 50 300
  arc 90 2
attack lh
  chain LH
  timing 120 100 200
  combo 50 300
  arc 60 2
attack hl
  chain HL
  timing 100 100 200
  combo 50 300
  arc 60 2
attack lll
  chain LLL
  finisher Triple Cut
  timing 100 120 300
  combo 50 300
  arc 180 2.5
  damage 3
  stamina 30
  launch 3
attack rising_cleave
  chain LLH
  timing 150 120 300
  combo 50 300
  arc 45 2.5
  damage 3
attack hhh
  chain HHH
  finisher Skyfall
  timing 200 120 350
  combo 50 300
  slam 2 1
  damage 4

moveset axe
attack heavy
  input primary
  timing 100 100 100
  charge 500 2 1.5
  slam 2 1
  armored

moveset dodge
attack roll
  input primary
  timing 30 300 100
  lunge 4
  iframes 0 300
  stamina 20

moveset bow
  hand left
  aim
attack shot
  input primary
  timing 200 20 100
  charge 500 2 1
  shoot arrow

moveset staff
attack bolt
  chain L
  timing 50 20 100
  combo 50 300
  shoot bolt
  mana 30
attack bolt2
  chain LL
  timing 50 20 100
  combo 50 300
  shoot bolt
  mana 5
attack volley
  chain LLL
  timing 50 20 100
  shoot bolt
  shots 3 40
  mana 5

projectile arrow
  speed 10 30
  gravity 10
  radius 0.1
  life 5
  stick 2
  ammo arrow

projectile bolt
  look bolt
  speed 20
  radius 0.2
  life 2
  homing 6
)";

const WeaponDb& testWeapons() {
    static const WeaponDb db = [] {
        WeaponDb out;
        std::vector<std::string> errors;
        WeaponDb::parse(kTestWeapons, out, errors);
        for (const std::string& e : errors) MESSAGE(e);
        return out;
    }();
    return db;
}

const char* kDummySpecies = R"(
creature dummy
  spine 0.44x0.44 0.3 0.5x0.5 0.3 0.42x0.44 0.16/30 0.3x0.3
  legs at=0 length=0.17,0.17 thick=0.09,0.06,0.05
  legs at=2 length=0.17,0.17 thick=0.09,0.06,0.05
  temper passive
  speed 1 2
  health 500
  group herd 5
)";

const CreatureDb& dummyDb() {
    static const CreatureDb db = [] {
        CreatureDb out;
        std::vector<std::string> errors;
        CreatureDb::parse(kDummySpecies, out, errors);
        for (const std::string& e : errors) MESSAGE(e);
        return out;
    }();
    return db;
}

const GroundFn kFlat = [](float, float) { return 0.0f; };

// Dummies standing at these spots (ids 1, 2, ...).
void spawnDummies(Creatures& cs, const std::vector<Vec2>& spots) {
    SpawnGroup g;
    g.id = 0x80;
    g.species = 0;
    g.home = spots.empty() ? Vec2{} : spots.front();
    for (std::size_t i = 0; i < spots.size(); ++i) {
        SpawnMember m;
        m.id = static_cast<std::uint64_t>(i) + 1;
        m.position = spots[i];
        g.members.push_back(m);
    }
    cs.spawnGroup(g, dummyDb(), kFlat);
}

ItemDef weaponItem(WeaponClass weapon, float damage) {
    ItemDef item;
    item.id = "test_weapon";
    item.category = ItemCategory::Weapon;
    item.weapon = weapon;
    item.damage = damage;
    return item;
}

// Runs the runner for `seconds` with fixed buttons (presses only on the first tick).
void run(ActionRunner& r, float seconds, ActionButtons buttons, const Moveset& set, std::vector<ActionEvent>& events,
         const Moveset* dodge = nullptr) {
    const int ticks = static_cast<int>(std::lround(seconds / kDt));
    for (int i = 0; i < ticks; ++i) {
        r.tick(kDt, buttons, set, dodge, 1.0f, {}, events);
        buttons.primaryPressed = buttons.secondaryPressed = buttons.dodgePressed = false;
    }
}

bool has(const std::vector<ActionEvent>& events, ActionEvent::Kind kind, int attack) {
    return std::any_of(events.begin(), events.end(),
                       [&](const ActionEvent& e) { return e.kind == kind && e.attack == attack; });
}

int attackIndex(const Moveset& set, std::string_view name) {
    const int i = set.find(name);
    REQUIRE(i >= 0);
    return i;
}

// Gives the inputs of `inputs` ('L', 'H') one at a time, each as soon as it counts (the
// attack before it is striking, or over), like a player clicking in rhythm, and runs until
// everything is over (the combo window closed too). The names of the attacks started, in order.
std::vector<std::string> play(const Moveset& set, std::string_view inputs, ActionRunner& r,
                              const ActionGate& gate = {}) {
    std::vector<std::string> started;
    std::vector<ActionEvent> events;
    std::size_t next = 0;
    for (int tick = 0; tick < 1200; ++tick) {
        ActionButtons b;
        const ActionPhase p = r.phase();
        const bool counts = !r.busy() || ((p == ActionPhase::Active || p == ActionPhase::Recovery) && r.queued() < 0);
        if (next < inputs.size() && counts) {
            (inputs[next] == 'H' ? b.secondaryPressed : b.primaryPressed) = true;
            ++next;
        }
        events.clear();
        r.tick(kDt, b, set, nullptr, 1.0f, gate, events);
        for (const ActionEvent& e : events) {
            if (e.kind == ActionEvent::Kind::Start) started.push_back(set.attacks[static_cast<std::size_t>(e.attack)].name);
        }
        if (next >= inputs.size() && !r.busy() && r.chain().empty()) break;  // the window closed too
    }
    return started;
}

using Names = std::vector<std::string>;

struct Arena {
    Creatures creatures;
    PlayerController player;
    PlayerCombat combat;
    CombatWorld world;
    CombatEvents events;
    ItemDef item;

    explicit Arena(WeaponClass weapon, std::vector<Vec2> dummies = {}, float damage = 10.0f) {
        item = weaponItem(weapon, damage);
        combat.setWeapons(&testWeapons());
        combat.equip(&item);
        player.place({0.0f, 0.0f, 0.0f}, 0.0f);  // facing -Z
        spawnDummies(creatures, dummies);
        world.creatures = &creatures;
        world.ground = kFlat;
    }
    void tick(ActionButtons buttons = {}, float seconds = kDt) {
        const int ticks = std::max(1, static_cast<int>(std::lround(seconds / kDt)));
        for (int i = 0; i < ticks; ++i) {
            CombatInput in;
            in.buttons = buttons;
            player.beginTick();
            combat.tick(kDt, in, player, world, events);
            player.move({}, 0.0f, kDt, kFlat, {});
            player.tickStatus(kDt);
            buttons.primaryPressed = buttons.secondaryPressed = buttons.dodgePressed = false;
        }
    }
    float health(std::uint64_t id) const { return creatures.find(id)->health; }
};

ActionButtons press() {
    ActionButtons b;
    b.primaryPressed = b.primaryDown = true;
    return b;
}

}  // namespace

// --- data ---------------------------------------------------------------------------------------

TEST_CASE("weapons: the data file parses, with a moveset for every class and ammo that exists") {
    const std::optional<std::string> text = engine::readTextFile(RPGLITE_ASSET_DIR "/data/weapons.txt");
    REQUIRE(text);
    WeaponDb db;
    std::vector<std::string> errors;
    const bool ok = WeaponDb::parse(*text, db, errors);
    for (const std::string& e : errors) MESSAGE(e);
    REQUIRE(ok);
    for (const char* name : {"sword", "axe", "spear", "dagger", "hammer", "bow", "staff", "pickaxe", "unarmed", "dodge"}) {
        INFO(name);
        const Moveset* m = db.moveset(name);
        REQUIRE(m);
        CHECK(m->first(AttackInput::Primary) >= 0);
        for (const AttackDef& a : m->attacks) {
            CHECK(a.total() > 0.0f);
            CHECK_FALSE(a.pose.empty());
        }
    }
    CHECK(db.forWeapon(WeaponClass::None) == db.moveset("unarmed"));
    CHECK(db.forWeapon(WeaponClass::Bow)->aim);
    CHECK(db.forWeapon(WeaponClass::Bow)->hand == Hand::Left);
    CHECK_FALSE(db.forWeapon(WeaponClass::Bow)->hasChains());
    // The sword's guard is on F, and its LLL finisher is a thrust.
    const Moveset& sword = *db.moveset("sword");
    REQUIRE(sword.first(AttackInput::Guard) >= 0);
    CHECK(sword.attacks[static_cast<std::size_t>(sword.first(AttackInput::Guard))].guard > 0.0f);
    REQUIRE(sword.step("LLL") >= 0);
    CHECK(sword.attacks[static_cast<std::size_t>(sword.step("LLL"))].shape.kind == HitShape::Kind::Thrust);

    // Every projectile's ammo is a real item, and every weapon item has a moveset.
    const std::optional<std::string> itemsText = engine::readTextFile(RPGLITE_ASSET_DIR "/data/items.txt");
    REQUIRE(itemsText);
    ItemDb items;
    std::vector<std::string> itemErrors;
    REQUIRE(ItemDb::parse(*itemsText, items, itemErrors));
    for (const ProjectileDef& p : db.projectiles()) {
        if (!p.ammo.empty()) CHECK(items.find(p.ammo));
    }
    for (const ItemDef& item : items.items()) {
        if (item.weapon == WeaponClass::None) continue;
        CHECK(db.moveset(weaponClassName(item.weapon)));
        CHECK(item.damage > 0.0f);
    }
}

TEST_CASE("weapons: every melee class and the staff chain light and heavy steps into their own combos") {
    const std::optional<std::string> text = engine::readTextFile(RPGLITE_ASSET_DIR "/data/weapons.txt");
    REQUIRE(text);
    WeaponDb db;
    std::vector<std::string> errors;
    REQUIRE(WeaponDb::parse(*text, db, errors));
    // Which three-input sequences finish a combo, per class.
    const std::vector<std::pair<const char*, Names>> tables = {
        {"sword", {"LLL", "LLH", "HHH"}},   {"axe", {"LLL", "LLH", "HHH"}},     {"spear", {"LLL", "LHH", "HHH"}},
        {"dagger", {"LLL", "LLH", "HLL"}},  {"hammer", {"LLL", "HHL", "HHH"}},  {"pickaxe", {"LLL", "LLH", "HHH"}},
        {"unarmed", {"LLL", "LLH", "HHH"}}, {"staff", {"LLL", "LLH", "HHH"}},
    };
    for (const auto& [name, combos] : tables) {
        INFO(name);
        const Moveset* m = db.moveset(name);
        REQUIRE(m);
        // Every one- and two-input step exists: a chain can go anywhere for two hits.
        for (const char* step : {"L", "H", "LL", "LH", "HL", "HH"}) {
            INFO(step);
            CHECK(m->step(step) >= 0);
        }
        Names defined = m->combos();
        std::sort(defined.begin(), defined.end());
        Names wanted = combos;
        std::sort(wanted.begin(), wanted.end());
        CHECK(defined == wanted);
        for (const std::string& combo : combos) {
            INFO(combo);
            const AttackDef& f = m->attacks[static_cast<std::size_t>(m->step(combo))];
            CHECK_FALSE(f.finisher.empty());
            // A finisher is clearly stronger than the step before it: more damage, a bigger
            // reach or more of them hit, and more hit-stop or shake.
            const AttackDef& before = m->attacks[static_cast<std::size_t>(m->step(combo.substr(0, 2)))];
            const float reach = [](const AttackDef& a) {
                return a.shape.kind == HitShape::Kind::Arc ? a.shape.reach * (0.5f + a.shape.angle) : a.shape.reach;
            }(f);
            const float reachBefore = [](const AttackDef& a) {
                return a.shape.kind == HitShape::Kind::Arc ? a.shape.reach * (0.5f + a.shape.angle) : a.shape.reach;
            }(before);
            CHECK((f.damage * static_cast<float>(f.shots) > before.damage * static_cast<float>(before.shots) ||
                   reach > reachBefore));
            CHECK(f.damage * static_cast<float>(f.shots) >= before.damage * static_cast<float>(before.shots));
            CHECK((f.shake > 0.0f || f.hitstop > 0.0f || f.launch > 0.0f));
        }
        for (const AttackDef& a : m->attacks) {
            INFO(a.name);
            // Heavy steps commit more than light ones at the same place.
            if (a.chain.empty() || a.chain.back() != kHeavy) continue;
            std::string light = a.chain;
            light.back() = kLight;
            const int l = m->step(light);
            if (l < 0 || a.isFinisher() || m->attacks[static_cast<std::size_t>(l)].isFinisher()) continue;
            CHECK(a.windup + a.chargeTime >= m->attacks[static_cast<std::size_t>(l)].windup);
        }
    }
    // Not every mix is a combo: the sword's HHL isn't, the dagger favors light chains and the
    // hammer heavy ones.
    CHECK(db.moveset("sword")->step("HHL") < 0);
    CHECK(db.moveset("dagger")->step("HHH") < 0);
    CHECK(db.moveset("hammer")->step("HHH") >= 0);
    CHECK(db.moveset("staff")->attacks[static_cast<std::size_t>(db.moveset("staff")->step("LLL"))].shots >= 3);
    // The guard is on F for the one-handed classes and bare hands.
    for (const char* name : {"sword", "axe", "spear", "dagger", "unarmed"}) {
        INFO(name);
        CHECK(db.moveset(name)->first(AttackInput::Guard) >= 0);
    }
}

TEST_CASE("weapons: chains, finishers and squash keys parse, and bad ones report their lines") {
    const WeaponDb& db = testWeapons();
    const Moveset& sword = *db.moveset("sword");
    CHECK(sword.hasChains());
    CHECK(sword.step("L") == sword.find("a"));
    CHECK(sword.attacks[static_cast<std::size_t>(sword.step("H"))].input == AttackInput::Secondary);
    CHECK(sword.attacks[static_cast<std::size_t>(sword.step("LH"))].input == AttackInput::Secondary);
    CHECK(sword.attacks[static_cast<std::size_t>(sword.step("HL"))].input == AttackInput::Primary);
    CHECK(sword.attacks[static_cast<std::size_t>(sword.find("guard"))].input == AttackInput::Guard);
    CHECK(sword.combos() == Names{"LLL", "LLH", "HHH"});
    CHECK(sword.attacks[static_cast<std::size_t>(sword.step("LLL"))].finisher == "Triple Cut");
    CHECK(sword.attacks[static_cast<std::size_t>(sword.step("LLH"))].finisher == "Rising Cleave");  // from its name
    CHECK(sword.attacks[static_cast<std::size_t>(sword.step("LLL"))].launch == doctest::Approx(3.0f));
    CHECK(sword.step("HHL") < 0);
    CHECK(sword.step("") < 0);
    const Moveset& staff = *db.moveset("staff");
    CHECK(staff.attacks[static_cast<std::size_t>(staff.step("LLL"))].shots == 3);
    CHECK(staff.attacks[static_cast<std::size_t>(staff.step("LLL"))].spread == doctest::Approx(engine::radians(40.0f)));

    const char* text = R"(moveset sword
attack a
  chain L
  key 0.5 squash 1.1 0.9 1.1
attack b
  chain LX
attack c
  chain HLL
attack d
  chain LL
  finisher Too Soon
attack e
  chain L
attack f
  chain LH
  input primary
attack g
  key 0.5 squash 0 1 1
)";
    WeaponDb bad;
    std::vector<std::string> errors;
    CHECK_FALSE(WeaponDb::parse(text, bad, errors));
    const auto mentions = [&](const char* line) {
        return std::any_of(errors.begin(), errors.end(), [&](const std::string& e) { return e.rfind(line, 0) == 0; });
    };
    CHECK_FALSE(mentions("line 4:"));  // squash is a bone
    CHECK(mentions("line 6:"));        // not L or H
    CHECK(mentions("line 7:"));        // HLL without H and HL before it
    CHECK(mentions("line 9:"));        // a finisher name on two steps
    CHECK(mentions("line 13:"));       // L twice
    CHECK(mentions("line 16:"));       // a chain step's input comes from its chain
    CHECK(mentions("line 18:"));       // squash factors must be above 0.2
    const PoseTrack* squash = findTrack(bad.moveset("sword")->attacks[0].pose, PoseBone::Squash);
    REQUIRE(squash);
    CHECK(squash->at(0.5f).y == doctest::Approx(0.9f));  // factors, not degrees
}

TEST_CASE("weapons: bad lines report their line numbers") {
    const char* text = R"(moveset sword
attack a
  timing 100 -5 200
  arc 200 2
  key 1.5 arm_r 0 0 0
  key 0.5 elbow 0 0 0
  next nowhere
  shoot nothing
  wobble 3
projectile p
  speed 0
grip 1 2 3
)";
    WeaponDb db;
    std::vector<std::string> errors;
    CHECK_FALSE(WeaponDb::parse(text, db, errors));
    const auto mentions = [&](const char* line) {
        return std::any_of(errors.begin(), errors.end(), [&](const std::string& e) { return e.rfind(line, 0) == 0; });
    };
    CHECK(mentions("line 3:"));   // negative timing
    CHECK(mentions("line 4:"));   // arc half-angle over 180
    CHECK(mentions("line 5:"));   // key time out of range
    CHECK(mentions("line 6:"));   // unknown bone
    CHECK(mentions("line 7:"));   // unknown next
    CHECK(mentions("line 8:"));   // unknown projectile
    CHECK(mentions("line 9:"));   // unknown key
    CHECK(mentions("line 11:"));  // speed 0
    CHECK(mentions("line 12:"));  // a moveset key inside a projectile
}

TEST_CASE("weapons: pose tracks ease between keys, run linear into linear keys, and hold at the ends") {
    PoseTrack t;
    t.bone = PoseBone::ArmR;
    t.keys = {{0.2f, {0.0f, 0.0f, 0.0f}, false}, {0.6f, {1.0f, 2.0f, 0.0f}, false}, {1.0f, {2.0f, 2.0f, 0.0f}, true}};
    CHECK(t.at(0.0f).x == doctest::Approx(0.0f));
    CHECK(t.at(0.4f).x == doctest::Approx(0.5f));   // the middle of an eased segment is halfway
    CHECK(t.at(0.25f).x < 0.125f);                  // ...but it starts slow
    CHECK(t.at(0.7f).x == doctest::Approx(1.25f));  // linear: a quarter of the way
    CHECK(t.at(1.5f).x == doctest::Approx(2.0f));
    // Degrees in the file, radians in memory.
    const Moveset& sword = *testWeapons().moveset("sword");
    CHECK(sword.grip.x == doctest::Approx(-engine::kPi * 0.5f));
    const PoseTrack* arm = findTrack(sword.attacks[0].pose, PoseBone::ArmR);
    REQUIRE(arm);
    CHECK(arm->at(0.5f).x == doctest::Approx(engine::kPi * 0.5f));
}

// --- the attack timeline ------------------------------------------------------------------------

TEST_CASE("attack timeline: windup, active and recovery by time, with start, release and end events") {
    const Moveset& set = *testWeapons().moveset("sword");
    ActionRunner r;
    std::vector<ActionEvent> events;
    run(r, kDt, press(), set, events);
    CHECK(has(events, ActionEvent::Kind::Start, 0));
    CHECK(r.phase() == ActionPhase::Windup);
    run(r, 0.1f, {}, set, events);
    CHECK(r.phase() == ActionPhase::Active);
    CHECK(has(events, ActionEvent::Kind::Release, 0));
    run(r, 0.1f, {}, set, events);
    CHECK(r.phase() == ActionPhase::Recovery);
    CHECK(r.normalized() >= 0.5f);
    run(r, 0.2f, {}, set, events);
    CHECK_FALSE(r.busy());
    CHECK(has(events, ActionEvent::Kind::End, 0));
    // The chain stays open for a while: the next click continues it.
    CHECK(r.chain() == "L");
    CHECK(r.comboLeft() > 0.5f);
    events.clear();
    run(r, 0.1f, press(), set, events);
    CHECK(r.attack() == 1);
    CHECK(r.chain() == "LL");
}

TEST_CASE("attack timeline: clicks from the active phase on are buffered and start the next hit at the link") {
    const Moveset& set = *testWeapons().moveset("sword");
    ActionRunner r;
    std::vector<ActionEvent> events;
    run(r, kDt, press(), set, events);
    // A click during the windup is too early: it's dropped.
    run(r, kDt, press(), set, events);
    CHECK(r.queued() < 0);
    run(r, 0.1f, {}, set, events);  // into the active phase
    run(r, kDt, press(), set, events);
    CHECK(r.queued() == 1);
    // The link is 50 ms into the recovery: 0.25 s after the start.
    events.clear();
    for (int i = 0; i < 60 && r.attack() == 0; ++i) run(r, kDt, {}, set, events);
    CHECK(r.attack() == 1);
    CHECK(has(events, ActionEvent::Kind::End, 0));
    CHECK(has(events, ActionEvent::Kind::Start, 1));
    CHECK(r.time() < 0.02f);
}

TEST_CASE("attack timeline: the combo resets after its window") {
    const Moveset& set = *testWeapons().moveset("sword");
    ActionRunner r;
    std::vector<ActionEvent> events;
    run(r, kDt, press(), set, events);
    run(r, 0.45f, {}, set, events);
    REQUIRE_FALSE(r.busy());
    run(r, 0.35f, {}, set, events);  // past the 300 ms window
    CHECK(r.chain().empty());
    CHECK(r.comboLeft() == 0.0f);
    run(r, kDt, press(), set, events);
    CHECK(r.attack() == 0);  // started over
    CHECK(r.chain() == "L");
}

TEST_CASE("combos: each input's step depends on the chain so far, and three in a row finish a combo") {
    const Moveset& set = *testWeapons().moveset("sword");
    ActionRunner r;
    CHECK(play(set, "LLL", r) == Names{"a", "b", "lll"});
    CHECK(play(set, "LLH", r) == Names{"a", "b", "rising_cleave"});
    CHECK(play(set, "HHH", r) == Names{"c", "hh", "hhh"});
    CHECK(play(set, "LH", r) == Names{"a", "lh"});
    CHECK(play(set, "HL", r) == Names{"c", "hl"});
}

TEST_CASE("combos: a third input that isn't a combo, or any after a finisher, starts a new chain") {
    const Moveset& set = *testWeapons().moveset("sword");
    ActionRunner r;
    CHECK(play(set, "HHL", r) == Names{"c", "hh", "a"});  // HHL isn't one of the sword's
    CHECK(play(set, "LHL", r) == Names{"a", "lh", "a"});
    CHECK(play(set, "LHLL", r) == Names{"a", "lh", "a", "b"});  // ...and the new chain goes on
    CHECK(play(set, "LLLL", r) == Names{"a", "b", "lll", "a"});  // after a finisher: a new chain
    CHECK(play(set, "HHHLLH", r) == Names{"c", "hh", "hhh", "a", "b", "rising_cleave"});
}

TEST_CASE("combos: inputs buffer from the active phase on, early ones are dropped, the window runs out") {
    const Moveset& set = *testWeapons().moveset("sword");
    ActionRunner r;
    std::vector<ActionEvent> events;
    run(r, kDt, press(), set, events);
    ActionButtons heavy;
    heavy.secondaryPressed = heavy.secondaryDown = true;
    run(r, kDt, heavy, set, events);  // during the windup: too early
    CHECK(r.queued() < 0);
    run(r, 0.1f, {}, set, events);
    REQUIRE(r.phase() == ActionPhase::Active);
    run(r, kDt, heavy, set, events);  // buffered: LH
    CHECK(r.queued() == attackIndex(set, "lh"));
    run(r, kDt, press(), set, events);  // a later input replaces it: LL
    CHECK(r.queued() == attackIndex(set, "b"));
    for (int i = 0; i < 60 && r.attack() == 0; ++i) run(r, kDt, {}, set, events);
    CHECK(r.attack() == attackIndex(set, "b"));
    CHECK(r.chain() == "LL");

    // Waiting out the window after LL: the next input starts over instead of finishing.
    run(r, 0.6f, {}, set, events);
    REQUIRE_FALSE(r.busy());
    CHECK(r.chain() == "LL");
    run(r, 0.32f, {}, set, events);
    CHECK(r.chain().empty());
    events.clear();
    run(r, kDt, press(), set, events);
    CHECK(r.attack() == attackIndex(set, "a"));
}

TEST_CASE("combos: a step the gate refuses (stamina) doesn't start, and the chain can still go on") {
    const Moveset& set = *testWeapons().moveset("sword");
    bool tired = false;
    const ActionGate gate = [&](const AttackDef& a, bool) { return !(tired && a.stamina >= 30.0f); };
    std::vector<ActionEvent> events;
    ActionRunner s;
    s.tick(kDt, press(), set, nullptr, 1.0f, gate, events);
    for (int i = 0; i < 30 && s.phase() != ActionPhase::Active; ++i) s.tick(kDt, {}, set, nullptr, 1.0f, gate, events);
    s.tick(kDt, press(), set, nullptr, 1.0f, gate, events);  // buffered: LL
    for (int i = 0; i < 60 && (s.busy() || s.chain() != "LL"); ++i) s.tick(kDt, {}, set, nullptr, 1.0f, gate, events);
    REQUIRE(s.chain() == "LL");
    REQUIRE_FALSE(s.busy());
    tired = true;
    events.clear();
    s.tick(kDt, press(), set, nullptr, 1.0f, gate, events);  // LLL costs 30: refused
    CHECK_FALSE(s.busy());
    CHECK(s.chain() == "LL");  // still open
    ActionButtons heavy;
    heavy.secondaryPressed = heavy.secondaryDown = true;
    s.tick(kDt, heavy, set, nullptr, 1.0f, gate, events);  // LLH is affordable
    CHECK(s.attack() == attackIndex(set, "rising_cleave"));
}

TEST_CASE("combos: the dodge and the guard cut into a chain and end it") {
    const Moveset& set = *testWeapons().moveset("sword");
    const Moveset* dodge = testWeapons().dodge();
    ActionRunner r;
    std::vector<ActionEvent> events;
    run(r, kDt, press(), set, events, dodge);
    run(r, 0.25f, {}, set, events, dodge);  // into the recovery of L
    REQUIRE(r.phase() == ActionPhase::Recovery);
    ActionButtons roll;
    roll.dodgePressed = true;
    run(r, kDt, roll, set, events, dodge);
    CHECK(r.dodging());
    CHECK(r.chain().empty());
    run(r, 0.6f, {}, set, events, dodge);
    REQUIRE_FALSE(r.busy());
    run(r, kDt, press(), set, events, dodge);
    CHECK(r.attack() == attackIndex(set, "a"));  // a new chain, not LL

    ActionRunner g;
    run(g, kDt, press(), set, events, dodge);  // L's windup
    ActionButtons guard;
    guard.guardPressed = guard.guardDown = true;
    run(g, kDt, guard, set, events, dodge);
    CHECK(g.attack() == attackIndex(set, "guard"));
    CHECK(g.chain().empty());
}

TEST_CASE("attack timeline: charging holds at the end of the windup and strikes on release") {
    const Moveset& set = *testWeapons().moveset("axe");
    ActionRunner r;
    std::vector<ActionEvent> events;
    ActionButtons hold;
    hold.primaryDown = true;
    run(r, kDt, press(), set, events);
    run(r, 0.2f, hold, set, events);
    CHECK(r.phase() == ActionPhase::Charge);
    CHECK(r.time() == doctest::Approx(0.1f));
    CHECK(r.charge() > 0.1f);
    CHECK(r.charge() < 0.5f);
    run(r, 0.6f, hold, set, events);
    CHECK(r.charge() == doctest::Approx(1.0f));  // full, and it waits
    CHECK(r.phase() == ActionPhase::Charge);
    events.clear();
    run(r, kDt, {}, set, events);
    REQUIRE(has(events, ActionEvent::Kind::Release, 0));
    CHECK(events.back().charge == doctest::Approx(1.0f));
    run(r, kDt, {}, set, events);
    CHECK(r.phase() == ActionPhase::Active);

    // A tap: released during the windup, it strikes uncharged.
    ActionRunner tap;
    events.clear();
    run(tap, kDt, press(), set, events);
    run(tap, 0.15f, {}, set, events);
    CHECK(has(events, ActionEvent::Kind::Release, 0));
    CHECK(tap.charge() == 0.0f);
}

TEST_CASE("attack timeline: a guard holds while its button is down; dodges cut into anything but a strike") {
    const Moveset& set = *testWeapons().moveset("sword");
    const Moveset* dodge = testWeapons().dodge();
    ActionRunner r;
    std::vector<ActionEvent> events;
    ActionButtons guard;
    guard.guardPressed = guard.guardDown = true;
    run(r, kDt, guard, set, events, dodge);
    guard.guardPressed = false;
    run(r, 0.5f, guard, set, events, dodge);
    const int guardIndex = attackIndex(set, "guard");
    CHECK(r.attack() == guardIndex);
    CHECK(r.holding());
    CHECK(r.holdTime() > 0.4f);
    // Attack buttons while guarding don't drop it.
    run(r, kDt, press(), set, events, dodge);
    CHECK(r.attack() == guardIndex);
    // A dodge from the guard.
    ActionButtons roll;
    roll.dodgePressed = true;
    events.clear();
    run(r, kDt, roll, set, events, dodge);
    CHECK(r.dodging());
    CHECK(has(events, ActionEvent::Kind::Cancel, guardIndex));
    // ...but not out of a strike's active phase.
    ActionRunner s;
    run(s, kDt, press(), set, events, dodge);
    run(s, 0.12f, {}, set, events, dodge);
    REQUIRE(s.phase() == ActionPhase::Active);
    run(s, kDt, roll, set, events, dodge);
    CHECK_FALSE(s.dodging());
}

TEST_CASE("attack timeline: the gate can refuse an attack (no stamina, mana or ammo)") {
    const Moveset& set = *testWeapons().moveset("sword");
    ActionRunner r;
    std::vector<ActionEvent> events;
    int asked = 0;
    const ActionGate no = [&](const AttackDef&, bool) {
        ++asked;
        return false;
    };
    r.tick(kDt, press(), set, nullptr, 1.0f, no, events);
    CHECK(asked == 1);
    CHECK_FALSE(r.busy());
    CHECK(events.empty());
}

// --- damage, guards, hits -------------------------------------------------------------------------

TEST_CASE("damage: rolls are deterministic per swing and target, vary a little, and crit about one in ten") {
    CHECK(rollDamage(10.0f, 7, 42).amount == rollDamage(10.0f, 7, 42).amount);
    CHECK(rollDamage(10.0f, 7, 42).crit == rollDamage(10.0f, 7, 42).crit);
    int crits = 0, differ = 0;
    const DamageRoll first = rollDamage(20.0f, 1, 1);
    for (std::uint32_t swing = 1; swing <= 2000; ++swing) {
        const DamageRoll r = rollDamage(20.0f, swing, 99);
        crits += r.crit ? 1 : 0;
        differ += r.amount != first.amount ? 1 : 0;
        const float base = r.crit ? 20.0f * kCritMultiplier : 20.0f;
        CHECK(r.amount >= std::floor(base * 0.9f) - 0.5f);
        CHECK(r.amount <= std::ceil(base * 1.1f) + 0.5f);
    }
    CHECK(crits > 120);
    CHECK(crits < 290);
    CHECK(differ > 100);
    CHECK(rollDamage(0.1f, 3, 3).amount >= 1.0f);  // never below 1
    CHECK(hitstopFor(40.0f) > hitstopFor(5.0f));
}

TEST_CASE("guards: only blows from the front are caught; a fresh guard parries") {
    // Facing -Z (yaw 0); a blow from an attacker in front travels +Z.
    const Vec3 fromFront{0.0f, 0.0f, 1.0f};
    const Vec3 fromBehind{0.0f, 0.0f, -1.0f};
    CHECK(resolveGuard(true, 0.1f, 0.2f, 0.0f, fromFront) == GuardResult::Parry);
    CHECK(resolveGuard(true, 0.5f, 0.2f, 0.0f, fromFront) == GuardResult::Block);
    CHECK(resolveGuard(true, 0.1f, 0.2f, 0.0f, fromBehind) == GuardResult::None);
    CHECK(resolveGuard(false, 0.1f, 0.2f, 0.0f, fromFront) == GuardResult::None);
    // Turned around (yaw pi), the one behind is now in front.
    CHECK(resolveGuard(true, 0.5f, 0.2f, engine::kPi, fromBehind) == GuardResult::Block);
}

TEST_CASE("hits: shapes reach what they should, and each swing hits each creature once") {
    // In front within the arc, one behind, one too far.
    Arena arena(WeaponClass::Sword, {{0.0f, -1.2f}, {0.6f, -1.3f}, {0.0f, 1.5f}, {0.0f, -6.0f}});
    std::vector<CreatureTarget> found;
    HitShape arc{HitShape::Kind::Arc, engine::radians(60.0f), 2.0f, 0.0f, 0};
    attackTargets(arena.creatures, arc, 1.0f, {0.0f, 0.0f, 0.0f}, 0.8f, 0.0f, found);
    CHECK(found.size() == 2);
    found.clear();
    attackTargets(arena.creatures, arc, 4.0f, {0.0f, 0.0f, 0.0f}, 0.8f, 0.0f, found);  // a long reach
    CHECK(found.size() == 3);

    arena.tick(press());
    arena.tick({}, 0.6f);  // the whole swing, hit-stop included
    const float expected = rollDamage(10.0f, arena.combat.runner().swing(), 1).amount;
    CHECK(arena.health(1) == doctest::Approx(500.0f - expected));  // once, not every active tick
    CHECK(arena.health(2) < 500.0f);
    CHECK(arena.health(3) == 500.0f);
    CHECK(arena.health(4) == 500.0f);
    CHECK(arena.combat.numbers().size() == 2);
    CHECK(arena.combat.bars().size() >= 2);
}

TEST_CASE("hits: a thrust runs through at most its pierce count, nearest first") {
    Arena arena(WeaponClass::Sword, {{0.0f, -0.9f}, {0.0f, -1.7f}, {0.0f, -2.5f}});
    // Second hit of the combo: the thrust, pierce 2, double damage.
    const Moveset& set = *arena.combat.moveset();
    arena.combat.showAttack(1, false, -1.0f);
    arena.tick({}, 0.45f);
    (void)set;
    CHECK(arena.health(1) < 500.0f);
    CHECK(arena.health(2) < 500.0f);
    CHECK(arena.health(3) == 500.0f);
    const float expected = rollDamage(20.0f, arena.combat.runner().swing(), 1).amount;
    CHECK(arena.health(1) == doctest::Approx(500.0f - expected));
}

TEST_CASE("hits: attacks cost stamina, and an exhausted player can't attack") {
    Arena arena(WeaponClass::Sword, {});
    arena.tick(press());
    CHECK(arena.player.vitals().stamina == doctest::Approx(90.0f));
    arena.tick({}, 1.0f);  // the attack and its combo window are over
    arena.player.vitals().spendStamina(200.0f);
    REQUIRE(arena.player.vitals().exhausted);
    arena.tick(press());
    CHECK_FALSE(arena.combat.runner().busy());
}

// --- getting hit ----------------------------------------------------------------------------------

TEST_CASE("defence: a roll's i-frames dodge blows; a fresh guard parries, an old one blocks") {
    CreatureAttack blow;
    blow.creature = 1;
    blow.damage = 20.0f;
    blow.direction = {0.0f, 0.0f, 1.0f};  // from in front
    blow.knockback = 4.0f;

    Arena rolling(WeaponClass::Sword, {{0.0f, -1.0f}});
    ActionButtons roll;
    roll.dodgePressed = true;
    rolling.tick(roll);
    rolling.tick({}, 0.05f);
    REQUIRE(rolling.combat.runner().dodging());
    CHECK_FALSE(rolling.player.vulnerable());
    rolling.combat.defend(blow, rolling.player, rolling.world);
    CHECK(rolling.player.vitals().health == 100.0f);
    rolling.tick({}, 0.5f);  // the roll is over
    CHECK(rolling.player.vulnerable());

    Arena guarding(WeaponClass::Sword, {{0.0f, -1.0f}});
    ActionButtons guard;
    guard.guardPressed = guard.guardDown = true;
    guarding.tick(guard);
    guard.guardPressed = false;
    guarding.tick(guard, 0.1f);  // raised 50 ms ago
    REQUIRE(guarding.combat.guarding());
    guarding.combat.defend(blow, guarding.player, guarding.world);
    CHECK(guarding.player.vitals().health == 100.0f);  // parried
    CHECK(guarding.creatures.find(1)->state == Creature::State::Hurt);  // the attacker reels
    guarding.tick(guard, 0.5f);
    guarding.combat.defend(blow, guarding.player, guarding.world);
    CHECK(guarding.player.vitals().health == doctest::Approx(95.0f));  // blocked: a quarter gets through
    CHECK(guarding.combat.guarding());  // and the guard holds

    Arena open(WeaponClass::Sword, {{0.0f, -1.0f}});
    open.tick(press());
    open.combat.defend(blow, open.player, open.world);
    CHECK(open.player.vitals().health == doctest::Approx(80.0f));
    CHECK_FALSE(open.combat.runner().busy());  // interrupted
    CHECK(open.player.staggered());
    CHECK_FALSE(open.player.vulnerable());  // i-frames after a hit
}

TEST_CASE("defence: armored attacks go on through a hit") {
    Arena arena(WeaponClass::Axe, {});
    arena.tick(press());
    CreatureAttack blow;
    blow.damage = 10.0f;
    blow.direction = {0.0f, 0.0f, 1.0f};
    arena.combat.defend(blow, arena.player, arena.world);
    CHECK(arena.player.vitals().health == doctest::Approx(90.0f));
    CHECK(arena.combat.runner().busy());
    CHECK_FALSE(arena.player.staggered());
}

// --- projectiles ----------------------------------------------------------------------------------

TEST_CASE("projectiles: arrows fly a parabola, stick in the ground, and go after a while") {
    const WeaponDb& db = testWeapons();
    const int arrow = db.projectileIndex("arrow");
    REQUIRE(arrow >= 0);
    Projectiles ps;
    ps.spawn(*db.projectile(arrow), arrow, {0.0f, 5.0f, 0.0f}, {10.0f, 5.0f, 0.0f}, 10.0f, 4.0f, 1);
    ProjectileWorld world;
    world.ground = kFlat;
    ProjectileEvents events;
    for (int i = 0; i < 30; ++i) ps.tick(kDt, db, world, events);
    const float t = 30 * kDt;
    const Projectile& p = ps.all().front();
    CHECK(p.position.x == doctest::Approx(10.0f * t).epsilon(0.01));
    CHECK(p.position.y == doctest::Approx(5.0f + 5.0f * t - 0.5f * 10.0f * t * t).epsilon(0.02));
    for (int i = 0; i < 200 && ps.all().front().flying(); ++i) ps.tick(kDt, db, world, events);
    REQUIRE(events.stuck.size() == 1);
    CHECK(events.stuck.front().y == doctest::Approx(0.0f).epsilon(0.02));
    CHECK_FALSE(ps.all().front().flying());
    for (int i = 0; i < 130; ++i) ps.tick(kDt, db, world, events);  // stick 2 s
    CHECK(ps.size() == 0);
}

TEST_CASE("projectiles: an arrow hits the first creature in its path; bolts home in") {
    const WeaponDb& db = testWeapons();
    Creatures cs;
    spawnDummies(cs, {{6.0f, 0.0f}, {9.0f, 0.0f}});
    const int arrow = db.projectileIndex("arrow");
    Projectiles ps;
    ps.spawn(*db.projectile(arrow), arrow, {0.0f, 0.5f, 0.0f}, {30.0f, 0.0f, 0.0f}, 10.0f, 4.0f, 1);
    ProjectileWorld world;
    world.ground = [](float, float) { return -10.0f; };  // nothing to stick in
    world.creatures = &cs;
    ProjectileEvents events;
    for (int i = 0; i < 40; ++i) ps.tick(kDt, db, world, events);
    REQUIRE(events.hits.size() == 1);
    CHECK(events.hits.front().creature == 1);
    CHECK(events.hits.front().damage == 10.0f);
    CHECK(ps.size() == 0);

    // A bolt shot off to the side turns toward its target.
    const int bolt = db.projectileIndex("bolt");
    events.clear();
    ps.spawn(*db.projectile(bolt), bolt, {9.0f, 0.5f, 8.0f}, {14.0f, 0.0f, -14.0f}, 5.0f, 2.0f, 2, 2);
    for (int i = 0; i < 60 && events.hits.empty(); ++i) ps.tick(kDt, db, world, events);
    REQUIRE(events.hits.size() == 1);
    CHECK(events.hits.front().creature == 2);
}

TEST_CASE("projectiles: the bow needs arrows and uses one per shot; the staff needs mana") {
    Arena arena(WeaponClass::Bow, {});
    int arrows = 1;
    arena.world.countItem = [&](std::string_view) { return arrows; };
    arena.world.takeItem = [&](std::string_view) { return arrows-- > 0; };
    arena.tick(press());
    arena.tick({}, 0.3f);
    CHECK(arrows == 0);
    CHECK(arena.combat.projectiles().size() == 1);
    arena.tick({}, 0.3f);
    arena.events.toasts.clear();
    arena.tick(press());
    CHECK_FALSE(arena.combat.runner().busy());
    CHECK(arena.events.toasts.size() == 1);

    Arena staff(WeaponClass::Staff, {});
    staff.player.vitals().mana = 20.0f;
    staff.tick(press());
    CHECK_FALSE(staff.combat.runner().busy());  // a bolt costs 30
    staff.player.vitals().mana = 100.0f;
    staff.tick(press());
    CHECK(staff.combat.runner().busy());
    CHECK(staff.player.vitals().mana == doctest::Approx(70.0f));
}

TEST_CASE("combos: the staff's LLL is a volley of three bolts; finishers name themselves for the indicator") {
    Arena staff(WeaponClass::Staff, {{0.0f, -8.0f}});
    staff.combat.showChain("LLL");
    int most = 0;
    std::string chain;
    for (int i = 0; i < 90; ++i) {
        staff.tick();
        most = std::max(most, static_cast<int>(staff.combat.projectiles().size()));
        if (staff.combat.combo().chain.size() > chain.size()) chain = staff.combat.combo().chain;
    }
    CHECK(chain == "LLL");
    CHECK(most == 5);  // a bolt, a bolt, then three at once
    const ComboView view = staff.combat.combo();
    CHECK(view.finisher == "Volley");
    CHECK(view.finisherAge < 1.5f);

    // The sword's chain shows in the view while it runs and its window lasts.
    Arena sword(WeaponClass::Sword, {});
    CHECK(sword.combat.combo().chain.empty());
    sword.tick(press());
    CHECK(sword.combat.combo().chain == "L");
    CHECK(sword.combat.combo().open == doctest::Approx(1.0f));
    sword.tick({}, 0.45f);
    CHECK(sword.combat.combo().open < 1.0f);
    CHECK(sword.combat.combo().open > 0.0f);
    sword.tick({}, 0.4f);
    CHECK(sword.combat.combo().chain.empty());
}

TEST_CASE("combos: a launcher finisher throws what it hits upward; every step hits a creature once") {
    Arena arena(WeaponClass::Sword, {{0.0f, -1.2f}});
    arena.combat.showChain("LLL");
    std::vector<float> healths{arena.health(1)};
    float highest = 0.0f;
    for (int i = 0; i < 160; ++i) {
        arena.tick();
        if (arena.health(1) != healths.back()) healths.push_back(arena.health(1));
        if (arena.combat.runner().chain() == "LLL") highest = std::max(highest, arena.creatures.find(1)->body.velocity.y);
    }
    CHECK(healths.size() >= 4);  // L, LL and LLL each hit once (then the replay goes on)
    CHECK(highest > 4.0f);       // launched: more than a plain knockback hop
}

// --- vitals and defeat ----------------------------------------------------------------------------

TEST_CASE("vitals: stamina comes back after a pause, exhaustion lasts until it's back to 30%; mana is slow") {
    PlayerVitals v;
    CHECK(v.spendStamina(40.0f));
    CHECK(v.stamina == 60.0f);
    v.tick(0.3f);
    CHECK(v.stamina == 60.0f);  // still waiting
    v.tick(0.5f);
    CHECK(v.stamina > 60.0f);
    CHECK(v.spendStamina(500.0f));
    CHECK(v.stamina == 0.0f);
    CHECK(v.exhausted);
    CHECK_FALSE(v.spendStamina(1.0f));
    for (int i = 0; i < 60; ++i) v.tick(kDt);
    CHECK(v.exhausted);
    for (int i = 0; i < 60; ++i) v.tick(kDt);
    CHECK_FALSE(v.exhausted);
    CHECK_FALSE(v.spendMana(150.0f));
    CHECK(v.spendMana(50.0f));
    for (int i = 0; i < 120; ++i) v.tick(kDt);  // 1.2 s of waiting, then slowly
    CHECK(v.mana < 60.0f);
    CHECK(v.mana > 50.0f);
}

TEST_CASE("defeat: at zero health the player falls, the screen goes dark, then they come back restored") {
    PlayerController p;
    p.place({0.0f, 0.0f, 0.0f}, 0.0f);
    CHECK(p.hurt(60.0f, {1.0f, 0.0f, 0.0f}, 3.0f) == doctest::Approx(60.0f));
    CHECK(p.hurt(10.0f, {1.0f, 0.0f, 0.0f}, 3.0f) == 0.0f);  // i-frames
    for (int i = 0; i < 60; ++i) p.tickStatus(kDt);
    CHECK(p.hurt(500.0f, {1.0f, 0.0f, 0.0f}, 3.0f) == doctest::Approx(40.0f));
    CHECK_FALSE(p.alive());
    CHECK(p.life().stage == PlayerLife::Stage::Falling);
    CHECK_FALSE(p.controllable());
    bool respawned = false;
    float darkest = 0.0f;
    for (int i = 0; i < 60 * 6 && !respawned; ++i) {
        respawned = p.tickStatus(kDt) == PlayerLife::Event::Respawn;
        darkest = std::max(darkest, p.life().darkness());
    }
    REQUIRE(respawned);
    CHECK(darkest == doctest::Approx(1.0f));
    p.respawn({10.0f, 0.0f, 10.0f}, 1.0f);
    CHECK(p.vitals().health == p.vitals().maxHealth);
    CHECK(p.body().position.x == 10.0f);
    bool revived = false;
    for (int i = 0; i < 60 * 2 && !revived; ++i) revived = p.tickStatus(kDt) == PlayerLife::Event::Revived;
    CHECK(revived);
    CHECK(p.alive());
    CHECK(p.life().darkness() == 0.0f);
}

TEST_CASE("defeat: creatures stop hunting a defeated player") {
    Arena arena(WeaponClass::Sword, {});
    arena.player.hurt(500.0f, {1.0f, 0.0f, 0.0f}, 0.0f);
    CHECK_FALSE(arena.player.alive());
    arena.tick(press());
    CHECK_FALSE(arena.combat.runner().busy());  // no attacking while down
}

// --- models ---------------------------------------------------------------------------------------

TEST_CASE("weapon models: every class builds, flat-shaded with a smooth outline shell") {
    for (WeaponClass w : {WeaponClass::Sword, WeaponClass::Axe, WeaponClass::Spear, WeaponClass::Dagger,
                          WeaponClass::Hammer, WeaponClass::Bow, WeaponClass::Staff, WeaponClass::Pickaxe}) {
        INFO(weaponClassName(w));
        const WeaponModelData m = buildWeaponModel(weaponItem(w, 1.0f), {});
        REQUIRE_FALSE(m.mesh.vertices.empty());
        int outlined = 0, details = 0;
        for (const engine::SkinnedVertex& v : m.mesh.vertices) {
            (v.flags & engine::kVertexNoOutline ? details : outlined) += 1;
            CHECK(v.bone == 0);
            CHECK(std::isfinite(v.normal.x + v.normal.y + v.normal.z));
        }
        CHECK(outlined > 0);
        CHECK(details > outlined);  // the shell welds the flat faces' corners
    }
    CHECK(buildWeaponModel(weaponItem(WeaponClass::None, 1.0f), {}).mesh.vertices.empty());

    // A box welds to its 8 corners, with normals pointing out diagonally, pulled in a bit.
    engine::MeshData box;
    box.addBox({0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}, engine::flatSurface({}));
    const engine::MeshData shell = smoothShell(box, 0.01f);
    CHECK(shell.vertices.size() == 8);
    CHECK(shell.indices.size() == box.indices.size());
    for (const engine::LitVertex& v : shell.vertices) {
        CHECK(std::fabs(v.normal.x) == doctest::Approx(1.0f / std::sqrt(3.0f)));
        CHECK(engine::length(v.position) < std::sqrt(3.0f));
    }
    CHECK_FALSE(buildArrowModel({}).vertices.empty());
}

namespace {

// A mesh as solids: its triangles joined into parts through corners at the same place.
// Closed: every edge is walked once each way (no holes, one winding); each part's signed
// volume is positive when its faces point out.
struct SolidCheck {
    bool closed = true;
    int parts = 0;
    float smallestVolume = 1e9f;
};
SolidCheck checkSolid(const engine::MeshData& m) {
    std::map<std::array<long long, 3>, int> weld;
    std::vector<int> id(m.vertices.size());
    for (std::size_t i = 0; i < m.vertices.size(); ++i) {
        const Vec3 p = m.vertices[i].position;
        const std::array<long long, 3> key = {std::llround(p.x * 1e4f), std::llround(p.y * 1e4f), std::llround(p.z * 1e4f)};
        id[i] = weld.emplace(key, static_cast<int>(weld.size())).first->second;
    }
    std::vector<int> parent(weld.size());
    std::iota(parent.begin(), parent.end(), 0);
    const auto root = [&](int v) {
        while (parent[static_cast<std::size_t>(v)] != v) v = parent[static_cast<std::size_t>(v)] = parent[static_cast<std::size_t>(parent[static_cast<std::size_t>(v)])];
        return v;
    };
    std::map<std::pair<int, int>, int> edges;
    for (std::size_t t = 0; t + 2 < m.indices.size(); t += 3) {
        const int c[3] = {id[m.indices[t]], id[m.indices[t + 1]], id[m.indices[t + 2]]};
        for (int k = 0; k < 3; ++k) {
            const int a = c[k], b = c[(k + 1) % 3];
            if (a == b) continue;
            ++edges[{a, b}];
            parent[static_cast<std::size_t>(root(a))] = root(b);
        }
    }
    SolidCheck out;
    for (const auto& [edge, n] : edges) {
        const auto back = edges.find({edge.second, edge.first});
        if (back == edges.end() || back->second != n) out.closed = false;
    }
    std::map<int, float> volume;
    for (std::size_t t = 0; t + 2 < m.indices.size(); t += 3) {
        const Vec3 a = m.vertices[m.indices[t]].position, b = m.vertices[m.indices[t + 1]].position,
                   c = m.vertices[m.indices[t + 2]].position;
        volume[root(id[m.indices[t]])] += engine::dot(a, engine::cross(b, c)) / 6.0f;
    }
    out.parts = static_cast<int>(volume.size());
    for (const auto& [part, v] : volume) out.smallestVolume = std::min(out.smallestVolume, v);
    return out;
}

// The model's corners below a height (scaled model space), sorted: the grip and what's
// fitted around it.
std::vector<std::array<float, 3>> cornersBelow(const engine::MeshData& m, float y) {
    std::vector<std::array<float, 3>> out;
    for (const engine::LitVertex& v : m.vertices) {
        if (v.position.y < y) out.push_back({v.position.x, v.position.y, v.position.z});
    }
    std::sort(out.begin(), out.end());
    return out;
}

ForgedShape scaledShape(ForgedShape s, float thick, int length) {
    for (std::uint8_t& t : s.thick) t = static_cast<std::uint8_t>(std::clamp(std::lround(t * thick), 0L, 255L));
    s.length = static_cast<std::uint8_t>(length);
    return s;
}

}  // namespace

TEST_CASE("weapon models: a forged piece's part comes from its shape; the grip stays at the origin") {
    const std::optional<std::string> text = engine::readTextFile(RPGLITE_ASSET_DIR "/data/forging.txt");
    REQUIRE(text);
    ForgeDb db;
    std::vector<std::string> errors;
    REQUIRE(ForgeDb::parse(*text, db, errors));
    // Where each class's forged part starts (scaled model space): what's below is the grip.
    const std::map<WeaponClass, float> gripBelow = {{WeaponClass::Sword, 0.12f},  {WeaponClass::Dagger, 0.08f},
                                                    {WeaponClass::Spear, 1.0f},   {WeaponClass::Axe, 0.36f},
                                                    {WeaponClass::Hammer, 0.36f}, {WeaponClass::Pickaxe, 0.36f}};
    for (const ForgeClass& c : db.classes()) {
        CAPTURE(c.name);
        if (c.armor) {  // armor's classes (game/equipment) shape plates, not weapon models
            CHECK(c.weapon == WeaponClass::None);
            CHECK_FALSE(forgedModel(c.weapon));
            CHECK(buildWeaponModel(weaponItem(c.weapon, 1.0f), {}, forgedShape(c.target)).mesh.vertices.empty());
            continue;
        }
        REQUIRE(forgedModel(c.weapon));
        const ItemDef item = weaponItem(c.weapon, 1.0f);
        const WeaponModelData designed = buildWeaponModel(item, {});
        const ForgedShape target = forgedShape(c.target);
        const auto along = [&](const WeaponModelData& m) {  // how far the forged part reaches
            const bool blade = c.weapon == WeaponClass::Sword || c.weapon == WeaponClass::Dagger || c.weapon == WeaponClass::Spear;
            float reach = 0.0f;
            for (const engine::LitVertex& v : m.flat.vertices) reach = std::max(reach, blade ? v.position.y : -v.position.z);
            return reach;
        };
        float lastReach = 0.0f;
        for (const ForgedShape& shape : {target, scaledShape(target, 1.6f, target.length), scaledShape(target, 0.6f, 48),
                                         scaledShape(target, 1.0f, 6)}) {
            const WeaponModelData forged = buildWeaponModel(item, {}, shape);
            REQUIRE_FALSE(forged.flat.vertices.empty());
            // The grip and its fittings are the designed model's, so held poses still fit.
            CHECK(cornersBelow(forged.flat, gripBelow.at(c.weapon)) == cornersBelow(designed.flat, gripBelow.at(c.weapon)));
            // Every part a closed solid, faces out.
            const SolidCheck solid = checkSolid(forged.flat);
            CHECK(solid.closed);
            CHECK(solid.smallestVolume > 0.0f);
            // The outline shell and the bone, as for any weapon.
            CHECK(forged.mesh.vertices.size() > forged.flat.vertices.size());
            for (const engine::SkinnedVertex& v : forged.mesh.vertices) CHECK(v.bone == 0);
            // Its length within 0.75-1.3 of the design's, however long it was forged.
            const float reach = along(forged), design = along(designed);
            CHECK(reach > 0.7f * design);
            CHECK(reach < 1.4f * design);
            // The trail runs along the forged part, out to its end.
            CHECK(engine::length(forged.trailTip - forged.trailBase) > 0.02f);
            lastReach = reach;
        }
        // Forged from its own target, it's about the designed part's size.
        CHECK(along(buildWeaponModel(item, {}, target)) == doctest::Approx(along(designed)).epsilon(0.12));
        CHECK(lastReach < along(buildWeaponModel(item, {}, scaledShape(target, 0.6f, 48))));  // short pieces are shorter
        // Laid on the ground: resting on y = 0, centered.
        const engine::Mat4 lying = weaponLyingDown(c.weapon, designed.flat);
        Vec3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
        for (const engine::LitVertex& v : designed.flat.vertices) {
            const Vec3 p = engine::transformPoint(lying, v.position);
            lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
            hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
        }
        CHECK(lo.y == doctest::Approx(0.0f).epsilon(1e-4));
        CHECK(lo.x + hi.x == doctest::Approx(0.0f).epsilon(1e-4));
        CHECK(lo.z + hi.z == doctest::Approx(0.0f).epsilon(1e-4));
        CHECK(hi.y < 0.25f);  // lying flat, not standing up
    }
    // Bows and staffs aren't forged: a shape doesn't change them.
    ForgedShape any;
    any.length = 20;
    any.thick.fill(64);
    for (const WeaponClass w : {WeaponClass::Bow, WeaponClass::Staff}) {
        CHECK_FALSE(forgedModel(w));
        CHECK(buildWeaponModel(weaponItem(w, 1.0f), {}, any).flat.vertices.size() ==
              buildWeaponModel(weaponItem(w, 1.0f), {}).flat.vertices.size());
    }
}
