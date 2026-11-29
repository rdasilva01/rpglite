#include <doctest/doctest.h>

#include <algorithm>
#include <optional>
#include <string>
#include <vector>

#include "engine/core/file.h"
#include "game/character/appearance.h"
#include "game/character/character_builder.h"
#include "game/character/character_db.h"
#include "game/crafting/recipes.h"
#include "game/equipment/equipment.h"
#include "game/equipment/equipment_panel.h"
#include "game/items/items.h"
#include "game/save/save_game.h"
#include "game/skills/skills.h"
#include "game/trade/shops.h"
#include "game/ui/inventory_screen.h"

using namespace rpg;

namespace {

std::string fileText(const char* path) {
    const std::optional<std::string> text = engine::readTextFile(path);
    REQUIRE_MESSAGE(text.has_value(), path);
    return *text;
}

std::string blankIcon() {
    std::string icon = "  icon\n";
    for (int i = 0; i < 16; ++i) icon += i == 7 ? "    ......aaaa......\n" : "    ................\n";
    return icon;
}

// A small item file: a helmet, a stack of rings, a tunic, a sword, a stick.
ItemDb testItems() {
    const std::string text = "color a Sand\n"
                             "item cap\n  name Cap\n  category armor\n  equip head defense=4\n"
                             "  wear helmet main=metal_iron trim=Slate accent=Rose\n" + blankIcon() +
                             "item helm\n  name Helm\n  category armor\n  tier 3\n  equip head defense=10\n"
                             "  wear helmet main=metal_iron\n" + blankIcon() +
                             "item ring\n  name Ring\n  category armor\n  stack 5\n  equip ring health=10 damage=5\n" + blankIcon() +
                             "item tunic\n  name Tunic\n  category armor\n  equip chest defense=3\n  wear tunic main=cloth_sky\n" +
                             blankIcon() + "item sword\n  name Sword\n  category weapon\n  weapon sword\n" + blankIcon() +
                             "item stick\n  name Stick\n  category material\n  stack 64\n" + blankIcon();
    ItemDb db;
    std::vector<std::string> errors;
    const bool ok = ItemDb::parse(text, db, errors);
    for (const std::string& e : errors) MESSAGE(e);
    REQUIRE(ok);
    return db;
}

}  // namespace

TEST_CASE("equipment: items parse their slot, stats and worn look; bad lines are reported") {
    const ItemDb db = testItems();
    const ItemDef* cap = db.find("cap");
    REQUIRE(cap);
    CHECK(cap->category == ItemCategory::Armor);
    REQUIRE(cap->equip.wearable());
    CHECK(*cap->equip.slot == EquipSlot::Head);
    CHECK(cap->equip.stats.defense == doctest::Approx(4.0f));
    REQUIRE(cap->equip.wear);
    CHECK(cap->equip.wear->kind == PieceKind::Helmet);
    REQUIRE(cap->equip.wear->main.size() == 1);
    CHECK(cap->equip.wear->main[0] == Dye::ofMaterial("metal_iron"));
    CHECK(cap->equip.wear->trim[0] == Dye::ofColor(Pal::Slate));
    const ItemDef* ring = db.find("ring");
    REQUIRE(ring);
    CHECK(*ring->equip.slot == EquipSlot::Ring);
    CHECK_FALSE(ring->equip.wear);
    CHECK(ring->equip.stats.health == doctest::Approx(10.0f));
    CHECK(ring->equip.stats.damage == doctest::Approx(0.05f));  // written in percent
    CHECK_FALSE(db.find("sword")->equip.wearable());
    CHECK(equipKind(*db.find("helm")) == "Armor - Head, tier 3");
    CHECK(equipKind(*ring) == "Accessory - Ring");

    for (const char* bad : {
             "  equip hat defense=2\n",                         // no such slot
             "  equip head defense=-1\n",                       // negative
             "  equip head armor=3\n",                          // no such stat
             "  equip head\n  wear boots\n",                    // boots aren't worn on the head
             "  wear helmet\n",                                 // a look without a slot
             "  equip ring\n  wear helmet\n",                   // rings don't show
             "  equip head\n  wear helmet main=NotAColor\n",    // a paint that isn't one
             "  equip head\n  wear crown\n",                    // no such piece
         }) {
        CAPTURE(bad);
        ItemDb out;
        std::vector<std::string> errors;
        CHECK_FALSE(ItemDb::parse("color a Sand\nitem x\n  name X\n" + std::string(bad) + blankIcon(), out, errors));
        CHECK_FALSE(errors.empty());
    }
    // The quality table's defense: its own key, defaulting like damage.
    ItemDb q;
    std::vector<std::string> errors;
    REQUIRE(ItemDb::parse("quality 2 Superior damage=1.2 defense=1.3\n", q, errors));
    CHECK(q.quality(2).defense == doctest::Approx(1.3f));
    CHECK(q.quality(1).defense == doctest::Approx(defaultQuality(1).damage));
    CHECK(defaultQuality(4).defense == doctest::Approx(1.4f));
}

