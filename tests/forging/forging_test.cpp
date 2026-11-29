#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "engine/core/file.h"
#include "game/crafting/recipes.h"
#include "game/forging/forge_data.h"
#include "game/forging/forge_piece.h"
#include "game/forging/forge_session.h"
#include "game/forging/forging.h"
#include "game/items/items.h"
#include "game/skills/skills.h"

using namespace rpg;

namespace {

std::string fileText(const char* path) {
    const std::optional<std::string> text = engine::readTextFile(path);
    REQUIRE_MESSAGE(text.has_value(), path);
    return *text;
}

const ForgeDb& gameDb() {
    static const ForgeDb db = [] {
        ForgeDb out;
        std::vector<std::string> errors;
        const bool ok = ForgeDb::parse(fileText(RPGLITE_ASSET_DIR "/data/forging.txt"), out, errors);
        for (const std::string& e : errors) MESSAGE(e);
        REQUIRE(ok);
        return out;
    }();
    return db;
}

// A bar of `length` columns `thick` cells thick from column `start`.
ForgeProfile bar(int start, int length, float thick) {
    ForgeProfile p;
    for (int i = start; i < start + length; ++i) p.thick[static_cast<std::size_t>(i)] = thick;
    return p;
}

// Where a decent smith would aim a technique now: drawing out where the bar is thicker than
// the target, flattening where it's thinner, beveling along the target's edge, pointing
// the end that tapers, bending each arm in turn.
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
        case StrikeEffect::Draw:
            return best([&](int k) { return p.thick[static_cast<std::size_t>(k)] - targetThick(k); });
        case StrikeEffect::Upset:
            return best([&](int k) { return targetThick(k) - p.thick[static_cast<std::size_t>(k)]; });
        case StrikeEffect::Bevel:
        case StrikeEffect::Pack: {
            int first = -1, last = -1;
            for (int c = 0; c < kForgeColumns; ++c) {
                if (target.edge[static_cast<std::size_t>(c)] > 0.5f) {
                    if (first < 0) first = c;
                    last = c;
                }
            }
            if (first < 0) return p.middle();
            const float quarter = static_cast<float>(last - first) * 0.25f;
            return static_cast<float>(first + shift) + 0.5f + quarter * (nth % 2 == 0 ? 1.0f : 3.0f);
        }
        case StrikeEffect::Point: {
            const int tf = target.first(), tl = target.last();
            const float left = target.thick[static_cast<std::size_t>(tf)], right = target.thick[static_cast<std::size_t>(tl)];
            const bool rightEnd = std::abs(left - right) < 0.5f ? nth % 2 == 1 : right < left;
            return rightEnd ? static_cast<float>(p.last()) : static_cast<float>(p.first()) + 1.0f;
        }
        case StrikeEffect::Bend: return p.middle() + (nth % 2 == 0 ? -3.0f : 3.0f);
        case StrikeEffect::Fold:
        case StrikeEffect::None: return p.middle();
    }
    return p.middle();
}

struct Play {
    std::vector<std::string> steps;  // technique ids, plus "reheat", "cool" (let it cool dark), "clay"
    float timingOffset = 0.0f;       // the needle off the ideal by this much
    float hour = 10.0f;
    int smithing = 1;
    bool reheatWhenDull = true;
};

struct Played {
    ForgeScore score;
    std::string script;  // as --forge-script would play it
    ForgePiece piece;
};

// Forges one piece of a class the way Play says, with a furnace at hand.
Played forge(const ForgeDb& db, WeaponClass weapon, const std::string& metal, const Play& play,
             const std::set<std::string>& known) {
    ForgeSetup setup;
    setup.item = "test";
    setup.metal = metal;
    setup.weapon = weapon;
    setup.smithing = play.smithing;
    setup.recipeLevel = 1;
    setup.seed = 77;
    ForgeSession s(db, setup);
    Played out;
    std::vector<int> nth(db.techniques().size(), 0);
    const auto wait = [&](float seconds) {
        for (float t = 0.0f; t < seconds; t += 1.0f / 60.0f) s.tick(1.0f / 60.0f, play.hour);
    };
    for (const std::string& step : play.steps) {
        if (!out.script.empty()) out.script += ",";
        if (step == "reheat") {
            s.reheat(true);
            wait(db.tuning().furnace + 0.1f);
            out.script += "reheat";
            continue;
        }
        if (step == "cool") {  // let it cool dark in the air
            float waited = 0.0f;
            while (s.heat() >= db.tuning().cooled && waited < 60.0f) {
                wait(0.5f);
                waited += 0.5f;
            }
            char text[32];
            std::snprintf(text, sizeof(text), "wait:%.0f", static_cast<double>(std::ceil(waited)));
            out.script += text;
            continue;
        }
        const TechniqueDef* t = db.technique(step);
        REQUIRE_MESSAGE(t, step);
        if (t->kind == TechniqueKind::Quench) {
            s.quench(play.hour);
            out.script += "quench";
            break;
        }
        if (t->kind == TechniqueKind::Action) {
            s.act(*t, play.hour);
            out.script += step;
            wait(0.3f);
            continue;
        }
        if (play.reheatWhenDull && s.heat() < 0.55f && t->effect != StrikeEffect::Pack) {
            s.reheat(true);
            wait(db.tuning().furnace + 0.1f);
            out.script += "reheat,";
        }
        const std::size_t index = static_cast<std::size_t>(t - db.techniques().data());
        const float x = aimFor(s, *t, nth[index]++);
        const float power = std::clamp(t->ideal + play.timingOffset, 0.0f, 1.0f);
        s.strikeWith(*t, x, power, play.hour);
        char text[64];
        std::snprintf(text, sizeof(text), "%s:%.1f:%.2f", step.c_str(), static_cast<double>(x), static_cast<double>(power));
        out.script += text;
        wait(0.45f);
    }
    out.piece = s.piece();
    out.score = scoreForge(db, s.forgeClass(), metal, s.piece(), s.log(), known);
    return out;
}

