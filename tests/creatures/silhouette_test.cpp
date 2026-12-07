#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <optional>
#include <string>
#include <vector>

#include "creature_pictures.h"
#include "engine/core/file.h"
#include "engine/gfx/image.h"
#include "engine/math/scalar.h"
#include "engine/platform/screenshot.h"
#include "engine/platform/time.h"
#include "game/creatures/creature_anim.h"
#include "game/creatures/creature_builder.h"
#include "game/creatures/creature_db.h"
#include "game/creatures/creature_genes.h"

using namespace rpg;
using engine::Vec3;

// Not a check: with RPGLITE_PICTURES=<dir> it draws every family's typical individual with
// the software renderer of creature_pictures.h, as three sheets: families_side.png (from the
// side, lit and inked), families_view.png (three quarters) and families_black.png (filled in
// flat black from the side: each should be told from the others by its outline alone; if
// two look alike, the skeletons aren't different enough) and families_front.png (from the
// front, a little to the side: ears and faces). RPGLITE_PICTURE_FAMILY=<id>,... draws only
// those families; RPGLITE_PICTURE_GENOMES=<word>,... draws those individuals instead
// (genomes_*.png).
TEST_CASE("creatures: family pictures" * doctest::skip()) {
    const char* dir = std::getenv("RPGLITE_PICTURES");
    if (!dir) return;
    CreatureDb db;
    std::vector<std::string> errors;
    const std::optional<std::string> text = engine::readTextFile(RPGLITE_ASSET_DIR "/data/creatures.txt");
    REQUIRE(text);
    CreatureDb::parse(*text, db, errors);
    for (const std::string& e : errors) MESSAGE(e);

    std::vector<Genome> genomes;
    std::vector<std::string> names;
    std::string prefix = "families";
    if (const char* words = std::getenv("RPGLITE_PICTURE_GENOMES")) {
        prefix = "genomes";
        const std::string list(words);
        for (std::size_t at = 0; at <= list.size();) {
            const std::size_t comma = std::min(list.find(',', at), list.size());
            std::string error;
            if (const std::optional<Genome> g = db.parseGenome(list.substr(at, comma - at), &error)) {
                genomes.push_back(*g), names.push_back(list.substr(at, comma - at));
            } else {
                MESSAGE(error);
            }
            at = comma + 1;
        }
    } else {
        const char* only = std::getenv("RPGLITE_PICTURE_FAMILY");
        for (const CreatureDef& def : db.species()) {
            if (only && ("," + std::string(only) + ",").find("," + def.id + ",") == std::string::npos) continue;
            genomes.push_back(baseGenome(def)), names.push_back(def.id);
        }
    }
    if (genomes.empty()) return;

    constexpr int kCell = 380, kColumns = 4;
    const int rows = (static_cast<int>(genomes.size()) + kColumns - 1) / kColumns;
    const engine::Rgba8 paper{244, 240, 230, 255}, black{20, 20, 24, 255};
    pictures::Canvas side(kColumns * kCell, rows * kCell, paper), view(kColumns * kCell, rows * kCell, paper),
        dark(kColumns * kCell, rows * kCell, paper), front(kColumns * kCell, rows * kCell, paper);
    // One scale for all of them, so sizes compare.
    std::vector<CreatureBuild> builds;
    float biggest = 0.01f;
    for (std::size_t i = 0; i < genomes.size(); ++i) {
        const std::uint64_t start = engine::nowNs();
        builds.push_back(buildCreature(genomes[i], db, {}));
        const CreatureBuild& b = builds.back();
        const double ms = static_cast<double>(engine::nowNs() - start) / 1.0e6;
        MESSAGE(names[i] << ": " << b.rig.size() << " bones, skin " << b.skin.vertices << " + parts " << b.mesh.vertices.size() - static_cast<std::size_t>(b.skin.vertices)
                         << " vertices, cell " << b.skin.cell * 1000.0f << " mm, " << b.skin.samples << " samples, " << ms << " ms; height " << b.shape.height
                         << " length " << b.shape.length << " radius " << b.shape.radius << " stride " << b.shape.stride);
        biggest = std::max({biggest, b.shape.boundsMax.z - b.shape.boundsMin.z, b.shape.boundsMax.y});
    }
    for (std::size_t i = 0; i < builds.size(); ++i) {
        const CreatureBuild& b = builds[i];
        const int left = static_cast<int>(i % kColumns) * kCell, top = static_cast<int>(i / kColumns) * kCell;
        const auto draw = [&](pictures::Canvas& canvas, float yaw, float pitch, const engine::Rgba8* flat, bool same) {
            pictures::View v;
            v.yaw = yaw, v.pitch = pitch, v.left = left, v.top = top, v.size = kCell;
            v.fit(b.shape.boundsMin, b.shape.boundsMax, 0.84f);
            if (same) v.scale = std::min(v.scale, 0.84f * static_cast<float>(kCell) / biggest * 1.9f);
            pictures::fill(canvas, v, b.mesh, flat);
            if (!flat) pictures::ink(canvas, v);
        };
        draw(side, -1.5708f, 0.0f, nullptr, false);
        draw(view, -2.2f, 0.22f, nullptr, false);
        draw(dark, -1.5708f, 0.0f, &black, false);
        draw(front, -2.85f, 0.1f, nullptr, false);
    }
    CHECK(engine::savePng(std::string(dir) + "/" + prefix + "_side.png", side.image));
    CHECK(engine::savePng(std::string(dir) + "/" + prefix + "_view.png", view.image));
    CHECK(engine::savePng(std::string(dir) + "/" + prefix + "_black.png", dark.image));
    CHECK(engine::savePng(std::string(dir) + "/" + prefix + "_front.png", front.image));
}

