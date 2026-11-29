#include <doctest/doctest.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "engine/core/file.h"
#include "engine/math/hash.h"
#include "engine/math/scalar.h"
#include "engine/platform/time.h"
#include "game/character/character_db.h"
#include "game/npc/dialogue.h"
#include "game/npc/residents.h"
#include "game/npc/villagers.h"
#include "game/world/settlements.h"

using namespace rpg;
using engine::Vec2;
using engine::Vec3;

namespace {

constexpr float kDt = 1.0f / 60.0f;

const CharacterDb& db() {
    static const CharacterDb parsed = [] {
        CharacterDb out;
        std::vector<std::string> errors;
        const std::optional<std::string> text = engine::readTextFile(RPGLITE_ASSET_DIR "/data/characters.txt");
        if (text) CharacterDb::parse(*text, out, errors);
        return out;
    }();
    return parsed;
}

const DialogueDb& dialogue() {
    static const DialogueDb parsed = [] {
        DialogueDb out;
        std::vector<std::string> errors;
        const std::optional<std::string> text = engine::readTextFile(RPGLITE_ASSET_DIR "/data/dialogue.txt");
        if (text) DialogueDb::parse(*text, out, errors);
        return out;
    }();
    return parsed;
}

const GroundFn kFlat = [](float, float) { return 2.0f; };

// A small hand-made village around the origin: four houses on the corners of a green,
// with a well, a bench and streets, and a house blocking the way north.
SettlementPtr testVillage() {
    auto s = std::make_shared<Settlement>();
    s->id = 0xabc123;
    s->kind = SettlementKind::Village;
    s->name = "Testbury";
    s->center = {0.0f, 0.0f};
    s->radius = 30.0f;
    s->influence = 40.0f;
    s->heart = {0.0f, 0.0f};
    s->heartRadius = 8.0f;
    s->approach = {0.0f, -28.0f};
    const Vec2 houses[] = {{-14.0f, -14.0f}, {14.0f, -14.0f}, {-14.0f, 14.0f}, {0.0f, 14.0f}};
    for (const Vec2 c : houses) {
        Building b;
        b.kind = BuildingKind::Cottage;
        b.center = c;
        b.halfSize = {3.0f, 2.5f};
        b.yaw = c.y < 0.0f ? engine::kPi : 0.0f;  // fronts face the green
        s->buildings.push_back(b);
    }
    for (std::size_t i = 0; i < s->buildings.size(); ++i) {
        const Building& b = s->buildings[i];
        s->spots.push_back({SpotKind::Door, b.doorFront(), b.yaw, static_cast<int>(i)});
    }
    s->spots.push_back({SpotKind::Plaza, {0.0f, 0.0f}, 0.0f, -1});
    s->spots.push_back({SpotKind::Plaza, {6.0f, 2.0f}, 1.0f, -1});
    s->spots.push_back({SpotKind::Well, {-6.0f, 0.0f}, 0.5f, -1});
    s->spots.push_back({SpotKind::Bench, {3.0f, -6.0f}, 3.0f, -1});
    s->spots.push_back({SpotKind::Street, {0.0f, -20.0f}, 0.0f, -1});
    s->spots.push_back({SpotKind::Street, {0.0f, 24.0f}, 0.0f, -1});  // behind the north house
    s->spots.push_back({SpotKind::Street, {18.0f, 0.0f}, 0.0f, -1});
    return s;
}

}  // namespace

TEST_CASE("villagers: walk graph links only clear walks") {
    const SettlementPtr s = testVillage();
    const WalkGraph g = buildWalkGraph(*s);
    CHECK(g.nodes.size() == s->spots.size());
    const int green = g.nodeOfSpot(4), north = g.nodeOfSpot(9), east = g.nodeOfSpot(10);
    REQUIRE(green >= 0);
    REQUIRE(north >= 0);
    const auto linked = [&](int a, int b) {
        const auto& l = g.links[static_cast<std::size_t>(a)];
        return std::find(l.begin(), l.end(), b) != l.end();
    };
    CHECK(linked(green, east));
    CHECK_FALSE(linked(green, north));  // the north house stands in the way
    for (std::size_t i = 0; i < g.links.size(); ++i) {
        for (const int j : g.links[i]) {
            CHECK(linked(j, static_cast<int>(i)));  // both ways
            CHECK(walkClear(*s, g.nodes[i].position, g.nodes[static_cast<std::size_t>(j)].position, 0.3f));
        }
    }
    CHECK(g.nearest({5.5f, 2.5f}) == g.nodeOfSpot(5));
}

