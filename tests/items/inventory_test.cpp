#include <doctest/doctest.h>

#include <string>

#include "game/items/inventory.h"
#include "game/items/items.h"

using namespace rpg;

namespace {

// stick stacks to 10, sword to 1.
ItemDb testDb() {
    ItemDb db;
    ItemDef stick;
    stick.id = "stick";
    stick.maxStack = 10;
    db.add(stick);
    ItemDef sword;
    sword.id = "sword";
    sword.maxStack = 1;
    db.add(sword);
    ItemDef apple;
    apple.id = "apple";
    apple.maxStack = 5;
    db.add(apple);
    return db;
}

}  // namespace

TEST_CASE("inventory: add tops up stacks first, then fills empty slots in order") {
    const ItemDb db = testDb();
    Container c(4);
    CHECK(c.add(db, "stick", 4) == 0);
    CHECK(c[0].item == "stick");
    CHECK(c[0].count == 4);
    c[2] = {"stick", 8};
    CHECK(c.add(db, "stick", 9) == 0);  // 0 -> 10, 2 -> 10, then 1 more in slot 1
    CHECK(c[0].count == 10);
    CHECK(c[1].count == 1);
    CHECK(c[2].count == 10);
    CHECK(c.count("stick") == 21);
    CHECK(c.room(db, "stick") == 9 + 10);
    CHECK(c.add(db, "stick", 30) == 11);  // only 19 fit
    CHECK(c.count("stick") == 40);
    CHECK(c.room(db, "stick") == 0);
    CHECK(c.add(db, "apple", 1) == 1);  // full of sticks
}

TEST_CASE("inventory: unstackable items take a slot each; ranges limit where things go") {
    const ItemDb db = testDb();
    Container c(6);
    CHECK(c.add(db, "sword", 3, 2, 4) == 1);  // slots 2 and 3 only
    CHECK(c[0].empty());
    CHECK(c[2].item == "sword");
    CHECK(c[3].count == 1);
    CHECK(c[4].empty());
    CHECK(c.room(db, "sword", 2, 4) == 0);
    CHECK(c.room(db, "sword") == 4);
    CHECK(c.add(db, "stick", 0) == 0);
    CHECK(c.add(db, "", 5) == 0);
}

TEST_CASE("inventory: remove takes from the last slots first and clears empty ones") {
    const ItemDb db = testDb();
    Container c(3);
    c[0] = {"stick", 5};
    c[1] = {"apple", 2};
    c[2] = {"stick", 3};
    CHECK(c.remove("stick", 4) == 4);
    CHECK(c[2].empty());
    CHECK(c[2].item.empty());
    CHECK(c[0].count == 4);
    CHECK(c.remove("stick", 10) == 4);
    CHECK(c.count("stick") == 0);
    CHECK(c.remove("sword", 1) == 0);
    CHECK_FALSE(c.empty());
    c.clear();
    CHECK(c.empty());
}

TEST_CASE("inventory: left click picks up, puts down, merges and swaps") {
    const ItemDb db = testDb();
    ItemStack cursor;
    ItemStack slot{"stick", 6};
    leftClickSlot(cursor, slot, db);  // pick up the whole stack
    CHECK(cursor.count == 6);
    CHECK(slot.empty());
    leftClickSlot(cursor, slot, db);  // put it all down
    CHECK(cursor.empty());
    CHECK(slot.count == 6);

    cursor = {"stick", 7};
    leftClickSlot(cursor, slot, db);  // merge up to the max: 6 + 4 = 10, 3 stay held
    CHECK(slot.count == 10);
    CHECK(cursor.count == 3);
    CHECK(cursor.item == "stick");

    cursor = {"apple", 2};
    leftClickSlot(cursor, slot, db);  // different items swap
    CHECK(slot.item == "apple");
    CHECK(slot.count == 2);
    CHECK(cursor.item == "stick");
    CHECK(cursor.count == 10);

    ItemStack empty;
    ItemStack nothing;
    leftClickSlot(empty, nothing, db);
    CHECK(empty.empty());
    CHECK(nothing.empty());
}