std::vector<std::string> instructions(const ForgeDb& db, WeaponClass weapon) {
    const ForgeClass* c = db.forClass(weapon);
    REQUIRE(c);
    return c->expanded();
}

}  // namespace

TEST_CASE("forging: data/forging.txt parses with every class, metal and technique the game needs") {
    const ForgeDb& db = gameDb();
    for (const WeaponClass w : {WeaponClass::Sword, WeaponClass::Axe, WeaponClass::Spear, WeaponClass::Dagger,
                                WeaponClass::Hammer, WeaponClass::Pickaxe}) {
        const ForgeClass* c = db.forClass(w);
        REQUIRE_MESSAGE(c, weaponClassName(w));
        CHECK(c->target.mass() > 40.0f);
        CHECK(c->steps.back().technique == "quench");
        // The billet fits the anvil and holds the target's metal.
        const ForgePiece billet = billetFor(*c);
        CHECK(billet.shape.mass() == doctest::Approx(c->target.mass()).epsilon(0.001));
        CHECK(billet.shape.first() >= 0);
    }
    for (int tier = 2; tier <= 6; ++tier) CHECK(db.metalOfTier(tier));
    for (const char* id : {"draw_out", "flatten", "bevel", "point", "bend", "fold", "quench"}) {
        const TechniqueDef* t = db.technique(id);
        REQUIRE_MESSAGE(t, id);
        CHECK(t->rank == 0);
    }
    // Every metal has a technique of each rank from 2 to 4 (so Legendary can be reached).
    for (const ForgeMetal& m : db.metals()) {
        for (int rank = 2; rank <= 4; ++rank) {
            const bool any = std::any_of(db.techniques().begin(), db.techniques().end(),
                                         [&](const TechniqueDef& t) { return t.rank == rank && t.forMetal(m.id); });
            CHECK_MESSAGE(any, m.id << " rank " << rank);
        }
    }
    // The grades climb.
    for (std::size_t i = 1; i < db.grades().size(); ++i) CHECK(db.grades()[i].score >= db.grades()[i - 1].score);
    CHECK(db.xpScale(4) > db.xpScale(1));
    CHECK(db.xpScale(-1) < db.xpScale(0));
}

TEST_CASE("forging: the parser reports bad lines") {
    for (const char* bad : {
             "technique a\n  strike wobble\n",
             "technique a\n  rank 1\n",
             "technique a\n  rule sideways a b\n",
             "technique a\n  rule heat a 0.9 0.1\n",
             "technique a\n  rank 2\n",  // a rank without rules
             "class sword\n  steps nothing\n",
             "class trebuchet\n",
             "class sword\n  shape\n  ...\n",
             "meter period=0\n",
             "grade 7 0.5\n",
             "xp 9=1\n",
             "frobnicate\n",
         }) {
        ForgeDb db;
        std::vector<std::string> errors;
        CHECK_MESSAGE(!ForgeDb::parse(bad, db, errors), bad);
        CHECK_FALSE(errors.empty());
    }
}