TEST_CASE("villagers: walking reaches the target, up a slope, and stops there") {
    const GroundFn slope = [](float x, float) { return 0.3f * x; };
    for (const GroundFn& ground : {kFlat, slope}) {
        PlayerState body;
        body.position = {0.0f, ground(0.0f, 0.0f), 0.0f};
        const PlayerTuning tuning = villagerTuning(1.45f, 0.28f);
        float left = 99.0f;
        for (int i = 0; i < 60 * 20 && left > 0.3f; ++i) left = walkToward(body, {12.0f, 5.0f}, {}, kDt, ground, {}, tuning);
        CHECK(left <= 0.3f);
        for (int i = 0; i < 120; ++i) walkToward(body, {12.0f, 5.0f}, {}, kDt, ground, {}, tuning);
        CHECK(std::hypot(body.velocity.x, body.velocity.z) < 0.3f);
        CHECK(engine::length(Vec2{body.position.x, body.position.z} - Vec2{12.0f, 5.0f}) < 0.4f);
        CHECK(body.position.y == doctest::Approx(ground(body.position.x, body.position.z)));
    }
}

TEST_CASE("villagers: walking never wades into deep water") {
    // A deep channel between x = 5 and x = 8.
    const GroundFn channel = [](float x, float) { return x > 5.0f && x < 8.0f ? -3.0f : 1.0f; };
    PlayerState body;
    body.position = {0.0f, 1.0f, 0.0f};
    const PlayerTuning tuning = villagerTuning(1.45f, 0.28f);
    for (int i = 0; i < 60 * 15; ++i) {
        walkToward(body, {12.0f, 0.0f}, {}, kDt, channel, {}, tuning);
        REQUIRE(body.position.y > 0.0f);
    }
    CHECK(body.position.x < 5.5f);
}

TEST_CASE("villagers: residents are a pure function of the settlement, sized by kind") {
    REQUIRE_FALSE(db().empty());
    std::set<std::uint64_t> ids;
    int huts = 0, villages = 0, towns = 0;
    for (const SettlementPtr& s : settlementsNear(1337, 0.0f, 0.0f, 2500.0f)) {
        const std::vector<Resident> a = residentsOf(1337, *s, db());
        const std::vector<Resident> b = residentsOf(1337, *s, db());
        REQUIRE(a.size() == b.size());
        for (std::size_t i = 0; i < a.size(); ++i) {
            CHECK(a[i].id == b[i].id);
            CHECK(a[i].name == b[i].name);
            CHECK(a[i].appearance.race == b[i].appearance.race);
            CHECK(a[i].appearance.variation == b[i].appearance.variation);
            CHECK(ids.insert(a[i].id).second);  // unique in the world
            CHECK(db().outfit(a[i].role) != nullptr);
            CHECK_FALSE(a[i].name.empty());
            if (a[i].home >= 0) CHECK(s->spots[static_cast<std::size_t>(a[i].home)].kind == SpotKind::Door);
        }
        const auto count = [&](const char* role) {
            return std::count_if(a.begin(), a.end(), [&](const Resident& r) { return r.role == role; });
        };
        const auto n = static_cast<std::ptrdiff_t>(a.size());
        const auto buildings = static_cast<std::ptrdiff_t>(s->buildings.size());
        switch (s->kind) {
            case SettlementKind::Hut:
                ++huts;
                CHECK(n == 1);
                CHECK((a[0].role == "woodcutter" || a[0].role == "hermit" || a[0].role == "farmer"));
                // "Mara's Hut" is Mara's.
                if (s->name.find("'s ") != std::string::npos && std::isupper(static_cast<unsigned char>(s->name[0])) &&
                    s->name.rfind(a[0].name, 0) == 0) {
                    CHECK(s->name.substr(0, a[0].name.size() + 2) == a[0].name + "'s");
                }
                break;
            case SettlementKind::Village:
                ++villages;
                CHECK(n >= buildings);
                CHECK(n <= 2 * buildings);
                break;
            case SettlementKind::Town: {
                ++towns;
                CHECK(n >= buildings + static_cast<std::ptrdiff_t>(s->stalls.size()) + 2);
                CHECK(count("guard") >= 2);
                CHECK(count("guard") <= 4);
                std::ptrdiff_t stallVendors = std::count_if(a.begin(), a.end(), [](const Resident& r) { return r.stall >= 0; });
                CHECK(stallVendors == static_cast<std::ptrdiff_t>(s->stalls.size()));
                const bool tavern = std::any_of(s->buildings.begin(), s->buildings.end(),
                                                [](const Building& bd) { return bd.kind == BuildingKind::Tavern; });
                CHECK(count("innkeeper") == (tavern ? 1 : 0));
                break;
            }
        }
    }
    CHECK(huts > 0);
    CHECK(villages > 0);
    CHECK(towns > 0);
}