TEST_CASE("inventory: right click takes half rounded up, or puts down one") {
    const ItemDb db = testDb();
    ItemStack cursor;
    ItemStack slot{"stick", 7};
    rightClickSlot(cursor, slot, db);
    CHECK(cursor.count == 4);
    CHECK(slot.count == 3);
    rightClickSlot(cursor, slot, db);  // same item: one goes down
    CHECK(cursor.count == 3);
    CHECK(slot.count == 4);
    ItemStack other;
    rightClickSlot(cursor, other, db);  // empty slot: one goes down
    CHECK(other.item == "stick");
    CHECK(other.count == 1);
    CHECK(cursor.count == 2);
    ItemStack apples{"apple", 3};
    rightClickSlot(cursor, apples, db);  // a different item: nothing happens
    CHECK(apples.count == 3);
    CHECK(cursor.count == 2);
    ItemStack one{"stick", 1};
    ItemStack hand;
    rightClickSlot(hand, one, db);  // half of one is one
    CHECK(hand.count == 1);
    CHECK(one.empty());
    ItemStack full{"stick", 10};
    rightClickSlot(hand, full, db);  // no room: nothing happens
    CHECK(hand.count == 1);
    CHECK(full.count == 10);
    rightClickSlot(hand, other, db);  // the last one held goes down and the hand empties
    CHECK(hand.empty());
    CHECK(other.count == 2);
}

TEST_CASE("inventory: quick move sends a stack across and keeps what doesn't fit") {
    const ItemDb db = testDb();
    Container to(2);
    to[0] = {"stick", 9};
    to[1] = {"sword", 1};
    ItemStack slot{"stick", 5};
    CHECK(quickMove(slot, to, db) == 1);
    CHECK(slot.count == 4);
    CHECK(to[0].count == 10);
    to[1].clear();
    CHECK(quickMove(slot, to, db) == 4);
    CHECK(slot.empty());
    CHECK(to[1].count == 4);
}

TEST_CASE("inventory: the player's hotbar fills before the backpack") {
    const ItemDb db = testDb();
    PlayerInventory inv;
    CHECK(inv.slots.size() == PlayerInventory::kHotbarSlots + PlayerInventory::kBackpackSlots);
    CHECK(inv.add(db, "sword", 10) == 0);
    for (int i = 0; i < PlayerInventory::kHotbarSlots; ++i) CHECK(inv.hotbar(i).item == "sword");
    CHECK(inv.backpack(0).item == "sword");
    CHECK(inv.backpack(1).item == "sword");
    CHECK(inv.backpack(2).empty());
    inv.selected = 3;
    CHECK(inv.selectedStack().item == "sword");
    CHECK(inv.count("sword") == 10);
    CHECK(inv.remove("sword", 2) == 2);
    CHECK(inv.backpack(1).empty());
}

TEST_CASE("inventory: stacks only merge with the same quality; every rule keeps it") {
    ItemDb db = testDb();
    ItemDef ingot;
    ingot.id = "ingot";
    ingot.maxStack = 10;
    db.add(ingot);
    Container c(4);
    // add() tops up only stacks of the same quality, then fills empty slots with it.
    CHECK(c.add(db, ItemStack{"ingot", 3, 0}) == 0);
    CHECK(c.add(db, ItemStack{"ingot", 2, 1}) == 0);
    CHECK(c.add(db, ItemStack{"ingot", 4, 1}) == 0);
    CHECK(c[0].count == 3);
    CHECK(c[0].quality == 0);
    CHECK(c[1].count == 6);
    CHECK(c[1].quality == 1);
    CHECK(c.count("ingot") == 9);  // any quality
    CHECK(c.count("ingot", 1) == 6);
    CHECK(c.count("ingot", 2) == 0);
    CHECK(c.room(db, "ingot", 1, 0, -1) == 4 + 10 + 10);
    CHECK(c.room(db, "ingot", 2, 0, -1) == 20);  // only the empty slots
    CHECK(c.add(db, "ingot", 9) == 0);           // Common: tops up slot 0, then slot 2
    CHECK(c[0].count == 10);
    CHECK(c[1].count == 6);
    CHECK(c[2].count == 2);
    CHECK(c[2].quality == 0);

    // Clicks: a different quality swaps instead of merging; picking up half keeps it.
    ItemStack cursor{"ingot", 3, 1};
    leftClickSlot(cursor, c[0], db);  // Common slot: swapped
    CHECK(c[0].quality == 1);
    CHECK(c[0].count == 3);
    CHECK(cursor.quality == 0);
    CHECK(cursor.count == 10);
    leftClickSlot(cursor, c[3], db);  // into the empty slot
    CHECK(c[3].count == 10);
    CHECK(c[3].quality == 0);
    rightClickSlot(cursor, c[1], db);  // half of the Fine stack
    CHECK(cursor.count == 3);
    CHECK(cursor.quality == 1);
    rightClickSlot(cursor, c[2], db);  // one onto a Common stack: refused
    CHECK(c[2].count == 2);
    CHECK(cursor.count == 3);
    rightClickSlot(cursor, c[0], db);  // one onto the Fine one
    CHECK(c[0].count == 4);
    CHECK(cursor.count == 2);
    leftClickSlot(cursor, c[0], db);   // the rest merges with the same quality
    CHECK(c[0].count == 6);
    CHECK(cursor.empty());
    CHECK(cursor.quality == 0);  // cleared

    // Shift-click moves keep the quality.
    Container chest(2);
    CHECK(quickMove(c[0], chest, db) == 6);
    CHECK(chest[0].quality == 1);
    CHECK(c[0].empty());

    // Removing (crafting inputs) takes any quality.
    CHECK(c.remove("ingot", 30) == 3 + 2 + 10);
    CHECK(c.empty());
}