TEST_CASE("forging: blows reshape the bar and keep its metal") {
    ForgePiece piece;
    piece.shape = bar(20, 8, 8.0f);
    const float mass = piece.shape.mass();

    // Drawing out lengthens and thins where it lands, both ways.
    ForgePiece drawn = piece;
    applyStrike(drawn, StrikeEffect::Draw, 24.0f, 1.3f, 6.0f);
    CHECK(drawn.shape.mass() == doctest::Approx(mass).epsilon(0.001));
    CHECK(drawn.shape.length() > 8 + 4);
    CHECK(drawn.shape.first() < 20);
    CHECK(drawn.shape.last() > 27);
    CHECK(drawn.shape.thick[24] < 6.0f);

    // Flattening shortens and thickens.
    ForgePiece upset = piece;
    upset.shape = bar(10, 20, 4.0f);
    applyStrike(upset, StrikeEffect::Upset, 20.0f, 1.0f, 4.0f);
    CHECK(upset.shape.mass() == doctest::Approx(80.0f).epsilon(0.001));
    CHECK(upset.shape.length() < 20);
    CHECK(upset.shape.thick[20] > 5.0f);

    // Pointing tapers the nearer end and draws the tip out.
    ForgePiece pointed;
    pointed.shape = bar(10, 20, 4.0f);
    applyStrike(pointed, StrikeEffect::Point, 28.0f, 1.0f, 5.0f);
    CHECK(pointed.shape.mass() == doctest::Approx(80.0f).epsilon(0.001));
    CHECK(pointed.shape.first() == 10);  // the far end stays
    CHECK(pointed.shape.last() > 29);
    const int tip = pointed.shape.last();
    CHECK(pointed.shape.thick[static_cast<std::size_t>(tip)] < pointed.shape.thick[20]);

    // Bending moves the nearer arm down, the rest stays.
    ForgePiece bent;
    bent.shape = bar(10, 20, 3.0f);
    applyStrike(bent, StrikeEffect::Bend, 24.0f, 1.0f, 3.0f);
    CHECK(bent.shape.center[28] > bent.shape.center[12] + 0.5f);
    CHECK(bent.shape.center[12] == doctest::Approx(7.0f));

    // Folding halves the length and doubles the thickness.
    ForgePiece folded;
    folded.shape = bar(10, 12, 3.0f);
    applyStrike(folded, StrikeEffect::Fold, 16.0f, 1.0f, 1.0f);
    CHECK(folded.folds == 1);
    CHECK(folded.shape.length() == 6);
    CHECK(folded.shape.thick[static_cast<std::size_t>(folded.shape.first())] == doctest::Approx(6.0f));
    CHECK(folded.shape.mass() == doctest::Approx(36.0f));

    // Beveling works the edge where it lands.
    ForgePiece beveled;
    beveled.shape = bar(10, 20, 4.0f);
    applyStrike(beveled, StrikeEffect::Bevel, 15.0f, 1.2f, 4.0f);
    CHECK(beveled.shape.edge[15] > 0.5f);
    CHECK(beveled.shape.edge[25] == 0.0f);

    // A long bar drawn near the anvil's end is pushed back on.
    ForgePiece edge;
    edge.shape = bar(38, 10, 8.0f);
    applyStrike(edge, StrikeEffect::Draw, 46.0f, 1.5f, 6.0f);
    CHECK(edge.shape.mass() == doctest::Approx(80.0f).epsilon(0.001));
    CHECK(edge.shape.last() <= kForgeColumns - 1);
}

TEST_CASE("forging: a shape fits its own target perfectly, wherever it lies") {
    const ForgeDb& db = gameDb();
    const ForgeClass& sword = *db.forClass(WeaponClass::Sword);
    ForgeProfile moved;
    int shift = 0;
    for (int i = 0; i < kForgeColumns; ++i) {
        if (i + 3 >= kForgeColumns) break;
        moved.thick[static_cast<std::size_t>(i + 3)] = sword.target.thick[static_cast<std::size_t>(i)];
        moved.center[static_cast<std::size_t>(i + 3)] = sword.target.center[static_cast<std::size_t>(i)];
        moved.edge[static_cast<std::size_t>(i + 3)] = sword.target.edge[static_cast<std::size_t>(i)];
    }
    CHECK(shapeFit(moved, sword.target, &shift) == doctest::Approx(1.0f));
    CHECK(shift == 3);
    // Without the bevel the fit loses the edge's share; the billet fits much worse.
    ForgeProfile dull = moved;
    dull.edge.fill(0.0f);
    CHECK(shapeFit(dull, sword.target) == doctest::Approx(0.8f));
    CHECK(shapeFit(billetFor(sword).shape, sword.target) < 0.45f);
}