TEST_CASE("villagers: names are pleasant and varied") {
    std::set<std::string> names;
    for (std::uint32_t h = 0; h < 300; ++h) {
        const std::string name = villagerName(engine::hash32(h));
        CHECK(name == villagerName(engine::hash32(h)));
        CHECK(std::isupper(static_cast<unsigned char>(name[0])));
        CHECK(name.size() >= 3);
        CHECK(name.size() <= 12);
        for (std::size_t i = 1; i < name.size(); ++i) CHECK(std::islower(static_cast<unsigned char>(name[i])));
        names.insert(name);
    }
    CHECK(names.size() > 200);
}

TEST_CASE("villagers: they live in their settlement, keep apart, and talk") {
    const SettlementPtr s = testVillage();
    Villagers villagers;
    villagers.spawn(7, s, db(), kFlat);
    REQUIRE(villagers.size() >= 4);
    REQUIRE(villagers.size() <= 8);
    const Vec3 player{40.0f, 2.0f, 0.0f};  // near enough to keep them awake, out of the way

    // A minute of village life.
    float farthest = 0.0f;
    int walked = 0;
    std::vector<Vec3> start;
    for (const auto& v : villagers.all()) start.push_back(v->body.position);
    // The houses are solid, as in the game.
    const ColliderQuery houses = [&](float, float, float, std::vector<Collider>& out) {
        for (const Building& b : s->buildings) out.push_back(Collider::box(b.center, b.halfSize, b.yaw));
    };
    float phaseJump = 0.0f;  // rendering blends the walk phase between ticks: it never wraps in between
    for (int i = 0; i < 60 * 60; ++i) {
        villagers.tick(kDt, player, kFlat, houses);
        for (const auto& v : villagers.all()) {
            farthest = std::max(farthest, engine::length(Vec2{v->body.position.x, v->body.position.z} - s->center));
            phaseJump = std::max(phaseJump, std::fabs(v->motion.walkPhase - v->prevMotion.walkPhase));
            REQUIRE_FALSE(v->frozen);
        }
    }
    CHECK(phaseJump < 1.0f);
    for (std::size_t i = 0; i < villagers.size(); ++i) {
        walked += engine::length(villagers.all()[i]->body.position - start[i]) > 2.0f;
    }
    CHECK(farthest < s->radius + 2.0f);
    CHECK(walked >= 2);
    // Nobody stands inside a house.
    for (const auto& v : villagers.all()) {
        for (const Building& b : s->buildings) CHECK_FALSE(b.contains({v->body.position.x, v->body.position.z}, 0.0f));
    }

    // Talk to one: it stops, turns to face the player and says something.
    const Villager& first = *villagers.all().front();
    const Vec3 near = first.body.position + Vec3{1.5f, 0.0f, 0.0f};
    const std::string* line = villagers.talk(first.resident.id, dialogue(), db());
    REQUIRE(line);
    CHECK_FALSE(line->empty());
    CHECK(line->find('{') == std::string::npos);
    CHECK(first.talking());
    for (int i = 0; i < 60; ++i) villagers.tick(kDt, near, kFlat, houses);
    const Vec2 toPlayer = engine::normalize(Vec2{near.x - first.body.position.x, near.z - first.body.position.z});
    const Vec2 facing{-std::sin(first.body.facing), -std::cos(first.body.facing)};
    CHECK(engine::dot(toPlayer, facing) > 0.9f);
    CHECK(std::hypot(first.body.velocity.x, first.body.velocity.z) < 0.3f);
    // The next talk says something else.
    const std::string before = *line;
    const std::string* next = villagers.talk(first.resident.id, dialogue(), db());
    REQUIRE(next);
    CHECK(*next != before);
    // Talking ends after a while.
    for (int i = 0; i < 60 * 12; ++i) villagers.tick(kDt, near, kFlat, houses);
    CHECK_FALSE(first.talking());

    // The player collides with them.
    std::vector<Collider> colliders;
    villagers.collidersNear(first.body.position.x, first.body.position.z, 1.0f, colliders);
    CHECK_FALSE(colliders.empty());
    // Far from the player they stand still.
    const Vec3 before2 = first.body.position;
    for (int i = 0; i < 300; ++i) villagers.tick(kDt, {500.0f, 2.0f, 500.0f}, kFlat, houses);
    CHECK(first.frozen);
    CHECK(engine::length(first.body.position - before2) < 1e-4f);
}