TEST_CASE("inventory: forged pieces of different shapes never merge; every rule keeps the shape") {
    ItemDb db = testDb();
    ItemDef ingot;
    ingot.id = "ingot";
    ingot.maxStack = 10;
    db.add(ingot);
    ForgedShape a;
    a.length = 30;
    a.thick.fill(64);
    a.center.fill(112);
    ForgedShape b = a;
    b.thick[5] = 80;  // one column a cell thicker
    const ItemStack pieceA{"ingot", 1, 1, a}, pieceB{"ingot", 1, 1, b}, plain{"ingot", 1, 1};
    CHECK(pieceA.sameKind(pieceA));
    CHECK_FALSE(pieceA.sameKind(pieceB));
    CHECK_FALSE(pieceA.sameKind(plain));
    CHECK(plain.sameKind("ingot", 1));
    CHECK_FALSE(pieceA.sameKind("ingot", 1));
    CHECK(pieceA.sameKind("ingot", 1, a));

    Container c(4);
    CHECK(c.add(db, pieceA) == 0);
    CHECK(c.add(db, pieceB) == 0);
    CHECK(c.add(db, pieceA) == 0);  // tops up its own shape only
    CHECK(c.add(db, plain) == 0);
    CHECK(c[0].count == 2);
    CHECK(c[0].shape == a);
    CHECK(c[1].count == 1);
    CHECK(c[1].shape == b);
    CHECK(c[2].shape.empty());
    CHECK(c.count("ingot", 1) == 4);                  // counts ignore the shape
    CHECK(c.room(db, pieceA) == 8 + 10);              // its own stack and the empty slot
    CHECK(c.room(db, "ingot", 1, 0, -1) == 9 + 10);  // the plain stack and the empty slot

    // Clicks: another shape swaps instead of merging; half a stack keeps its shape.
    ItemStack cursor = pieceB;
    leftClickSlot(cursor, c[0], db);
    CHECK(c[0].shape == b);
    CHECK(cursor.shape == a);
    CHECK(cursor.count == 2);
    ItemStack half;
    rightClickSlot(half, cursor, db);
    CHECK(half.shape == a);
    CHECK(half.count == 1);
    rightClickSlot(half, c[3], db);  // put one down in the empty slot
    CHECK(c[3].shape == a);
    CHECK(half.empty());
    CHECK(half.shape.empty());  // a cleared stack forgets it
    // A shift-click carries it across.
    Container chest(2);
    CHECK(quickMove(c[3], chest, db) == 1);
    CHECK(chest[0].shape == a);
}

TEST_CASE("forged shapes: one hex word, read back exactly; anything else is no shape") {
    ForgedShape s;
    s.length = 38;
    for (int k = 0; k < kShapeColumns; ++k) {
        s.thick[static_cast<std::size_t>(k)] = static_cast<std::uint8_t>(16 + 7 * k);
        s.center[static_cast<std::size_t>(k)] = static_cast<std::uint8_t>(112 + (k % 3));
        s.edge[static_cast<std::size_t>(k)] = static_cast<std::uint8_t>(k * 11);
    }
    const std::string text = encodeShape(s);
    CHECK(text.size() == 2 * (2 + 3 * kShapeColumns));
    CHECK(text.find_first_not_of("0123456789abcdef") == std::string::npos);
    REQUIRE(decodeShape(text).has_value());
    CHECK(*decodeShape(text) == s);
    CHECK(encodeShape(ForgedShape{}).empty());
    CHECK_FALSE(decodeShape("").has_value());
    CHECK_FALSE(decodeShape(text.substr(1)).has_value());            // cut short
    CHECK_FALSE(decodeShape("02" + text.substr(2)).has_value());     // another version
    CHECK_FALSE(decodeShape(text.substr(0, 10) + "zz" + text.substr(12)).has_value());
    // Samples: column middles exactly, linear between, level past the ends.
    CHECK(s.at((0.5f + 3.0f) / kShapeColumns).thick == doctest::Approx(s.thickness(3)));
    CHECK(s.at((1.0f + 3.0f) / kShapeColumns).thick == doctest::Approx(0.5f * (s.thickness(3) + s.thickness(4))));
    CHECK(s.at(0.0f).thick == doctest::Approx(s.thickness(0)));
    CHECK(s.at(1.0f).thick == doctest::Approx(s.thickness(kShapeColumns - 1)));
}