TEST_CASE("forging: rules read the log") {
    const auto ev = [](const char* what, TechniqueKind kind, float heat = 1.0f, float hour = 12.0f, float accuracy = 1.0f) {
        ForgeEvent e;
        e.what = what;
        e.kind = kind;
        e.heat = heat;
        e.hour = hour;
        e.accuracy = accuracy;
        return e;
    };
    const auto rule = [](ForgeRule::Kind kind, std::vector<std::string> names, float a = 0.0f, float b = 1.0f, int n = 1) {
        ForgeRule r;
        r.kind = kind;
        r.names = std::move(names);
        r.min = a;
        r.max = b;
        r.count = n;
        return r;
    };
    const std::vector<ForgeEvent> log = {
        ev("fold", TechniqueKind::Strike, 0.9f),       ev("draw_out", TechniqueKind::Strike, 0.8f),
        ev("draw_out", TechniqueKind::Strike, 0.5f),   ev("bevel", TechniqueKind::Strike, 0.7f, 12.0f, 0.6f),
        ev("reheat", TechniqueKind::Rule),             ev("cooled", TechniqueKind::Rule, 0.29f),
        ev("reheat", TechniqueKind::Rule),             ev("quench", TechniqueKind::Quench, 1.0f, 22.5f),
    };
    using K = ForgeRule::Kind;
    CHECK(ruleMet(rule(K::Before, {"fold", "draw_out"}), log));
    CHECK_FALSE(ruleMet(rule(K::Before, {"draw_out", "fold"}), log));
    CHECK_FALSE(ruleMet(rule(K::Before, {"fold", "point"}), log));  // both must happen
    CHECK(ruleMet(rule(K::After, {"bevel", "draw_out"}), log));
    CHECK(ruleMet(rule(K::Count, {"draw_out"}, 0, 1, 2), log));
    CHECK_FALSE(ruleMet(rule(K::Count, {"draw_out"}, 0, 1, 3), log));
    CHECK(ruleMet(rule(K::Heat, {"draw_out"}, 0.5f, 1.0f), log));
    CHECK_FALSE(ruleMet(rule(K::Heat, {"draw_out"}, 0.6f, 1.0f), log));
    CHECK_FALSE(ruleMet(rule(K::Heat, {"point"}, 0.0f, 1.0f), log));  // none at all
    CHECK(ruleMet(rule(K::Hour, {"quench"}, 21.0f, 4.0f), log));   // wraps midnight
    CHECK_FALSE(ruleMet(rule(K::Hour, {"quench"}, 11.0f, 14.0f), log));
    CHECK(ruleMet(rule(K::Timing, {"draw_out"}, 0.9f), log));
    CHECK_FALSE(ruleMet(rule(K::Timing, {"bevel"}, 0.7f), log));
    CHECK(ruleMet(rule(K::Finish, {"reheat", "cooled", "reheat", "quench"}), log));
    CHECK_FALSE(ruleMet(rule(K::Finish, {"cooled", "cooled", "quench"}), log));
    // Blows after the cooling break it.
    std::vector<ForgeEvent> late = log;
    late.insert(late.end() - 1, ev("bevel", TechniqueKind::Strike));
    CHECK_FALSE(ruleMet(rule(K::Finish, {"reheat", "cooled", "reheat", "quench"}), late));
    CHECK(commonSteps({"a", "a", "b", "q"}, {"a", "x", "b", "a", "q"}) == 3);
}

TEST_CASE("forging: the meter, heat, reheating and cracks") {
    const ForgeDb& db = gameDb();
    const ForgeTuning& t = db.tuning();
    CHECK(needleAt(0.0f, 1.4f) == doctest::Approx(0.0f));
    CHECK(needleAt(0.7f, 1.4f) == doctest::Approx(1.0f));
    CHECK(timingAccuracy(0.7f, 0.7f, 0.1f) == doctest::Approx(1.0f));
    CHECK(timingAccuracy(0.8f, 0.7f, 0.1f) == doctest::Approx(2.0f / 3.0f));
    CHECK(timingAccuracy(0.2f, 0.7f, 0.1f) == doctest::Approx(0.0f));
    // Practice widens the zone, up to a point.
    CHECK(zoneHalfWidth(t, 10, 10) == doctest::Approx(t.zone));
    CHECK(zoneHalfWidth(t, 20, 10) > zoneHalfWidth(t, 12, 10));
    CHECK(zoneHalfWidth(t, 99, 1) == doctest::Approx(t.zone * t.widenMax));

    ForgeSetup setup;
    setup.weapon = WeaponClass::Sword;
    setup.metal = "iron";
    setup.seed = 5;
    ForgeSession s(db, setup);
    CHECK(s.heat() == doctest::Approx(1.0f));
    for (int i = 0; i < 60 * 5; ++i) s.tick(1.0f / 60.0f, 10.0f);
    const float after5 = s.heat();
    CHECK(after5 < 0.9f);
    CHECK(after5 > 0.5f);
    // It cools dark in time, once.
    for (int i = 0; i < 60 * 40; ++i) s.tick(1.0f / 60.0f, 10.0f);
    CHECK(s.heat() < t.cooled);
    CHECK(std::count_if(s.log().begin(), s.log().end(), [](const ForgeEvent& e) { return e.what == "cooled"; }) == 1);
    // Blows on cold metal crack it, sooner or later (and say so).
    const TechniqueDef& draw = *db.technique("draw_out");
    int cracks = 0;
    for (int i = 0; i < 12; ++i) cracks += s.strikeWith(draw, s.piece().shape.middle(), 1.0f, 10.0f).cracked ? 1 : 0;
    CHECK(cracks > 0);
    CHECK(static_cast<int>(s.piece().cracks.size()) == cracks);
    // A reheat at the furnace is quick, and nothing can be struck meanwhile.
    s.reheat(true);
    CHECK(s.reheating());
    CHECK_FALSE(s.strikeWith(draw, 20.0f, 0.7f, 10.0f).done);
    for (int i = 0; i < 70; ++i) s.tick(1.0f / 60.0f, 10.0f);
    CHECK_FALSE(s.reheating());
    CHECK(s.heat() > 0.98f);
    CHECK(s.log().back().what == "reheat");
    // Selecting needs a known strike technique that works on the metal.
    CHECK(s.select("draw_out", {}));
    CHECK_FALSE(s.select("quench", {}));
    CHECK_FALSE(s.select("planishing", {}));             // not known
    CHECK(s.select("planishing", {"planishing"}));       // iron: yes
    s.aim(20.5f);
    CHECK(s.aimed());
    CHECK(s.needle() == doctest::Approx(0.0f));
    s.quench(10.0f);
    CHECK(s.done());
    CHECK_FALSE(s.strike(10.0f).done);
}