TEST_CASE("equipment: only what fits goes on; clicks swap, take off and put on") {
    const ItemDb db = testItems();
    PlayerEquipment worn;
    ItemStack cursor{"sword", 1, 0};
    ItemStack& head = worn.at(EquipSlot::Head);
    CHECK_FALSE(clickEquipSlot(cursor, head, EquipSlot::Head, db));  // a sword isn't worn
    CHECK(head.empty());
    cursor = {"tunic", 1, 0};
    CHECK_FALSE(clickEquipSlot(cursor, head, EquipSlot::Head, db));  // a tunic, not on the head
    cursor = {"cap", 1, 0};
    CHECK(clickEquipSlot(cursor, head, EquipSlot::Head, db));
    CHECK(cursor.empty());
    CHECK(head.item == "cap");
    cursor = {"helm", 1, 2};
    CHECK(clickEquipSlot(cursor, head, EquipSlot::Head, db));  // swapped
    CHECK(head.sameKind({"helm", 1, 2}));
    CHECK(cursor.item == "cap");
    cursor.clear();
    CHECK(clickEquipSlot(cursor, head, EquipSlot::Head, db));  // taken off onto the mouse
    CHECK(cursor.sameKind({"helm", 1, 2}));
    CHECK(head.empty());
    // One off a stack.
    cursor = {"ring", 3, 0};
    ItemStack& ring = worn.at(EquipSlot::Ring);
    CHECK(clickEquipSlot(cursor, ring, EquipSlot::Ring, db));
    CHECK(ring.count == 1);
    CHECK(cursor.count == 2);
    CHECK_FALSE(clickEquipSlot(cursor, ring, EquipSlot::Ring, db));  // can't swap a stack for one

    // Shift-clicks: from the inventory it goes on, what was worn takes its place.
    PlayerInventory inv;
    inv.slots[8] = {"helm", 1, 1};
    worn.at(EquipSlot::Head) = {"cap", 1, 0};
    CHECK(equipFrom(inv.slots[8], worn, inv.slots, db));
    CHECK(worn.at(EquipSlot::Head).sameKind({"helm", 1, 1}));
    CHECK(inv.slots[8].item == "cap");
    CHECK_FALSE(equipFrom(inv.slots[0] = {"stick", 5, 0}, worn, inv.slots, db));  // not wearable
    // ...and back off into the backpack first.
    CHECK(unequipInto(worn.at(EquipSlot::Head), inv.slots, db, PlayerInventory::kBackpackBegin));
    CHECK(worn.at(EquipSlot::Head).empty());
    CHECK(inv.slots[9].sameKind({"helm", 1, 1}));
    // A full inventory keeps it on.
    for (int i = 0; i < inv.slots.size(); ++i) inv.slots[i] = {"stick", 64, 0};
    worn.at(EquipSlot::Chest) = {"tunic", 1, 0};
    CHECK_FALSE(unequipInto(worn.at(EquipSlot::Chest), inv.slots, db, PlayerInventory::kBackpackBegin));
    CHECK(worn.at(EquipSlot::Chest).item == "tunic");
}

