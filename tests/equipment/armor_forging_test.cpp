// Forging armor (data/forging.txt's armor classes: head, chest, legs, feet, hands): a decent
// smith following the instructions makes Fine pieces, as with blades; the forged quality
// scales the defense. The helpers mirror tests/forging/forging_test.cpp's decent smith.

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "engine/core/file.h"
#include "game/combat/weapon_models.h"
#include "game/crafting/recipes.h"
#include "game/equipment/equipment.h"
#include "game/forging/forge_data.h"
#include "game/forging/forge_piece.h"
#include "game/forging/forge_session.h"
#include "game/forging/forging.h"
#include "game/items/items.h"
#include "game/skills/skills.h"
#include "game/ui/forged_silhouette.h"
#include "game/world/ground_items.h"

using namespace rpg;

namespace {

constexpr EquipSlot kArmorSlots[] = {EquipSlot::Head, EquipSlot::Chest, EquipSlot::Legs, EquipSlot::Feet, EquipSlot::Hands};

std::string fileText(const char* path) {
    const std::optional<std::string> text = engine::readTextFile(path);
    REQUIRE_MESSAGE(text.has_value(), path);
    return *text;
}

ForgeDb parseForge(const std::string& text) {
    ForgeDb out;
    std::vector<std::string> errors;
    const bool ok = ForgeDb::parse(text, out, errors);
    for (const std::string& e : errors) MESSAGE(e);
    REQUIRE(ok);
    return out;
}

const ForgeDb& gameDb() {
    static const ForgeDb db = parseForge(fileText(RPGLITE_ASSET_DIR "/data/forging.txt"));
    return db;
}

// Where a decent smith aims (as in forging_test.cpp): drawing out where the bar is thicker
// than the target, flattening where it's thinner, bending each arm in turn.
float aimFor(const ForgeSession& s, const TechniqueDef& t, int nth) {
    const ForgeProfile& p = s.piece().shape;
    const ForgeProfile& target = s.forgeClass().target;
    int shift = 0;
    shapeFit(p, target, &shift);
    const auto targetThick = [&](int i) {
        const int c = i - shift;
        return c >= 0 && c < kForgeColumns ? target.thick[static_cast<std::size_t>(c)] : 0.0f;
    };
    const auto best = [&](auto score) {
        float bestScore = -1e9f;
        int bestColumn = p.first();
        for (int c = p.first(); c <= p.last(); ++c) {
            float sum = 0.0f;
            for (int k = c - 2; k <= c + 2; ++k) {
                if (k >= 0 && k < kForgeColumns) sum += score(k);
            }
            if (sum > bestScore) bestScore = sum, bestColumn = c;
        }
        return static_cast<float>(bestColumn) + 0.5f;
    };
    switch (t.effect) {
        case StrikeEffect::Draw: return best([&](int k) { return p.thick[static_cast<std::size_t>(k)] - targetThick(k); });
        case StrikeEffect::Upset: return best([&](int k) { return targetThick(k) - p.thick[static_cast<std::size_t>(k)]; });
        case StrikeEffect::Bend: return p.middle() + (nth % 2 == 0 ? -3.0f : 3.0f);
        default: return p.middle();
    }
}

struct Played {
    ForgeScore score;
    ForgePiece piece;
    std::string script;  // as --forge-script plays it
};

// One piece of an armor class, its instructions (plus `extra` before them) played well.
Played forgeArmor(const ForgeDb& db, EquipSlot slot, const std::vector<std::string>& steps, float timingOffset = 0.0f) {
    ForgeSetup setup;
    setup.item = "test";
    setup.metal = "iron";
    setup.armor = slot;
    setup.seed = 77;
    ForgeSession s(db, setup);
    std::vector<int> nth(db.techniques().size(), 0);
    const auto wait = [&](float seconds) {
        for (float t = 0.0f; t < seconds; t += 1.0f / 60.0f) s.tick(1.0f / 60.0f, 10.0f);
    };
    Played out;
    for (const std::string& step : steps) {
        const TechniqueDef* t = db.technique(step);
        REQUIRE_MESSAGE(t, step);
        if (!out.script.empty()) out.script += ",";
        if (t->kind == TechniqueKind::Quench) {
            s.quench(10.0f);
            out.script += "quench";
            break;
        }
        if (s.heat() < 0.55f) {
            s.reheat(true);
            wait(db.tuning().furnace + 0.1f);
            out.script += "reheat,";
        }
        const std::size_t index = static_cast<std::size_t>(t - db.techniques().data());
        const float x = aimFor(s, *t, nth[index]++);
        const float power = std::clamp(t->ideal + timingOffset, 0.0f, 1.0f);
        s.strikeWith(*t, x, power, 10.0f);
        char text[64];
        std::snprintf(text, sizeof(text), "%s:%.1f:%.2f", step.c_str(), static_cast<double>(x), static_cast<double>(power));
        out.script += text;
        wait(0.45f);
    }
    out.piece = s.piece();
    out.score = scoreForge(db, s.forgeClass(), "iron", s.piece(), s.log(), {});
    return out;
}

}  // namespace