TEST_CASE("forging: following the instructions well makes Fine; tricks Superior; sloppy work less") {
    const ForgeDb& db = gameDb();
    for (const WeaponClass w : {WeaponClass::Sword, WeaponClass::Axe, WeaponClass::Spear, WeaponClass::Dagger,
                                WeaponClass::Hammer, WeaponClass::Pickaxe}) {
        CAPTURE(weaponClassName(w));
        Play good;
        good.steps = instructions(db, w);
        const Played fine = forge(db, w, "iron", good, {});
        CHECK(fine.score.quality == 1);
        CHECK(fine.score.steps == doctest::Approx(1.0f));
        CHECK(fine.score.discovered.empty());

        // Folding first: Superior, and the trick is discovered.
        Play folded = good;
        folded.steps.insert(folded.steps.begin(), "fold");
        const Played superior = forge(db, w, "iron", folded, {});
        CHECK(superior.score.quality == 2);
        CHECK(std::find(superior.score.discovered.begin(), superior.score.discovered.end(), "folding") !=
              superior.score.discovered.end());
        // ...known already: still Superior, nothing new.
        const Played again = forge(db, w, "iron", folded, {"folding"});
        CHECK(again.score.quality == 2);
        CHECK(again.score.discovered.empty());

        // Normalizing does it too.
        Play normalized = good;
        normalized.steps.insert(normalized.steps.end() - 1, {"reheat", "cool", "reheat"});
        CHECK(forge(db, w, "iron", normalized, {}).score.quality == 2);

        // Sloppy timing and skipped steps: Common or worse.
        Play sloppy = good;
        sloppy.timingOffset = 0.25f;
        sloppy.steps.erase(sloppy.steps.begin() + 1);
        CHECK(forge(db, w, "iron", sloppy, {}).score.quality <= 0);
        // Barely touched: Flawed.
        Play lazy;
        lazy.steps = {"quench"};
        CHECK(forge(db, w, "iron", lazy, {}).score.quality == -1);
    }
}

TEST_CASE("forging: book techniques count once known; Masterwork and Legendary need every rank") {
    const ForgeDb& db = gameDb();
    const WeaponClass w = WeaponClass::Sword;
    // Iron: Clay Temper (3) and Planishing (4).
    Play best;
    best.steps = instructions(db, w);
    best.steps.insert(best.steps.begin(), "fold");
    best.steps.insert(best.steps.end() - 1, {"cool", "planishing", "planishing", "planishing", "reheat", "clay_temper"});
    best.reheatWhenDull = true;
    const Played unknown = forge(db, w, "iron", best, {});
    CHECK(unknown.score.quality == 2);  // the book techniques aren't known: they don't count
    const Played master = forge(db, w, "iron", best, {"folding", "clay_temper"});
    CHECK(master.score.quality == 3);
    const Played legend = forge(db, w, "iron", best, {"folding", "clay_temper", "planishing"});
    CHECK(legend.score.quality == 4);
    CHECK(legend.score.applied.front() == "planishing");
    // Without a rank 2 trick, the higher ones don't lift it.
    Play noTrick = best;
    noTrick.steps.erase(noTrick.steps.begin());
    CHECK(forge(db, w, "iron", noTrick, {"clay_temper", "planishing"}).score.quality == 1);

    // Moonsteel: Star Folding, then the Moonlit Quench at night only.
    Play moon;
    // Fold, draw out, fold, draw out...: a bar must be thin enough to fold again.
    moon.steps = {"fold",   "draw_out", "draw_out", "reheat", "fold",  "draw_out", "draw_out", "reheat",
                  "fold",   "draw_out", "draw_out", "bevel",  "bevel", "point",    "quench"};
    moon.hour = 23.0f;
    const std::set<std::string> books = {"star_folding", "moonlit_quench"};
    const Played moonlit = forge(db, w, "moonsteel", moon, books);
    CAPTURE(moonlit.script);
    CHECK(moonlit.piece.folds == 3);
    CHECK(moonlit.score.quality == 4);
    moon.hour = 15.0f;
    CHECK(forge(db, w, "moonsteel", moon, books).score.quality == 3);
    // Iron's techniques don't work on moonsteel.
    CHECK(forge(db, w, "moonsteel", best, {"folding", "clay_temper", "planishing"}).score.quality == 2);
}