TEST_CASE("villagers: an alarm sends them hurrying home to wait, then back to their day") {
    const SettlementPtr s = testVillage();
    Villagers villagers;
    villagers.spawn(7, s, db(), kFlat);
    REQUIRE(villagers.size() >= 4);
    const Vec3 player{40.0f, 2.0f, 0.0f};
    for (int i = 0; i < 60; ++i) villagers.tick(kDt, player, kFlat, {});
    std::vector<float> before;
    for (const auto& v : villagers.all()) before.push_back(engine::length(Vec2{v->body.position.x, v->body.position.z} - v->home));
    villagers.alarm(s->center, 200.0f);
    for (const auto& v : villagers.all()) CHECK(v->mode == Villager::Mode::Shelter);
    for (int i = 0; i < 60 * 4; ++i) villagers.tick(kDt, player, kFlat, {});
    for (std::size_t i = 0; i < villagers.size(); ++i) {
        const Villager& v = *villagers.all()[i];
        CHECK(v.mode == Villager::Mode::Shelter);
        const float now = engine::length(Vec2{v.body.position.x, v.body.position.z} - v.home);
        CHECK(now <= std::max(1.0f, before[i]));  // home, or on the way
    }
    // Calm returns once the danger has passed.
    for (int i = 0; i < static_cast<int>(60 * (Villagers::kShelterSeconds + 1.0f)); ++i) villagers.tick(kDt, player, kFlat, {});
    for (const auto& v : villagers.all()) CHECK(v->mode != Villager::Mode::Shelter);
    // Far from the alarm, nobody minds.
    villagers.alarm(s->center + Vec2{500.0f, 0.0f}, 20.0f);
    for (const auto& v : villagers.all()) CHECK(v->mode != Villager::Mode::Shelter);
}

TEST_CASE("villagers: at bedtime they walk home and go in, guards stay out, all come back in the morning") {
    const SettlementPtr s = testVillage();
    Villagers villagers;
    villagers.setHour(12.0f);
    villagers.spawn(7, s, db(), kFlat);
    REQUIRE(villagers.size() >= 4);
    const Vec3 player{40.0f, 2.0f, 0.0f};
    for (int i = 0; i < 60; ++i) villagers.tick(kDt, player, kFlat, {});
    for (const auto& v : villagers.all()) CHECK(!v->indoors);
    // Midnight: everyone but the night owls heads home and goes in, within a minute.
    villagers.setHour(23.5f);
    for (int i = 0; i < 60 * 60; ++i) villagers.tick(kDt, player, kFlat, {});
    for (const auto& v : villagers.all()) {
        CHECK(v->indoors == !v->nightOwl);
        if (v->indoors) CHECK(engine::length(Vec2{v->body.position.x, v->body.position.z} - v->door) < 1.5f);
    }
    // Nobody indoors is solid or can be talked to.
    std::vector<Collider> solid;
    villagers.collidersNear(0.0f, 0.0f, 100.0f, solid);
    std::vector<Interactable> talkable;
    villagers.gather({0.0f, 2.0f, 0.0f}, 100.0f, talkable);
    std::size_t out = 0;
    for (const auto& v : villagers.all()) out += v->indoors ? 0 : 1;
    CHECK(solid.size() == out);
    CHECK(talkable.size() == out);
    // A settlement spawning at night starts with its people already in.
    Villagers late;
    late.setHour(2.0f);
    late.spawn(7, s, db(), kFlat);
    for (const auto& v : late.all()) CHECK(v->indoors == !v->nightOwl);
    // Morning: out of the door and on with the day.
    villagers.setHour(9.0f);
    for (int i = 0; i < 60; ++i) villagers.tick(kDt, player, kFlat, {});
    for (const auto& v : villagers.all()) {
        CHECK(!v->indoors);
        CHECK(v->mode != Villager::Mode::Home);
    }
}

