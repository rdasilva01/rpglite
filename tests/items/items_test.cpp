#include <doctest/doctest.h>

#include <optional>
#include <string>
#include <vector>

#include "engine/core/file.h"
#include "game/items/items.h"
#include "game/palette.h"
#include "game/world/props.h"

using namespace rpg;

namespace {

constexpr const char* kSmallIcon = R"(
  icon
    ................
    ................
    ................
    ................
    ......aaaa......
    ......abba......
    ......abba......
    ......aaaa......
    ................
    ................
    ................
    ................
    ................
    ................
    ................
    ................
)";

struct Parsed {
    bool ok = false;
    ItemDb db;
    std::vector<std::string> errors;
};

Parsed parse(const std::string& text) {
    Parsed p;
    p.ok = ItemDb::parse(text, p.db, p.errors);
    return p;
}

bool hasErrorAt(const Parsed& p, int line) {
    const std::string prefix = "line " + std::to_string(line) + ":";
    for (const std::string& e : p.errors) {
        if (e.rfind(prefix, 0) == 0) return true;
    }
    return false;
}

engine::Rgba8 pal(Pal entry) {
    return engine::toRgba8(color(entry));
}

bool same(engine::Rgba8 a, engine::Rgba8 b) {
    return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

}  // namespace

TEST_CASE("items: parses every key, the shared legend and per-item colors") {
    const Parsed p = parse(std::string(R"(
# comment
color a Grass
color b Moss
item thing
  name Shiny Thing   # trailing comment
  category weapon
  weapon spear
  stack 12
  size 0.5
  desc Pointy. Very pointy.
  color b Rose
)") + kSmallIcon + R"(
item plain
  name Plain
)" + kSmallIcon);
    INFO(p.errors.size());
    REQUIRE(p.ok);
    REQUIRE(p.db.size() == 2);
    const ItemDef* thing = p.db.find("thing");
    REQUIRE(thing != nullptr);
    CHECK(thing->name == "Shiny Thing");
    CHECK(thing->category == ItemCategory::Weapon);
    CHECK(thing->weapon == WeaponClass::Spear);
    CHECK(thing->maxStack == 12);
    CHECK(thing->size == doctest::Approx(0.5f));
    CHECK(thing->groundSize() == doctest::Approx(0.5f));
    CHECK(thing->description == "Pointy. Very pointy.");
    CHECK(thing->iconLayer == 0);

    const auto at = [](const ItemDef& item, int x, int y) { return item.icon[static_cast<std::size_t>(y * kIconSize + x)]; };
    CHECK(same(at(*thing, 6, 4), pal(Pal::Grass)));
    CHECK(same(at(*thing, 7, 5), pal(Pal::Rose)));  // the item's own 'b'
    CHECK(at(*thing, 0, 0).a == 0);                  // transparent
    CHECK(same(at(*thing, 5, 4), pal(Pal::Black)));  // the automatic outline
    CHECK(same(at(*thing, 6, 3), pal(Pal::Black)));
    CHECK(at(*thing, 5, 3).a == 0);                  // 4-neighbors only: corners stay clear

    const ItemDef* plain = p.db.find("plain");
    REQUIRE(plain != nullptr);
    CHECK(same(at(*plain, 7, 5), pal(Pal::Moss)));  // the shared 'b'
    CHECK(plain->category == ItemCategory::Misc);
    CHECK(plain->maxStack == 1);
    CHECK(plain->weapon == WeaponClass::None);
    CHECK(plain->iconLayer == 1);
}

TEST_CASE("items: outline off keeps the icon as drawn") {
    const Parsed p = parse(std::string("color a Grass\ncolor b Moss\nitem bare\n  outline off\n") + kSmallIcon);
    REQUIRE(p.ok);
    CHECK(p.db.find("bare")->icon[static_cast<std::size_t>(4 * kIconSize + 5)].a == 0);
}

TEST_CASE("items: errors name the line") {
    const Parsed p = parse(std::string(R"(color a Grass
color b Moss
name orphan
item one
  stack 0
  category food-ish
  weapon wand
  colour x Grass
  color x NotAColor
)") + kSmallIcon + R"(item one
item two
  icon
    ...
)");
    CHECK_FALSE(p.ok);
    CHECK(hasErrorAt(p, 3));   // a key before any item
    CHECK(hasErrorAt(p, 5));   // stack out of range
    CHECK(hasErrorAt(p, 6));   // unknown category
    CHECK(hasErrorAt(p, 7));   // unknown weapon class
    CHECK(hasErrorAt(p, 8));   // unknown key
    CHECK(hasErrorAt(p, 9));   // unknown palette color
    CHECK(hasErrorAt(p, 28));  // duplicate id
    CHECK(hasErrorAt(p, 31));  // short icon row
}

TEST_CASE("items: undefined icon characters and missing icons are errors") {
    Parsed p = parse(std::string("color a Grass\nitem one\n") + kSmallIcon);  // 'b' is not defined
    CHECK_FALSE(p.ok);
    CHECK(hasErrorAt(p, 10));  // the first row using it
    p = parse("item lonely\n  name Lonely\n");
    CHECK_FALSE(p.ok);
    CHECK(hasErrorAt(p, 1));
}

TEST_CASE("items: unknown ids still have a name, a stack size and an icon") {
    const Parsed p = parse(std::string("color a Grass\ncolor b Moss\nitem one\n  stack 5\n") + kSmallIcon);
    REQUIRE(p.ok);
    CHECK(p.db.maxStack("one") == 5);
    CHECK(p.db.maxStack("ghost") == 1);
    CHECK(p.db.name("ghost") == "ghost");
    CHECK(p.db.iconLayer("ghost") == p.db.unknownIconLayer());
    CHECK(p.db.unknownIconLayer() == 1);
    const std::vector<engine::Rgba8> pixels = p.db.iconPixels();
    CHECK(pixels.size() == static_cast<std::size_t>(2 * kIconSize * kIconSize));
}

TEST_CASE("items: outlineIcon rings opaque pixels with black, in the icon's bounds") {
    IconPixels icon = clearIcon();
    icon[0] = pal(Pal::Grass);  // a corner pixel: its outline is clipped at the edges
    icon[static_cast<std::size_t>(8 * kIconSize + 8)] = pal(Pal::Rose);
    outlineIcon(icon);
    CHECK(same(icon[1], pal(Pal::Black)));
    CHECK(same(icon[kIconSize], pal(Pal::Black)));
    CHECK(same(icon[static_cast<std::size_t>(8 * kIconSize + 7)], pal(Pal::Black)));
    CHECK(same(icon[static_cast<std::size_t>(7 * kIconSize + 8)], pal(Pal::Black)));
    CHECK(icon[static_cast<std::size_t>(7 * kIconSize + 7)].a == 0);
    CHECK(same(icon[static_cast<std::size_t>(8 * kIconSize + 8)], pal(Pal::Rose)));
}

TEST_CASE("items: data/items.txt parses and has what the game and world need") {
    const std::optional<std::string> text = engine::readTextFile(RPGLITE_ASSET_DIR "/data/items.txt");
    REQUIRE(text);
    const Parsed p = parse(*text);
    for (const std::string& e : p.errors) INFO(e);
    REQUIRE(p.ok);
    // Every pickable prop gives an item that exists.
    for (std::size_t k = 0; k < kPropKindCount; ++k) {
        const std::string_view item = propInfo(static_cast<PropKind>(k)).item;
        if (!item.empty()) CHECK_MESSAGE(p.db.find(item) != nullptr, item);
    }
    for (const char* id : {"stick", "stone", "flower", "mushroom", "log", "berries", "apple", "coin"}) {
        CHECK_MESSAGE(p.db.find(id) != nullptr, id);
    }
    // One test weapon per class.
    for (int w = 1; w <= static_cast<int>(kLastWeaponClass); ++w) {
        bool found = false;
        for (const ItemDef& item : p.db.items()) found = found || item.weapon == static_cast<WeaponClass>(w);
        CHECK_MESSAGE(found, weaponClassName(static_cast<WeaponClass>(w)));
    }
    // Every icon has something in it and leaves the outline room to show.
    for (const ItemDef& item : p.db.items()) {
        int opaque = 0;
        for (const engine::Rgba8& c : item.icon) opaque += c.a > 0 ? 1 : 0;
        CHECK_MESSAGE(opaque > 20, item.id);
        CHECK_MESSAGE(!item.name.empty(), item.id);
        CHECK_MESSAGE(!item.description.empty(), item.id);
    }
}

TEST_CASE("items: the quality table, its defaults and quality names") {
    ItemDb db;
    std::vector<std::string> errors;
    std::string icon;
    for (int i = 0; i < 16; ++i) icon += "................\n";
    REQUIRE(ItemDb::parse("quality 1 Polished damage=1.1 power=1.2 value=2 color=Mint\n"
                          "quality 4 Mythic\n"
                          "item sword\nname Iron Sword\nicon\n" + icon,
                          db, errors));
    CHECK(db.quality(1).name == "Polished");
    CHECK(db.quality(1).damage == doctest::Approx(1.1f));
    CHECK(db.quality(1).power == doctest::Approx(1.2f));
    CHECK(db.quality(1).value == doctest::Approx(2.0f));
    CHECK(db.quality(1).color == Pal::Mint);
    CHECK(db.quality(4).name == "Mythic");
    CHECK(db.quality(4).damage == doctest::Approx(1.4f));  // unset: the default table's
    CHECK(db.quality(-1).name == "Flawed");
    CHECK(db.quality(-1).value == doctest::Approx(0.5f));
    CHECK(db.quality(-7).level == -1);  // clamped
    CHECK(db.displayName("sword", 0) == "Iron Sword");
    CHECK(db.displayName("sword", 1) == "Polished Iron Sword");
    CHECK(db.displayName(ItemStack{"sword", 1, -1}) == "Flawed Iron Sword");

    for (const char* bad : {"quality 5 Godly\n", "quality 1\n", "quality 1 Fine damage=0\n", "quality 1 Fine color=Plaid\n",
                            "quality 1 Fine luck=2\n"}) {
        errors.clear();
        ItemDb out;
        CHECK_FALSE(ItemDb::parse(bad, out, errors));
        CHECK(errors.size() == 1);
    }

    // The game's table is the agreed one.
    ItemDb game;
    errors.clear();
    const std::optional<std::string> text = engine::readTextFile(RPGLITE_ASSET_DIR "/data/items.txt");
    REQUIRE(text.has_value());
    REQUIRE(ItemDb::parse(*text, game, errors));
    const float damage[] = {0.85f, 1.0f, 1.08f, 1.16f, 1.28f, 1.4f};
    const float value[] = {0.5f, 1.0f, 1.5f, 2.5f, 5.0f, 10.0f};
    const char* names[] = {"Flawed", "Common", "Fine", "Superior", "Masterwork", "Legendary"};
    for (int q = kMinQuality; q <= kMaxQuality; ++q) {
        const QualityDef& def = game.quality(q);
        CHECK(def.name == names[q + 1]);
        CHECK(def.damage == doctest::Approx(damage[q + 1]));
        CHECK(def.power == doctest::Approx(damage[q + 1]));
        CHECK(def.value == doctest::Approx(value[q + 1]));
    }
}