TEST_CASE("forging: cracks and a cold quench lower the result") {
    const ForgeDb& db = gameDb();
    Play cold;
    cold.steps = instructions(db, WeaponClass::Sword);
    cold.steps.insert(cold.steps.end() - 1, "cool");  // quenched dark: soft
    const Played soft = forge(db, WeaponClass::Sword, "iron", cold, {});
    CHECK(soft.score.softQuench);
    CHECK(soft.score.quality <= 0);

    Play cracking;
    cracking.steps = {"cool", "draw_out", "draw_out", "draw_out", "draw_out", "draw_out", "draw_out"};
    cracking.reheatWhenDull = false;
    cracking.steps.push_back("reheat");
    for (const std::string& s : instructions(db, WeaponClass::Sword)) cracking.steps.push_back(s);
    const Played cracked = forge(db, WeaponClass::Sword, "iron", cracking, {});
    CHECK(cracked.score.cracks > 0);
    CHECK(cracked.score.quality == std::max(kMinQuality, cracked.score.base - cracked.score.cracks));
}

TEST_CASE("forging: tune" * doctest::skip()) {
    const ForgeDb& db = gameDb();
    for (const WeaponClass w : {WeaponClass::Sword, WeaponClass::Axe, WeaponClass::Spear, WeaponClass::Dagger,
                                WeaponClass::Hammer, WeaponClass::Pickaxe}) {
        for (const float offset : {0.0f, 0.05f, 0.1f, 0.2f}) {
            Play play;
            play.steps = instructions(db, w);
            play.timingOffset = offset;
            const Played p = forge(db, w, "iron", play, {});
            std::printf("%-8s off %.2f: fit %.2f shape %.2f timing %.2f steps %.2f total %.2f -> %d\n",
                        std::string(weaponClassName(w)).c_str(), static_cast<double>(offset),
                        static_cast<double>(p.score.fit), static_cast<double>(p.score.shape),
                        static_cast<double>(p.score.timing), static_cast<double>(p.score.steps),
                        static_cast<double>(p.score.total), p.score.quality);
            if (offset == 0.0f) {
                std::printf("  --forge-script %s\n", p.script.c_str());
                for (int y = 0; y < kForgeRows; ++y) {
                    std::printf("  ");
                    for (int x = 0; x < kForgeColumns; ++x) {
                        const bool a = p.piece.shape.filled(x, y);
                        int shift = 0;
                        shapeFit(p.piece.shape, db.forClass(w)->target, &shift);
                        const bool b = db.forClass(w)->target.filled(x - shift, y);
                        std::printf("%c", a && b ? '#' : (a ? '+' : (b ? '-' : '.')));
                    }
                    std::printf("\n");
                }
            }
        }
    }
}

TEST_CASE("forging: every book teaches a technique, and every ranked technique has a book") {
    const ForgeDb& db = gameDb();
    ItemDb items;
    std::vector<std::string> errors;
    REQUIRE(ItemDb::parse(fileText(RPGLITE_ASSET_DIR "/data/items.txt"), items, errors));
    CHECK(db.validate(items, errors));
    for (const std::string& e : errors) MESSAGE(e);
    for (const TechniqueDef& t : db.techniques()) {
        if (t.rank < 2) continue;
        const bool book = std::any_of(items.items().begin(), items.items().end(), [&](const ItemDef& i) { return i.teaches == t.id; });
        CHECK_MESSAGE(book, t.id);
    }
    // A book that teaches nothing real is caught.
    ItemDef bad;
    bad.id = "book_of_lies";
    bad.teaches = "levitation";
    items.add(bad);
    errors.clear();
    CHECK_FALSE(db.validate(items, errors));
}