TEST_CASE("villagers: spawn and leave with the player's distance, never twice") {
    Villagers villagers;
    const SettlementPtr town = nearestSettlement(1337, 0.0f, 0.0f, SettlementKind::Town, 3000.0f);
    REQUIRE(town);
    const Vec3 at{town->center.x, 0.0f, town->center.y};
    villagers.update(1337, at, db(), kFlat);
    const std::size_t count = villagers.size();
    CHECK(count >= residentsOf(1337, *town, db()).size());
    villagers.spawn(1337, town, db(), kFlat);  // already there
    CHECK(villagers.size() == count);
    for (int i = 0; i < 40; ++i) villagers.update(1337, at + Vec3{3000.0f, 0.0f, 0.0f}, db(), kFlat);
    CHECK(villagers.size() == 0);
}

TEST_CASE("dialogue: the parser reports bad lines; lines pick, cycle and fill in") {
    DialogueDb d;
    std::vector<std::string> errors;
    CHECK_FALSE(DialogueDb::parse(R"(line Orphan line.
role vendor
  first Hello, I'm {name}!
  line Fine {goods} here.
  line Welcome to {settlement}, a lovely {kind}.
  line Hi {nmae}.
  shout HEY
  line
role vendor
)", d, errors));
    const auto has = [&](const char* prefix) {
        return std::any_of(errors.begin(), errors.end(), [&](const std::string& e) { return e.rfind(prefix, 0) == 0; });
    };
    CHECK(has("line 1: 'line' before any 'role'"));
    CHECK(has("line 6: unknown placeholder '{nmae}'"));
    CHECK(has("line 7: unknown key 'shout'"));
    CHECK(has("line 8: expected 'line <text>'"));
    CHECK(has("line 9: role 'vendor' is defined twice"));

    errors.clear();
    REQUIRE(DialogueDb::parse(R"(
role vendor
  first Hello, I'm {name}!
  line Fine {goods} here.
  line Welcome to {settlement}, a lovely {kind}.
role any
  line Nice weather.
)", d, errors));
    const DialogueVars vars{"Tilda", "Brindlemoor", "town", "Merchant", "apples and pears"};
    CHECK(d.line("vendor", 99, 0, vars) == "Hello, I'm Tilda!");
    std::set<std::string> said;
    for (int talk = 1; talk <= 3; ++talk) said.insert(d.line("vendor", 99, talk, vars));
    CHECK(said == std::set<std::string>{"Fine apples and pears here.", "Welcome to Brindlemoor, a lovely town.", "Nice weather."});
    CHECK(d.line("vendor", 99, 2, vars) == d.line("vendor", 99, 2, vars));
    CHECK(d.line("nobody", 5, 3, vars) == "Nice weather.");  // only the shared lines
    CHECK(fillLine("{unknown} stays", vars) == "{unknown} stays");
}

TEST_CASE("dialogue: data/dialogue.txt parses and every role has something to say") {
    const std::optional<std::string> text = engine::readTextFile(RPGLITE_ASSET_DIR "/data/dialogue.txt");
    REQUIRE(text);
    DialogueDb d;
    std::vector<std::string> errors;
    const bool ok = DialogueDb::parse(*text, d, errors);
    for (const std::string& e : errors) INFO(e);
    REQUIRE(ok);
    for (const OutfitDef* role : db().roles()) {
        const RoleLines* lines = d.role(role->id);
        CHECK_MESSAGE(lines, role->id);
        if (lines) CHECK_MESSAGE(lines->lines.size() >= 3, role->id);
    }
}

// Stats for tuning: rpglite_tests -tc="villagers: dump" --no-skip
TEST_CASE("villagers: dump" * doctest::skip()) {
    for (const SettlementPtr& s : settlementsNear(1337, 0.0f, 0.0f, 2500.0f)) {
        if (s->kind == SettlementKind::Hut) continue;
        const std::uint64_t t0 = engine::nowNs();
        const WalkGraph g = buildWalkGraph(*s);
        const std::uint64_t t1 = engine::nowNs();
        int links = 0, isolated = 0, streets = 0;
        for (std::size_t i = 0; i < g.links.size(); ++i) {
            links += static_cast<int>(g.links[i].size());
            isolated += g.links[i].empty();
            streets += g.nodes[i].kind == SpotKind::Street;
        }
        const std::vector<Resident> residents = residentsOf(1337, *s, db());
        MESSAGE(s->name << " " << settlementKindName(s->kind) << ": " << residents.size() << " residents, " << g.nodes.size()
                        << " nodes (" << streets << " street, " << isolated << " isolated), " << links / 2 << " links, "
                        << static_cast<double>(t1 - t0) * 1e-6 << " ms");
    }
}