TEST_CASE("equipment: defense softens blows on a curve that never reaches zero; quality scales it") {
    CHECK(damageAfterDefense(10.0f, 0.0f) == doctest::Approx(10.0f));
    CHECK(damageAfterDefense(10.0f, kDefenseHalf) == doctest::Approx(5.0f));
    CHECK(blockedShare(2.0f * kDefenseHalf) == doctest::Approx(2.0f / 3.0f));
    float last = 1e9f;
    for (float d = 0.0f; d <= 2000.0f; d += 25.0f) {
        const float taken = damageAfterDefense(20.0f, d);
        CHECK(taken > 0.0f);
        CHECK(taken < last);
        last = taken;
    }
    CHECK(damageAfterDefense(20.0f, -5.0f) == doctest::Approx(20.0f));  // never more than the blow

    const ItemDb db = testItems();
    PlayerEquipment worn;
    worn.at(EquipSlot::Head) = {"helm", 1, 2};   // Superior: x1.16
    worn.at(EquipSlot::Chest) = {"tunic", 1, 0};
    worn.at(EquipSlot::Ring) = {"ring", 1, 0};
    const EquipStats total = totalStats(db, worn);
    CHECK(total.defense == doctest::Approx(10.0f * 1.16f + 3.0f));
    CHECK(total.health == doctest::Approx(10.0f));
    CHECK(total.damage == doctest::Approx(0.05f));
    worn.at(EquipSlot::Feet) = {"helm", 1, 0};  // in the wrong slot (an edited save): counts nothing
    CHECK(totalStats(db, worn).defense == doctest::Approx(total.defense));
    CHECK(statsText(total).starts_with("Defense 14.6"));

    // The tooltip's details: its defense and what wearing it would do.
    const ItemStack other{"cap", 1, 0};
    const std::vector<EquipLine> lines = equipDetails(db, other, &worn);
    REQUIRE(lines.size() == 2);
    CHECK(lines[0].text == "Defense 4");
    CHECK(lines[1].color == Pal::Rose);  // worse than the helm worn now
    const std::vector<EquipLine> wornLines = equipDetails(db, worn.at(EquipSlot::Head), &worn);
    CHECK(wornLines[0].text.find("Superior +16%") != std::string::npos);
    CHECK(wornLines.back().text.starts_with("Worn: blows -"));
}

TEST_CASE("equipment: worn pieces replace the outfit's; taking them off brings it back") {
    const ItemDb db = testItems();
    CharacterDb chars;
    std::vector<std::string> errors;
    REQUIRE(CharacterDb::parse(fileText(RPGLITE_ASSET_DIR "/data/characters.txt"), chars, errors));
    const Appearance base = defaultAppearance(chars, "human", "warrior");
    PlayerEquipment worn;
    Appearance a = base;
    dress(a, db, worn);
    CHECK(resolveOutfit(chars, a)[0].kind == PieceKind::Bandana);  // the warrior's own
    const std::string bare = lookKey(db, worn);

    worn.at(EquipSlot::Head) = {"cap", 1, 0};
    worn.at(EquipSlot::Chest) = {"tunic", 1, 0};
    worn.at(EquipSlot::Ring) = {"ring", 1, 0};
    a = base;
    dress(a, db, worn);
    const Outfit outfit = resolveOutfit(chars, a);
    CHECK(outfit[static_cast<std::size_t>(Slot::Head)].kind == PieceKind::Helmet);
    CHECK(outfit[static_cast<std::size_t>(Slot::Head)].main == Dye::ofMaterial("metal_iron"));
    CHECK(outfit[static_cast<std::size_t>(Slot::Chest)].kind == PieceKind::Tunic);
    CHECK(outfit[static_cast<std::size_t>(Slot::Back)].kind == PieceKind::Cape);  // untouched
    const std::string dressed = lookKey(db, worn);
    CHECK(dressed != bare);
    worn.at(EquipSlot::Ring).clear();
    CHECK(lookKey(db, worn) == dressed);  // rings don't show: same look
    worn.at(EquipSlot::Head).clear();
    worn.at(EquipSlot::Chest).clear();
    CHECK(lookKey(db, worn) == bare);
    a = base;
    dress(a, db, worn);
    CHECK(resolveOutfit(chars, a)[static_cast<std::size_t>(Slot::Chest)].kind == PieceKind::Padded);  // back to the class's
}