TEST_CASE("forging: a piece takes its inputs, comes out at its quality with XP; closing early quenches it; books teach") {
    ItemDb items;
    SkillDb skills;
    RecipeDb recipes;
    std::vector<std::string> errors;
    REQUIRE(ItemDb::parse(fileText(RPGLITE_ASSET_DIR "/data/items.txt"), items, errors));
    REQUIRE(SkillDb::parse(fileText(RPGLITE_ASSET_DIR "/data/skills.txt"), skills, errors));
    REQUIRE(RecipeDb::parse(fileText(RPGLITE_ASSET_DIR "/data/recipes.txt"), recipes, errors));
    Forging forging;
    REQUIRE(forging.load(RPGLITE_ASSET_DIR "/data/forging.txt", items));
    const RecipeDef* sword = recipes.find("iron_sword");
    REQUIRE(sword);
    CHECK(forging.forgeable(*sword, items));
    for (const RecipeDef& r : recipes.recipes()) {  // only the anvil's weapons and tools
        if (forging.forgeable(r, items)) CHECK(r.station == Station::Anvil);
        if (r.output.item == "iron_bow" || r.output.item == "iron_ingot") CHECK_FALSE(forging.forgeable(r, items));
    }

    Container inventory(32);
    PlayerSkills smith;
    smith.setLevel(skills, "smithing", sword->level);
    std::vector<ItemStack> given;
    float xp = 0.0f;
    std::vector<std::string> toasts;
    ForgeWorld w;
    w.inventory = &inventory;
    w.items = &items;
    w.skills = &skills;
    w.playerSkills = &smith;
    w.hour = 10.0f;
    w.furnaceNear = true;
    w.give = [&](const ItemStack& s) { given.push_back(s); };
    w.addXp = [&](std::string_view, float amount) { xp += amount; };
    w.toast = [&](const std::string& text, Pal) { toasts.push_back(text); };

    CHECK_FALSE(forging.start(*sword, 7, w));  // nothing to forge it from
    REQUIRE_FALSE(toasts.empty());
    CHECK(toasts.back().starts_with("Missing"));
    for (const ItemStack& in : sword->inputs) inventory.add(items, in.item, in.count);
    REQUIRE(forging.start(*sword, 7, w));
    CHECK(forging.working());
    CHECK(forging.anvil() == 7);
    for (const ItemStack& in : sword->inputs) CHECK(inventory.count(in.item) == 0);  // into the fire
    CHECK(forging.inputsInProgress().size() == sword->inputs.size());

    // The instructions, through the window's requests.
    const ForgeDb& db = forging.db();
    std::vector<int> nth(db.techniques().size(), 0);
    for (const std::string& step : forging.session()->forgeClass().expanded()) {
        const TechniqueDef& t = *db.technique(step);
        if (t.kind == TechniqueKind::Quench) {
            forging.handle({ForgeRequest::Kind::Quench, {}, 0.0f, -1.0f}, w);
            break;
        }
        forging.handle({ForgeRequest::Kind::Select, step, 0.0f, -1.0f}, w);
        const std::size_t index = static_cast<std::size_t>(&t - db.techniques().data());
        forging.handle({ForgeRequest::Kind::Aim, {}, aimFor(*forging.session(), t, nth[index]++), -1.0f}, w);
        forging.handle({ForgeRequest::Kind::Strike, {}, 0.0f, t.ideal}, w);
        for (int i = 0; i < 27; ++i) forging.tick(1.0f / 60.0f, w);
    }
    CHECK(forging.blows() == 6);
    CHECK_FALSE(forging.working());
    CHECK(forging.active());  // the reveal
    REQUIRE(forging.outcome().has_value());
    REQUIRE(given.size() == 1);
    CHECK(given[0].item == "iron_sword");
    CHECK(given[0].quality == 1);
    CHECK_FALSE(given[0].shape.empty());  // the piece as it came off the anvil
    CHECK(given[0].shape == forgedShape(forging.session()->piece().shape));
    CHECK(xp == doctest::Approx(sword->xp * db.xpScale(1)));
    CHECK(forging.inputsInProgress().empty());
    forging.close(w);
    CHECK_FALSE(forging.active());
    CHECK(given.size() == 1);

    // Walking off mid-work: quenched as it is (no blows: Flawed), nothing lost.
    for (const ItemStack& in : sword->inputs) inventory.add(items, in.item, in.count);
    REQUIRE(forging.start(*sword, 7, w));
    forging.handle({ForgeRequest::Kind::Close, {}, 0.0f, -1.0f}, w);
    CHECK_FALSE(forging.active());
    REQUIRE(given.size() == 2);
    CHECK(given[1].quality == -1);

    // Books.
    const ItemDef* book = items.find("book_folding");
    REQUIRE(book);
    CHECK_FALSE(forging.knows("folding"));
    CHECK(forging.read(*book) == Forging::Read::Learned);
    CHECK(forging.knows("folding"));
    CHECK(forging.read(*book) == Forging::Read::Known);
    CHECK(forging.read(*items.find("iron_sword")) == Forging::Read::NotABook);
}