// Not a check either: with RPGLITE_PICTURES=<dir> it draws how every family moves, a sheet
// each (motion_<family>.png; RPGLITE_PICTURE_FAMILY=<id>,... for only some), from the side
// over the ground line. Row 1: the model at rest, then posed standing, grazing, alert,
// gathering to strike, striking, hurt, and dead; row 2: eight moments of a walk cycle; row
// 3: of a run; row 4: the same walk seen from three quarters in front.
TEST_CASE("creatures: motion pictures" * doctest::skip()) {
    const char* dir = std::getenv("RPGLITE_PICTURES");
    if (!dir) return;
    CreatureDb db;
    std::vector<std::string> errors;
    const std::optional<std::string> text = engine::readTextFile(RPGLITE_ASSET_DIR "/data/creatures.txt");
    REQUIRE(text);
    CreatureDb::parse(*text, db, errors);
    const char* only = std::getenv("RPGLITE_PICTURE_FAMILY");
    const std::string wanted = only ? "," + std::string(only) + "," : "";

    constexpr int kCell = 250, kColumns = 8, kRows = 4;
    const engine::Rgba8 paper{244, 240, 230, 255}, ground{150, 140, 130, 255};
    for (const CreatureDef& def : db.species()) {
        if (!wanted.empty() && wanted.find("," + def.id + ",") == std::string::npos) continue;
        const CreatureBuild b = buildCreature(baseGenome(def), db, {});
        pictures::Canvas sheet(kColumns * kCell, kRows * kCell, paper);
        // One frame for every cell, with room to stride, hop and fall over.
        Vec3 lo = b.shape.boundsMin, hi = b.shape.boundsMax;
        const float room = 0.14f * (hi.z - lo.z) + 0.1f * hi.y;
        lo = lo - Vec3{0.0f, 0.0f, room}, hi = hi + Vec3{0.0f, room, room};
        const auto cell = [&](int column, int row, const CreatureMotion* motion, float yaw, float pitch) {
            pictures::View v;
            v.yaw = yaw, v.pitch = pitch, v.left = column * kCell, v.top = row * kCell, v.size = kCell;
            v.fit(lo, hi, 0.96f);
            pictures::line(sheet, v, {0.0f, 0.0f, lo.z}, {0.0f, 0.0f, hi.z}, ground, 1);
            if (!motion) {
                pictures::fill(sheet, v, b.mesh);
            } else {
                engine::Pose pose;
                animateCreature(b.shape, b.rig, *motion, pose);
                pictures::fill(sheet, v, pictures::posed(b.mesh, b.rig, pose));
            }
            pictures::ink(sheet, v);
        };
        CreatureMotion stand;
        stand.time = 0.4f;
        cell(0, 0, nullptr, -1.5708f, 0.0f);
        cell(1, 0, &stand, -1.5708f, 0.0f);
        CreatureMotion m = stand;
        m.graze = 1.0f, cell(2, 0, &m, -1.5708f, 0.0f);
        m = stand, m.alert = 1.0f, cell(3, 0, &m, -1.5708f, 0.0f);
        m = stand, m.windup = 1.0f, cell(4, 0, &m, -1.5708f, 0.0f);
        m = stand, m.strike = 0.5f, cell(5, 0, &m, -1.5708f, 0.0f);
        m = stand, m.hurt = 1.0f, cell(6, 0, &m, -1.5708f, 0.0f);
        m = stand, m.dead = 1.0f, cell(7, 0, &m, -1.5708f, 0.0f);
        for (int i = 0; i < kColumns; ++i) {
            m = stand;
            m.walkAmount = 1.0f, m.walkPhase = engine::kTwoPi * static_cast<float>(i) / static_cast<float>(kColumns);
            cell(i, 1, &m, -1.5708f, 0.0f);
            cell(i, 3, &m, -2.3f, 0.25f);
            m.run = 1.0f;
            cell(i, 2, &m, -1.5708f, 0.0f);
        }
        CHECK(engine::savePng(std::string(dir) + "/motion_" + def.id + ".png", sheet.image));
    }
}