TEST_CASE("equipment: a save keeps what's worn; older saves wear nothing") {
    SaveGame game;
    game.seed = 5;
    game.equipment.at(EquipSlot::Head) = {"iron_helmet", 1, 3};
    game.equipment.at(EquipSlot::Ring) = {"silver_ring", 1, 0};
    game.equipment.at(EquipSlot::Back) = {"some_future_cloak", 1, 0};  // unknown ids are kept
    const std::string text = formatSave(game);
    CHECK(text.find("[equipment]") != std::string::npos);
    SaveGame back;
    std::string error;
    REQUIRE(parseSave(text, back, error));
    for (int i = 0; i < kEquipSlots; ++i) {
        CAPTURE(i);
        CHECK(back.equipment.slots[i].sameKind(game.equipment.slots[i]));
        CHECK(back.equipment.slots[i].count == game.equipment.slots[i].count);
    }
    CHECK(formatSave(back) == text);
    // Without the section: nothing worn.
    std::string old = text.substr(0, text.find("[equipment]")) + "end\n";
    SaveGame older;
    REQUIRE(parseSave(old, older, error));
    CHECK(older.equipment.slots.empty());
}

TEST_CASE("equipment: the game's armor ladder, its recipes, and every race wearing it") {
    ItemDb items;
    std::vector<std::string> errors;
    const bool itemsOk = ItemDb::parse(fileText(RPGLITE_ASSET_DIR "/data/items.txt"), items, errors);
    for (const std::string& e : errors) MESSAGE(e);
    REQUIRE(itemsOk);
    SkillDb skills;
    REQUIRE(SkillDb::parse(fileText(RPGLITE_ASSET_DIR "/data/skills.txt"), skills, errors));
    RecipeDb recipes;
    REQUIRE(RecipeDb::parse(fileText(RPGLITE_ASSET_DIR "/data/recipes.txt"), recipes, errors));
    CHECK(recipes.validate(items, skills, errors));
    for (const std::string& e : errors) MESSAGE(e);
    CharacterDb chars;
    REQUIRE(CharacterDb::parse(fileText(RPGLITE_ASSET_DIR "/data/characters.txt"), chars, errors));

    const auto recipeFor = [&](const std::string& id) -> const RecipeDef* {
        for (const RecipeDef& r : recipes.recipes()) {
            if (r.output.item == id) return &r;
        }
        return nullptr;
    };
    // Every wearable can be made, shows (unless it's an accessory) and gives something.
    int wearables = 0;
    for (const ItemDef& item : items.items()) {
        if (!item.equip.wearable()) continue;
        CAPTURE(item.id);
        ++wearables;
        CHECK(item.category == ItemCategory::Armor);
        CHECK(item.maxStack == 1);
        CHECK(item.equip.stats.any());
        CHECK(item.equip.wear.has_value() == !isAccessory(*item.equip.slot));
        CHECK(recipeFor(item.id) != nullptr);
    }
    CHECK(wearables >= 40);
    // Five metals, five pieces each: defense climbs tier by tier, and so does the Smithing
    // the anvil asks; the full sets block more and more of a blow.
    const char* metals[] = {"copper", "iron", "silver", "gold", "moonsteel"};
    const char* pieces[] = {"helmet", "cuirass", "greaves", "boots", "gauntlets"};
    float lastSet = 0.0f;
    for (int t = 0; t < 5; ++t) {
        CAPTURE(metals[t]);
        PlayerEquipment set;
        for (const char* piece : pieces) {
            const std::string id = std::string(metals[t]) + "_" + piece;
            CAPTURE(id);
            const ItemDef* def = items.find(id);
            REQUIRE(def);
            CHECK(def->tier == t + 2);
            const RecipeDef* r = recipeFor(id);
            REQUIRE(r);
            CHECK(r->station == Station::Anvil);
            CHECK(r->skill == "smithing");
            CHECK(r->level > (t == 0 ? 0 : t * 10 - 1));
            set.at(*def->equip.slot) = {id, 1, 0};
            if (t > 0) {
                const ItemDef* lower = items.find(std::string(metals[t - 1]) + "_" + piece);
                CHECK(def->equip.stats.defense > lower->equip.stats.defense);
            }
        }
        const float total = totalStats(items, set).defense;
        CHECK(total > lastSet);
        lastSet = total;
        // A full set softens a blow by a quarter to two thirds, never all of it.
        CHECK(blockedShare(total) > 0.25f);
        CHECK(blockedShare(total) < 0.7f);

        // Every race wears it, with a cloak: the model builds, its rig fits the shader, the
        // look is the armor's, and the race's features are still there.
        set.at(EquipSlot::Back) = {"fur_cloak", 1, 0};
        for (const RaceDef& race : chars.races()) {
            CAPTURE(race.id);
            Appearance a = defaultAppearance(chars, race.id, "adventurer");
            dress(a, items, set);
            const CharacterBuild build = buildCharacter(chars, a, {});
            CHECK(static_cast<int>(build.rig.bones.size()) <= kMaxCharacterBones);
            CHECK_FALSE(build.mesh.vertices.empty());
            CHECK(build.shape.height == doctest::Approx(race.height).epsilon(0.05));
            const Outfit worn = resolveOutfit(chars, a);
            CHECK(worn[static_cast<std::size_t>(Slot::Head)].kind == PieceKind::Helmet);
            CHECK(worn[static_cast<std::size_t>(Slot::Chest)].kind == PieceKind::Padded);
            CHECK(worn[static_cast<std::size_t>(Slot::Back)].kind == PieceKind::Cloak);
            const Appearance bare = defaultAppearance(chars, race.id, "adventurer");
            const CharacterShape plain = buildCharacter(chars, bare, {}).shape;
            CHECK(build.shape.hasEars == plain.hasEars);
            CHECK(build.shape.hasTail == plain.hasTail);
            CHECK(build.shape.hasWings == plain.hasWings);
        }
    }
    // The cloth and leather goods come from wool and hides at the workbench (Tailoring).
    for (const char* id : {"cloth", "leather", "wool_tunic", "leather_jerkin", "leather_boots"}) {
        CAPTURE(id);
        const RecipeDef* r = recipeFor(id);
        REQUIRE(r);
        CHECK(r->station == Station::Workbench);
        CHECK(r->skill == "tailoring");
    }
    REQUIRE(skills.find("tailoring"));
    CHECK(skills.find("tailoring")->group == "Crafting");
}