TEST_CASE("armor forging: every metal armor piece is forgeable at the anvil; a decent smith makes it Fine") {
    const ForgeDb& db = gameDb();
    ItemDb items;
    std::vector<std::string> errors;
    REQUIRE(ItemDb::parse(fileText(RPGLITE_ASSET_DIR "/data/items.txt"), items, errors));
    SkillDb skills;
    REQUIRE(SkillDb::parse(fileText(RPGLITE_ASSET_DIR "/data/skills.txt"), skills, errors));
    RecipeDb recipes;
    REQUIRE(RecipeDb::parse(fileText(RPGLITE_ASSET_DIR "/data/recipes.txt"), recipes, errors));
    Forging forging;
    REQUIRE(forging.load(RPGLITE_ASSET_DIR "/data/forging.txt", items));

    for (const EquipSlot slot : kArmorSlots) {
        CAPTURE(equipSlotName(slot));
        const ForgeClass* cls = db.forArmor(slot);
        REQUIRE(cls);
        CHECK(cls->weapon == WeaponClass::None);
        CHECK(cls->steps.back().technique == "quench");
        CHECK(cls->target.mass() > 40.0f);
        const ForgePiece billet = billetFor(*cls);
        CHECK(billet.shape.mass() == doctest::Approx(cls->target.mass()).epsilon(0.001));
        // Weapons' classes are still found by their weapon class, never an armor one.
        CHECK(db.forClass(WeaponClass::None) == nullptr);

        const Played fine = forgeArmor(db, slot, cls->expanded());
        CAPTURE(fine.score.fit);
        CAPTURE(fine.score.total);
        CHECK(fine.score.quality == 1);
        CHECK(fine.score.steps == doctest::Approx(1.0f));
        // Folding first: Superior.
        std::vector<std::string> folded = cls->expanded();
        folded.insert(folded.begin(), "fold");
        CHECK(forgeArmor(db, slot, folded).score.quality == 2);
        // Sloppy work: Common or worse.
        std::vector<std::string> sloppy = cls->expanded();
        sloppy.erase(sloppy.begin() + 1);
        CHECK(forgeArmor(db, slot, sloppy, 0.25f).score.quality <= 0);
    }
    // Every metal armor piece's anvil recipe offers Forge; cloth, leather and rings don't.
    int forgeable = 0;
    for (const RecipeDef& r : recipes.recipes()) {
        const ItemDef* out = items.find(r.output.item);
        if (!out || !out->equip.wearable()) continue;
        CAPTURE(r.id);
        const bool metal = r.station == Station::Anvil && !isAccessory(*out->equip.slot);
        CHECK(forging.forgeable(r, items) == metal);
        forgeable += metal ? 1 : 0;
    }
    CHECK(forgeable == 25);
}

// For drawing the armor classes' targets: rpglite_tests -tc="armor forging: shapes" --no-skip
// plays each class's instructions from a plain bar of its mass, a few times over (each
// time aiming at the last result), and prints the shape for data/forging.txt.
TEST_CASE("armor forging: shapes" * doctest::skip()) {
    const std::string game = fileText(RPGLITE_ASSET_DIR "/data/forging.txt");
    const std::string base = game.substr(0, game.find("# --- the classes"));
    struct Plan {
        const char* slot;
        const char* steps;
        float billet;
        int length;
        float thick;
    };
    const Plan plans[] = {
        {"head", "draw_out:3 bend:2 quench", 7.0f, 30, 3.0f},
        {"chest", "draw_out:4 bend:2 quench", 8.0f, 36, 3.0f},
        {"legs", "draw_out:3 bend quench", 7.0f, 30, 3.0f},
        {"feet", "draw_out:2 bend flatten quench", 7.0f, 22, 3.5f},
        {"hands", "draw_out:2 bend:2 quench", 6.0f, 20, 3.0f},
    };
    for (const Plan& plan : plans) {
        std::vector<std::string> rows(kForgeRows, std::string(kForgeColumns, '.'));
        const int start = (kForgeColumns - plan.length) / 2;
        for (int c = start; c < start + plan.length; ++c) {
            for (int r = 7 - static_cast<int>(plan.thick / 2); r < 7 - static_cast<int>(plan.thick / 2) + static_cast<int>(plan.thick); ++r) {
                rows[static_cast<std::size_t>(r)][static_cast<std::size_t>(c)] = 'X';
            }
        }
        float fit = 0.0f;
        for (int round = 0; round < 4; ++round) {
            std::string text = base + "class " + plan.slot + "\n  steps " + plan.steps + "\n  billet " +
                               std::to_string(plan.billet) + "\n  shape\n";
            for (const std::string& row : rows) text += "    " + row + "\n";
            const ForgeDb db = parseForge(text);
            const EquipSlot slot = *parseEquipSlot(plan.slot);
            const Played p = forgeArmor(db, slot, db.forArmor(slot)->expanded());
            fit = shapeFit(p.piece.shape, db.forArmor(slot)->target);
            for (int r = 0; r < kForgeRows; ++r) {
                for (int c = 0; c < kForgeColumns; ++c) {
                    rows[static_cast<std::size_t>(r)][static_cast<std::size_t>(c)] = p.piece.shape.filled(c, r) ? 'X' : '.';
                }
            }
        }
        std::printf("class %s (fit %.2f)\n  steps %s\n  billet %g\n  shape\n", plan.slot, static_cast<double>(fit), plan.steps,
                    static_cast<double>(plan.billet));
        for (const std::string& row : rows) std::printf("    %s\n", row.c_str());
    }
}