TEST_CASE("forging: scripts" * doctest::skip()) {
    // --forge-script lines for screenshots: a decent smith's sword in several ways, then every
    // other class done well (fine), sloppily (lumpy: off timing, a step skipped) and at its best.
    const ForgeDb& db = gameDb();
    const auto show = [&](const std::string& label, const char* metal, Play play, const std::set<std::string>& known,
                          WeaponClass weapon = WeaponClass::Sword) {
        const Played p = forge(db, weapon, metal, play, known);
        std::printf("%s: quality %d total %.2f\n  %s\n", label.c_str(), p.score.quality,
                    static_cast<double>(p.score.total), p.script.c_str());
    };
    for (const WeaponClass w : {WeaponClass::Axe, WeaponClass::Spear, WeaponClass::Dagger, WeaponClass::Hammer,
                                WeaponClass::Pickaxe}) {
        const std::string name(weaponClassName(w));
        Play good;
        good.steps = instructions(db, w);
        show(name + " fine", "iron", good, {}, w);
        Play lumpy = good;
        lumpy.timingOffset = 0.22f;
        lumpy.steps.erase(lumpy.steps.begin());
        show(name + " lumpy", "iron", lumpy, {}, w);
        Play best = good;
        best.steps.insert(best.steps.begin(), "fold");
        best.steps.insert(best.steps.end() - 1, {"cool", "planishing", "planishing", "planishing", "reheat", "clay_temper"});
        show(name + " legendary", "iron", best, {"folding", "clay_temper", "planishing"}, w);
    }
    Play fine;
    fine.steps = instructions(db, WeaponClass::Sword);
    show("fine", "iron", fine, {});
    Play folded = fine;
    folded.steps.insert(folded.steps.begin(), "fold");
    show("folding", "iron", folded, {});
    Play normalized = fine;
    normalized.steps.insert(normalized.steps.end() - 1, {"reheat", "cool", "reheat"});
    show("normalizing", "iron", normalized, {});
    Play flawed = fine;
    flawed.timingOffset = 0.3f;
    flawed.steps = {"bevel", "draw_out", "point", "quench"};
    show("flawed", "iron", flawed, {});
    Play best = folded;
    best.steps.insert(best.steps.end() - 1, {"cool", "planishing", "planishing", "planishing", "reheat", "clay_temper"});
    show("legendary", "iron", best, {"folding", "clay_temper", "planishing"});
}

TEST_CASE("forging: a finished piece keeps its shape, resampled into the item's columns") {
    // A plain bar: every column as thick, its length and metal kept, wherever it lay.
    const ForgedShape plain = forgedShape(bar(10, 24, 4.0f));
    CHECK(static_cast<int>(plain.length) == 24);
    for (int k = 0; k < kShapeColumns; ++k) {
        CHECK(plain.thickness(k) == doctest::Approx(4.0f));
        CHECK(plain.middle(k) == doctest::Approx(static_cast<float>(kForgeRows) * 0.5f));
        CHECK(plain.bevel(k) == 0.0f);
    }
    CHECK(plain.mass() == doctest::Approx(96.0f));
    CHECK(forgedShape(bar(0, 24, 4.0f)) == plain);
    CHECK(forgedShape(ForgeProfile{}).empty());
    // Every class's target: its length, its metal (to the stored units), and each column the
    // target's average over its span.
    const ForgeDb& db = gameDb();
    for (const ForgeClass& c : db.classes()) {
        CAPTURE(c.name);
        const ForgedShape s = forgedShape(c.target);
        CHECK(static_cast<int>(s.length) == c.target.length());
        CHECK(s.mass() == doctest::Approx(c.target.mass()).epsilon(0.02));
        CHECK(decodeShape(encodeShape(s)) == s);
    }
    // The sword: a thin tang, a blade four cells wide and beveled, a point.
    const ForgedShape sword = forgedShape(db.forClass(WeaponClass::Sword)->target);
    CHECK(sword.thickness(1) == doctest::Approx(2.0f).epsilon(0.05));
    CHECK(sword.thickness(12) == doctest::Approx(4.0f).epsilon(0.05));
    CHECK(sword.thickness(kShapeColumns - 1) < 2.0f);
    CHECK(sword.bevel(12) > 0.9f);
    CHECK(sword.bevel(1) < 0.1f);
    // The pickaxe is bent: both ends well under its middle.
    const ForgedShape pick = forgedShape(db.forClass(WeaponClass::Pickaxe)->target);
    CHECK(pick.middle(0) > pick.middle(12) + 2.0f);
    CHECK(pick.middle(kShapeColumns - 1) > pick.middle(12) + 2.0f);
    // A blow shows: drawing out the middle of a bar thins it there and lengthens it.
    ForgePiece piece = billetFor(*db.forClass(WeaponClass::Sword));
    const ForgedShape before = forgedShape(piece.shape);
    applyStrike(piece, StrikeEffect::Draw, piece.shape.middle(), 1.0f, 4.0f);
    const ForgedShape after = forgedShape(piece.shape);
    CHECK(after.length > before.length);
    CHECK(after.thickness(kShapeColumns / 2) < before.thickness(kShapeColumns / 2) - 0.5f);
    CHECK(after.mass() == doctest::Approx(before.mass()).epsilon(0.02));
}