TEST_CASE("equipment: the inventory window fits the Equipment panel at the top left at 1600x900 and 1080p") {
    for (const auto [w, h] : {std::pair{1600, 900}, std::pair{1920, 1080}, std::pair{1280, 720}, std::pair{2560, 1440}}) {
        CAPTURE(w);
        const ui::Canvas canvas = ui::Canvas::forWindow(w, h);
        const InventoryScreen::Layout l = InventoryScreen::layout(InventoryScreen::Mode::Inventory, canvas, 0, "Crafting");
        const auto find = [&](const std::string& title) {
            for (const InventoryScreen::PanelView& p : l.panels) {
                if (p.title == title) return p.rect;
            }
            FAIL("no panel " << title);
            return engine::UiRect{};
        };
        const engine::UiRect equip = find("Equipment"), backpack = find("Backpack"), crafting = l.crafting;
        // Every panel on screen, none overlapping.
        for (const InventoryScreen::PanelView& p : l.panels) {
            CHECK(p.rect.x >= 0.0f);
            CHECK(p.rect.y >= 0.0f);
            CHECK(p.rect.right() <= static_cast<float>(w));
            CHECK(p.rect.bottom() <= static_cast<float>(h));
            for (const InventoryScreen::PanelView& q : l.panels) {
                if (&p == &q) continue;
                const bool apart = p.rect.right() <= q.rect.x || q.rect.right() <= p.rect.x || p.rect.bottom() <= q.rect.y ||
                                   q.rect.bottom() <= p.rect.y;
                CHECK_MESSAGE(apart, p.title << " / " << q.title);
            }
        }
        // The Equipment panel: top left, over the backpack, left of the crafting panel.
        CHECK(equip.x == backpack.x);
        CHECK(equip.bottom() < backpack.y);
        CHECK(equip.right() < crafting.x);
        CHECK(crafting.w >= canvas.px(186.0f));
        // Its eight slots, inside it; and the stats line.
        int slots = 0;
        for (const InventoryScreen::SlotView& s : l.slots) {
            if (s.group != InventoryScreen::Group::Equipment) continue;
            ++slots;
            CHECK(s.rect.x >= equip.x);
            CHECK(s.rect.right() <= equip.right());
            CHECK(s.rect.bottom() <= l.equipStats.y);
        }
        CHECK(slots == kEquipSlots);
        CHECK(l.equipStats.bottom() <= equip.bottom());
        // The other windows have no equipment slots.
        const InventoryScreen::Layout chest = InventoryScreen::layout(InventoryScreen::Mode::Chest, canvas, 16, "Chest");
        CHECK(std::none_of(chest.slots.begin(), chest.slots.end(),
                           [](const InventoryScreen::SlotView& s) { return s.group == InventoryScreen::Group::Equipment; }));
    }
}