// A decent smith's scripts for --forge-script: rpglite_tests -tc="armor forging: scripts" --no-skip
TEST_CASE("armor forging: scripts" * doctest::skip()) {
    const ForgeDb& db = gameDb();
    for (const EquipSlot slot : kArmorSlots) {
        const Played p = forgeArmor(db, slot, db.forArmor(slot)->expanded());
        std::printf("%s (quality %d, fit %.2f): %s\n", std::string(equipSlotName(slot)).c_str(), p.score.quality,
                    static_cast<double>(p.score.fit), p.script.c_str());
    }
}

TEST_CASE("forged armor: keeps its shape and quality on and off, and never builds a weapon model") {
    ItemDb items;
    std::vector<std::string> errors;
    REQUIRE(ItemDb::parse(fileText(RPGLITE_ASSET_DIR "/data/items.txt"), items, errors));
    // A cuirass off the anvil: its plate's shape, as Forging::finish keeps it.
    const Played played = forgeArmor(gameDb(), EquipSlot::Chest, gameDb().forArmor(EquipSlot::Chest)->expanded());
    const ForgedShape shape = forgedShape(played.piece.shape);
    REQUIRE_FALSE(shape.empty());
    ForgedShape other = shape;
    other.thick[3] = static_cast<std::uint8_t>(other.thick[3] + 16);
    const ItemStack forged{"iron_cuirass", 1, 2, shape};

    // Put on with a click and taken off again: the very piece.
    PlayerEquipment worn;
    ItemStack cursor = forged;
    CHECK(clickEquipSlot(cursor, worn.at(EquipSlot::Chest), EquipSlot::Chest, items));
    CHECK(worn.at(EquipSlot::Chest).sameKind(forged));
    CHECK(cursor.empty());
    CHECK(clickEquipSlot(cursor, worn.at(EquipSlot::Chest), EquipSlot::Chest, items));
    CHECK(cursor.sameKind(forged));
    // Shift-clicks: on from the backpack (the old piece takes its place), off into it.
    PlayerInventory inv;
    inv.slots[8] = forged;
    worn.at(EquipSlot::Chest) = {"iron_cuirass", 1, 2, other};
    CHECK(equipFrom(inv.slots[8], worn, inv.slots, items));
    CHECK(worn.at(EquipSlot::Chest).shape == shape);
    CHECK(inv.slots[8].shape == other);  // two shapes: two pieces, never one stack
    CHECK(unequipInto(worn.at(EquipSlot::Chest), inv.slots, items, PlayerInventory::kBackpackBegin));
    CHECK(inv.count("iron_cuirass") == 2);
    int shapes = 0;
    for (const ItemStack& s : inv.slots.slots()) shapes += !s.empty() && (s.shape == shape || s.shape == other) ? 1 : 0;
    CHECK(shapes == 2);
    // Its quality sets its defense, whatever its shape.
    worn.at(EquipSlot::Chest) = forged;
    const float base = items.find("iron_cuirass")->equip.stats.defense;
    CHECK(pieceStats(items, forged).defense == doctest::Approx(base * items.quality(2).defense));
    CHECK(pieceStats(items, {"iron_cuirass", 1, 2}).defense == doctest::Approx(pieceStats(items, forged).defense));

    // No weapon class: no weapon model from its shape (held or lying down), and on the ground
    // it keeps its icon slab; the tooltip shows its plate, in its tier's metal.
    const ItemDef& def = *items.find("iron_cuirass");
    CHECK(def.weapon == WeaponClass::None);
    CHECK_FALSE(forgedModel(def.weapon));
    CHECK(buildWeaponModel(def, {}, shape).mesh.vertices.empty());
    CHECK(buildWeaponModel(def, {}, shape).flat.vertices.empty());
    CHECK_FALSE(forgedOnGround(forged, &def));
    CHECK_FALSE(groundItemModel(def, nullptr).vertices.empty());
    CHECK_FALSE(ui::silhouetteOf(shape).empty());
    CHECK(ui::tierMetal(def.tier) == "metal_iron");
    CHECK(ui::metalTones(ui::tierMetal(def.tier)).body == Pal::Blue);
}
