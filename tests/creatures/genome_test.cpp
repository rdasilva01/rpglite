#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "engine/core/file.h"
#include "engine/math/hash.h"
#include "engine/math/scalar.h"
#include "engine/platform/time.h"
#include "game/character/character_anim.h"
#include "game/creatures/creature_anim.h"
#include "game/creatures/creature_aura.h"
#include "game/creatures/creature_builder.h"
#include "game/creatures/creature_db.h"
#include "game/creatures/creature_genes.h"
#include "game/creatures/creature_spawn.h"
#include "game/creatures/creatures.h"
#include "game/creatures/genome.h"
#include "game/creatures/genome_mix.h"
#include "game/creatures/world_animals.h"
#include "game/world/settlements.h"

using namespace rpg;
using engine::Vec2;
using engine::Vec3;

namespace {

const CreatureDb& gameDb() {
    static const CreatureDb parsed = [] {
        CreatureDb out;
        std::vector<std::string> errors;
        const std::optional<std::string> text = engine::readTextFile(RPGLITE_ASSET_DIR "/data/creatures.txt");
        if (text) CreatureDb::parse(*text, out, errors);
        return out;
    }();
    return parsed;
}

// A small world of elements and two families, so tuning the game's data doesn't break the
// rules' tests.
const char* kTestData = R"(
strength strong=1.5 weak=0.5
element ember
  name Ember
  colors main=Peach light=Yellow dark=Clay
  shape flames
  aura embers rate=4
  lean attack=1.2
  strong gale
  habitat ground=sand
element gale
  shape feathers
  strong stone
  habitat ground=grass
  weight 3
element stone
  shape stone
  strong ember
  habitat ground=rock
  habitat ground=grass
element dust
  from gale stone
  habitat ground=snow
element all
  from ember gale stone
  rare 0.05
aspect day
  colors main=Yellow light=Butter dark=Ochre
  accent inner=light
  parts disc
  lean health=1.5
creature critter
  spine 0.14x0.15 0.3 0.16x0.17 0.26 0.13x0.13
  head muzzle=0.1
  tail 2 length=0.3 thick=0.05,0.08,0.03
  legs at=0 length=0.15,0.15
  legs at=1 length=0.15,0.15
  spread 0.3
  vary 0.8-1.25
  paint body=Cream|Sand|Peach tip=Umber
  look pale weight=1
  look dark weight=1 body=Umber|Bark
  feature ears round|pointed|long size=0.6-1.6
  feature horns nubs chance=0.5
  rare wings bat|fairy chance=0.05
  elemental 0.5
  affinity stone=0
  health 40
  attack damage=10
  speed 1 5
creature plainling
  spine 0.1x0.1 0.15 0.1x0.1
  legs at=0 length=0.1
  elemental 0
)";

const CreatureDb& testDb() {
    static const CreatureDb parsed = [] {
        CreatureDb out;
        std::vector<std::string> errors;
        CreatureDb::parse(kTestData, out, errors);
        for (const std::string& e : errors) MESSAGE(e);
        return out;
    }();
    return parsed;
}

// The i-th individual of a region, with an id as spawning would give one.
std::uint64_t idOf(int regionX, int regionZ, int i) {
    return creatureId(regionX * 4 + i % 4, regionZ * 4 + (i / 4) % 4, (i / 16) % 5, i / 80);
}

// Bodies as different as they get, to try everything on: four legs with a tail, a bird on
// two with wings, a blob with no limbs at all, something on one pair of legs with arms, and
// the most a rig can hold (5 spine bones, 4 tail bones, 3 pairs of 3-segment limbs).
enum class Body { Quadruped, Bird, Blob, Biped, Most, Count };
const char* bodyName(Body body) {
    const char* names[] = {"quadruped", "bird", "blob", "biped", "most"};
    return names[static_cast<std::size_t>(body)];
}
LimbPlan limbOf(LimbKind kind, int at, std::initializer_list<float> lengths) {
    LimbPlan l;
    l.kind = kind, l.at = at;
    l.segments = static_cast<int>(lengths.size());
    std::copy(lengths.begin(), lengths.end(), l.length.begin());
    if (kind == LimbKind::Wing) l.set = 0.55f, l.foot = 0.0f;
    return l;
}
// A genome of such a body and nothing else.
Genome bare(Body body) {
    Genome g;
    g.family = familyKey("test");
    SkeletonPlan p;
    const auto bones = [&](int count, float length, float w, float h) {
        p.spine = count;
        p.rumpWidth = w, p.rumpHeight = h;
        for (SpineBonePlan& b : p.bones) b = {length, 0.0f, w, h};
    };
    switch (body) {
        case Body::Quadruped:
            bones(3, 0.22f, 0.14f, 0.15f);
            p.tail = 2;
            p.limbs = 2;
            p.limb[0] = limbOf(LimbKind::Leg, 0, {0.15f, 0.15f});
            p.limb[1] = limbOf(LimbKind::Leg, 2, {0.15f, 0.15f});
            break;
        case Body::Bird:
            bones(2, 0.14f, 0.11f, 0.11f);
            p.bones[1].bend = 60.0f;
            p.headBend = -60.0f, p.muzzle = 0.0f;
            p.tail = 1, p.tailLength = 0.1f;
            p.limbs = 2;
            p.limb[0] = limbOf(LimbKind::Leg, 0, {0.1f});
            p.limb[1] = limbOf(LimbKind::Wing, 1, {0.18f});
            g[Gene::Wings] = static_cast<std::uint8_t>(WingStyle::Feather);
            g[Gene::Nose] = static_cast<std::uint8_t>(NoseStyle::Beak);
            break;
        case Body::Blob:
            bones(1, 0.05f, 0.25f, 0.22f);
            p.muzzle = 0.0f;
            break;
        case Body::Biped:
            bones(2, 0.2f, 0.13f, 0.13f);
            p.bones[0].bend = 80.0f;
            p.headBend = -80.0f;
            p.limbs = 2;
            p.limb[0] = limbOf(LimbKind::Leg, 0, {0.14f, 0.14f});
            p.limb[1] = limbOf(LimbKind::Arm, 1, {0.12f, 0.1f});
            break;
        case Body::Most:
        case Body::Count:
            bones(kMaxSpineBones, 0.16f, 0.12f, 0.13f);
            p.tail = kMaxTailBones, p.tailLength = 0.5f;
            p.limbs = kMaxLimbPairs;
            p.limb[0] = limbOf(LimbKind::Leg, 0, {0.12f, 0.12f, 0.06f});
            p.limb[1] = limbOf(LimbKind::Leg, 2, {0.12f, 0.12f, 0.06f});
            p.limb[2] = limbOf(LimbKind::Leg, 4, {0.12f, 0.12f, 0.06f});
            break;
    }
    setSkeleton(g, p);
    return g;
}

int styleCount(CreaturePartKind kind) {
    return static_cast<int>(creaturePartStyles(kind).size());
}

void checkStands(const CreatureBuild& b) {
    CHECK_FALSE(b.mesh.vertices.empty());
    CHECK(b.rig.size() <= static_cast<std::size_t>(kMaxCreatureBones));
    bool bonesOk = true;
    for (const engine::SkinnedVertex& v : b.mesh.vertices) {
        bonesOk = bonesOk && v.bone < b.rig.size() && std::isfinite(v.position.x + v.position.y + v.position.z);
    }
    CHECK(bonesOk);
    CHECK(b.shape.boundsMin.y > -0.02f);
    CHECK(b.shape.boundsMin.y < 0.03f);
    CHECK(b.shape.height > 0.15f);
}

// Faces whose winding disagrees with their vertices' normals, of all that have an area.
// The share of a build's triangles that face against their corners' normals, at rest. A
// folded wing of skin's sail isn't counted where it hangs between two bones: it is laid out
// spread, and such a triangle may lie folded over at rest (the sail test checks it spread).
float inwardShare(const CreatureBuild& b) {
    int inward = 0, counted = 0;
    const auto& idx = b.mesh.indices;
    const auto onSail = [&](const engine::SkinnedVertex& v) {
        for (int k = 0; k < b.shape.limbCount; ++k) {
            const SkeletonLimb& l = b.shape.limbs[static_cast<std::size_t>(k)];
            if (!l.membrane) continue;
            for (int i = 0; i < l.segments; ++i) {
                if (v.bone == l.right[static_cast<std::size_t>(i)] || v.bone == l.left[static_cast<std::size_t>(i)]) return true;
            }
        }
        return false;
    };
    for (std::size_t i = 0; i + 2 < idx.size(); i += 3) {
        const engine::SkinnedVertex& a = b.mesh.vertices[idx[i]];
        const engine::SkinnedVertex& c = b.mesh.vertices[idx[i + 1]];
        const engine::SkinnedVertex& d = b.mesh.vertices[idx[i + 2]];
        if ((a.bone != c.bone || a.bone != d.bone) && (onSail(a) || onSail(c) || onSail(d))) continue;
        const Vec3 face = engine::cross(c.position - a.position, d.position - a.position);
        if (engine::length(face) < 1e-7f) continue;
        ++counted;
        if (engine::dot(face, a.normal + c.normal + d.normal) < 0.0f) ++inward;
    }
    return counted ? static_cast<float>(inward) / static_cast<float>(counted) : 1.0f;
}

bool sameBones(const CreatureShape& a, const CreatureShape& b) {
    bool same = a.rootBone == b.rootBone && a.headBone == b.headBone && a.spineBones == b.spineBones && a.spine == b.spine &&
                a.tailBones == b.tailBones && a.tail == b.tail && a.limbCount == b.limbCount && a.legPairs == b.legPairs &&
                a.neckFrom == b.neckFrom && a.earR == b.earR && a.earL == b.earL;
    for (int k = 0; same && k < a.limbCount; ++k) {
        const SkeletonLimb& x = a.limbs[static_cast<std::size_t>(k)];
        const SkeletonLimb& y = b.limbs[static_cast<std::size_t>(k)];
        same = x.kind == y.kind && x.segments == y.segments && x.parent == y.parent && x.right == y.right && x.left == y.left;
    }
    return same;
}

// The skeleton's measures a genome has: scalar genes from the spine to the last limb.
std::vector<Gene> skeletonMeasures() {
    std::vector<Gene> out;
    for (int i = static_cast<int>(Gene::Spine); i < static_cast<int>(Gene::Ears); ++i) {
        if (geneInfo(static_cast<Gene>(i)).kind == GeneKind::Scalar) out.push_back(static_cast<Gene>(i));
    }
    return out;
}

}  // namespace

// --- the genome itself ------------------------------------------------------------------------------

TEST_CASE("genome: every gene has a range, a neutral level and a scale that reads back") {
    std::set<std::string_view> names;
    for (std::size_t i = 0; i < kGeneCount; ++i) {
        const Gene gene = static_cast<Gene>(i);
        const GeneInfo& info = geneInfo(gene);
        INFO(info.name);
        CHECK_FALSE(info.name.empty());
        CHECK(names.insert(info.name).second);
        CHECK(info.max < kGeneLevels);
        CHECK(info.neutral <= info.max);
        if (info.kind != GeneKind::Scalar) continue;
        CHECK(info.scale != GeneScale::None);
        // Values rise with the level, and every level reads back as itself.
        for (int level = 0; level <= info.max; ++level) {
            CHECK(geneLevel(gene, geneValue(gene, level)) == level);
            if (level > 0) CHECK(geneValue(gene, level) > geneValue(gene, level - 1));
        }
        // Out-of-range values clamp to the ends.
        CHECK(geneLevel(gene, -1e6f) == 0);
        CHECK(geneLevel(gene, 1e6f) == info.max);
    }
    // The neutral creature: size, part sizes and stats at exactly 1, temper leanings at 0.
    const Genome plain;
    CHECK(validGenome(plain));
    CHECK(plain.family == 0);
    for (const Gene g : {Gene::Size, Gene::EarSize, Gene::WingSize, Gene::Health, Gene::Attack, Gene::Speed, Gene::Defense, Gene::EyeSize}) {
        CHECK(plain.value(g) == doctest::Approx(1.0f));
    }
    CHECK(plain.value(Gene::Bold) == doctest::Approx(0.0f));
    CHECK(plain.value(Gene::Wary) == doctest::Approx(0.0f));
    for (std::size_t slot = 0; slot < kElementSlots; ++slot) CHECK(plain[slotGene(static_cast<ElementSlot>(slot))] == 0);
    CHECK(plain[Gene::Aspect] == 0);
    for (std::size_t k = 0; k < kCreaturePartKinds; ++k) CHECK(plain[partStyleGene(static_cast<CreaturePartKind>(k))] == 0);
    // The layout the header documents.
    CHECK(static_cast<int>(Gene::Pep) == 0);
    CHECK(static_cast<int>(Gene::Spine) == 2);
    CHECK(boneGene(0, BoneGene::Length) == Gene::Bones);
    CHECK(static_cast<int>(boneGene(kMaxSpineBones - 1, BoneGene::Height)) == 24);
    CHECK(static_cast<int>(Gene::HeadBend) == 25);
    CHECK(static_cast<int>(Gene::TailBones) == 31);
    CHECK(static_cast<int>(tailThickGene(kMaxTailBones)) == 39);
    CHECK(static_cast<int>(Gene::Limbs) == 41);
    CHECK(limbGene(0, LimbGene::Kind) == Gene::LimbGenes);
    CHECK(static_cast<int>(limbGene(kMaxLimbPairs - 1, LimbGene::Foot)) == 89);
    CHECK(static_cast<int>(Gene::Ears) == 90);
    CHECK(static_cast<int>(Gene::Coat) == 110);
    CHECK(static_cast<int>(Gene::BodyColor) == 114);
    CHECK(static_cast<int>(Gene::CoatElement) == 131);
    CHECK(slotGene(ElementSlot::Feet) == Gene::FeetElement);
    CHECK(static_cast<int>(Gene::Aspect) == 139);
    CHECK(static_cast<int>(Gene::Health) == 140);
    CHECK(static_cast<int>(Gene::Bold) == 144);
    // (The fearsome genes come after them: the "fearsome:" tests below.)
    CHECK(kBaseGenes == 146);
    CHECK(static_cast<int>(Gene::Fierce) == 146);
    CHECK(kGeneCount == 160);
    // The rig the genes can describe fits the character shader's bones: a root, the spine,
    // the head, the tail, the limbs' two sides, and a pair of ears.
    CHECK(1 + kMaxSpineBones + 1 + kMaxTailBones + 2 * kMaxLimbPairs * kMaxLimbSegments + 2 <= kMaxCreatureBones);
    CHECK(partStyleGene(CreaturePartKind::Nose) == Gene::Nose);
    CHECK(partSizeGene(CreaturePartKind::Wings) == Gene::WingSize);
    CHECK(colorGene(CreatureColor::Eyes) == Gene::EyeColor);
    CHECK(kGeneAlphabet.size() == static_cast<std::size_t>(kGeneLevels));
}

TEST_CASE("genome: a word reads back, and older and newer words read too") {
    const CreatureDb& db = gameDb();
    REQUIRE_FALSE(db.empty());
    int checked = 0;
    for (std::size_t f = 0; f < db.size(); ++f) {
        for (int i = 0; i < 40; ++i) {
            const Genome g = wildGenome(db, static_cast<int>(f), 99, idOf(i, -i, i * 7), WildSpot{i, -i, 1 + i % 15});
            // (No fearsome genes at the spawn: the word is as long as it was before them.)
            const std::string genes = encodeGenes(g);
            CHECK(genes.size() == kBaseGenes);
            Genome back;
            back.family = g.family;
            REQUIRE(decodeGenes(genes, back));
            CHECK(back == g);
            // With the family in front.
            const std::string word = db.genomeWord(g);
            CHECK(word == db.species()[f].id + "." + genes);
            const std::optional<Genome> parsed = db.parseGenome(word);
            REQUIRE(parsed);
            CHECK(*parsed == g);
            ++checked;
        }
    }
    CHECK(checked >= 400);

    // A word written before the last genes existed: they read as neutral.
    const Genome full = wildGenome(db, 0, 5, idOf(1, 2, 3), WildSpot{1, 2, 3});
    const std::string genes = encodeGenes(full);
    Genome shorter;
    REQUIRE(decodeGenes(std::string_view(genes).substr(0, 60), shorter));
    for (std::size_t i = 0; i < 60; ++i) CHECK(shorter.genes[i] == full.genes[i]);
    for (std::size_t i = 60; i < kGeneCount; ++i) CHECK(shorter.genes[i] == geneInfo(static_cast<Gene>(i)).neutral);
    // A word from a version with more genes: the extra ones are ignored.
    Genome longer;
    REQUIRE(decodeGenes(genes + std::string(kGeneCount - genes.size(), kGeneAlphabet[0]) + "abc", longer));
    longer.family = full.family;
    CHECK(longer == full);
    // An empty word is the neutral creature; characters that aren't levels fail.
    Genome empty;
    CHECK(decodeGenes("", empty));
    CHECK(empty == Genome{});
    Genome bad;
    CHECK_FALSE(decodeGenes("0!", bad));
    CHECK_FALSE(decodeGenes("009", bad));  // a spine has at most 5 bones
    CHECK_FALSE(decodeGenes(" 0", bad));

    // By name: a family's id alone is its typical member.
    const CreatureDef& first = db.species()[0];
    const std::optional<Genome> typical = db.parseGenome(first.id);
    REQUIRE(typical);
    CHECK(*typical == baseGenome(first));
    std::string error;
    CHECK_FALSE(db.parseGenome("unicorn.00W", &error));
    CHECK(error.find("unicorn") != std::string::npos);
    CHECK_FALSE(db.parseGenome(first.id + ".0!", &error));
    CHECK_FALSE(db.parseGenome("", &error));

    // With an element and an aspect after it: every part it has carries the element (a
    // hybrid's two in turn), under the aspect. Any word takes them.
    const int fox = db.indexOf("fox");
    REQUIRE(fox >= 0);
    const Genome plain = baseGenome(db.species()[static_cast<std::size_t>(fox)]);
    const std::optional<Genome> fire = db.parseGenome("fox:fire");
    REQUIRE(fire);
    CHECK(fire->family == plain.family);
    CHECK(elementsOf(db, *fire).named == db.elementIndex("fire"));
    CHECK((*fire)[Gene::Aspect] == 0);
    CHECK((*fire)[Gene::Spine] == plain[Gene::Spine]);  // the body is the same
    const std::optional<Genome> steam = db.parseGenome("fox:steam:moon");
    REQUIRE(steam);
    CHECK(elementsOf(db, *steam).named == db.elementIndex("steam"));
    CHECK((*steam)[Gene::Aspect] == db.aspectIndex("moon"));
    const std::optional<Genome> worded = db.parseGenome(db.genomeWord(plain) + ":moon:fire");
    REQUIRE(worded);
    CHECK((*worded)[Gene::Aspect] == db.aspectIndex("moon"));
    CHECK(elementsOf(db, *worded).named == db.elementIndex("fire"));
    // The word a creature with them encodes to parses back to the same creature.
    CHECK(db.parseGenome(db.genomeWord(*steam)) == steam);
    CHECK_FALSE(db.parseGenome("fox:plaid", &error));
    CHECK(error.find("plaid") != std::string::npos);
}

TEST_CASE("genome: out-of-range genes are caught and pulled back in") {
    Genome g;
    CHECK(validGenome(g));
    g[Gene::Ears] = 60;  // no such ear style
    CHECK_FALSE(validGenome(g));
    g[Gene::BodyColor] = 31;  // neither a palette color nor an element's
    g[Gene::Size] = 200;
    clampGenome(g);
    CHECK(validGenome(g));
    CHECK(g[Gene::Ears] == geneInfo(Gene::Ears).max);
    CHECK(g[Gene::BodyColor] == static_cast<std::uint8_t>(Pal::Cream));
    CHECK(g[Gene::Size] == 63);
    for (const int v : {0, 29, 32, 33, 34, 36, 37, 38}) CHECK(validColorGene(v));
    for (const int v : {-1, 30, 31, 35, 39, 63}) CHECK_FALSE(validColorGene(v));
}

TEST_CASE("genome: the mesh genome keeps what shows and drops what doesn't") {
    const CreatureDb& db = gameDb();
    const int family = std::max(0, db.indexOf("fox"));
    Genome a = wildGenome(db, family, 11, idOf(2, 3, 5), WildSpot{2, 3, 0});
    Genome b = a;
    // Size, stats and temper don't change the mesh...
    b.set(Gene::Size, 1.3f);
    b.set(Gene::Health, 1.4f);
    b.set(Gene::Attack, 0.8f);
    b.set(Gene::Speed, 1.2f);
    b.set(Gene::Defense, 1.3f);
    b.set(Gene::Bold, 0.9f);
    b.set(Gene::Wary, -0.9f);
    CHECK_FALSE(a == b);
    CHECK(meshGenome(a) == meshGenome(b));
    // ...nor does the size or color of a part it doesn't have.
    REQUIRE(a[Gene::Horns] == 0);
    b[Gene::HornSize] = 50;
    b[Gene::HornColor] = static_cast<std::uint8_t>(Pal::Rose);
    REQUIRE(a[Gene::Wings] == 0);
    b[Gene::WingSize] = 9;
    CHECK(meshGenome(a) == meshGenome(b));
    // What shows does.
    Genome c = a;
    c[Gene::Horns] = static_cast<std::uint8_t>(HornStyle::Nubs);
    CHECK_FALSE(meshGenome(a) == meshGenome(c));
    // Wings are limbs: the wing part's style alone shows nothing, a grown pair does.
    Genome w = a;
    w[Gene::Wings] = static_cast<std::uint8_t>(WingStyle::Bat);
    CHECK(meshGenome(a) == meshGenome(w));
    REQUIRE(growWings(w));
    CHECK(hasLimb(w, LimbKind::Wing));
    CHECK_FALSE(meshGenome(a) == meshGenome(w));
    Genome d = a;
    d[Gene::CoatElement] = 2;
    CHECK_FALSE(meshGenome(a) == meshGenome(d));
    // Done twice it changes nothing more, the family stays, and it's still a valid genome.
    for (const Genome& g : {a, b, c, d}) {
        const Genome m = meshGenome(g);
        CHECK(meshGenome(m) == m);
        CHECK(m.family == g.family);
        CHECK(validGenome(m));
        CHECK(m.value(Gene::Size) == doctest::Approx(1.0f));
        // The skeleton's measures move by less than a step; the genes of bones and limbs it
        // doesn't have go back to neutral, so they can't keep two models apart.
        for (const Gene gene : skeletonMeasures()) {
            const bool dormant = m[gene] == geneInfo(gene).neutral;
            CHECK((dormant || std::abs(static_cast<int>(m[gene]) - static_cast<int>(g[gene])) < kMeshStep));
        }
        const SkeletonPlan whole = skeletonOf(g), drawn = skeletonOf(m);
        CHECK(whole.spine == drawn.spine);
        CHECK(whole.tail == drawn.tail);
        CHECK(whole.limbs == drawn.limbs);
        CHECK(creatureShape(m).height == doctest::Approx(creatureShape(g).height).epsilon(0.08));
        CHECK(creatureShape(m).length == doctest::Approx(creatureShape(g).length).epsilon(0.08));
    }
    // A dormant gene changes nothing: a bone the fox doesn't have, a limb pair it doesn't have.
    {
        Genome e = a;
        const SkeletonPlan plan = skeletonOf(a);
        REQUIRE(plan.spine < kMaxSpineBones);
        REQUIRE(plan.limbs < kMaxLimbPairs);
        e[boneGene(kMaxSpineBones - 1, BoneGene::Length)] = 60;
        e[limbGene(kMaxLimbPairs - 1, LimbGene::Length)] = 60;
        CHECK_FALSE(a == e);
        CHECK(meshGenome(a) == meshGenome(e));
    }
    // A step of 1 keeps every measure of what it has.
    for (const Gene gene : skeletonMeasures()) {
        const Genome exact = meshGenome(a, 1);
        CHECK((exact[gene] == a[gene] || exact[gene] == geneInfo(gene).neutral));
    }
    // The hash tells them apart.
    CHECK(GenomeHash{}(meshGenome(a)) == GenomeHash{}(meshGenome(b)));
    CHECK(GenomeHash{}(meshGenome(a)) != GenomeHash{}(meshGenome(c)));
}

// --- elements ---------------------------------------------------------------------------------------

TEST_CASE("elements: strengths, hybrids and the damage factors come from the data") {
    const CreatureDb& db = testDb();
    REQUIRE(db.elements().size() == 6);
    REQUIRE(db.aspects().size() == 2);
    const int ember = db.elementIndex("ember"), gale = db.elementIndex("gale"), stone = db.elementIndex("stone");
    const int dust = db.elementIndex("dust"), all = db.elementIndex("all");
    CHECK(db.elementIndex("plain") == 0);
    CHECK(ember == 1);
    CHECK(all == 5);
    CHECK(db.elementIndex("nothing") == -1);
    CHECK(db.aspectIndex("none") == 0);
    CHECK(db.aspectIndex("day") == 1);
    CHECK(db.strongFactor() == doctest::Approx(1.5f));
    CHECK(db.weakFactor() == doctest::Approx(0.5f));
    // The circle: each strong against the next, weak to the one before.
    CHECK(db.elementFactor(ember, gale) == doctest::Approx(1.5f));
    CHECK(db.elementFactor(gale, ember) == doctest::Approx(0.5f));
    CHECK(db.elementFactor(gale, stone) == doctest::Approx(1.5f));
    CHECK(db.elementFactor(stone, ember) == doctest::Approx(1.5f));
    CHECK(db.elementFactor(ember, stone) == doctest::Approx(0.5f));
    CHECK(db.elementFactor(ember, ember) == doctest::Approx(1.0f));
    // The plain neither have nor suffer an edge; nor do numbers that aren't elements.
    for (int e = 0; e < 6; ++e) {
        CHECK(db.elementFactor(0, e) == doctest::Approx(1.0f));
        CHECK(db.elementFactor(e, 0) == doctest::Approx(1.0f));
        CHECK(db.elementFactor(e, 99) == doctest::Approx(1.0f));
        CHECK(db.elementFactor(-1, e) == doctest::Approx(1.0f));
    }
    // A hybrid counts as both: dust is gale and stone.
    CHECK(db.element(dust).hybrid());
    CHECK(db.element(dust).bases == std::vector<int>{gale, stone});
    CHECK(db.element(ember).bases == std::vector<int>{ember});
    CHECK(db.hybridOf(gale, stone) == dust);
    CHECK(db.hybridOf(stone, gale) == dust);
    CHECK(db.hybridOf(ember, gale) == -1);
    CHECK(db.hybridOf(gale, gale) == -1);
    CHECK(db.elementFactor(dust, stone) == doctest::Approx(1.5f));  // its gale beats stone; stone beats nothing of it
    CHECK(db.elementFactor(stone, dust) == doctest::Approx(0.5f));
    CHECK(db.elementFactor(dust, gale) == doctest::Approx(0.5f));   // gale beats its stone
    CHECK(db.elementFactor(dust, ember) == doctest::Approx(1.0f));  // its stone beats ember, ember beats its gale: they cancel
    CHECK(db.elementFactor(ember, dust) == doctest::Approx(1.0f));
    // The one that carries everything is never ahead nor behind.
    for (int e = 0; e < 6; ++e) {
        CHECK(db.elementFactor(all, e) == doctest::Approx(1.0f));
        CHECK(db.elementFactor(e, all) == doctest::Approx(1.0f));
    }
    // The data's looks and leanings.
    CHECK(db.element(ember).colors[0] == Pal::Peach);
    CHECK(db.element(ember).shape == ElementShape::Flames);
    CHECK(db.element(dust).shape == ElementShape::None);  // a hybrid's parts wear its parents' shapes
    CHECK(db.aspect(1).has(ElementPart::Disc));
    CHECK(db.aspect(1).accent[static_cast<std::size_t>(CreatureColor::Inner)] == 1);
    CHECK(db.element(ember).aura == ElementAura::Embers);
    CHECK(db.element(ember).attack == doctest::Approx(1.2f));
    CHECK(db.element(99).id == "plain");
    CHECK(db.aspect(1).health == doctest::Approx(1.5f));
}

TEST_CASE("elements: the game's five, its ten hybrids, the prism and the aspects") {
    const CreatureDb& db = gameDb();
    const char* bases[] = {"fire", "wind", "earth", "lightning", "water"};
    // The circle: water douses fire, fire feeds on wind, wind wears down earth, earth
    // grounds lightning, lightning shocks water.
    const std::pair<const char*, const char*> beats[] = {
        {"water", "fire"}, {"fire", "wind"}, {"wind", "earth"}, {"earth", "lightning"}, {"lightning", "water"}};
    for (const auto& [strong, weak] : beats) {
        const int a = db.elementIndex(strong), b = db.elementIndex(weak);
        REQUIRE(a > 0);
        REQUIRE(b > 0);
        CHECK(db.elementFactor(a, b) == doctest::Approx(1.25f));
        CHECK(db.elementFactor(b, a) == doctest::Approx(0.8f));
    }
    // In the chart's order: the five first, then the ten.
    for (int i = 0; i < 5; ++i) CHECK(db.elementIndex(bases[i]) == i + 1);
    const char* hybrids[] = {"steam", "ash", "sand", "crystal", "storm", "frost", "magma", "thunder", "bloom", "flare"};
    const std::pair<const char*, const char*> parents[] = {
        {"water", "fire"}, {"fire", "wind"}, {"wind", "earth"}, {"earth", "lightning"}, {"lightning", "water"},
        {"water", "wind"}, {"fire", "earth"}, {"wind", "lightning"}, {"earth", "water"}, {"lightning", "fire"}};
    for (int i = 0; i < 10; ++i) {
        INFO(hybrids[i]);
        CHECK(db.elementIndex(hybrids[i]) == i + 6);
        CHECK(db.hybridOf(db.elementIndex(parents[i].first), db.elementIndex(parents[i].second)) == i + 6);
    }
    // Every pair of base elements has its hybrid, and none is its own.
    for (int a = 1; a <= 5; ++a) {
        for (int b = 1; b <= 5; ++b) CHECK((db.hybridOf(a, b) > 5) == (a != b));
    }
    const int prism = db.elementIndex("prism");
    REQUIRE(prism == 16);
    CHECK(db.element(prism).bases.size() == 5);
    // The table: three values, mirrored (who's ahead one way is behind the other), the prism level with all.
    const int n = static_cast<int>(db.elements().size());
    for (int a = 0; a < n; ++a) {
        for (int b = 0; b < n; ++b) {
            const float f = db.elementFactor(a, b), back = db.elementFactor(b, a);
            CHECK((f == doctest::Approx(1.25f) || f == doctest::Approx(1.0f) || f == doctest::Approx(0.8f)));
            CHECK((f > 1.1f) == (back < 0.9f));
            if (a == prism || b == prism || a == 0 || b == 0) CHECK(f == doctest::Approx(1.0f));
        }
    }
    // A few by hand. Steam is water and fire: ahead of wind (its fire) and of fire (its
    // water, and fire has nothing on it), behind lightning (which shocks its water) and
    // behind water (which douses its fire); level with itself.
    const auto f = [&](const char* a, const char* b) { return db.elementFactor(db.elementIndex(a), db.elementIndex(b)); };
    CHECK(f("steam", "wind") == doctest::Approx(1.25f));
    CHECK(f("steam", "fire") == doctest::Approx(1.25f));
    CHECK(f("steam", "lightning") == doctest::Approx(0.8f));
    CHECK(f("steam", "water") == doctest::Approx(0.8f));
    CHECK(f("steam", "steam") == doctest::Approx(1.0f));
    CHECK(f("frost", "magma") == doctest::Approx(1.0f));   // its water douses magma's fire, magma's fire feeds on its wind: they cancel
    CHECK(f("bloom", "storm") == doctest::Approx(1.0f));   // earth grounds lightning, lightning shocks water
    CHECK(f("sand", "crystal") == doctest::Approx(1.25f)); // wind wears down earth, earth grounds lightning; nothing of crystal's beats sand
    // Every element shows: its own colors, a shape for its parts (the base ones), and something drifting off it.
    std::set<std::string> looks;
    for (int e = 1; e < n; ++e) {
        const ElementDef& el = db.elements()[static_cast<std::size_t>(e)];
        INFO(el.id);
        CHECK((el.shape != ElementShape::None) == !el.hybrid());
        CHECK(el.aura != ElementAura::None);
        CHECK(looks.insert(std::to_string(static_cast<int>(el.colors[0]))).second);  // no two share a main color
        // Small leanings only.
        for (const float lean : {el.health, el.attack, el.speed, el.defense}) {
            CHECK(lean >= 0.85f);
            CHECK(lean <= 1.2f);
        }
        // The prism is all but never born in the wild; nothing else is common out of place.
        CHECK(el.rare <= 0.01f);
        if (e == prism) CHECK(el.rare < 0.0001f);
        if (e != prism) CHECK_FALSE(el.habitats.empty());
    }
    // Sun, Moon and Eclipse (which joins the two).
    REQUIRE(db.aspects().size() == 4);
    CHECK(db.aspectIndex("sun") == 1);
    CHECK(db.aspectIndex("moon") == 2);
    CHECK(db.aspectIndex("eclipse") == 3);
    CHECK(db.aspect(3).from == std::vector<int>{1, 2});
}

TEST_CASE("elements: bad element lines report their line numbers") {
    const char* text = R"(element a
  colors main=Peach glow=Yellow
  strong b
  shape flames
element b
  strong a
  parts flame wobble
  aura fog
  shape fins
element a
element half
  from a
element both
  from a b
  strong a
element twin
  from b a
element lost
  from a nowhere
element plain
  strong a
aspect dawn
  habitat ground=grass
)";
    CreatureDb db;
    std::vector<std::string> errors;
    CHECK_FALSE(CreatureDb::parse(text, db, errors));
    const auto hasLine = [&](int line) {
        const std::string prefix = "line " + std::to_string(line) + ":";
        return std::any_of(errors.begin(), errors.end(), [&](const std::string& e) { return e.starts_with(prefix); });
    };
    for (const int line : {2, 7, 8, 10, 12, 15, 17, 19, 21, 23}) CHECK_MESSAGE(hasLine(line), "line ", line);
    for (const int line : {1, 3, 4, 5, 6, 9, 13, 14}) CHECK_MESSAGE(!hasLine(line), "line ", line);
}

// --- wild genomes -----------------------------------------------------------------------------------

TEST_CASE("wild genomes: a pure function of the seed and the id, within the family's ranges") {
    for (const CreatureDb* dbp : {&testDb(), &gameDb()}) {
        const CreatureDb& db = *dbp;
        REQUIRE_FALSE(db.empty());
        const int elements = static_cast<int>(db.elements().size());
        for (std::size_t f = 0; f < db.size(); ++f) {
            const CreatureDef& def = db.species()[f];
            INFO(def.id);
            const Genome typical = baseGenome(def);
            const int pairs = typical[Gene::Limbs];
            const float least = (1.0f - def.spread) * (1.0f - def.spread), most = (1.0f + def.spread) * (1.0f + def.spread);
            int differ = 0;
            for (int i = 0; i < 300; ++i) {
                const int rx = i / 30 - 5, rz = (i * 7) % 11 - 5;
                const std::uint64_t id = idOf(rx, rz, i);
                const WildSpot spot{rx, rz, i % elements};
                const Genome g = wildGenome(db, static_cast<int>(f), 1337, id, spot);
                CHECK(g == wildGenome(db, static_cast<int>(f), 1337, id, spot));  // the same every time
                if (!(g == wildGenome(db, static_cast<int>(f), 1338, id, spot))) ++differ;
                REQUIRE(validGenome(g));
                CHECK(g.family == def.key());
                CHECK(g[Gene::Aspect] == 0);  // nothing wild is born with one
                // The skeleton is the family's: its bones, its tail and its limbs (a rare find
                // may have grown a pair of wings more), set and bent the same way, and every
                // length and thickness within the family's spread of the typical one's (two of
                // its factors multiply at most), to the gene's nearest level.
                CHECK(g[Gene::Spine] == typical[Gene::Spine]);
                CHECK(g[Gene::TailBones] == typical[Gene::TailBones]);
                const bool grew = g[Gene::Limbs] == pairs + 1 && !hasLimb(typical, LimbKind::Wing) &&
                                  g[limbGene(pairs, LimbGene::Kind)] == static_cast<std::uint8_t>(LimbKind::Wing);
                CHECK((g[Gene::Limbs] == pairs || grew));
                for (int k = static_cast<int>(Gene::Spine) + 1; k < static_cast<int>(Gene::Ears); ++k) {
                    const Gene gene = static_cast<Gene>(k);
                    if (gene == Gene::Limbs || (pairs < kMaxLimbPairs && k >= static_cast<int>(limbGene(pairs, LimbGene::Kind)))) continue;
                    const GeneInfo& info = geneInfo(gene);
                    if (info.kind != GeneKind::Scalar || (info.scale != GeneScale::Log && info.scale != GeneScale::Square)) {
                        if (g[gene] != typical[gene]) FAIL_CHECK(info.name, " is ", static_cast<int>(g[gene]), ", the family's ", static_cast<int>(typical[gene]));
                        continue;
                    }
                    const float usual = typical.value(gene);
                    if (g[gene] < geneLevel(gene, least * usual) - 1 || g[gene] > geneLevel(gene, most * usual) + 1) {
                        FAIL_CHECK(info.name, " is ", g.value(gene), ", the family's ", usual);
                    }
                }
                CHECK(g[Gene::Size] >= geneLevel(Gene::Size, def.varyMin));
                CHECK(g[Gene::Size] <= geneLevel(Gene::Size, def.varyMax));
                // Parts: a style the family lists for that kind (or none), at a size in its range.
                for (std::size_t k = 0; k < kCreaturePartKinds; ++k) {
                    const auto kind = static_cast<CreaturePartKind>(k);
                    const int style = g[partStyleGene(kind)];
                    if (kind == CreaturePartKind::Nose && !def.part(kind)) continue;  // every face has one
                    if (style == 0 && kind != CreaturePartKind::Nose) continue;
                    bool listed = false;
                    for (const FamilyPart& p : def.parts) {
                        if (p.kind != kind || std::find(p.styles.begin(), p.styles.end(), style) == p.styles.end()) continue;
                        const Gene size = partSizeGene(kind);
                        listed = listed || (g[size] >= geneLevel(size, p.size.lo) && g[size] <= geneLevel(size, p.size.hi));
                    }
                    CHECK_MESSAGE(listed, creaturePartKindName(kind), " style ", style);
                }
                // Colors: one of the family's picks for the part (an element shows on a part
                // without touching its color gene).
                for (std::size_t c = 0; c < kCreatureColors; ++c) {
                    const auto part = static_cast<CreatureColor>(c);
                    const std::uint8_t pick = g[colorGene(part)];
                    bool allowed = false;
                    for (int look = 0; look < static_cast<int>(def.looks.size()); ++look) {
                        const ColorPicks& picks = def.colors(part, look);
                        allowed = allowed || std::find(picks.begin(), picks.end(), pick) != picks.end();
                    }
                    CHECK_MESSAGE(allowed, creatureColorName(part), " = ", static_cast<int>(pick));
                }
                // Stat genes stay near 1, temper leanings near the family's.
                for (const Gene s : {Gene::Health, Gene::Attack, Gene::Defense}) {
                    CHECK(g.value(s) > 0.84f);
                    CHECK(g.value(s) < 1.19f);
                }
                CHECK(g.value(Gene::Speed) > 0.9f);
                CHECK(g.value(Gene::Speed) < 1.11f);
                CHECK(std::fabs(g.value(Gene::Bold)) < 0.65f);
                CHECK(std::fabs(g.value(Gene::Wary)) < 0.65f);
            }
            CHECK(differ > 290);  // another world, other creatures
        }
    }
}

TEST_CASE("wild genomes: strains differ between regions and agree within one") {
    const CreatureDb& db = testDb();
    const int critter = db.indexOf("critter");
    REQUIRE(critter >= 0);
    constexpr int kRegions = 40, kEach = 120;
    // Per region: the mean level of a few measures, how much its individuals spread around
    // it, and its most common look and ear style.
    const Gene kBodyLength = boneGene(0, BoneGene::Length), kLegLength = limbGene(0, LimbGene::Length);
    for (const Gene gene : {kBodyLength, kLegLength, Gene::EarSize, Gene::Size, Gene::Health}) {
        INFO(geneInfo(gene).name);
        std::vector<double> means;
        double within = 0.0;
        for (int r = 0; r < kRegions; ++r) {
            double sum = 0.0, squares = 0.0;
            for (int i = 0; i < kEach; ++i) {
                const double v = wildGenome(db, critter, 7, idOf(r, 3 * r, i), WildSpot{r, 3 * r, 0})[gene];
                sum += v;
                squares += v * v;
            }
            const double mean = sum / kEach;
            means.push_back(mean);
            within += std::sqrt(std::max(0.0, squares / kEach - mean * mean));
        }
        within /= kRegions;
        double all = 0.0, spread = 0.0;
        for (const double m : means) all += m;
        all /= kRegions;
        for (const double m : means) spread += (m - all) * (m - all);
        const double between = std::sqrt(spread / kRegions);
        // The regions' strains lie well apart; a region's own individuals keep close together.
        CHECK(between > 2.0 * within);
        CHECK(within > 0.0);  // but they aren't clones
    }
    int sameStyle = 0, sameLook = 0;
    std::set<int> styles, bodies;
    for (int r = 0; r < kRegions; ++r) {
        std::map<int, int> ears, body;
        for (int i = 0; i < kEach; ++i) {
            const Genome g = wildGenome(db, critter, 7, idOf(r, 3 * r, i), WildSpot{r, 3 * r, 0});
            ++ears[g[Gene::Ears]];
            ++body[g[Gene::BodyColor]];
        }
        const auto most = [](const std::map<int, int>& counts) {
            return std::max_element(counts.begin(), counts.end(), [](const auto& a, const auto& b) { return a.second < b.second; });
        };
        if (most(ears)->second >= kEach * 3 / 4) ++sameStyle;
        if (most(body)->second >= kEach / 2) ++sameLook;
        styles.insert(most(ears)->first);
        bodies.insert(most(body)->first);
    }
    // Nearly every region has its favorite ears and coat; the favorites differ from region to region.
    CHECK(sameStyle >= kRegions * 9 / 10);
    CHECK(sameLook >= kRegions * 8 / 10);
    CHECK(styles.size() == 3);
    CHECK(bodies.size() >= 4);
    // Two individuals of one region are closer than two of different regions, measure by measure, on average.
    double near = 0.0, apart = 0.0;
    for (int r = 0; r < kRegions; ++r) {
        const Genome a = wildGenome(db, critter, 7, idOf(r, 3 * r, 1), WildSpot{r, 3 * r, 0});
        const Genome b = wildGenome(db, critter, 7, idOf(r, 3 * r, 50), WildSpot{r, 3 * r, 0});
        const Genome c = wildGenome(db, critter, 7, idOf(r + 1, 3 * r + 3, 50), WildSpot{r + 1, 3 * r + 3, 0});
        for (const Gene gene : {kBodyLength, kLegLength, Gene::EarSize, Gene::Size}) {
            near += std::abs(static_cast<int>(a[gene]) - static_cast<int>(b[gene]));
            apart += std::abs(static_cast<int>(a[gene]) - static_cast<int>(c[gene]));
        }
    }
    CHECK(apart > 2.0 * near);
    // The region is the strain: the same id in another region is another creature.
    CHECK_FALSE(wildGenome(db, critter, 7, idOf(0, 0, 1), WildSpot{0, 0, 0}) == wildGenome(db, critter, 7, idOf(0, 0, 1), WildSpot{9, 9, 0}));
    CHECK(strainRegionOf(0.0f) == 0);
    CHECK(strainRegionOf(-1.0f) == -1);
    CHECK(strainRegionOf(kStrainRegion * 2.5f) == 2);
}

TEST_CASE("wild genomes: parts some have and rare finds come up at about their chance") {
    const CreatureDb& db = testDb();
    const int critter = db.indexOf("critter");
    constexpr int kRegions = 50, kEach = 400;
    int horned = 0, winged = 0, noted = 0, eared = 0;
    float fewest = 1.0f, most = 0.0f, fewestWings = 1.0f, mostWings = 0.0f;
    std::set<int> wingStyles;
    for (int r = 0; r < kRegions; ++r) {
        int horns = 0, wings = 0;
        for (int i = 0; i < kEach; ++i) {
            WildNotes notes;
            const Genome g = wildGenome(db, critter, 21, idOf(r, -r, i), WildSpot{r, -r, 0}, &notes);
            if (g[Gene::Horns] != 0) ++horns;
            if (g[Gene::Wings] != 0) {
                ++wings;
                wingStyles.insert(g[Gene::Wings]);
            }
            // Wings are limbs: whoever has the part has grown the pair, and the tail it was born with.
            CHECK(hasLimb(g, LimbKind::Wing) == (g[Gene::Wings] != 0));
            CHECK(skeletonOf(g).limbs == (g[Gene::Wings] != 0 ? 3 : 2));
            CHECK(skeletonOf(g).tail == 2);
            if (notes.rarePart == static_cast<int>(CreaturePartKind::Wings)) ++noted;
            if (g[Gene::Ears] != 0) ++eared;
        }
        horned += horns;
        winged += wings;
        fewest = std::min(fewest, static_cast<float>(horns) / kEach);
        most = std::max(most, static_cast<float>(horns) / kEach);
        fewestWings = std::min(fewestWings, static_cast<float>(wings) / kEach);
        mostWings = std::max(mostWings, static_cast<float>(wings) / kEach);
    }
    const int total = kRegions * kEach;
    CHECK(eared == total);  // a part with no chance given: everyone
    // "chance=0.5": about half overall, but a region's strain has many more or far fewer.
    CHECK(horned > total * 35 / 100);
    CHECK(horned < total * 65 / 100);
    CHECK(fewest < 0.3f);
    CHECK(most > 0.7f);
    // A rare part: exactly its chance (5%: 1000 of 20000, give or take five sigmas), in every region alike.
    CHECK(noted == winged);
    CHECK(winged > 850);
    CHECK(winged < 1150);
    CHECK(fewestWings > 0.01f);
    CHECK(mostWings < 0.11f);
    CHECK(wingStyles.size() == 2);  // either of its styles

    // The game's rare lines too: each at about its chance.
    const CreatureDb& game = gameDb();
    for (std::size_t f = 0; f < game.size(); ++f) {
        const CreatureDef& def = game.species()[f];
        std::map<int, float> chance;  // part kind -> the chance of any rare line of that kind
        for (const FamilyPart& p : def.parts) {
            if (p.rare) chance[static_cast<int>(p.kind)] += p.chance;
        }
        if (chance.empty()) continue;
        std::map<int, int> found;
        constexpr int kTries = 30000;
        for (int i = 0; i < kTries; ++i) {
            WildNotes notes;
            wildGenome(game, static_cast<int>(f), 5, idOf(i / 500, 2, i), WildSpot{i / 500, 2, 0}, &notes);
            if (notes.rarePart >= 0) ++found[notes.rarePart];
        }
        for (const auto& [kind, c] : chance) {
            INFO(def.id, " rare ", creaturePartKindName(static_cast<CreaturePartKind>(kind)), " chance ", c);
            const float expected = c * kTries, sigma = std::sqrt(expected);
            // (When two rare lines both come up the later one is noted: a little under, at most.)
            CHECK(static_cast<float>(found[kind]) > expected - 5.0f * sigma - 0.02f * expected);
            CHECK(static_cast<float>(found[kind]) < expected + 5.0f * sigma);
        }
    }
}

TEST_CASE("wild genomes: the land gives the element, to the share of the family that carries one") {
    const CreatureDb& db = testDb();
    const int critter = db.indexOf("critter"), plainling = db.indexOf("plainling");
    const int ember = db.elementIndex("ember"), gale = db.elementIndex("gale"), stone = db.elementIndex("stone");
    const int dust = db.elementIndex("dust"), all = db.elementIndex("all");
    HabitatSample sample;
    sample.height = 10.0f;
    const auto on = [&](Ground ground) {
        HabitatSample s = sample;
        s.ground = ground;
        return s;
    };
    // The land's element: the one whose habitat fits; by weight where several do; none where none does.
    CHECK(elementFits(db.element(ember), on(Ground::Sand)));
    CHECK_FALSE(elementFits(db.element(ember), on(Ground::Grass)));
    CHECK_FALSE(elementFits(db.element(all), on(Ground::Grass)));  // no habitat: nowhere
    int gales = 0, stones = 0;
    for (int r = 0; r < 400; ++r) {
        CHECK(habitatElement(db, 3, plainling, r, 5, on(Ground::Sand)) == ember);
        CHECK(habitatElement(db, 3, plainling, r, 5, on(Ground::Snow)) == dust);
        CHECK(habitatElement(db, 3, plainling, r, 5, on(Ground::Dirt)) == 0);
        CHECK(habitatElement(db, 3, plainling, r, 5, on(Ground::Rock)) == stone);
        // A family's affinity: critters never take stone.
        CHECK(habitatElement(db, 3, critter, r, 5, on(Ground::Rock)) == 0);
        CHECK(habitatElement(db, 3, critter, r, 5, on(Ground::Grass)) == gale);
        const int e = habitatElement(db, 3, plainling, r, 5, on(Ground::Grass));
        CHECK((e == gale || e == stone));
        (e == gale ? gales : stones) += 1;
        // The same all over a region, whoever asks and wherever in it.
        CHECK(habitatElement(db, 3, plainling, r, 5, on(Ground::Grass)) == e);
    }
    CHECK(gales > 250);  // weights 3 to 1
    CHECK(gales < 350);
    CHECK(stones > 50);
    CHECK(habitatElement(db, 3, -1, 0, 0, on(Ground::Grass)) == 0);

    // Who carries it: about `elemental` of the family overall (more in some regions, fewer
    // in others), on one to three of their parts, now and then with a part of another
    // element; a rare find is one of an element the land doesn't give, on every part.
    int carry = 0, rare = 0, plainRare = 0, strays = 0;
    std::array<int, 4> byParts{};
    constexpr int kTries = 20000;
    for (int i = 0; i < kTries; ++i) {
        const int r = i / 400;
        WildNotes notes;
        const Genome g = wildGenome(db, critter, 4, idOf(r, 1, i), WildSpot{r, 1, gale}, &notes);
        const ElementMix mix = elementsOf(db, g);
        if (notes.rareElement) {
            ++rare;
            CHECK(mix.named == all);
            CHECK(mix.elemental == mix.parts);  // every part of it
        } else if (mix.elemental > 0) {
            ++carry;
            CHECK(mix.count(gale) >= 1);
            CHECK(mix.count(gale) <= 3);
            CHECK(mix.main() == gale);
            ++byParts[static_cast<std::size_t>(mix.count(gale))];
            CHECK(mix.elemental <= mix.count(gale) + 1);
            if (mix.elemental > mix.count(gale)) {
                ++strays;
                CHECK(mix.count(stone) + mix.count(ember) == 1);
            }
        }
        // A family that carries none is plain, but for the rare finds.
        WildNotes plainNotes;
        const Genome p = wildGenome(db, plainling, 4, idOf(r, 1, i), WildSpot{r, 1, gale}, &plainNotes);
        CHECK((elementsOf(db, p).elemental == 0 || plainNotes.rareElement));
        if (plainNotes.rareElement) ++plainRare;
        // Where the land gives nothing, nothing but the rare.
        WildNotes bareNotes;
        const Genome bare = wildGenome(db, critter, 4, idOf(r, 1, i), WildSpot{r, 1, 0}, &bareNotes);
        CHECK((elementsOf(db, bare).elemental == 0 || bareNotes.rareElement));
    }
    CHECK(carry > kTries * 28 / 100);
    CHECK(carry < kTries * 65 / 100);
    CHECK(byParts[1] > carry / 8);  // one, two and three parts all turn up
    CHECK(byParts[2] > carry / 8);
    CHECK(byParts[3] > carry / 8);
    CHECK(strays > carry / 30);     // about 8% have caught a second element
    CHECK(strays < carry / 6);
    CHECK(rare > 850);  // 5%
    CHECK(rare < 1150);
    CHECK(plainRare > 850);
    CHECK(plainRare < 1150);

    // applyElement by hand: that many parts (at least one for each element it's made of),
    // every part for a pure one; 0 takes it away; color genes are left alone.
    Genome g = baseGenome(db.species()[static_cast<std::size_t>(critter)]);
    CHECK(g[Gene::TipColor] == static_cast<std::uint8_t>(Pal::Umber));
    const int slots = elementsOf(db, g).parts;
    CHECK(slots == 5);  // coat, ears, horns, tail, feet
    applyElement(g, db, ember, 2, 7);
    CHECK(elementsOf(db, g).count(ember) == 2);
    CHECK(elementsOf(db, g).named == ember);
    CHECK(g[Gene::TipColor] == static_cast<std::uint8_t>(Pal::Umber));
    applyElement(g, db, ember, static_cast<int>(kElementSlots), 7);
    CHECK(elementsOf(db, g).count(ember) == slots);
    CHECK(elementsOf(db, g).affinity(db, ember) == doctest::Approx(1.0f));
    applyElement(g, db, dust, 1, 7);  // a hybrid needs a part of each parent
    CHECK(elementsOf(db, g).elemental == 2);
    CHECK(elementsOf(db, g).named == dust);
    Genome other = g;
    applyElement(other, db, dust, 1, 8);  // the seed picks which parts
    applyElement(g, db, dust, 1, 7);
    CHECK(elementsOf(db, other).named == dust);
    applyElement(g, db, 0, 0, 0);
    CHECK(elementsOf(db, g).elemental == 0);
    CHECK(elementsOf(db, g).named == 0);
    applyAspect(g, db, 1);
    CHECK(g[Gene::Aspect] == 1);
    CHECK(g[Gene::InnerColor] == kAspectColor + 1);
    CHECK(validGenome(g));
}

TEST_CASE("elements belong to parts: counts, the main one, the name and the affinities") {
    const CreatureDb& db = testDb();
    const int ember = db.elementIndex("ember"), gale = db.elementIndex("gale"), stone = db.elementIndex("stone");
    const int dust = db.elementIndex("dust"), all = db.elementIndex("all");
    // A quadruped with ears, a tail and wings: coat, ears, tail, wings, feet.
    Genome g = bare(Body::Quadruped);
    g[Gene::Ears] = 1, g[Gene::Wings] = 1;
    CHECK_FALSE(slotPresent(g, ElementSlot::Wings));  // the part alone isn't a wing: the limbs are
    REQUIRE(growWings(g));
    CHECK(slotPresent(g, ElementSlot::Coat));
    CHECK(slotPresent(g, ElementSlot::Feet));
    CHECK(slotPresent(g, ElementSlot::Tail));
    CHECK(slotPresent(g, ElementSlot::Wings));
    CHECK_FALSE(slotPresent(g, ElementSlot::Horns));
    CHECK_FALSE(slotPresent(bare(Body::Blob), ElementSlot::Feet));  // a blob has no feet
    CHECK_FALSE(slotPresent(bare(Body::Blob), ElementSlot::Tail));  // and no tail
    CHECK(slotPresent(bare(Body::Bird), ElementSlot::Wings));
    ElementMix mix = elementsOf(db, g);
    CHECK(mix.parts == 5);
    CHECK(mix.elemental == 0);
    CHECK(mix.named == 0);
    CHECK(mix.main() == 0);
    CHECK(elementLabel(db, mix).empty());
    CHECK(mix.affinity(db, ember) == doctest::Approx(0.0f));

    // A slot without its part doesn't count, whatever its gene says; nor does anything but a base element.
    g[Gene::HornElement] = static_cast<std::uint8_t>(ember);
    g[Gene::ManeElement] = static_cast<std::uint8_t>(gale);
    g[Gene::CoatElement] = static_cast<std::uint8_t>(dust);
    CHECK(elementsOf(db, g).elemental == 0);
    CHECK(formOf(g).elements[static_cast<std::size_t>(ElementSlot::Horns)] == 0);
    g[Gene::CoatElement] = 0;

    // One element: named it; how well it does grows with its share of all the parts.
    g[Gene::TailElement] = static_cast<std::uint8_t>(gale);
    mix = elementsOf(db, g);
    CHECK(mix.named == gale);
    CHECK(mix.count(gale) == 1);
    CHECK(mix.affinity(db, gale) == doctest::Approx(0.2f));
    CHECK(elementLabel(db, mix) == db.element(gale).name + " (" + db.element(gale).name + " 1)");
    g[Gene::EarElement] = g[Gene::WingElement] = static_cast<std::uint8_t>(gale);
    CHECK(elementsOf(db, g).affinity(db, gale) == doctest::Approx(0.6f));

    // A second one: the hybrid of the two once it has at least half as many parts as the main.
    g[Gene::FeetElement] = static_cast<std::uint8_t>(stone);
    mix = elementsOf(db, g);
    CHECK(mix.main() == gale);
    CHECK(mix.second() == stone);
    CHECK(mix.named == gale);  // 3 to 1: still a gale creature
    CHECK(mix.affinity(db, dust) == doctest::Approx(0.4f));  // one part of each parent, of five
    g[Gene::CoatElement] = static_cast<std::uint8_t>(stone);
    mix = elementsOf(db, g);
    CHECK(mix.named == dust);  // 3 to 2
    CHECK(mix.affinity(db, dust) == doctest::Approx(0.8f));
    CHECK(mix.affinity(db, gale) == doctest::Approx(0.6f));
    CHECK(mix.affinity(db, stone) == doctest::Approx(0.4f));
    CHECK(elementLabel(db, mix) == db.element(dust).name + " (" + db.element(gale).name + " 3, " + db.element(stone).name + " 2)");
    // Two without a hybrid of their own: the main one's name.
    Genome pair = bare(Body::Quadruped);
    pair[Gene::CoatElement] = static_cast<std::uint8_t>(ember);
    pair[Gene::FeetElement] = static_cast<std::uint8_t>(gale);
    CHECK(elementsOf(db, pair).named == ember);  // a tie: the coat is the bigger part
    pair[Gene::CoatElement] = static_cast<std::uint8_t>(gale);
    pair[Gene::FeetElement] = static_cast<std::uint8_t>(ember);
    CHECK(elementsOf(db, pair).named == gale);
    // Ties go to the bigger part: a tail before ears.
    Genome tie = bare(Body::Quadruped);
    tie[Gene::Ears] = 1;
    tie[Gene::EarElement] = static_cast<std::uint8_t>(stone);
    tie[Gene::TailElement] = static_cast<std::uint8_t>(gale);
    CHECK(elementsOf(db, tie).main() == gale);
    CHECK(elementsOf(db, tie).named == dust);

    // A part of every element an element of three is made of: that one.
    g[Gene::EarElement] = static_cast<std::uint8_t>(ember);
    mix = elementsOf(db, g);
    CHECK(mix.kinds == 3);
    CHECK(mix.named == all);
    CHECK(mix.affinity(db, all) == doctest::Approx(0.6f));  // one of each, of five parts
    // Blows go by the named element.
    CHECK(db.elementFactor(elementsOf(db, tie).named, ember) == doctest::Approx(db.elementFactor(dust, ember)));

    // A fully random genome is valid, and the same for the same seed.
    const int critter = db.indexOf("critter");
    std::set<std::string> words;
    for (std::uint32_t seed = 0; seed < 200; ++seed) {
        const Genome r = chaosGenome(db, critter, seed);
        CHECK(validGenome(r));
        CHECK(r == chaosGenome(db, critter, seed));
        CHECK(r == randomGenome(db, critter, seed, 3.0f));  // a wild past 2: the same roll
        for (std::size_t slot = 0; slot < kElementSlots; ++slot) {
            const int e = r[slotGene(static_cast<ElementSlot>(slot))];
            CHECK((e == 0 || db.baseElement(e)));
        }
        words.insert(db.genomeWord(r));
        const std::optional<Genome> back = db.parseGenome(db.genomeWord(r));
        REQUIRE(back);
        CHECK(*back == r);
    }
    CHECK(words.size() == 200);
}

TEST_CASE("elements: a base element needs a shape, a hybrid has none, and marks are the aspects'") {
    const auto errorsOf = [](const char* text) {
        CreatureDb db;
        std::vector<std::string> errors;
        CreatureDb::parse(text, db, errors);
        // (A file without creatures says so; these are about the lines.)
        std::erase_if(errors, [](const std::string& e) { return !e.starts_with("line "); });
        return errors;
    };
    CHECK(errorsOf("element a\n  shape flames\nelement b\n  shape fins\nelement c\n  from a b\n").empty());
    CHECK(errorsOf("element a\n").size() == 1);                                  // no shape
    CHECK(errorsOf("element a\n  shape wobbly\n").size() >= 1);                  // not a shape
    CHECK(errorsOf("element a\n  shape flames\nelement b\n  shape fins\nelement c\n  from a b\n  shape stone\n").size() == 1);
    CHECK(errorsOf("element a\n  shape flames\n  accent tip=main\n").size() == 1);
    CHECK(errorsOf("element a\n  shape flames\n  parts disc\n").size() == 1);
    CHECK(errorsOf("element a\n  shape flames\n  names Ember Flame\n").empty());
    CHECK(errorsOf("element a\n  shape flames\n  names\n").size() == 1);         // no words
    CHECK(errorsOf("aspect a\n  names Sun\n").size() >= 1);                      // an element's line
    CHECK(errorsOf("aspect day\n  accent tip=main\n  parts disc rays\n").empty());
    CHECK(errorsOf("aspect day\n  parts flame\n").size() == 1);  // elements' old marks are gone
}

TEST_CASE("wild genomes: in the game's world, elements follow the land") {
    const CreatureDb& db = gameDb();
    REQUIRE_FALSE(db.empty());
    std::map<std::string, int> counts;
    std::map<std::string, std::map<std::string, int>> byFamily;
    int members = 0, elemental = 0, outOfPlace = 0;
    for (const std::uint32_t seed : {1337u, 42u}) {
        clearSettlementCache();
        for (int cz = -10; cz < 10; ++cz) {
            for (int cx = -10; cx < 10; ++cx) {
                for (const SpawnGroup& g : spawnGroupsInCell(seed, cx, cz, db)) {
                    const CreatureDef& def = db.species()[static_cast<std::size_t>(g.species)];
                    const HabitatSample home = sampleHabitat(seed, g.home.x, g.home.y);
                    const int rx = strainRegionOf(g.home.x), rz = strainRegionOf(g.home.y);
                    const int land = habitatElement(db, seed, g.species, rx, rz, home);
                    const float fierce = db.world().fierceAt(engine::length(g.home - worldSpawn(seed)));
                    // What the land gives fits the land.
                    if (land != 0) CHECK(elementFits(db.element(land), home));
                    for (const SpawnMember& m : g.members) {
                        ++members;
                        // Its genome is the one its id makes there: of its family, or of the
                        // world's own animal its group is.
                        if (g.animal < 0) {
                            CHECK(m.genome == wildGenome(db, g.species, seed, m.id, WildSpot{rx, rz, land, fierce}));
                        } else {
                            const WorldAnimal own = worldAnimals(seed, db).animals[static_cast<std::size_t>(g.animal)];
                            CHECK(m.genome == wildIndividual(db, own.genome, own.key, seed, m.id, WildSpot{rx, rz, land, fierce}));
                        }
                        CHECK(m.genome[Gene::Aspect] == 0);
                        const ElementMix mix = elementsOf(db, m.genome);
                        const int e = mix.named;
                        ++byFamily[def.id][db.element(e).id];
                        if (e == 0) continue;
                        ++elemental;
                        ++counts[db.element(e).id];
                        // Its parts carry the land's element (a hybrid land: its parents'),
                        // but for a stray part or a rare find.
                        // (A world animal's individual has its own rolls: the rare find is its own.)
                        WildNotes notes;
                        if (g.animal < 0) {
                            wildGenome(db, g.species, seed, m.id, WildSpot{rx, rz, land, fierce}, &notes);
                        } else {
                            const WorldAnimal own = worldAnimals(seed, db).animals[static_cast<std::size_t>(g.animal)];
                            wildIndividual(db, own.genome, own.key, seed, m.id, WildSpot{rx, rz, land, fierce}, &notes);
                        }
                        if (notes.rareElement) {
                            ++outOfPlace;
                            CHECK(db.element(e).rare > 0.0f);
                            CHECK(mix.elemental == mix.parts);
                        } else {
                            REQUIRE(land != 0);
                            CAPTURE(def.id);
                            CAPTURE(g.animal);
                            CAPTURE(db.element(e).id);
                            CAPTURE(db.element(land).id);
                            const std::vector<int>& bases = db.element(land).bases;
                            int native = 0;
                            for (const int base : bases) native += mix.count(base);
                            CHECK(native >= std::min<int>(mix.parts, static_cast<int>(bases.size())));
                            CHECK(mix.elemental <= native + 1);
                            CHECK(def.elemental > 0.0f);
                        }
                    }
                }
            }
        }
    }
    CHECK(members > 800);
    // A good share of the wild is elemental, most of it the common elements of the land;
    // the rare ones stay rare.
    CHECK(elemental > members / 8);
    CHECK(elemental < members * 3 / 4);
    CHECK(outOfPlace < members / 40);
    CHECK(counts.size() >= 6);
    CHECK(counts["prism"] == 0);
    // Farm animals stay plain (but for a rare find).
    for (const char* farm : {"chicken", "cow"}) {
        int total = 0;
        for (const auto& [element, n] : byFamily[farm]) total += n;
        if (total > 0) CHECK(byFamily[farm]["plain"] >= total * 9 / 10);
    }
    std::string summary;
    for (const auto& [element, n] : counts) summary += element + " " + std::to_string(n) + "  ";
    MESSAGE(members, " wild creatures, ", elemental, " elemental: ", summary);
}

TEST_CASE("wild genomes: stats are the family's by the genes, the element and the aspect") {
    const CreatureDb& db = testDb();
    const CreatureDef& def = *db.find("critter");
    Genome g = baseGenome(def);
    CreatureStats s = creatureStats(db, def, g);
    CHECK(s.health == doctest::Approx(40.0f));
    CHECK(s.damage == doctest::Approx(10.0f));
    CHECK(s.walkSpeed == doctest::Approx(1.0f));
    CHECK(s.runSpeed == doctest::Approx(5.0f));
    CHECK(s.defense == doctest::Approx(1.0f));
    CHECK(s.alert == doctest::Approx(def.alert));
    CHECK(s.flee == doctest::Approx(def.flee));
    CHECK(s.leash == doctest::Approx(def.leash));
    // Stat genes scale them.
    g.set(Gene::Health, 1.2f);
    g.set(Gene::Attack, 0.9f);
    g.set(Gene::Speed, 1.1f);
    g.set(Gene::Defense, 1.25f);
    s = creatureStats(db, def, g);
    CHECK(s.health == doctest::Approx(40.0f * g.value(Gene::Health)));
    CHECK(s.health == doctest::Approx(48.0f).epsilon(0.02));
    CHECK(s.damage == doctest::Approx(9.0f).epsilon(0.02));
    CHECK(s.runSpeed == doctest::Approx(5.5f).epsilon(0.02));
    CHECK(s.defense == doctest::Approx(1.25f).epsilon(0.02));
    // The element leans, and so does the aspect.
    Genome fiery = baseGenome(def);
    applyElement(fiery, db, db.elementIndex("ember"), static_cast<int>(kElementSlots), 1);
    CHECK(creatureStats(db, def, fiery).damage == doctest::Approx(12.0f));
    CHECK(creatureStats(db, def, fiery).health == doctest::Approx(40.0f));
    CHECK(creatureStats(db, def, fiery).element == db.elementIndex("ember"));
    CHECK(creatureStats(db, def, fiery).elemental == doctest::Approx(1.0f));
    // Two of its five parts: two fifths of the lean.
    Genome warm = baseGenome(def);
    applyElement(warm, db, db.elementIndex("ember"), 2, 1);
    CHECK(creatureStats(db, def, warm).elemental == doctest::Approx(0.4f));
    CHECK(creatureStats(db, def, warm).damage == doctest::Approx(10.8f));
    applyAspect(fiery, db, 1);
    CHECK(creatureStats(db, def, fiery).health == doctest::Approx(60.0f));
    // Temper leanings move the senses: the watchful notice from farther, the timid run
    // farther, the fierce chase farther.
    Genome wary = baseGenome(def);
    wary.set(Gene::Wary, 0.9f);
    wary.set(Gene::Bold, -0.9f);
    const CreatureStats w = creatureStats(db, def, wary);
    CHECK(w.alert > def.alert * 1.1f);
    CHECK(w.flee > def.flee * 1.1f);
    CHECK(w.leash < def.leash * 0.9f);
}

// --- the builder -------------------------------------------------------------------------------------

namespace {

// A coarse skin: the rig, the shape and every part as at full detail, in a fraction of the time.
constexpr float kCoarse = 1300.0f;

// Whether two builds show anything different: the mesh's size, a vertex's place or its paint.
bool sameMesh(const CreatureBuild& a, const CreatureBuild& b) {
    if (a.mesh.vertices.size() != b.mesh.vertices.size() || a.mesh.indices.size() != b.mesh.indices.size()) return false;
    for (std::size_t i = 0; i < a.mesh.vertices.size(); ++i) {
        const engine::SkinnedVertex& x = a.mesh.vertices[i];
        const engine::SkinnedVertex& y = b.mesh.vertices[i];
        const bool painted = x.color.r == y.color.r && x.color.g == y.color.g && x.color.b == y.color.b && x.layer == y.layer;
        if (engine::length(x.position - y.position) > 1e-6f || !painted) return false;
    }
    return true;
}

// The model's bounds, from its vertices.
void boundsOf(const CreatureBuild& b, Vec3& lo, Vec3& hi) {
    lo = Vec3{1e9f, 1e9f, 1e9f}, hi = Vec3{-1e9f, -1e9f, -1e9f};
    for (const engine::SkinnedVertex& v : b.mesh.vertices) {
        lo = {std::min(lo.x, v.position.x), std::min(lo.y, v.position.y), std::min(lo.z, v.position.z)};
        hi = {std::max(hi.x, v.position.x), std::max(hi.y, v.position.y), std::max(hi.z, v.position.z)};
    }
}

// The skin's edges where it is open: those an odd number of its faces share (the skin is
// the first part of the mesh; vertices doubled along a paint's border count as one). `pinched`
// counts the edges four faces share, where two sheets of the surface touch (surface nets
// leave a few where a cell is ambiguous).
int openEdges(const CreatureBuild& b, int* pinched = nullptr) {
    std::map<std::array<float, 3>, int> welded;
    const auto idOf = [&](std::uint32_t v) {
        const Vec3 p = b.mesh.vertices[v].position;
        return welded.try_emplace({p.x, p.y, p.z}, static_cast<int>(welded.size())).first->second;
    };
    std::map<std::pair<int, int>, int> edges;
    for (int t = 0; t < b.skin.triangles; ++t) {
        int v[3];
        for (int i = 0; i < 3; ++i) v[i] = idOf(b.mesh.indices[static_cast<std::size_t>(3 * t + i)]);
        if (v[0] == v[1] || v[1] == v[2] || v[2] == v[0]) continue;
        for (int i = 0; i < 3; ++i) ++edges[std::minmax(v[i], v[(i + 1) % 3])];
    }
    int open = 0;
    for (const auto& [edge, count] : edges) {
        open += count % 2;
        if (pinched && count > 2) ++*pinched;
    }
    return open;
}

// A body with its lengths and its thicknesses scaled.
SkeletonPlan stretched(SkeletonPlan p, float reach, float girth) {
    p.rumpWidth *= girth, p.rumpHeight *= girth;
    for (SpineBonePlan& b : p.bones) b.length *= reach, b.width *= girth, b.height *= girth;
    p.muzzle *= reach, p.muzzleWidth *= girth, p.muzzleHeight *= girth;
    p.tailLength *= reach;
    for (float& t : p.tailThick) t *= girth;
    for (LimbPlan& l : p.limb) {
        for (float& length : l.length) length *= reach;
        for (float& t : l.thick) t *= girth;
    }
    return p;
}

void checkAnimates(const CreatureBuild& b) {
    bool finite = true;
    for (int i = 0; i < 12; ++i) {
        engine::Pose pose;
        CreatureMotion motion;
        motion.time = 0.37f * static_cast<float>(i);
        motion.walkAmount = i % 3 == 0 ? 0.0f : 1.0f;
        motion.run = i % 2 == 0 ? 1.0f : 0.0f;
        motion.walkPhase = 0.9f * static_cast<float>(i);
        motion.air = i == 5 ? 1.0f : 0.0f;
        motion.graze = i == 6 ? 1.0f : 0.0f;
        motion.windup = i == 7 ? 1.0f : 0.0f;
        motion.strike = i == 8 ? 0.5f : 0.0f;
        motion.hurt = i == 9 ? 1.0f : 0.0f;
        motion.dead = i == 10 ? 1.0f : 0.0f;
        animateCreature(b.shape, b.rig, motion, pose);
        REQUIRE(pose.rotation.size() == b.rig.size());
        for (const Vec3& r : pose.rotation) finite = finite && std::isfinite(r.x + r.y + r.z);
        for (const Vec3& sc : pose.scale) finite = finite && std::isfinite(sc.x + sc.y + sc.z) && sc.x > 0.0f && sc.y > 0.0f && sc.z > 0.0f;
        finite = finite && std::isfinite(pose.rootOffset.x + pose.rootOffset.y + pose.rootOffset.z);
    }
    CHECK(finite);
}

}  // namespace

TEST_CASE("creature builder: every part builds on every kind of body") {
    const CreatureDb& db = gameDb();
    std::size_t mostBones = 0;
    for (int which = 0; which < static_cast<int>(Body::Count); ++which) {
        const Body body = static_cast<Body>(which);
        const Genome base = bare(body);
        REQUIRE(validGenome(base));
        const CreatureBuild plain = buildCreature(base, db, {}, kCoarse);
        INFO("body ", std::string(bodyName(body)));
        checkStands(plain);
        checkAnimates(plain);
        CHECK(inwardShare(plain) < 0.01f);
        CHECK(sameBones(creatureShape(base), plain.shape));
        // One part at a time, every style, small, usual and large in turn.
        int turn = 0;
        for (std::size_t k = 0; k < kCreaturePartKinds; ++k) {
            const auto kind = static_cast<CreaturePartKind>(k);
            const int first = kind == CreaturePartKind::Nose ? 0 : 1;
            const int last = kind == CreaturePartKind::Nose ? styleCount(kind) - 1 : styleCount(kind);
            for (int style = first; style <= last; ++style) {
                const float size = std::array{0.6f, 1.0f, 1.6f}[static_cast<std::size_t>(turn++ % 3)];
                Genome g = base;
                g[partStyleGene(kind)] = static_cast<std::uint8_t>(style);
                g.set(partSizeGene(kind), size);
                REQUIRE(validGenome(g));
                INFO(creaturePartKindName(kind), " ", creaturePartStyleName(kind, style), " x", size);
                const CreatureBuild b = buildCreature(g, db, {}, kCoarse);
                checkStands(b);
                CHECK(inwardShare(b) < 0.01f);
                // The part shows (a wing style only on wing limbs; the plain nose is the one a bare body has).
                const bool shows = (kind != CreaturePartKind::Wings || hasLimb(g, LimbKind::Wing)) &&
                                   (kind != CreaturePartKind::Nose || style != g[Gene::Nose] || style != base[Gene::Nose]);
                if (shows && g[partStyleGene(kind)] != base[partStyleGene(kind)]) CHECK_FALSE(sameMesh(b, plain));
                // The shape the simulation takes without building is the built one's, bones and all.
                const CreatureShape shape = creatureShape(g);
                CHECK(sameBones(shape, b.shape));
                CHECK(shape.height == doctest::Approx(b.shape.height));
                CHECK(shape.radius == doctest::Approx(b.shape.radius));
                CHECK(shape.length == doctest::Approx(b.shape.length));
                mostBones = std::max(mostBones, b.rig.size());
            }
        }
        // Ears are two bones more; a pair of wings grows where there is room for a pair of limbs.
        Genome g = base;
        g[Gene::Ears] = static_cast<std::uint8_t>(EarStyle::Long);
        const CreatureBuild eared = buildCreature(g, db, {}, kCoarse);
        CHECK(eared.shape.earL >= 0);
        CHECK(eared.shape.earR >= 0);
        CHECK(eared.rig.size() == plain.rig.size() + 2);
        const bool had = hasLimb(base, LimbKind::Wing), room = skeletonOf(base).limbs < kMaxLimbPairs;
        g[Gene::Wings] = static_cast<std::uint8_t>(WingStyle::Bat);
        CHECK(growWings(g) == (had || room));
        if (!had && room) {
            const CreatureBuild winged = buildCreature(g, db, {}, kCoarse);
            checkStands(winged);
            CHECK(winged.shape.limbCount == plain.shape.limbCount + 1);
            CHECK(winged.shape.legPairs == plain.shape.legPairs);
            CHECK(winged.rig.size() == eared.rig.size() + 6);  // a wing of skin: three bones a side
            CHECK(winged.mesh.vertices.size() > eared.mesh.vertices.size());
            CHECK(sameBones(creatureShape(g), winged.shape));
        }
        // Everything at once, every style of each in turn, at the sizes' ends.
        for (int round = 0; round < 6; ++round) {
            const float size = std::array{0.42f, 1.0f, 2.4f}[static_cast<std::size_t>(round % 3)];
            Genome all = base;
            for (std::size_t k = 0; k < kCreaturePartKinds; ++k) {
                const auto kind = static_cast<CreaturePartKind>(k);
                const int styles = styleCount(kind);
                all[partStyleGene(kind)] = static_cast<std::uint8_t>(
                    kind == CreaturePartKind::Nose ? round % styles : 1 + round % styles);
                all.set(partSizeGene(kind), size);
            }
            growWings(all);
            all[Gene::Coat] = static_cast<std::uint8_t>(round % kCoats);
            all[Gene::Pattern] = static_cast<std::uint8_t>(round * 11);
            REQUIRE(validGenome(all));
            const CreatureBuild b = buildCreature(all, db, {}, kCoarse);
            INFO("everything, round ", round, " x", size);
            CHECK_FALSE(b.mesh.vertices.empty());
            CHECK(b.rig.size() <= static_cast<std::size_t>(kMaxCreatureBones));
            CHECK(inwardShare(b) < 0.01f);
            CHECK(sameBones(creatureShape(all), b.shape));
            if (size <= 1.0f) checkStands(b);
            mostBones = std::max(mostBones, b.rig.size());
            checkAnimates(b);
        }
        // Every element and every aspect, on this body too: they show, and cost no bones.
        for (std::size_t e = 1; e < db.elements().size(); ++e) {
            Genome elemental = base;
            applyElement(elemental, db, static_cast<int>(e), static_cast<int>(kElementSlots), 3);
            INFO(db.elements()[e].id);
            const CreatureBuild b = buildCreature(elemental, db, {}, kCoarse);
            checkStands(b);
            CHECK(inwardShare(b) < 0.01f);
            CHECK_FALSE(sameMesh(b, plain));
            CHECK(b.rig.size() == plain.rig.size());
        }
        for (std::size_t a = 1; a < db.aspects().size(); ++a) {
            Genome raised = base;
            applyAspect(raised, db, static_cast<int>(a));
            const CreatureBuild b = buildCreature(raised, db, {}, kCoarse);
            checkStands(b);
            CHECK_FALSE(sameMesh(b, plain));
            CHECK(b.rig.size() == plain.rig.size());
        }
    }
    // The budget: a root, five spine bones, the head, four tail bones, three pairs of
    // three-segment limbs and two ears.
    CHECK(mostBones == 31);
    CHECK(mostBones <= static_cast<std::size_t>(kMaxCreatureBones));
}

TEST_CASE("creature builder: the skin is one closed, mirrored surface, the same every time") {
    const CreatureDb& db = gameDb();
    for (const char* id : {"fox", "cow", "duck", "slime", "shroomling"}) {
        const CreatureDef* def = db.find(id);
        REQUIRE(def);
        INFO(std::string(id));
        const Genome g = baseGenome(*def);
        const CreatureBuild a = buildCreature(g, db, {}, kCoarse);
        const CreatureBuild b = buildCreature(g, db, {}, kCoarse);
        CHECK(sameMesh(a, b));
        CHECK(a.mesh.indices == b.mesh.indices);
        // The model's bounds are the shape's, and it is as wide to the left as to the right.
        Vec3 lo, hi;
        boundsOf(a, lo, hi);
        CHECK(lo.x == doctest::Approx(-hi.x).epsilon(0.001));
        CHECK(a.shape.boundsMin.y == doctest::Approx(lo.y).epsilon(0.001));
        CHECK(a.shape.boundsMax.y == doctest::Approx(hi.y).epsilon(0.001));
        CHECK(a.shape.boundsMax.x == doctest::Approx(hi.x).epsilon(0.001));
        // The skin's own numbers: closed (every edge of it shared by two faces) and all of a piece.
        CHECK(a.skin.vertices > 500);
        int pinched = 0;
        CHECK(openEdges(a, &pinched) == 0);
        CHECK(pinched <= 16);
        // A finer skin is the same body: the same rig and shape, more vertices, bounds within a cell.
        const CreatureBuild fine = buildCreature(g, db, {}, 2.0f * kCoarse);
        CHECK(fine.mesh.vertices.size() > a.mesh.vertices.size());
        CHECK(fine.rig.size() == a.rig.size());
        CHECK(sameBones(fine.shape, a.shape));
        CHECK(fine.shape.height == doctest::Approx(a.shape.height));
        Vec3 flo, fhi;
        boundsOf(fine, flo, fhi);
        CHECK(engine::length(fhi - hi) < 2.5f * a.skin.cell);
        CHECK(engine::length(flo - lo) < 2.5f * a.skin.cell);
    }
}

TEST_CASE("creature builder: every family's individuals build, with every part the family may have") {
    const CreatureDb& db = gameDb();
    std::size_t mostVertices = 0, mostBones = 0;
    for (std::size_t f = 0; f < db.size(); ++f) {
        const CreatureDef& def = db.species()[f];
        INFO(def.id);
        // The typical one as the game draws it.
        {
            const Genome g = meshGenome(baseGenome(def));
            const CreatureBuild b = buildCreature(g, db, {});
            checkStands(b);
            checkAnimates(b);
            CHECK(inwardShare(b) < 0.01f);
            CHECK(sameBones(creatureShape(g), b.shape));
            mostVertices = std::max(mostVertices, b.mesh.vertices.size());
            mostBones = std::max(mostBones, b.rig.size());
        }
        // Wild ones from many regions, in every element.
        for (int i = 0; i < 8; ++i) {
            const Genome g = wildGenome(db, static_cast<int>(f), 77, idOf(7 * i, i / 3, 11 * i), WildSpot{7 * i, i / 3, (5 * i) % 17});
            const CreatureBuild b = buildCreature(meshGenome(g), db, {}, kCoarse);
            checkStands(b);
            checkAnimates(b);
            CHECK(inwardShare(b) < 0.01f);
            CHECK(sameBones(creatureShape(meshGenome(g)), b.shape));
            mostBones = std::max(mostBones, b.rig.size());
        }
        // Every part line, every style, at the ends of its size range in turn; rare finds included.
        int turn = 0;
        for (const FamilyPart& p : def.parts) {
            for (const std::uint8_t style : p.styles) {
                const float size = turn++ % 2 == 0 ? p.size.lo : p.size.hi;
                Genome g = baseGenome(def);
                g[partStyleGene(p.kind)] = style;
                g.set(partSizeGene(p.kind), size);
                if (p.kind == CreaturePartKind::Wings) growWings(g, size);
                INFO(creaturePartKindName(p.kind), " ", creaturePartStyleName(p.kind, style), " x", size);
                const CreatureBuild b = buildCreature(g, db, {}, kCoarse);
                checkStands(b);
                CHECK(inwardShare(b) < 0.01f);
                mostBones = std::max(mostBones, b.rig.size());
            }
        }
        // The ends of its spread: long and thin, short and stocky.
        for (const bool lanky : {false, true}) {
            Genome g = baseGenome(def);
            setSkeleton(g, stretched(def.skeleton, lanky ? 1.0f + def.spread : 1.0f - def.spread,
                                     lanky ? 1.0f - def.spread : 1.0f + def.spread));
            const CreatureBuild b = buildCreature(g, db, {}, kCoarse);
            checkStands(b);
            checkAnimates(b);
        }
    }
    MESSAGE("the families' typical models: at most ", mostVertices, " vertices and ", mostBones, " bones");
    CHECK(mostVertices < 12000);
    CHECK(mostBones <= static_cast<std::size_t>(kMaxCreatureBones));
}

TEST_CASE("creature animation: wings fold and beat, tails wag and ears flick, on any body") {
    const CreatureDb& db = gameDb();
    for (const Body body : {Body::Quadruped, Body::Bird, Body::Blob, Body::Biped}) {
        INFO("body ", std::string(bodyName(body)));
        Genome g = bare(body);
        SkeletonPlan plan = skeletonOf(g);
        if (plan.tail == 0) plan.tail = 2;
        setSkeleton(g, plan);
        g[Gene::Wings] = static_cast<std::uint8_t>(WingStyle::Bat);
        g[Gene::Ears] = static_cast<std::uint8_t>(EarStyle::Pointed);
        REQUIRE(growWings(g));
        const CreatureBuild b = buildCreature(g, db, {}, kCoarse);
        const CreatureShape& sh = b.shape;
        int wingR = -1, wingL = -1;
        for (int k = 0; k < sh.limbCount; ++k) {
            const SkeletonLimb& l = sh.limbs[static_cast<std::size_t>(k)];
            if (l.kind == LimbKind::Wing) wingR = l.right[0], wingL = l.left[0];
        }
        REQUIRE(wingR >= 0);
        REQUIRE(wingL >= 0);
        REQUIRE(sh.tailBones >= 1);
        REQUIRE(sh.earR >= 0);
        const int tail1 = sh.tail[0];
        const auto wing = [&](const CreatureMotion& m) {
            engine::Pose pose;
            animateCreature(b.shape, b.rig, m, pose);
            return pose.rotation[static_cast<std::size_t>(wingR)];
        };
        // Standing: folded for most of the time, a shiver now and then.
        float shiver = 0.0f, tailLeft = 0.0f, tailRight = 0.0f, earFlick = 0.0f;
        int folded = 0;
        for (int i = 0; i < 600; ++i) {
            CreatureMotion idle;
            idle.time = 0.05f * static_cast<float>(i);
            engine::Pose pose;
            animateCreature(b.shape, b.rig, idle, pose);
            const float open = engine::length(pose.rotation[static_cast<std::size_t>(wingR)]);
            shiver = std::max(shiver, open);
            if (open < 0.12f) ++folded;
            const float wag = pose.rotation[static_cast<std::size_t>(tail1)].y;
            tailLeft = std::min(tailLeft, wag);
            tailRight = std::max(tailRight, wag);
            earFlick = std::max(earFlick, std::fabs(pose.rotation[static_cast<std::size_t>(sh.earR)].z));
            // Left and right mirror each other.
            const Vec3 r = pose.rotation[static_cast<std::size_t>(wingR)];
            const Vec3 l = pose.rotation[static_cast<std::size_t>(wingL)];
            CHECK(engine::length(l - engine::mirrorRotation(r)) < 1e-4f);
        }
        CHECK(folded > 300);
        CHECK(tailLeft < -0.05f);  // the tail wags both ways (a bird's only a little)
        CHECK(tailRight > 0.05f);
        CHECK(earFlick > 0.05f);
        // Running: open and beating.
        float low = 1e9f, high = -1e9f;
        for (int i = 0; i < 60; ++i) {
            CreatureMotion run;
            run.time = 0.016f * static_cast<float>(i);
            run.walkAmount = 1.0f;
            run.run = 1.0f;
            const Vec3 r = wing(run);
            low = std::min(low, r.z);
            high = std::max(high, r.z);
            CHECK(engine::length(r) > 0.05f);
        }
        CHECK(high - low > 0.5f);
        CHECK(shiver <= 1.3f);
    }
}

TEST_CASE("creature builder: a bat wing is one sail from the body out, and lies folded along the flank") {
    const CreatureDb& db = gameDb();
    const CreatureDef* def = db.find("drake");
    REQUIRE(def);
    const CreatureBuild b = buildCreature(meshGenome(baseGenome(*def)), db, {}, kCoarse);
    const CreatureShape& sh = b.shape;
    REQUIRE(sh.wingFan > 1.0f);
    const SkeletonLimb* wing = nullptr;
    for (int k = 0; k < sh.limbCount; ++k) {
        if (sh.limbs[static_cast<std::size_t>(k)].kind == LimbKind::Wing) wing = &sh.limbs[static_cast<std::size_t>(k)];
    }
    REQUIRE(wing);
    REQUIRE(wing->membrane);
    REQUIRE(wing->segments == 3);  // an upper arm, a forearm and a hand
    const auto last = static_cast<std::size_t>(wing->segments - 1);
    const int handR = wing->right[last], handL = wing->left[last];
    float arm = 0.0f;
    for (int i = 0; i < wing->segments; ++i) arm += wing->length[static_cast<std::size_t>(i)];
    const auto onWing = [&](int bone, bool right) {
        for (int i = 0; i < wing->segments; ++i) {
            if ((right ? wing->right : wing->left)[static_cast<std::size_t>(i)] == bone) return true;
        }
        return false;
    };
    const auto onSpine = [&](int bone) {
        for (int i = 0; i < sh.spineBones; ++i) {
            if (sh.spine[static_cast<std::size_t>(i)] == bone) return true;
        }
        return bone == sh.rootBone;
    };
    // The sail's panels to the body: triangles with a corner riding a bone of the wing and a
    // corner riding the spine, each on that bone alone (nothing else joins the two: the wing's
    // other pieces are each on one bone).
    const auto rides = [](const engine::SkinnedVertex& v) { return v.bone2 == v.bone || v.weight == 0; };
    std::vector<std::size_t> panelsR, panelsL, wingR;  // (wingR: every face of the right wing)
    const auto& idx = b.mesh.indices;
    // ...and its leaves: no face of a wing joins the hand to the upper arm (the forearm's leaf
    // lies between theirs), so folded, nothing is stretched across the fold.
    int across = 0;
    for (std::size_t i = 0; i + 2 < idx.size(); i += 3) {
        bool body = false, right = false, left = false, hand = false, upper = false;
        for (std::size_t k = 0; k < 3; ++k) {
            const engine::SkinnedVertex& v = b.mesh.vertices[idx[i + k]];
            if (!rides(v)) continue;
            body = body || onSpine(v.bone);
            right = right || onWing(v.bone, true);
            left = left || onWing(v.bone, false);
            hand = hand || v.bone == handR || v.bone == handL;
            upper = upper || v.bone == wing->right[0] || v.bone == wing->left[0];
        }
        if (body && right) panelsR.push_back(i);
        if (body && left) panelsL.push_back(i);
        if (right) wingR.push_back(i);
        if (hand && upper) ++across;
        if (hand && body) ++across;
    }
    CHECK(panelsR.size() >= 4);  // both faces of the panel to the flank, at least
    CHECK(panelsR.size() == panelsL.size());
    CHECK(across == 0);

    BoneMatrices transforms, skin;
    const auto posed = [&](const CreatureMotion& m) {
        engine::Pose pose;
        animateCreature(sh, b.rig, m, pose);
        poseMatrices(b.rig, pose, transforms, skin);
    };
    const auto at = [&](std::uint32_t vertex) { return engine::skinnedPosition(b.mesh.vertices[vertex], skin); };
    const auto area = [&](const std::vector<std::size_t>& panels) {
        float sum = 0.0f;
        for (const std::size_t i : panels) sum += 0.5f * engine::length(engine::cross(at(idx[i + 1]) - at(idx[i]), at(idx[i + 2]) - at(idx[i])));
        return sum;
    };
    // How far the wings' own vertices get from the middle line, how high, how low, and how far
    // forward and back.
    struct Reach {
        float out = 0.0f, up = 0.0f, low = 1e9f, front = 1e9f, back = -1e9f;
    };
    const auto reachOf = [&] {
        Reach r;
        for (std::uint32_t i = 0; i < b.mesh.vertices.size(); ++i) {
            const engine::SkinnedVertex& v = b.mesh.vertices[i];
            if (!onWing(v.bone, true) && !onWing(v.bone, false)) continue;
            const Vec3 p = at(i);
            r.out = std::max(r.out, std::fabs(p.x)), r.up = std::max(r.up, p.y), r.low = std::min(r.low, p.y);
            r.front = std::min(r.front, p.z), r.back = std::max(r.back, p.z);
        }
        return r;
    };
    // The share of the wings' triangles that face against their corners' normals, as posed.
    const auto inward = [&] {
        int against = 0, counted = 0;
        for (std::size_t i = 0; i + 2 < idx.size(); i += 3) {
            bool wingy = false;
            Vec3 normal;
            for (std::size_t k = 0; k < 3; ++k) {
                const engine::SkinnedVertex& v = b.mesh.vertices[idx[i + k]];
                wingy = wingy || onWing(v.bone, true) || onWing(v.bone, false);
                normal += engine::normalize(engine::skinNormal(engine::vertexSkin(v, skin), v.normal));
            }
            if (!wingy) continue;
            const Vec3 face = engine::cross(at(idx[i + 1]) - at(idx[i]), at(idx[i + 2]) - at(idx[i]));
            if (engine::length(face) < 1e-7f) continue;
            ++counted;
            if (engine::dot(face, normal) < 0.0f) ++against;
        }
        return counted ? static_cast<float>(against) / static_cast<float>(counted) : 1.0f;
    };

    // At rest (a moment its wings don't shiver) the wings lie folded in a Z against the flank:
    // the upper arm back along the ribs, the forearm doubled forward to the shoulder, the hand
    // back again over them, level.
    {
        const Vec3 shoulder = wing->joint[0], elbow = wing->joint[1], wrist = wing->joint[2], tip = wing->joint[3];
        CHECK(elbow.z > shoulder.z + 0.9f * wing->length[0]);
        CHECK(std::fabs(wrist.z - shoulder.z) < 0.25f * wing->length[1]);
        CHECK(wrist.x == doctest::Approx(elbow.x));  // (doubled straight back: the hand lies over it)
        CHECK(elbow.x >= shoulder.x);
        CHECK(tip.z > wrist.z + 0.99f * wing->length[2]);
        CHECK(tip.x == doctest::Approx(wrist.x));
        for (int i = 1; i <= 3; ++i) CHECK(wing->joint[static_cast<std::size_t>(i)].y == doctest::Approx(shoulder.y));
        // Every hinge is upright: batWingPose turns each bone about the vertical alone, the
        // hand's pitch aside, and opens the wing by a scale on its first bone and the hand's
        // own on top: folded, the fan is gathered and what hangs from the arm drawn up into it.
        for (const float open : {0.0f, 0.3f, 1.0f}) {
            const BatWingPose p = batWingPose(*wing, open);
            CHECK(p.turn[0].x == 0.0f);
            CHECK(p.turn[1].x == 0.0f);
            CHECK(p.turn[1].z == 0.0f);
            CHECK(p.turn[2].z == 0.0f);
            CHECK(p.scale.y == doctest::Approx(engine::lerp(kWingTuck, kWingFan, open)));
            CHECK(p.scale.y * p.hand.y == doctest::Approx(engine::lerp(kWingGather, kWingFan, open * open)));
            CHECK(p.scale.x == 1.0f);
            CHECK(p.hand.x == 1.0f);
            if (open == 0.0f) {
                for (int i = 0; i < 3; ++i) CHECK(engine::length(p.turn[static_cast<std::size_t>(i)]) == 0.0f);
            }
        }
    }
    CreatureMotion rest;
    float still = 0.0f;
    for (int i = 0; i < 200; ++i) {
        rest.time = 0.05f * static_cast<float>(i);
        engine::Pose pose;
        animateCreature(sh, b.rig, rest, pose);
        if (engine::length(pose.rotation[static_cast<std::size_t>(wing->right[0])]) < 1e-3f) {
            still = rest.time;
            break;
        }
    }
    rest.time = still;
    posed(rest);
    const Reach folded = reachOf();
    const float foldedArea = area(panelsR), wingFolded = area(wingR);
    // Spread to warn (gathering to strike): one sail from the flank and the shoulder out to the fingertips.
    CreatureMotion warn = rest;
    warn.windup = 1.0f;
    posed(warn);
    const Reach spread = reachOf();
    const float spreadArea = area(panelsR), wingSpread = area(wingR);
    MESSAGE("a drake's wing: arm " << arm << " m; folded it reaches " << folded.out << " m out and " << folded.up << " m up (the body is "
                                   << sh.boundsMax.x << " wide, " << sh.height << " tall); spread " << spread.out << " out, " << spread.up
                                   << " up, its lowest point " << spread.low << "; panels to the body: " << panelsR.size() << " triangles, "
                                   << foldedArea << " m2 folded, " << spreadArea << " m2 spread; wingSpan " << sh.wingSpan);
    // Folded it is a narrow leaf close to the body, from the shoulder to about the hip (the
    // hind legs' joint): not a plank past the rump, standing off the flank.
    float bodyWide = 0.0f;
    for (const engine::SkinnedVertex& v : b.mesh.vertices) {
        if (onSpine(v.bone) && onSpine(v.bone2)) bodyWide = std::max(bodyWide, std::fabs(v.position.x));
    }
    const float hipZ = sh.joints[0].z, shoulderZ = wing->joint[0].z;
    MESSAGE("folded: from " << folded.front - shoulderZ << " to " << folded.back - shoulderZ << " m behind the shoulder (the hip is "
                            << hipZ - shoulderZ << " behind it), " << folded.up - folded.low << " m deep, " << folded.out - bodyWide
                            << " m past the body's widest; spread " << spread.up - spread.low << " m deep");
    CHECK(folded.out < bodyWide + 0.12f);
    CHECK(folded.back < hipZ + 0.25f * (hipZ - shoulderZ));
    CHECK(folded.back > shoulderZ + 0.7f * (hipZ - shoulderZ));
    CHECK(folded.front > shoulderZ - 0.35f * (hipZ - shoulderZ));
    CHECK(folded.up - folded.low < 0.4f * (spread.up - spread.low));
    CHECK(spread.out > folded.out + 0.4f * arm);
    CHECK(spreadArea > 0.1f * arm * arm);
    CHECK(wingSpread > 2.0f * wingFolded);
    CHECK(area(panelsL) == doctest::Approx(spreadArea).epsilon(0.02));
    CHECK(spread.low > -0.01f);
    // Spread, where it is seen, every face of the wings looks the way its normals say.
    CHECK(inward() < 0.02f);
    // Half open, the hand's leaf has turned no way but about the upright: it hangs as deep as
    // the wing's scale has it, no deeper.
    CreatureMotion half = rest;
    half.alert = 0.5f;
    posed(half);
    const Reach halfway = reachOf();
    CHECK(halfway.up - halfway.low > folded.up - folded.low);
    CHECK(halfway.up - halfway.low < spread.up - spread.low);
    CHECK(halfway.out > folded.out);
    CHECK(halfway.out < spread.out);
    // ...and all of it is behind the shoulder: the forearm swings the wrist out and back, so a
    // wing half open never stands out beside the neck.
    MESSAGE("half open: from " << halfway.front - shoulderZ << " m behind the shoulder, " << halfway.out << " m out");
    CHECK(halfway.front > shoulderZ - wing->thick[0]);  // (its arm's own round end at the shoulder)
    for (int i = 1; i <= 10; ++i) {
        CreatureMotion opening = rest;
        opening.alert = 0.1f * static_cast<float>(i);
        posed(opening);
        CHECK(reachOf().front > folded.front - 0.01f);
    }
    // Running, the wings beat: all of it stays within the span the view culls by, off the ground.
    float out = 0.0f, up = 0.0f, low = 1e9f;
    for (int i = 0; i < 80; ++i) {
        CreatureMotion run;
        run.time = 0.02f * static_cast<float>(i);
        run.walkAmount = 1.0f, run.run = 1.0f;
        run.walkPhase = 0.4f * static_cast<float>(i);
        posed(run);
        const Reach r = reachOf();
        out = std::max(out, r.out), up = std::max(up, r.up), low = std::min(low, r.low);
    }
    MESSAGE("beating at a run: " << out << " m out, " << up << " m up, lowest " << low);
    CHECK(out <= 1.02f * sh.wingSpan);
    CHECK(up <= 1.02f * sh.wingSpan);
    CHECK(out > 0.6f * sh.wingSpan);
    CHECK(low > -0.03f);
}

TEST_CASE("skeleton: a wing of skin too long for its body is built smaller, so it folds away on it") {
    const CreatureDb& db = gameDb();
    const CreatureDef* def = db.find("drake");
    REQUIRE(def);
    const SkeletonPlan plan = skeletonOf(baseGenome(*def));
    int pair = -1;
    for (int k = 0; k < plan.limbs; ++k) {
        if (plan.limb[static_cast<std::size_t>(k)].kind == LimbKind::Wing && plan.limb[static_cast<std::size_t>(k)].membrane) pair = k;
    }
    REQUIRE(pair >= 0);
    const auto p = static_cast<std::size_t>(pair);
    // Where a folded wing may end: about where the tail leaves the rump.
    const auto built = [&](const SkeletonPlan& from) {
        struct Built {
            SkeletonLimb wing;
            float rump = 0.0f, share = 0.0f;
        };
        const Skeleton sk = buildSkeleton(from);
        Built out;
        for (const SkeletonLimb& l : sk.limbs) {
            if (l.kind == LimbKind::Wing) out.wing = l;
        }
        out.rump = sk.joints[0].z + 0.55f * std::min(from.rumpWidth, from.rumpHeight);
        out.share = out.wing.length[0] / from.limb[p].length[0];
        return out;
    };
    // The drake's own wing folds away on its body as its data has it.
    const auto own = built(plan);
    REQUIRE(own.wing.segments == 3);
    CHECK(own.share == doctest::Approx(1.0f));
    CHECK(own.wing.joint[3].z < own.rump);
    // Twice as long, or on a body half as long, it is smaller, every bone by the same share, and
    // its folded hand ends at the rump: never a plank along the tail.
    SkeletonPlan longer = plan;
    for (float& length : longer.limb[p].length) length *= 2.0f;
    SkeletonPlan shorter = plan;
    for (SpineBonePlan& bone : shorter.bones) bone.length *= 0.5f;
    for (const SkeletonPlan& odd : {longer, shorter}) {
        const auto fit = built(odd);
        CHECK(fit.share < 0.95f);
        CHECK(fit.share >= 0.4f - 1e-4f);
        for (std::size_t i = 0; i < 3; ++i) CHECK(fit.wing.length[i] == doctest::Approx(odd.limb[p].length[i] * fit.share));
        if (fit.share > 0.4f + 1e-3f) {
            CHECK(fit.wing.joint[3].z <= fit.rump + 1e-3f);
            CHECK(fit.wing.joint[3].z > fit.rump - 0.05f);  // (its upper arm slants out to the elbow: a little short of it)
        }
        // Still a Z seen from above: the forearm doubles forward, the hand lies back over it.
        CHECK(fit.wing.joint[2].z < fit.wing.joint[1].z);
        CHECK(fit.wing.joint[3].z > fit.wing.joint[2].z);
        CHECK(fit.wing.joint[3].x == doctest::Approx(fit.wing.joint[2].x));
    }
}

TEST_CASE("creatures: an individual lives by its genome") {
    const CreatureDb& db = testDb();
    const int critter = db.indexOf("critter");
    const CreatureDef& def = db.species()[static_cast<std::size_t>(critter)];
    const GroundFn flat = [](float, float) { return 2.0f; };
    Genome big = baseGenome(def);
    big.set(Gene::Size, 1.25f);
    big.set(Gene::Health, 1.3f);
    big.set(Gene::Defense, 1.25f);
    big.set(Gene::Speed, 1.2f);
    applyElement(big, db, db.elementIndex("ember"), static_cast<int>(kElementSlots), 1);
    Genome small = baseGenome(def);
    small.set(Gene::Size, 0.8f);
    SpawnGroup group;
    group.id = 0x80;
    group.species = critter;
    for (int i = 0; i < 3; ++i) {
        SpawnMember m;
        m.id = static_cast<std::uint64_t>(i) + 1;
        m.position = {2.0f * static_cast<float>(i), 0.0f};
        if (i == 0) m.genome = big;
        if (i == 1) m.genome = small;
        group.members.push_back(m);  // the third has no genes: the family's typical one
    }
    Creatures cs;
    cs.spawnGroup(group, db, flat);
    REQUIRE(cs.all().size() == 3);
    const Creature& a = *cs.find(1);
    const Creature& b = *cs.find(2);
    const Creature& c = *cs.find(3);
    CHECK(a.genome == big);
    CHECK(a.mesh == meshGenome(big));
    CHECK(c.genome == baseGenome(def));
    // Size scales the body it collides with; the mesh is shared by size.
    CHECK(a.scale == doctest::Approx(1.25f).epsilon(0.03));
    CHECK(b.scale == doctest::Approx(0.8f).epsilon(0.03));
    CHECK(a.radius > c.radius * 1.15f);
    CHECK(b.height < c.height * 0.9f);
    CHECK(b.mesh == c.mesh);
    // Health, defense and speed come from its genes.
    CHECK(a.maxHealth == doctest::Approx(40.0f * big.value(Gene::Health)));
    CHECK(c.maxHealth == doctest::Approx(40.0f));
    CHECK(a.stats.runSpeed > c.stats.runSpeed * 1.1f);
    CHECK(a.stats.damage == doctest::Approx(12.0f));  // ember leans to attack
    // A blow lands softer on the tougher one.
    CreatureHit hit;
    hit.damage = 10.0f;
    hit.source = {0.0f, 2.0f, 5.0f};
    cs.hit(1, hit);
    cs.hit(3, hit);
    CHECK(a.maxHealth - a.health == doctest::Approx(10.0f / big.value(Gene::Defense)));
    CHECK(c.maxHealth - c.health == doctest::Approx(10.0f));

    // Its element's particles drift off it, the same ones every run; the plain shed none.
    engine::ParticleSystem first(256), second(256), none(256);
    AuraBody body;
    body.id = 1;
    body.feet = {0.0f, 2.0f, 0.0f};
    body.power = 0.8f;
    for (std::uint64_t tick = 0; tick < 600; ++tick) {
        emitAura(db.element(a.stats.element), body, tick, 1.0f / 60.0f, first);
        emitAura(db.element(a.stats.element), body, tick, 1.0f / 60.0f, second);
        emitAura(db.element(0), body, tick, 1.0f / 60.0f, none);
    }
    CHECK(first.size() > 20);  // about 4 a second at this power, for ten seconds
    CHECK(first.size() < 120);
    CHECK(none.size() == 0);
    REQUIRE(first.size() == second.size());
    for (std::size_t i = 0; i < first.size(); ++i) {
        CHECK(first.particles()[i].position.x == second.particles()[i].position.x);
        CHECK(first.particles()[i].velocity.y == second.particles()[i].velocity.y);
    }
}

// --- crossing and varying ----------------------------------------------------------------------

namespace {

// The genes a cross never changes: the body's layout, and the wings with what they carry.
std::vector<Gene> layoutGenes() {
    std::vector<Gene> out{Gene::Spine, Gene::Limbs, Gene::Wings, Gene::WingColor, Gene::WingElement};
    for (int k = 0; k < kMaxLimbPairs; ++k) {
        for (const LimbGene which : {LimbGene::Kind, LimbGene::At, LimbGene::Segments}) out.push_back(limbGene(k, which));
    }
    return out;
}

// A stray keeps its family's layout; a strange one (wild past 1) may have grown a pair of
// wings on it, and wears its element where it will. One that wears a look of its family's
// (above kCrossFrom) has its wings in that look's color: one of the family's own.
void checkLayout(const Genome& g, const Genome& base, bool strange, const CreatureDef* looks = nullptr) {
    Genome expect = base;
    if (strange && hasLimb(g, LimbKind::Wing) && !hasLimb(base, LimbKind::Wing)) {
        expect[Gene::Wings] = g[Gene::Wings];  // (the wings grow as their style has them)
        REQUIRE(growWings(expect));
        CHECK(g[Gene::Wings] != 0);
    }
    for (const Gene gene : layoutGenes()) {
        if (strange && gene == Gene::WingElement) continue;
        if (looks && gene == Gene::WingColor) {
            bool own = false;
            for (int look = 0; look < std::max<int>(1, static_cast<int>(looks->looks.size())); ++look) {
                const ColorPicks& picks = looks->colors(CreatureColor::Wings, look);
                own = own || std::find(picks.begin(), picks.end(), g[gene]) != picks.end();
            }
            CHECK(own);
            continue;
        }
        CHECK(g[gene] == expect[gene]);
    }
}

// How many things set a stray apart from its family's typical one at a glance: parts it has
// that the family doesn't (or of another style), another coat, wings, an element.
int oddities(const Genome& g, const Genome& base) {
    int n = 0;
    for (std::size_t k = 0; k < kCreaturePartKinds; ++k) {
        const Gene style = partStyleGene(static_cast<CreaturePartKind>(k));
        if (g[style] != base[style]) ++n;
    }
    if (g[Gene::BodyColor] != base[Gene::BodyColor] || g[Gene::Coat] != base[Gene::Coat]) ++n;
    if (g[Gene::TailBones] != base[Gene::TailBones]) ++n;
    bool element = false;
    for (std::size_t i = 0; i < kElementSlots; ++i) element = element || g[slotGene(static_cast<ElementSlot>(i))] != 0;
    return n + (element ? 2 : 0);
}

// The parts a cross passes whole: each a list of genes that come from one of the two together.
const std::vector<std::vector<Gene>>& partGroups() {
    static const std::vector<std::vector<Gene>> groups{
        {Gene::Coat, Gene::BodyColor, Gene::BellyColor, Gene::HeadColor, Gene::LegColor, Gene::CoatElement},
        {Gene::FeetColor, Gene::FeetElement},
        {Gene::Ears, Gene::EarColor, Gene::InnerColor, Gene::EarElement},
        {Gene::Horns, Gene::HornColor, Gene::HornElement},
        {Gene::Tusks},
        {Gene::Mane, Gene::ManeColor, Gene::ManeElement},
        {Gene::Crest, Gene::CrestColor, Gene::CrestElement},
        {Gene::Wool, Gene::WoolColor},
        {Gene::Spots, Gene::SpotColor, Gene::Pattern},
        {Gene::Beard},
        {Gene::Nose, Gene::SnoutColor},
        {Gene::EyeColor, Gene::Blush},
        {Gene::TailBones, Gene::TailColor, Gene::TipColor, Gene::TailElement},
    };
    return groups;
}

float spineMeters(const Genome& g) {
    float total = 0.0f;
    for (int b = 0; b < g[Gene::Spine]; ++b) total += g.value(boneGene(b, BoneGene::Length));
    return total;
}

// How far a genome's skeleton measures are from another's, in levels a gene.
float buildDistance(const Genome& a, const Genome& b) {
    float sum = 0.0f;
    int count = 0;
    for (std::size_t i = static_cast<std::size_t>(Gene::Spine); i < static_cast<std::size_t>(Gene::Ears); ++i) {
        if (geneInfo(static_cast<Gene>(i)).kind != GeneKind::Scalar) continue;
        sum += std::fabs(static_cast<float>(a.genes[i]) - static_cast<float>(b.genes[i]));
        ++count;
    }
    return sum / static_cast<float>(count);
}

}  // namespace

TEST_CASE("genome mix: a cross keeps the base's layout, leans its measures and passes parts whole") {
    const CreatureDb& db = gameDb();
    REQUIRE(db.size() >= 10);
    const std::vector<Gene> layout = layoutGenes();
    const std::array<Gene, 15> blended{Gene::Pep, Gene::Size, Gene::HeadBend, Gene::Muzzle, Gene::MuzzleWidth, Gene::MuzzleHeight,
                                       Gene::NoseTip, Gene::MuzzleSet, Gene::EyeSize, Gene::Health, Gene::Attack, Gene::Speed,
                                       Gene::Defense, Gene::Bold, Gene::Wary};
    int theirs = 0, mine = 0, moved = 0;
    for (std::size_t i = 0; i < db.size(); ++i) {
        for (std::size_t j = 0; j < db.size(); ++j) {
            if (i == j) continue;
            const Genome a = baseGenome(db.species()[i]), b = baseGenome(db.species()[j]);
            for (std::uint32_t seed = 0; seed < 12; ++seed) {
                const Genome child = crossGenomes(a, b, CrossRule{}, seed);
                CAPTURE(db.species()[i].id);
                CAPTURE(db.species()[j].id);
                CAPTURE(seed);
                REQUIRE(validGenome(child));
                CHECK(child == crossGenomes(a, b, CrossRule{}, seed));
                CHECK(child.family == a.family);
                CHECK(child[Gene::Aspect] == 0);
                for (const Gene g : layout) CHECK(child[g] == a[g]);
                // Single measures end between the two's, a level off at most.
                for (const Gene g : blended) {
                    CHECK(child[g] + 1 >= std::min(a[g], b[g]));
                    CHECK(child[g] <= std::max(a[g], b[g]) + 1);
                }
                // A part is one's or the other's, with its colors and its element.
                for (const std::vector<Gene>& group : partGroups()) {
                    const bool fromA = std::all_of(group.begin(), group.end(), [&](Gene g) { return child[g] == a[g]; });
                    const bool fromB = std::all_of(group.begin(), group.end(), [&](Gene g) { return child[g] == b[g]; });
                    CHECK((fromA || fromB));
                    if (fromA && !fromB) ++mine;
                    if (fromB && !fromA) ++theirs;
                }
                if (child != a) ++moved;
            }
        }
    }
    // About half the parts that differ come from each.
    CHECK(theirs > mine / 2);
    CHECK(mine > theirs / 2);
    CHECK(moved > 0);

    // Leaning nowhere, taking nothing: the base itself. Another seed: another child.
    const Genome fox = baseGenome(*db.find("fox")), deer = baseGenome(*db.find("deer"));
    CHECK(crossGenomes(fox, deer, CrossRule{0.0f, 0.0f, 0.0f, 0.0f}, 7) == fox);
    CHECK(crossGenomes(fox, deer, CrossRule{}, 7) != crossGenomes(fox, deer, CrossRule{}, 8));

    // Leaning all the way: the other's spine on the base's bones, as long as it was, from
    // its rump to its skull, whatever the two's bone counts.
    for (std::size_t i = 0; i < db.size(); ++i) {
        for (std::size_t j = 0; j < db.size(); ++j) {
            const Genome a = baseGenome(db.species()[i]), b = baseGenome(db.species()[j]);
            const Genome child = crossGenomes(a, b, CrossRule{1.0f, 1.0f, 0.0f, 0.0f}, 3);
            CAPTURE(db.species()[i].id);
            CAPTURE(db.species()[j].id);
            CHECK(child[Gene::Spine] == a[Gene::Spine]);
            // (A bone is 0.9 m at most, so a one-bone body can't be as long as a cow.)
            CHECK(spineMeters(child) == doctest::Approx(std::min(spineMeters(b), 0.9f * static_cast<float>(a[Gene::Spine]))).epsilon(0.06));
            CHECK(child[Gene::RumpWidth] == b[Gene::RumpWidth]);
            const int last = child[Gene::Spine] - 1, theirLast = b[Gene::Spine] - 1;
            CHECK(child[boneGene(last, BoneGene::Width)] == b[boneGene(theirLast, BoneGene::Width)]);
            CHECK(child[boneGene(last, BoneGene::Height)] == b[boneGene(theirLast, BoneGene::Height)]);
            if (a[Gene::Spine] == b[Gene::Spine]) {
                for (int bone = 0; bone <= last; ++bone) {
                    CHECK(child[boneGene(bone, BoneGene::Length)] == b[boneGene(bone, BoneGene::Length)]);
                    CHECK(child[boneGene(bone, BoneGene::Bend)] == b[boneGene(bone, BoneGene::Bend)]);
                }
            }
        }
    }
    // A tail taken from a bigger animal comes at the smaller one's size.
    const Genome rabbit = baseGenome(*db.find("rabbit")), cow = baseGenome(*db.find("cow"));
    REQUIRE(cow[Gene::TailBones] > 0);
    const Genome child = crossGenomes(rabbit, cow, CrossRule{0.0f, 0.0f, 1.0f, 0.0f}, 5);
    CHECK(child[Gene::TailBones] == cow[Gene::TailBones]);
    CHECK(child[Gene::TailColor] == cow[Gene::TailColor]);
    CHECK(child.value(Gene::TailLength) < 0.75f * cow.value(Gene::TailLength));
    CHECK(child.value(Gene::TailLength) < 1.6f * spineMeters(rabbit));
}

TEST_CASE("genome mix: a build varies as a whole and stays smooth") {
    const CreatureDb& db = gameDb();
    REQUIRE(db.size() >= 10);
    float little = 0.0f, lot = 0.0f, together = 0.0f;
    for (std::size_t f = 0; f < db.size(); ++f) {
        const Genome base = baseGenome(db.species()[f]);
        for (std::uint32_t seed = 0; seed < 40; ++seed) {
            const Genome v = varyBuild(base, 0.5f, seed);
            CAPTURE(db.species()[f].id);
            CAPTURE(seed);
            REQUIRE(validGenome(v));
            CHECK(v == varyBuild(base, 0.5f, seed));
            CHECK(v.family == base.family);
            // Counts, kinds, styles, colors and elements are as they were.
            for (std::size_t i = 0; i < kGeneCount; ++i) {
                if (geneInfo(static_cast<Gene>(i)).kind != GeneKind::Scalar) CHECK(v.genes[i] == base.genes[i]);
            }
            // The trunk's sections move together: no joint more than a few levels from its neighbors' change.
            const int n = base[Gene::Spine];
            std::vector<int> change{v[Gene::RumpWidth] - base[Gene::RumpWidth], v[Gene::RumpHeight] - base[Gene::RumpHeight]};
            for (int b = 0; b + 1 < n; ++b) {
                change.push_back(v[boneGene(b, BoneGene::Width)] - base[boneGene(b, BoneGene::Width)]);
                change.push_back(v[boneGene(b, BoneGene::Height)] - base[boneGene(b, BoneGene::Height)]);
            }
            const auto [low, high] = std::minmax_element(change.begin(), change.end());
            CHECK(*high - *low <= 5);
            together = std::max(together, static_cast<float>(std::abs(*low + *high)) * 0.5f);
            little += buildDistance(base, varyBuild(base, 0.0f, seed));
            lot += buildDistance(base, varyBuild(base, 1.0f, seed));
        }
    }
    CHECK(together >= 4.0f);  // ...while the girth itself goes a long way
    CHECK(little > 0.0f);
    CHECK(lot > 1.6f * little);
    CHECK(varyBuild(baseGenome(*db.find("fox")), 0.5f, 1) != varyBuild(baseGenome(*db.find("fox")), 0.5f, 2));
}

TEST_CASE("genome mix: random creatures stay close to their family, and every one builds") {
    const CreatureDb& db = gameDb();
    REQUIRE(db.size() >= 10);
    const std::vector<Gene> layout = layoutGenes();
    std::set<std::string> words;
    float close = 0.0f, wide = 0.0f, chaos = 0.0f;
    int crossed = 0, built = 0;
    int tameOdd = 0, strangeOdd = 0, elemental = 0, winged = 0;
    for (int f = 0; f < static_cast<int>(db.size()); ++f) {
        const CreatureDef& def = db.species()[static_cast<std::size_t>(f)];
        const Genome base = baseGenome(def);
        for (std::uint32_t seed = 0; seed < 24; ++seed) {
            for (const float wild : {0.0f, 0.3f, 0.6f, 1.0f, 1.5f, 2.0f}) {
                int other = -2;
                const Genome r = randomGenome(db, f, seed, wild, &other);
                CAPTURE(def.id);
                CAPTURE(seed);
                CAPTURE(wild);
                REQUIRE(validGenome(r));
                CHECK(r == randomGenome(db, f, seed, wild));
                CHECK(r.family == def.key());
                checkLayout(r, base, wild > 1.0f, wild > kCrossFrom ? &def : nullptr);
                // It never loses what its family has: a cross only adds and swaps (a shroomling keeps its cap).
                for (std::size_t k = 0; k < kCreaturePartKinds; ++k) {
                    const Gene style = partStyleGene(static_cast<CreaturePartKind>(k));
                    if (style == Gene::Nose) continue;  // (every creature has a nose: its style 0 is one too)
                    if (base[style] != 0) CHECK(r[style] != 0);
                }
                if (base[Gene::TailBones] != 0) CHECK(r[Gene::TailBones] != 0);
                if (wild == 0.6f) tameOdd += oddities(r, base);
                if (wild == 2.0f) {
                    strangeOdd += oddities(r, base);
                    for (std::size_t i = 0; i < kElementSlots; ++i) {
                        if (r[slotGene(static_cast<ElementSlot>(i))] != 0) {
                            ++elemental;
                            break;
                        }
                    }
                    if (hasLimb(r, LimbKind::Wing) && !hasLimb(base, LimbKind::Wing)) ++winged;
                } else if (wild <= 1.0f) {
                    // Up to 1 nothing nobody gave it: no element, no wings.
                    for (std::size_t i = 0; i < kElementSlots; ++i) CHECK(r[slotGene(static_cast<ElementSlot>(i))] == 0);
                }
                // Up to wild 0.3 it is its own family's creature with a build of its own.
                if (wild <= kCrossFrom) {
                    CHECK(other == -1);
                    for (std::size_t i = 0; i < kGeneCount; ++i) {
                        if (geneInfo(static_cast<Gene>(i)).kind != GeneKind::Scalar) CHECK(r.genes[i] == base.genes[i]);
                    }
                } else {
                    REQUIRE(other >= 0);
                    CHECK(other != f);
                    CHECK(db.species()[static_cast<std::size_t>(other)].kind == def.kind);  // a monster toward a monster
                    if (r[Gene::BodyColor] != base[Gene::BodyColor] || r[Gene::Ears] != base[Gene::Ears]) ++crossed;
                }
                const std::optional<Genome> back = db.parseGenome(db.genomeWord(r));
                REQUIRE(back);
                CHECK(*back == r);
                if (wild == 0.6f) words.insert(db.genomeWord(r));
                if (wild == 0.0f) close += buildDistance(base, r);
                if (wild == 1.0f) wide += buildDistance(base, r);
                // Every one builds: a skin on its family's bones, standing on the ground.
                if (seed < 2 && wild >= 0.6f) {
                    const CreatureBuild b = buildCreature(meshGenome(r), db, {}, kCoarse);
                    CHECK(b.mesh.vertices.size() > 200);
                    CHECK(b.rig.size() >= 2);
                    CHECK(b.shape.boundsMin.y > -0.02f);
                    CHECK(b.shape.boundsMin.y < 0.05f);
                    CHECK(b.shape.height > 0.05f);
                    ++built;
                }
            }
            chaos += buildDistance(base, chaosGenome(db, f, seed));
        }
    }
    CHECK(words.size() == db.size() * 24);
    CHECK(crossed > 0);
    CHECK(built == static_cast<int>(db.size()) * 8);
    // Past 1 they are strange: far more sets them apart, most carry an element, some have wings.
    const int made = static_cast<int>(db.size()) * 24;
    MESSAGE("oddities a creature: wild 0.6 " << static_cast<float>(tameOdd) / static_cast<float>(made) << ", wild 2 "
                                             << static_cast<float>(strangeOdd) / static_cast<float>(made) << "; at wild 2 " << elemental
                                             << " of " << made << " carry an element, " << winged << " grew wings");
    CHECK(strangeOdd > 2 * tameOdd);
    CHECK(elemental * 3 > made * 2);
    CHECK(winged > 0);
    // The dial: further at 1 than at 0, and nowhere near a fully random roll.
    CHECK(wide > 1.3f * close);
    CHECK(chaos > 2.0f * wide);
    const float rolls = static_cast<float>(db.size() * 24);
    MESSAGE("levels a measure from the family's: wild 0 " << close / rolls << ", wild 1 " << wide / rolls << ", chaos " << chaos / rolls);
}

// --- faces ---------------------------------------------------------------------------------------

namespace {

// How far along a ray the nearest triangle of a mesh is (a huge number: none).
float rayHit(const engine::SkinnedMeshData& mesh, Vec3 from, Vec3 dir) {
    float nearest = 1e9f;
    for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        const Vec3 a = mesh.vertices[mesh.indices[i]].position, b = mesh.vertices[mesh.indices[i + 1]].position,
                   c = mesh.vertices[mesh.indices[i + 2]].position;
        const Vec3 e1 = b - a, e2 = c - a, p = engine::cross(dir, e2);
        const float det = engine::dot(e1, p);
        if (std::fabs(det) < 1e-12f) continue;
        const Vec3 t = from - a;
        const float u = engine::dot(t, p) / det;
        if (u < 0.0f || u > 1.0f) continue;
        const Vec3 q = engine::cross(t, e1);
        const float v = engine::dot(dir, q) / det;
        if (v < 0.0f || u + v > 1.0f) continue;
        const float along = engine::dot(e2, q) / det;
        if (along > 1e-5f) nearest = std::min(nearest, along);
    }
    return nearest;
}

float facePitch(const Genome& g) {
    const Skeleton sk = buildSkeleton(skeletonOf(g));
    return std::atan2(sk.forward.y, -sk.forward.z) * (180.0f / engine::kPi);
}

}  // namespace

TEST_CASE("faces: every creature has eyes that show, whatever rolled it") {
    const CreatureDb& db = gameDb();
    REQUIRE(db.size() >= 10);
    // The color rule.
    CHECK(eyeColorOn(Pal::Black, Pal::Cream) == Pal::Black);
    CHECK(eyeColorOn(Pal::Peach, Pal::Peach) == Pal::Black);  // never the head's own
    CHECK(eyeColorOn(Pal::Lavender, Pal::Blue) == Pal::Black);
    CHECK(eyeColorOn(Pal::Black, Pal::Black) == Pal::Cream);  // a light eye on a dark head
    for (int e = 0; e < static_cast<int>(Pal::Count); ++e) {
        for (int h = 0; h < static_cast<int>(Pal::Count); ++h) {
            const Pal drawn = eyeColorOn(static_cast<Pal>(e), static_cast<Pal>(h));
            CHECK(std::fabs(lightness(drawn) - lightness(static_cast<Pal>(h))) >= 0.3f);
        }
    }

    struct Case {
        Genome genome;
        bool generated;
        std::string what;
    };
    std::vector<Case> cases;
    for (int f = 0; f < static_cast<int>(db.size()); ++f) {
        const CreatureDef& def = db.species()[static_cast<std::size_t>(f)];
        const Genome base = baseGenome(def);
        // The families' own genomes pass the generators' rule unchanged.
        Genome kept = base;
        keepFace(kept);
        CHECK(kept == base);
        cases.push_back({base, false, def.id});
        // One wearing every part its family may have, the rare finds too, each at its biggest
        // (a lizard's spines and ridge, a snake's rare horns, a drake's horns over its brow).
        Genome full = base;
        for (const FamilyPart& p : def.parts) {
            full[partStyleGene(p.kind)] = p.styles.front();
            full.set(partSizeGene(p.kind), p.size.hi);
            if (p.kind == CreaturePartKind::Wings) growWings(full, p.size.hi);
        }
        REQUIRE(validGenome(full));
        cases.push_back({full, false, def.id + " with everything it may have"});
        for (std::uint32_t seed = 0; seed < 2; ++seed) {
            cases.push_back({randomGenome(db, f, seed, 1.0f), true, def.id + " wild 1 seed " + std::to_string(seed)});
            cases.push_back({chaosGenome(db, f, seed), true, def.id + " chaos seed " + std::to_string(seed)});
            cases.push_back({chaosGenome(db, f, seed + 50), true, def.id + " chaos seed " + std::to_string(seed + 50)});
        }
    }
    // The soft parts at their biggest on every kind of body: a ruff, a fleece, every crest.
    for (int which = 0; which < static_cast<int>(Body::Count); ++which) {
        const Body body = static_cast<Body>(which);
        for (const CreaturePartKind kind : {CreaturePartKind::Mane, CreaturePartKind::Wool, CreaturePartKind::Crest}) {
            for (int style = 1; style <= styleCount(kind); ++style) {
                Genome g = bare(body);
                g[partStyleGene(kind)] = static_cast<std::uint8_t>(style);
                g.set(partSizeGene(kind), 1.6f);
                REQUIRE(validGenome(g));
                cases.push_back({g, false,
                                 std::string(bodyName(body)) + " with a big " + std::string(creaturePartStyleName(kind, style)) + " " +
                                     std::string(creaturePartKindName(kind))});
            }
        }
    }
    float smallest = 1.0f;
    for (const Case& c : cases) {
        CAPTURE(c.what);
        const Genome g = meshGenome(c.genome);
        const CreatureBuild b = buildCreature(g, db, {}, kCoarse);
        const CreatureFace& face = b.face;
        // Both eyes exist (the left is the right one's mirror), on the side of the head.
        CHECK(face.eyeWidth > 0.0f);
        CHECK(face.eye.x > 0.0f);
        CHECK(face.normal.x > 0.0f);
        // Big enough against the whole creature, as far as its skull has room.
        const float bulk = std::sqrt(b.shape.height * b.shape.length);
        const Skeleton sk = buildSkeleton(skeletonOf(g));
        const float room = 0.27f * 1.7f * std::min(sk.skullWidth, std::max(sk.skullLength, sk.skullHeight));
        CHECK(face.eyeHeight >= 0.98f * std::min(kEyeFloor * bulk, room));
        CHECK(face.eyeHeight <= 1.02f * std::max(room, 0.27f * 2.0f * sk.skullWidth));
        smallest = std::min(smallest, face.eyeHeight / bulk);
        // A color that shows on the head.
        CHECK(std::fabs(lightness(face.eyeColor) - lightness(face.headColor)) >= 0.3f);
        // Nothing lies over it: from just above the eye, straight out, the way is clear.
        const float clear = rayHit(b.mesh, face.eye + face.normal * 0.012f, face.normal);
        CHECK(clear > 2.0f * face.eyeHeight);
        // A generated head faces ahead, not the sky or the ground.
        if (c.generated) {
            CHECK(facePitch(c.genome) <= kFaceUp + 2.0f);
            CHECK(facePitch(c.genome) >= -kFaceDown - 2.0f);
        }
    }
    MESSAGE("the smallest eye is " << smallest << " of its creature's bulk tall (half its height)");
}

// --- each world's own animals --------------------------------------------------------------------

namespace {

// The game's data without its `world` block: every group is its family.
const CreatureDb& familiesOnlyDb() {
    static const CreatureDb parsed = [] {
        CreatureDb out;
        std::vector<std::string> errors;
        std::string text = engine::readTextFile(RPGLITE_ASSET_DIR "/data/creatures.txt").value_or("");
        std::erase(text, '\r');  // a checkout may have turned the line ends
        const std::size_t from = text.find("\nworld\n");
        if (from != std::string::npos) {
            std::size_t to = from + 7;
            while (to < text.size() && text[to] == ' ') to = text.find('\n', to) + 1;  // its indented lines
            text.erase(from + 1, to - from - 1);
        }
        CreatureDb::parse(text, out, errors);
        return out;
    }();
    return parsed;
}

// The game's data with far wilds that start at the spawn, half of them odd.
const CreatureDb& oddWildsDb() {
    static const CreatureDb parsed = [] {
        CreatureDb out;
        std::vector<std::string> errors;
        std::string text = engine::readTextFile(RPGLITE_ASSET_DIR "/data/creatures.txt").value_or("");
        std::erase(text, '\r');  // a checkout may have turned the line ends
        const std::size_t from = text.find("\n  chaos ");
        if (from != std::string::npos) text.replace(from, text.find('\n', from + 1) - from, "\n  chaos 0 0.5");
        CreatureDb::parse(text, out, errors);
        return out;
    }();
    return parsed;
}

struct GroupCount {
    int groups = 0, own = 0;  // of families the wild places; and how many are the world's animals
    int farm = 0, farmOwn = 0;
};

// The groups of the spawn cells within `reach` cells of a point.
GroupCount countGroups(std::uint32_t seed, const CreatureDb& db, Vec2 around, int reach) {
    GroupCount count;
    const int cx = spawnCellOf(around.x), cz = spawnCellOf(around.y);
    for (int j = -reach; j <= reach; ++j) {
        for (int i = -reach; i <= reach; ++i) {
            for (const SpawnGroup& g : spawnGroupsInCell(seed, cx + i, cz + j, db)) {
                const CreatureDef& def = db.species()[static_cast<std::size_t>(g.species)];
                if (def.settlements == SettlementRule::Near) {
                    ++count.farm;
                    if (g.animal >= 0) ++count.farmOwn;
                } else if (def.animal != AnimalKind::None) {
                    ++count.groups;
                    if (g.animal >= 0) ++count.own;
                }
            }
        }
    }
    return count;
}

}  // namespace

TEST_CASE("world animals: every world has a roster of its own, and every animal of it is a sound one") {
    const CreatureDb& db = gameDb();
    REQUIRE(db.size() >= 10);
    const WorldRules& rules = db.world();
    REQUIRE(rules.bands.size() >= 3);
    int expected = 0;
    for (const WorldBand& band : rules.bands) expected += band.animals;
    CHECK(worldBandAt(rules, 0.0f) == 0);
    CHECK(worldBandAt(rules, 1e6f) == static_cast<int>(rules.bands.size()) - 1);
    CHECK(worldShareAt(rules, 0.0f) == doctest::Approx(rules.shareNear));
    CHECK(worldShareAt(rules, 1e6f) == doctest::Approx(rules.shareFar));
    CHECK(worldShareAt(rules, 0.5f * rules.shareBy) > rules.shareNear);
    CHECK(db.find("fox")->animal == AnimalKind::Mammal);
    CHECK(db.find("duck")->animal == AnimalKind::Bird);
    CHECK(db.find("slime")->animal == AnimalKind::None);

    std::set<std::string> words;
    std::vector<float> odd(rules.bands.size(), 0.0f), far(rules.bands.size(), 0.0f), count(rules.bands.size(), 0.0f);
    for (const std::uint32_t seed : {1337u, 7u, 42u}) {
        const WorldAnimals world = makeWorldAnimals(seed, db);
        const WorldAnimals again = makeWorldAnimals(seed, db);
        const WorldAnimals kept = worldAnimals(seed, db);
        REQUIRE(static_cast<int>(world.animals.size()) == expected);
        CHECK(world.spawn.x == worldSpawn(seed).x);
        std::set<std::string> names;
        std::set<int> bases;
        for (std::size_t i = 0; i < world.animals.size(); ++i) {
            const WorldAnimal& a = world.animals[i];
            CAPTURE(seed);
            CAPTURE(a.name);
            // The same seed, the same animals.
            CHECK(a.genome == again.animals[i].genome);
            CHECK(a.genome == kept.animals[i].genome);
            CHECK(a.name == again.animals[i].name);
            CHECK(a.index == static_cast<int>(i));
            CHECK(!a.name.empty());
            CHECK(names.insert(a.name).second);
            words.insert(db.genomeWord(a.genome));
            // It is its family in the simulation, never a farm animal, and of its band.
            const CreatureDef& def = db.species()[static_cast<std::size_t>(a.family)];
            CHECK(a.genome.family == def.key());
            CHECK(def.settlements != SettlementRule::Near);
            CHECK(def.animal != AnimalKind::None);
            CHECK(a.kind == def.animal);
            REQUIRE(a.band >= 0);
            REQUIRE(a.band < static_cast<int>(rules.bands.size()));
            CHECK(a.wild == rules.bands[static_cast<std::size_t>(a.band)].wild);
            if (i > 0) CHECK(a.band >= world.animals[i - 1].band);
            bases.insert(a.family);
            // A tame one leans toward its own kind: a bird stays a bird.
            REQUIRE(a.other >= 0);
            CHECK(a.other != a.family);
            if (a.wild < rules.mixFrom) CHECK(db.species()[static_cast<std::size_t>(a.other)].animal == a.kind);
            // Its body is its family's layout: the same bones, so it moves as its skeleton says.
            REQUIRE(validGenome(a.genome));
            const Genome base = baseGenome(def);
            checkLayout(a.genome, base, a.wild > 1.0f, a.wild > kCrossFrom ? &def : nullptr);
            // The strange ones have a third family in them; the others don't.
            CHECK((a.third >= 0) == (a.wild > 1.0f));
            if (a.third >= 0) CHECK(a.third != a.other);
            if (a.third >= 0) CHECK(a.third != a.family);
            odd[static_cast<std::size_t>(a.band)] += static_cast<float>(oddities(a.genome, base));
            far[static_cast<std::size_t>(a.band)] += buildDistance(base, a.genome);
            count[static_cast<std::size_t>(a.band)] += 1.0f;
            const Genome mesh = meshGenome(a.genome);
            const CreatureBuild b = buildCreature(mesh, db, {}, kCoarse);
            CHECK(b.mesh.vertices.size() > 200);
            // Legs that reach the ground, and a stride to walk with.
            CHECK(b.shape.legPairs == creatureShape(base).legPairs);
            CHECK(b.shape.boundsMin.y > -0.02f);
            CHECK(b.shape.boundsMin.y < 0.05f);
            if (b.shape.legPairs > 0) CHECK(b.shape.legLength > 0.02f);  // (a lizard's are short, out at its sides)
            CHECK(b.shape.stride > 0.05f);
            CHECK(std::isfinite(b.shape.stride));
            // A face: eyes that show.
            const float bulk = std::sqrt(b.shape.height * b.shape.length);
            CHECK(b.face.eyeHeight >= 0.98f * kEyeFloor * bulk);
            CHECK(std::fabs(lightness(b.face.eyeColor) - lightness(b.face.headColor)) >= 0.3f);
            CHECK(rayHit(b.mesh, b.face.eye + b.face.normal * 0.012f, b.face.normal) > 2.0f * b.face.eyeHeight);
            CHECK(facePitch(a.genome) <= kFaceUp + 2.0f);
            CHECK(facePitch(a.genome) >= -kFaceDown - 2.0f);
        }
        CHECK(bases.size() >= 6);  // most families have an animal somewhere
    }
    // The farther, the stranger: band by band more sets an animal apart from its family, and
    // the last band's are several times as odd as the first's.
    std::string gradient;
    for (std::size_t b = 0; b < rules.bands.size(); ++b) {
        REQUIRE(count[b] > 0.0f);
        odd[b] /= count[b], far[b] /= count[b];
        char text[96];
        std::snprintf(text, sizeof text, "  from %.0f m: %.1f oddities, %.1f levels a measure", static_cast<double>(rules.bands[b].from),
                      static_cast<double>(odd[b]), static_cast<double>(far[b]));
        gradient += text;
        if (b > 0) CHECK(odd[b] >= odd[b - 1] - 0.5f);  // (the first two are both tame: a handful of animals each)
    }
    MESSAGE("the world's animals, by band:" << gradient);
    CHECK(odd.front() < 2.0f);
    CHECK(odd.back() > 5.0f);
    CHECK(odd.back() > 3.0f * odd.front());
    CHECK(far.back() > 1.5f * far.front());
    // Another seed, other animals.
    CHECK(static_cast<int>(words.size()) == 3 * expected);
    // No bands, no animals.
    CHECK(makeWorldAnimals(1337, familiesOnlyDb()).animals.empty());
}

TEST_CASE("world animals: the wild grows stranger with the distance from the spawn") {
    const CreatureDb& db = gameDb();
    const CreatureDb& plain = familiesOnlyDb();
    REQUIRE(db.size() == plain.size());
    const WorldRules& rules = db.world();
    GroupCount close, away;
    int odd = 0, farMembers = 0;
    for (const std::uint32_t seed : {1337u, 7u, 42u}) {
        const WorldAnimals world = worldAnimals(seed, db);  // a copy: the other db's roster takes its place below
        const Vec2 farOff = world.spawn + Vec2{0.7f, 0.7f} * (rules.bands.back().from + 800.0f);
        for (const Vec2 around : {world.spawn, farOff}) {
            const bool isFar = around.x != world.spawn.x;
            const GroupCount count = countGroups(seed, db, around, isFar ? 5 : 3);
            GroupCount& sum = isFar ? away : close;
            sum.groups += count.groups, sum.own += count.own, sum.farm += count.farm, sum.farmOwn += count.farmOwn;
            // Cell by cell: the same groups in the same places with the same ids as without
            // the world's animals, and the families' own groups are untouched by them.
            const int cx = spawnCellOf(around.x), cz = spawnCellOf(around.y);
            for (int j = -2; j <= 2; ++j) {
                for (int i = -2; i <= 2; ++i) {
                    const std::vector<SpawnGroup> with = spawnGroupsInCell(seed, cx + i, cz + j, db);
                    const std::vector<SpawnGroup> again = spawnGroupsInCell(seed, cx + i, cz + j, db);
                    const std::vector<SpawnGroup> without = spawnGroupsInCell(seed, cx + i, cz + j, plain);
                    REQUIRE(with.size() == again.size());
                    for (const SpawnGroup& g : without) CHECK(g.animal == -1);
                    std::size_t w = 0;
                    for (const SpawnGroup& g : without) {
                        // (A group all of whose members found no place to stand isn't there.)
                        if (w >= with.size() || with[w].id != g.id) continue;
                        const SpawnGroup& mine = with[w++];
                        CHECK(mine.species == g.species);
                        CHECK(mine.home.x == g.home.x);
                        CHECK(mine.home.y == g.home.y);
                        CHECK(mine.animal == again[w - 1].animal);
                        REQUIRE(mine.members.size() == again[w - 1].members.size());
                        for (std::size_t m = 0; m < mine.members.size(); ++m) {
                            CHECK(mine.members[m].genome == again[w - 1].members[m].genome);
                            CHECK((mine.members[m].id >> 8) == (mine.id >> 8));  // its cell and attempt
                        }
                        if (mine.animal < 0 && !isFar) {
                            REQUIRE(mine.members.size() == g.members.size());
                            for (std::size_t m = 0; m < mine.members.size(); ++m) {
                                CHECK(mine.members[m].id == g.members[m].id);
                                CHECK(mine.members[m].genome == g.members[m].genome);
                                CHECK(mine.members[m].position.x == g.members[m].position.x);
                            }
                        }
                        if (mine.animal >= 0) {
                            // A herd of the same animal: its bones, and builds within a level or two.
                            const WorldAnimal& a = world.animals[static_cast<std::size_t>(mine.animal)];
                            CHECK(a.family == mine.species);
                            for (const SpawnMember& member : mine.members) {
                                ++farMembers;
                                // (The land's element on a winged one's wings is no other layout.)
                                bool same = true;
                                for (const Gene gene : layoutGenes()) same = same && (gene == Gene::WingElement || member.genome[gene] == a.genome[gene]);
                                if (!same) {
                                    ++odd;  // the far wilds' odd one out
                                    CHECK(isFar);
                                    continue;
                                }
                                CHECK(validGenome(member.genome));
                                CHECK(buildDistance(member.genome, a.genome) < 1.5f);
                            }
                        }
                    }
                    CHECK(w == with.size());
                }
            }
        }
    }
    MESSAGE("groups of the world's own animals: " << close.own << " of " << close.groups << " near the spawn, " << away.own << " of "
                                                   << away.groups << " far out; odd individuals far out: " << odd << " of " << farMembers);
    REQUIRE(close.groups > 20);
    REQUIRE(away.groups > 20);
    // Near the spawn most groups are the families themselves, with a few of the world's own.
    CHECK(close.own * 4 < close.groups);
    // Far out, the world's animals are common.
    CHECK(away.own * 3 > away.groups);
    CHECK(away.own * close.groups > 2 * close.own * away.groups);
    // Farm animals are always themselves.
    CHECK(close.farmOwn == 0);
    CHECK(away.farmOwn == 0);
    CHECK(odd * 10 < std::max(farMembers, 1));
}

TEST_CASE("world animals: the far wilds' odd ones are rare, whole and in their group's place") {
    const CreatureDb& db = gameDb();
    const CreatureDb& odd = oddWildsDb();
    REQUIRE(db.size() == odd.size());
    REQUIRE(odd.world().chaosShare == doctest::Approx(0.5f));
    REQUIRE(odd.world().chaosFrom == 0.0f);
    CHECK(db.world().chaosShare > 0.0f);
    CHECK(db.world().chaosShare < 0.1f);
    CHECK(db.world().chaosFrom >= db.world().bands.back().from);
    const std::uint32_t seed = 1337;
    const Vec2 spawn = worldSpawn(seed);
    const int cx = spawnCellOf(spawn.x), cz = spawnCellOf(spawn.y);
    int members = 0, odds = 0, built = 0;
    for (int j = -3; j <= 3; ++j) {
        for (int i = -3; i <= 3; ++i) {
            const std::vector<SpawnGroup> usual = spawnGroupsInCell(seed, cx + i, cz + j, db);
            const std::vector<SpawnGroup> wilds = spawnGroupsInCell(seed, cx + i, cz + j, odd);
            // The same groups of the same animals, each member where it stood.
            REQUIRE(usual.size() == wilds.size());
            for (std::size_t g = 0; g < usual.size(); ++g) {
                CHECK(usual[g].id == wilds[g].id);
                CHECK(usual[g].species == wilds[g].species);
                CHECK(usual[g].animal == wilds[g].animal);
                REQUIRE(usual[g].members.size() == wilds[g].members.size());
                const CreatureDef& def = db.species()[static_cast<std::size_t>(usual[g].species)];
                const bool may = def.animal != AnimalKind::None && def.settlements != SettlementRule::Near;
                for (std::size_t m = 0; m < usual[g].members.size(); ++m) {
                    const SpawnMember& a = usual[g].members[m];
                    const SpawnMember& b = wilds[g].members[m];
                    CHECK(a.id == b.id);
                    CHECK(a.position.x == b.position.x);
                    CHECK(a.position.y == b.position.y);
                    if (may) ++members;
                    if (a.genome == b.genome) continue;
                    // An odd one: only of the wild's animals; its family still, and a creature that builds with a face.
                    ++odds;
                    CHECK(may);
                    CHECK(b.genome.family == def.key());
                    REQUIRE(validGenome(b.genome));
                    if (built < 12) {
                        ++built;
                        const CreatureBuild build = buildCreature(meshGenome(b.genome), db, {}, kCoarse);
                        CHECK(build.mesh.vertices.size() > 100);
                        const float bulk = std::sqrt(build.shape.height * build.shape.length);
                        CHECK(build.face.eyeHeight >= 0.98f * kEyeFloor * bulk);
                    }
                }
            }
        }
    }
    MESSAGE("odd ones at a share of 0.5: " << odds << " of " << members);
    REQUIRE(members > 60);
    CHECK(odds * 10 > members * 3);
    CHECK(odds * 10 < members * 7);
}

TEST_CASE("world animals: the data's world block, and its bad lines") {
    const std::string animal = "creature a\n  spine 0.2x0.2 0.3 0.2x0.2\ncreature b\n  spine 0.2x0.2 0.3 0.2x0.2\n";
    const auto parsed = [&](const std::string& block, std::vector<std::string>& errors) {
        CreatureDb db;
        CreatureDb::parse(animal + block, db, errors);
        return db;
    };
    const auto errorsOf = [&](const std::string& block) {
        std::vector<std::string> errors;
        parsed(block, errors);
        return errors;
    };
    {
        std::vector<std::string> errors;
        const CreatureDb db = parsed("world\n  kind mammal a\n  kind bird b\n  band 900 0.8 2\n  band 0 0.3 1\n  share 0.2 0.6 1000\n"
                                     "  mix 0.5\n  chaos 4000 0.1\n",
                                     errors);
        for (const std::string& e : errors) MESSAGE(e);
        REQUIRE(errors.empty());
        CHECK(db.find("a")->animal == AnimalKind::Mammal);
        CHECK(db.find("b")->animal == AnimalKind::Bird);
        const WorldRules& w = db.world();
        REQUIRE(w.bands.size() == 2);
        CHECK(w.bands[0].from == 0.0f);  // in order of distance, however written
        CHECK(w.bands[0].animals == 1);
        CHECK(w.bands[1].from == 900.0f);
        CHECK(w.bands[1].wild == doctest::Approx(0.8f));
        CHECK(w.shareNear == doctest::Approx(0.2f));
        CHECK(w.shareFar == doctest::Approx(0.6f));
        CHECK(w.shareBy == doctest::Approx(1000.0f));
        CHECK(w.mixFrom == doctest::Approx(0.5f));
        CHECK(w.chaosFrom == doctest::Approx(4000.0f));
        CHECK(w.chaosShare == doctest::Approx(0.1f));
        CHECK(worldBandAt(w, 100.0f) == 0);
        CHECK(worldBandAt(w, 899.0f) == 0);
        CHECK(worldBandAt(w, 900.0f) == 1);
        // Three animals, each from one of the two families toward the other.
        const WorldAnimals world = makeWorldAnimals(5, db);
        REQUIRE(world.animals.size() == 3);
        for (const WorldAnimal& a : world.animals) {
            CHECK(a.other == 1 - a.family);
            CHECK(validGenome(a.genome));
        }
        // Another db is another roster, the same one the same.
        std::vector<std::string> more;
        const CreatureDb again = parsed("world\n  kind mammal a\n  band 0 0.3 2\n", more);
        CHECK(again.stamp() != db.stamp());
        CHECK(worldAnimals(5, db).animals.size() == 3);
        CHECK(worldAnimals(5, again).animals.size() == 2);
        CHECK(worldAnimals(5, db).animals.size() == 3);
    }
    // No block: no kinds, no bands, no animals.
    {
        std::vector<std::string> errors;
        const CreatureDb db = parsed("", errors);
        CHECK(errors.empty());
        CHECK(db.find("a")->animal == AnimalKind::None);
        CHECK(db.world().bands.empty());
        CHECK(makeWorldAnimals(5, db).animals.empty());
        CHECK(worldBandAt(db.world(), 100.0f) == -1);
    }
    // Kinds alone: nothing to base an animal's band on, so none.
    {
        std::vector<std::string> errors;
        const CreatureDb db = parsed("world\n  kind mammal a b\n", errors);
        CHECK(errors.empty());
        CHECK(makeWorldAnimals(5, db).animals.empty());
    }
    CHECK(errorsOf("world\n  kind fish a\n").size() == 1);
    CHECK(errorsOf("world\n  kind mammal\n").size() == 1);
    CHECK(errorsOf("world\n  kind mammal nobody\n").size() == 1);
    CHECK(errorsOf("world\n  kind mammal a\n  kind bird a\n").size() == 1);  // one kind each
    CHECK(errorsOf("world\n  band 0 0.4\n").size() == 1);
    CHECK(errorsOf("world\n  band 0 1.5 3\n").empty());  // past 1: strange
    CHECK(errorsOf("world\n  band 0 2.5 3\n").size() == 1);
    CHECK(errorsOf("world\n  recolor 1.5\n").size() == 1);
    CHECK(errorsOf("world\n  recolor 0.4\n").empty());
    CHECK(errorsOf("world\n  band -5 0.5 3\n").size() == 1);
    CHECK(errorsOf("world\n  share 0.1 2 1500\n").size() == 1);
    CHECK(errorsOf("world\n  mix\n").size() == 1);
    CHECK(errorsOf("world\n  chaos 6000\n").size() == 1);
    CHECK(errorsOf("world\n  bands 0 0.4 3\n").size() == 1);
    const std::vector<std::string> errors = errorsOf("world\n  kind mammal nobody\n");
    REQUIRE(errors.size() == 1);
    CHECK(errors[0].starts_with("line 6:"));
}

TEST_CASE("world animals: a name says what the animal is, and no kind of animal is the prism") {
    const CreatureDb& db = gameDb();
    // Every element brings its words.
    const std::span<const ElementDef> elements = db.elements();
    for (std::size_t e = 1; e < elements.size(); ++e) {
        CAPTURE(elements[e].id);
        CHECK(elements[e].names.size() >= 2);
    }
    const auto startsWithOneOf = [](const std::string& name, const std::vector<std::string>& words) {
        return std::any_of(words.begin(), words.end(), [&](const std::string& w) { return name.starts_with(w); });
    };
    const auto many = [](const ElementDef& e) { return e.from.size() > 2; };
    int elemental = 0, plain = 0, hybrids = 0, horned = 0, fleeced = 0, fanged = 0, scaled = 0, clawed = 0, coiled = 0, wingedReptiles = 0;
    for (std::uint32_t seed = 1; seed <= 60; ++seed) {
        const WorldAnimals world = makeWorldAnimals(seed, db);
        for (const WorldAnimal& a : world.animals) {
            CAPTURE(seed);
            CAPTURE(a.name);
            const Genome& g = a.genome;
            // No species is of an element made of more than two: the prism is bred, or one
            // creature's rare find.
            const int element = elementsOf(db, g).named;
            CAPTURE(db.element(element).id);
            CHECK_FALSE(many(db.element(element)));
            // Its first word is one of its element's, and only then an element's at all.
            if (element > 0) {
                ++elemental;
                if (!db.baseElement(element)) ++hybrids;
                CHECK(startsWithOneOf(a.name, db.element(element).names));
            } else {
                ++plain;
                for (std::size_t e = 1; e < elements.size(); ++e) CHECK_FALSE(startsWithOneOf(a.name, elements[e].names));
            }
            // Its second word is a part it has.
            const auto has = [&](CreaturePartKind part) { return g[partStyleGene(part)] != 0; };
            if (a.name.ends_with("horn")) {
                CHECK(has(CreaturePartKind::Horns));
                ++horned;
            }
            if (a.name.ends_with("fleece")) {
                CHECK(has(CreaturePartKind::Wool));
                ++fleeced;
            }
            if (a.name.ends_with("mane")) CHECK((has(CreaturePartKind::Mane) && !has(CreaturePartKind::Wool)));
            if (a.name.ends_with("crest")) CHECK(has(CreaturePartKind::Crest));
            // (Tusks or fangs, as its teeth are; a patterned coat only on fur and feathers, scales on a scaled one.)
            const bool fangs = g[Gene::Tusks] == static_cast<std::uint8_t>(TuskStyle::Fangs);
            const bool scales = g[Gene::Coat] == static_cast<std::uint8_t>(Coat::Scales);
            if (a.name.ends_with("tusk")) CHECK((has(CreaturePartKind::Tusks) && !fangs));
            if (a.name.ends_with("fang")) {
                CHECK(fangs);
                ++fanged;
            }
            if (a.name.ends_with("coat")) CHECK((has(CreaturePartKind::Spots) && !scales));
            if (a.name.ends_with("scale")) {
                CHECK(scales);
                ++scaled;
            }
            if (a.name.ends_with("wing")) CHECK(has(CreaturePartKind::Wings));
            if (a.name.ends_with("tail")) CHECK(g[Gene::TailBones] > 0);
            // A reptile's own words: claws on one with legs, coils on one without.
            if (a.name.ends_with("claw")) {
                CHECK(a.kind == AnimalKind::Reptile);
                CHECK(hasLimb(g, LimbKind::Leg));
                ++clawed;
            }
            if (a.name.ends_with("coil")) {
                CHECK(a.kind == AnimalKind::Reptile);
                CHECK_FALSE(hasLimb(g, LimbKind::Leg));
                ++coiled;
            }
            if (a.name.ends_with("basker")) CHECK(a.kind == AnimalKind::Reptile);
            if (a.kind == AnimalKind::Reptile && a.name.ends_with("wing")) {
                CHECK(wingedGenome(g));
                ++wingedReptiles;
            }
        }
    }
    // (The far bands still have their elements, hybrids among them, and the names their parts.)
    CHECK(elemental > 100);
    CHECK(hybrids > 20);
    CHECK(plain > elemental);
    CHECK(horned > 0);
    CHECK(fleeced > 0);
    CHECK(fanged > 0);
    CHECK(scaled > 0);
    CHECK(clawed > 0);
    CHECK(coiled > 0);
    CHECK(wingedReptiles > 0);

    // The same goes for whatever else is rolled: strays at any dial, and fully random creatures.
    int strayHybrids = 0, chaosHybrids = 0;
    for (int family = 0; family < static_cast<int>(db.size()); ++family) {
        for (std::uint32_t seed = 0; seed < 300; ++seed) {
            for (const float wild : {1.2f, 1.6f, 2.0f}) {
                const int element = elementsOf(db, randomGenome(db, family, seed, wild)).named;
                CHECK_FALSE(many(db.element(element)));
                if (element > 0 && !db.baseElement(element)) ++strayHybrids;
            }
        }
        for (std::uint32_t seed = 0; seed < 2000; ++seed) {
            const Genome g = chaosGenome(db, family, seed);
            REQUIRE(validGenome(g));
            const int element = elementsOf(db, g).named;
            CHECK_FALSE(many(db.element(element)));
            if (element > 0 && !db.baseElement(element)) ++chaosHybrids;
        }
    }
    CHECK(strayHybrids > 100);
    CHECK(chaosHybrids > 1000);
}

// --- reptiles, and dragons far out ------------------------------------------------------------------

namespace {

bool hasPart(const Genome& g, CreaturePartKind part) {
    return g[partStyleGene(part)] != 0;
}
bool fangedGenome(const Genome& g) {
    return g[Gene::Tusks] == static_cast<std::uint8_t>(TuskStyle::Fangs);
}
bool hornedAndTusked(const Genome& g) {
    return hasPart(g, CreaturePartKind::Horns) && hasPart(g, CreaturePartKind::Tusks);
}

}  // namespace

TEST_CASE("world animals: a family's range, what it keeps, and the families a band always has") {
    // Two families that live anywhere, a winged, horned and fanged one of the far country, a
    // farm animal and one without a kind.
    const std::string body = "  spine 0.2x0.2 0.3 0.2x0.2 0.3 0.16x0.16\n  legs at=0 length=0.15,0.15\n  legs at=1 length=0.15,0.15\n";
    const auto parsed = [&](const std::string& more, const std::string& bands, std::vector<std::string>& errors) {
        CreatureDb db;
        CreatureDb::parse("creature a\n" + body + "creature b\n" + body + "  feature ears round\ncreature far\n" + body +
                              "  wings at=1 length=0.2,0.3\n  feature wings bat\n  feature horns nubs\n  feature tusks fangs\n" + more +
                              "creature tame\n" + body + "  settlements near 60\ncreature loner\n" + body +
                              "world\n  kind reptile a far tame\n  kind mammal b\n  band 0 0.4 2\n  band 1000 1.6 4\n" + bands,
                          db, errors);
        return db;
    };
    const auto errorsOf = [&](const std::string& more, const std::string& bands = "") {
        std::vector<std::string> errors;
        parsed(more, bands, errors);
        return errors.size();
    };
    std::vector<std::string> errors;
    const CreatureDb db = parsed("  range 2000\n  keeps 0.75 tusks horns\n", "  band 2000 1.9 6 far\n", errors);
    for (const std::string& e : errors) MESSAGE(e);
    REQUIRE(errors.empty());
    const int a = db.indexOf("a"), far = db.indexOf("far");
    REQUIRE(a >= 0);
    REQUIRE(far >= 0);
    const CreatureDef& dragon = db.species()[static_cast<std::size_t>(far)];
    CHECK(dragon.rangeFrom == 2000.0f);
    CHECK(dragon.rangeTo == 0.0f);
    CHECK_FALSE(dragon.inRange(1999.0f));
    CHECK(dragon.inRange(2000.0f));
    CHECK(dragon.inRange(1e6f));
    CHECK(dragon.keeps == doctest::Approx(0.75f));
    CHECK(dragon.keptParts == ((1u << static_cast<unsigned>(CreaturePartKind::Tusks)) | (1u << static_cast<unsigned>(CreaturePartKind::Horns))));
    CHECK(db.find("a")->inRange(0.0f));
    CHECK(db.find("a")->keeps == 0.0f);
    CHECK(db.find("a")->keptParts == 0);
    const WorldRules& rules = db.world();
    REQUIRE(rules.bands.size() == 3);
    CHECK(rules.bands[0].always.empty());
    CHECK(rules.bands[1].always.empty());
    REQUIRE(rules.bands[2].always.size() == 1);
    CHECK(rules.bands[2].always[0] == far);
    // A range with an end.
    {
        std::vector<std::string> none;
        const CreatureDb ended = parsed("  range 100 500\n", "", none);
        CHECK(none.empty());
        const CreatureDef& def = *ended.find("far");
        CHECK_FALSE(def.inRange(99.0f));
        CHECK(def.inRange(100.0f));
        CHECK(def.inRange(499.0f));
        CHECK_FALSE(def.inRange(500.0f));
        // No band starts within it: nothing is based on it or leans toward it.
        for (const WorldAnimal& w : makeWorldAnimals(9, ended).animals) {
            CHECK(w.family != far);
            CHECK(w.other != far);
        }
    }

    // The rosters of many worlds.
    const Genome typical = baseGenome(dragon);
    REQUIRE(wingedGenome(typical));
    int wingedMammals = 0, grewWings = 0, dragons = 0;
    for (std::uint32_t seed = 1; seed <= 150; ++seed) {
        const WorldAnimals world = makeWorldAnimals(seed, db);
        REQUIRE(world.animals.size() == 12);
        int first = -1;
        for (const WorldAnimal& w : world.animals) {
            CAPTURE(seed);
            CAPTURE(w.name);
            const float from = rules.bands[static_cast<std::size_t>(w.band)].from;
            const bool winged = wingedGenome(w.genome);
            if (from < dragon.rangeFrom) {
                // The far family isn't there to be based on or leaned toward.
                CHECK(w.family != far);
                CHECK(w.other != far);
                CHECK(w.third != far);
                CHECK(w.from == 0.0f);
                if (w.kind == AnimalKind::Reptile) {
                    // Its kind's wings begin where its winged family lives: none here, however
                    // strange the band, nor horns and fangs together.
                    CHECK_FALSE(winged);
                    CHECK_FALSE(hasLimb(w.genome, LimbKind::Wing));
                    CHECK_FALSE(hornedAndTusked(w.genome));
                } else if (winged) {
                    ++wingedMammals;  // (another kind's strange ones grow them as ever)
                }
                continue;
            }
            if (first < 0) first = w.family;
            if (w.family == far) {
                // It keeps its wings (they are its bones), and its horns and fangs: no other
                // family's style, and about its own size (they vary a little with its build).
                ++dragons;
                CHECK(winged);
                for (const CreaturePartKind kept : {CreaturePartKind::Tusks, CreaturePartKind::Horns}) {
                    CHECK(w.genome[partStyleGene(kept)] == typical[partStyleGene(kept)]);
                    CHECK(std::abs(static_cast<int>(w.genome[partSizeGene(kept)]) - static_cast<int>(typical[partSizeGene(kept)])) <= 10);
                }
                CHECK(w.from == dragon.rangeFrom);
            } else if (winged && w.kind == AnimalKind::Reptile) {
                // One that grew wings lives where its kind's wings do.
                ++grewWings;
                CHECK(w.from == dragon.rangeFrom);
            }
        }
        // The band's first animal is of the family it names.
        CHECK(first == far);
    }
    CHECK(dragons >= 150);
    CHECK(wingedMammals > 0);
    CHECK(grewWings > 0);

    // Where a group lives decides, though bands run into each other: an animal is never met
    // nearer the spawn than it lives.
    const WorldAnimals world = makeWorldAnimals(3, db);
    int metFar = 0, metNear = 0;
    for (const float distance : {900.0f, 1750.0f, 1900.0f, 1999.0f, 2000.0f, 2100.0f, 2600.0f}) {
        for (std::uint32_t h = 0; h < 400; ++h) {
            for (const int family : {a, far}) {
                const int met = worldAnimalAt(world, db, family, world.spawn + Vec2{distance, 0.0f}, engine::hash32(h * 2U + 1U));
                if (met < 0) continue;
                const WorldAnimal& w = world.animals[static_cast<std::size_t>(met)];
                CAPTURE(distance);
                CAPTURE(w.name);
                CHECK(w.family == family);
                CHECK(w.from <= distance);
                if (distance < dragon.rangeFrom) {
                    CHECK_FALSE(wingedGenome(w.genome));
                    ++metNear;
                } else if (family == far) {
                    ++metFar;
                }
            }
        }
    }
    CHECK(metNear > 0);
    CHECK(metFar > 0);

    // Bad lines.
    CHECK(errorsOf("  range\n") == 1);
    CHECK(errorsOf("  range far\n") == 1);
    CHECK(errorsOf("  range -5\n") == 1);
    CHECK(errorsOf("  range 500 100\n") == 1);  // the end before the start
    CHECK(errorsOf("  range 100 x\n") == 1);
    CHECK(errorsOf("  range 100 200 300\n") == 1);
    CHECK(errorsOf("  range 100 200\n") == 0);
    CHECK(errorsOf("  keeps\n") == 1);
    CHECK(errorsOf("  keeps 1.5\n") == 1);
    CHECK(errorsOf("  keeps 0.5 toes\n") == 1);
    CHECK(errorsOf("  keeps 0.5 wings tusks\n") == 0);
    CHECK(errorsOf("", "  band 2000 1 2 a\n") == 0);
    CHECK(errorsOf("", "  band 2000 1 2 nobody\n") == 1);
    CHECK(errorsOf("", "  band 2000 1 2 loner\n") == 1);                // no kind: nothing is based on it
    CHECK(errorsOf("", "  band 2000 1 2 tame\n") == 1);                 // a farm animal stays itself
    CHECK(errorsOf("  range 2000\n", "  band 500 1 2 far\n") == 1);     // it doesn't live that near
    CHECK(errorsOf("", "  band 2000 1 1 a far\n") == 1);                // more families than animals
}

TEST_CASE("world animals: reptiles live from the spawn on, and what reads as a dragon only far out") {
    const CreatureDb& db = gameDb();
    const WorldRules& rules = db.world();
    const int drake = db.indexOf("drake"), lizard = db.indexOf("lizard"), snake = db.indexOf("snake");
    REQUIRE(drake >= 0);
    REQUIRE(lizard >= 0);
    REQUIRE(snake >= 0);
    const CreatureDef& dragon = db.species()[static_cast<std::size_t>(drake)];
    const float range = dragon.rangeFrom;
    REQUIRE(range >= 1000.0f);

    // The data. Three reptiles in scales with nostrils. Lizards and snakes live anywhere, have no
    // wings (not even as a rare find) and never horns and tusks together; the drake lives far
    // out, with bat wings, horns and fangs, and no blushing cheeks.
    for (const int f : {drake, lizard, snake}) {
        const CreatureDef& def = db.species()[static_cast<std::size_t>(f)];
        CAPTURE(def.id);
        CHECK(def.animal == AnimalKind::Reptile);
        CHECK(def.coat == Coat::Scales);
        const Genome typical = baseGenome(def);
        CHECK(typical[Gene::Nose] == static_cast<std::uint8_t>(NoseStyle::Nostrils));
        CHECK(typical[Gene::Coat] == static_cast<std::uint8_t>(Coat::Scales));
        if (f == drake) continue;
        CHECK(def.rangeFrom == 0.0f);
        CHECK_FALSE(def.fierce());
        CHECK_FALSE(hasLimb(typical, LimbKind::Wing));
        bool horns = false, tusks = false;
        for (const FamilyPart& p : def.parts) {
            CHECK(p.kind != CreaturePartKind::Wings);
            horns = horns || p.kind == CreaturePartKind::Horns;
            tusks = tusks || p.kind == CreaturePartKind::Tusks;
        }
        CHECK_FALSE((horns && tusks));
    }
    const Genome typical = baseGenome(dragon);
    CHECK(wingedGenome(typical));
    CHECK(typical[Gene::Wings] == static_cast<std::uint8_t>(WingStyle::Bat));
    CHECK(fangedGenome(typical));
    CHECK(hasPart(typical, CreaturePartKind::Horns));
    CHECK(dragon.fierce());
    CHECK(typical[Gene::Blush] == 0);
    // A band starts where the drake's range does, and every band from there on names it.
    REQUIRE(worldBandAt(rules, range) >= 1);
    CHECK(rules.bands[static_cast<std::size_t>(worldBandAt(rules, range))].from == range);
    for (const WorldBand& band : rules.bands) {
        const bool named = std::find(band.always.begin(), band.always.end(), drake) != band.always.end();
        CHECK(named == (band.from >= range));
    }

    // Over many worlds.
    const int worlds = 200;
    int atTheSpawn = 0, grewWings = 0, othersWinged = 0;
    for (std::uint32_t seed = 1; seed <= static_cast<std::uint32_t>(worlds); ++seed) {
        const WorldAnimals world = makeWorldAnimals(seed, db);
        std::set<int> nearFamilies;
        std::vector<int> dragonsIn(rules.bands.size(), 0);
        bool first = false;
        for (const WorldAnimal& a : world.animals) {
            CAPTURE(seed);
            CAPTURE(a.name);
            const float from = rules.bands[static_cast<std::size_t>(a.band)].from;
            const bool winged = wingedGenome(a.genome);
            if (a.kind != AnimalKind::Reptile) {
                if (winged) ++othersWinged;  // (other kinds' far animals grow wings as ever)
                continue;
            }
            if (from < range) {
                // Nearer than the drake lives: a lizard's or a snake's animal, without wings and
                // without the drake's horns-and-fangs look, living from the spawn on.
                CHECK(a.family != drake);
                CHECK(a.other != drake);
                CHECK(a.third != drake);
                CHECK_FALSE(winged);
                CHECK_FALSE(hasLimb(a.genome, LimbKind::Wing));
                CHECK_FALSE(hornedAndTusked(a.genome));
                CHECK(a.from == 0.0f);
                nearFamilies.insert(a.family);
                first = first || a.band == 0;
                continue;
            }
            if (winged) CHECK(a.from >= range);
            if (a.family == drake) {
                // The world's own dragon: winged and fanged, whatever it leans toward.
                CHECK(winged);
                CHECK(fangedGenome(a.genome));
                CHECK(a.from == range);
            } else if (winged) {
                ++grewWings;
            }
            if (winged && fangedGenome(a.genome)) ++dragonsIn[static_cast<std::size_t>(a.band)];
        }
        // Every roster has a lizard's and a snake's animal before the drake's range...
        CHECK(nearFamilies.count(lizard) == 1);
        CHECK(nearFamilies.count(snake) == 1);
        // ...and from that range on, every band has at least one winged, fanged reptile.
        for (std::size_t b = 0; b < rules.bands.size(); ++b) {
            CAPTURE(seed);
            CAPTURE(rules.bands[b].from);
            if (rules.bands[b].from >= range) CHECK(dragonsIn[b] >= 1);
        }
        if (first) ++atTheSpawn;
    }
    MESSAGE("of " << worlds << " worlds, " << atTheSpawn << " have a reptile of their own in the nearest band; far out " << grewWings
                  << " lizards' and snakes' animals grew wings, and " << othersWinged << " other animals");
    // A reptile of the world's own may live right at the spawn: in many worlds one does.
    CHECK(atTheSpawn * 3 > worlds);
    CHECK(atTheSpawn < worlds);
    CHECK(othersWinged > 0);

    // In the world itself: no group of drakes nearer the spawn than their range, no winged
    // reptile there at all, and the nearest drakes are winged and fanged.
    int nearReptiles = 0;
    for (const std::uint32_t seed : {1337u, 42u}) {
        const Vec2 spawn = worldSpawn(seed);
        const auto check = [&](int cx, int cz) {
            for (const SpawnGroup& g : spawnGroupsInCell(seed, cx, cz, db)) {
                const CreatureDef& def = db.species()[static_cast<std::size_t>(g.species)];
                if (def.animal != AnimalKind::Reptile) continue;
                const float distance = engine::length(g.home - spawn);
                CAPTURE(seed);
                CAPTURE(def.id);
                CAPTURE(distance);
                if (g.species == drake) CHECK(distance >= range);
                if (distance < range) ++nearReptiles;
                for (const SpawnMember& m : g.members) {
                    if (distance < range) {
                        CHECK_FALSE(wingedGenome(m.genome));
                    } else if (g.species == drake && g.animal < 0) {
                        CHECK(wingedGenome(m.genome));
                        CHECK(fangedGenome(m.genome));
                    }
                }
            }
        };
        // Around the spawn, and four strips out across where the drake's range begins.
        const int sx = spawnCellOf(spawn.x), sz = spawnCellOf(spawn.y);
        for (int j = -4; j <= 4; ++j) {
            for (int i = -4; i <= 4; ++i) check(sx + i, sz + j);
        }
        const int lo = static_cast<int>((range - 500.0f) / kSpawnCell), hi = static_cast<int>((range + 500.0f) / kSpawnCell);
        for (int step = lo; step <= hi; ++step) {
            check(sx + step, sz), check(sx - step, sz), check(sx, sz + step), check(sx, sz - step);
        }
        // The nearest drakes (what --spawn-near-creature drake finds).
        const std::optional<SpawnGroup> found = nearestSpawnGroup(seed, spawn, db, drake, 8000.0f);
        REQUIRE(found);
        CHECK(found->species == drake);
        CHECK(engine::length(found->home - spawn) >= range);
        for (const SpawnMember& m : found->members) {
            CHECK(wingedGenome(m.genome));
            CHECK(fangedGenome(m.genome));
        }
    }
    CHECK(nearReptiles > 0);  // (lizards and snakes do live near the spawn)
}

// --- the fearsome parts ------------------------------------------------------------------------------

namespace {

// The game's data without the wild's fierceness: its world as it was before the fearsome genes.
const CreatureDb& tameDb() {
    static const CreatureDb parsed = [] {
        CreatureDb out;
        std::vector<std::string> errors;
        std::string text = engine::readTextFile(RPGLITE_ASSET_DIR "/data/creatures.txt").value_or("");
        std::erase(text, '\r');  // a checkout may have turned the line ends
        const std::size_t from = text.find("\n  fierce ");
        if (from != std::string::npos) text.erase(from, text.find('\n', from + 1) - from);
        CreatureDb::parse(text, out, errors);
        return out;
    }();
    return parsed;
}

// Whether a genome has none of the fearsome parts: the creature its older genes alone make.
bool tame(const Genome& g) {
    for (std::size_t i = kBaseGenes; i < kGeneCount; ++i) {
        if (g.genes[i] != 0) return false;
    }
    return true;
}
// Whether two genomes are the same creature in every gene older than the fearsome ones.
bool sameOldGenes(const Genome& a, const Genome& b) {
    return a.family == b.family && std::equal(a.genes.begin(), a.genes.begin() + static_cast<std::ptrdiff_t>(kBaseGenes), b.genes.begin());
}
// The fearsome genes the wild may show (creature_genes.h): every other one is a great form's.
bool wildGene(Gene gene) {
    return gene == Gene::Fierce || gene == Gene::Claws || gene == Gene::Crown || gene == Gene::Teeth;
}

// A build's surface: its skin and the parts on it, without what is only painted on (eyes,
// marks: they lie on the skin and carry no ink).
float meshArea(const CreatureBuild& b) {
    float sum = 0.0f;
    const auto& idx = b.mesh.indices;
    for (std::size_t i = 0; i + 2 < idx.size(); i += 3) {
        if (b.mesh.vertices[idx[i]].flags & engine::kVertexNoOutline) continue;
        const Vec3 a = b.mesh.vertices[idx[i]].position;
        sum += 0.5f * engine::length(engine::cross(b.mesh.vertices[idx[i + 1]].position - a, b.mesh.vertices[idx[i + 2]].position - a));
    }
    return sum;
}

// How much of a fierce eye shows of the eye it narrows: lower, and under its brow.
float fierceShown(float fierce) {
    return engine::lerp(1.0f, kFierceLow, fierce) * (1.0f - 0.5f * (kBrowIn + kBrowOut) * fierce);
}

// The face rules on a built creature, fierce or not: its eyes exist, what shows of them is big
// enough against the whole creature (as far as its skull has room), in a color that shows on
// the head, and nothing lies over them: not a brow, a horn or a spike, seen straight on or
// from a little above (where the game's camera is).
void checkFace(const Genome& g, const CreatureBuild& b, float& smallest) {
    const CreatureFace& face = b.face;
    CHECK(face.eyeWidth > 0.0f);
    CHECK(face.eye.x > 0.0f);
    CHECK(face.normal.x > 0.0f);
    const float bulk = std::sqrt(b.shape.height * b.shape.length);
    const Skeleton sk = buildSkeleton(skeletonOf(g));
    const float room = 0.27f * 1.7f * std::min(sk.skullWidth, std::max(sk.skullLength, sk.skullHeight)) * fierceShown(g.value(Gene::Fierce));
    CHECK(face.eyeHeight >= 0.98f * std::min(kEyeFloor * bulk, room));
    smallest = std::min(smallest, face.eyeHeight / bulk);
    CHECK(std::fabs(lightness(face.eyeColor) - lightness(face.headColor)) >= 0.3f);
    const Vec3 from = face.eye + face.normal * 0.012f;
    CHECK(rayHit(b.mesh, from, face.normal) > 2.0f * face.eyeHeight);
    CHECK(rayHit(b.mesh, from, engine::normalize(face.normal + Vec3{0.0f, 0.35f, 0.0f})) > 2.0f * face.eyeHeight);
}

// A built creature stands, fits the rig, faces out and moves through every pose, a roar too.
void checkSound(const Genome& g, const CreatureBuild& b) {
    checkStands(b);
    checkAnimates(b);
    CHECK(inwardShare(b) < 0.01f);
    CHECK(sameBones(creatureShape(g), b.shape));
    CHECK(creatureShape(g).jawBone == b.shape.jawBone);
    engine::Pose pose;
    CreatureMotion roar;
    roar.roar = 1.0f, roar.time = 0.3f;
    animateCreature(b.shape, b.rig, roar, pose);
    bool finite = pose.rotation.size() == b.rig.size();
    for (const Vec3& r : pose.rotation) finite = finite && std::isfinite(r.x + r.y + r.z);
    CHECK(finite);
}

}  // namespace

TEST_CASE("fearsome: the new genes come last, read as none, and have their names") {
    const std::vector<std::pair<Gene, const char*>> expected = {
        {Gene::Fierce, "fierce"},       {Gene::Teeth, "teeth"},          {Gene::Crown, "crown"},          {Gene::ChinSpikes, "chin_spikes"},
        {sprawlGene(0), "limb1_sprawl"}, {sprawlGene(1), "limb2_sprawl"}, {sprawlGene(2), "limb3_sprawl"}, {Gene::Claws, "claws"},
        {Gene::WingCarry, "wing_carry"}, {Gene::WingSkin, "wing_skin"},   {Gene::Plates, "plates"},        {Gene::SpineRun, "spine_run"},
        {Gene::TailTip, "tail_tip"},     {Gene::TailTipSize, "tail_tip_size"}};
    REQUIRE(kMaxLimbPairs == 3);
    REQUIRE(expected.size() == kGeneCount - kBaseGenes);
    for (std::size_t i = 0; i < expected.size(); ++i) {
        const Gene gene = expected[i].first;
        const std::string_view name = expected[i].second;
        INFO(name);
        // In this order, after every gene there was before them.
        CHECK(static_cast<std::size_t>(gene) == kBaseGenes + i);
        const GeneInfo& info = geneInfo(gene);
        CHECK(info.name == name);
        const std::optional<Gene> named = geneNamed(name);
        REQUIRE(named);
        CHECK(*named == gene);
        // None of it at level 0, which is what a word without the gene reads as.
        CHECK(info.neutral == 0);
        if (gene == Gene::WingSkin || gene == Gene::TailTip) {
            CHECK(info.kind == GeneKind::Choice);
            continue;
        }
        // From nothing to all of it in even steps: a level or two is a small change anywhere.
        CHECK(info.kind == GeneKind::Scalar);
        CHECK(info.max == 63);
        CHECK(geneValue(gene, 0) == 0.0f);
        CHECK(geneValue(gene, 63) == doctest::Approx(1.0f));
        for (int level = 1; level <= 63; ++level) CHECK(geneValue(gene, level) - geneValue(gene, level - 1) == doctest::Approx(1.0f / 63.0f));
    }
    CHECK(geneInfo(Gene::TailTip).max == kTailTipStyles - 1);
    CHECK(geneInfo(Gene::WingSkin).max == static_cast<int>(Pal::Count));  // none, or a palette entry + 1

    // Nothing the data's families are has any: a plain genome, and every family's typical creature.
    const CreatureDb& db = gameDb();
    CHECK(tame(Genome{}));
    for (const CreatureDef& def : db.species()) {
        INFO(def.id);
        const Genome g = baseGenome(def);
        CHECK(tame(g));
        CHECK(encodeGenes(g).size() == kBaseGenes);
        const CreatureForm form = formOf(g);
        CHECK(form.fierce == 0.0f);
        CHECK(form.teeth == 0.0f);
        CHECK(form.crown == 0.0f);
        CHECK(form.chinSpikes == 0.0f);
        CHECK(form.claws == 0.0f);
        CHECK(form.plates == 0.0f);
        CHECK(form.spineRun == 0.0f);
        CHECK(form.wingSkin == 0);
        CHECK(form.tailTip == TailTipStyle::None);
        CHECK(form.tailTipSize == 0.0f);
        for (const LimbPlan& l : form.skeleton.limb) {
            CHECK(l.sprawl == 0.0f);
            CHECK(l.carry == 0.0f);
        }
        CHECK(creatureShape(g).jawBone == -1);
    }

    // Set, the form reads them: a leg's sprawl is its pair's, a wing's carry the wings'.
    const CreatureDef* drake = db.find("drake");
    REQUIRE(drake);
    Genome g = baseGenome(*drake);
    g[Gene::Fierce] = 63, g[Gene::Teeth] = 21, g[Gene::Claws] = 42;
    g[sprawlGene(0)] = 0, g[sprawlGene(1)] = 21, g[sprawlGene(2)] = 63;  // (the third pair are its wings)
    g[Gene::WingCarry] = 63;
    g[Gene::WingSkin] = static_cast<std::uint8_t>(static_cast<int>(Pal::Violet) + 1);
    g[Gene::TailTip] = static_cast<std::uint8_t>(TailTipStyle::Club), g[Gene::TailTipSize] = 42;
    REQUIRE(validGenome(g));
    const CreatureForm form = formOf(g);
    CHECK(form.fierce == doctest::Approx(1.0f));
    CHECK(form.teeth == doctest::Approx(1.0f / 3.0f));
    CHECK(form.claws == doctest::Approx(2.0f / 3.0f));
    REQUIRE(form.skeleton.limbs == 3);
    REQUIRE(form.skeleton.limb[2].kind == LimbKind::Wing);
    CHECK(form.skeleton.limb[0].sprawl == 0.0f);
    CHECK(form.skeleton.limb[1].sprawl == doctest::Approx(1.0f / 3.0f));
    CHECK(form.skeleton.limb[2].sprawl == 0.0f);  // wings don't sprawl
    CHECK(form.skeleton.limb[2].carry == doctest::Approx(1.0f));
    CHECK(form.skeleton.limb[1].carry == 0.0f);  // legs aren't carried
    CHECK(form.wingSkin == static_cast<int>(Pal::Violet) + 1);
    CHECK(form.tailTip == TailTipStyle::Club);
    CHECK(form.tailTipSize == doctest::Approx(2.0f / 3.0f));
    g[Gene::TailTip] = 0;
    CHECK(formOf(g).tailTipSize == 0.0f);  // no part, no size
    // A skeleton's plan carries the sprawl and the carry back into the genes.
    Genome again = baseGenome(*drake);
    setSkeleton(again, form.skeleton);
    CHECK(again[sprawlGene(1)] == 21);
    CHECK(again[Gene::WingCarry] == 63);

    // The mesh genome keeps them, for they show (rounded like every measure), and leaves out
    // those of what a body doesn't have: no jaws without a muzzle, no claws without limbs, no
    // sprawl but a leg's, no carry or skin without wings, no tail tip without a tail.
    g[Gene::TailTip] = static_cast<std::uint8_t>(TailTipStyle::Club);
    const Genome shown = meshGenome(g);
    for (const Gene gene : {Gene::Fierce, Gene::Teeth, Gene::Claws, sprawlGene(1), Gene::WingCarry, Gene::TailTipSize}) {
        CHECK(std::abs(static_cast<int>(shown[gene]) - static_cast<int>(g[gene])) <= 1);
    }
    CHECK(shown[sprawlGene(2)] == 0);
    CHECK(shown[Gene::WingSkin] == g[Gene::WingSkin]);
    CHECK(shown[Gene::TailTip] == g[Gene::TailTip]);
    Genome blob = bare(Body::Blob);
    for (std::size_t i = kBaseGenes; i < kGeneCount; ++i) blob.genes[i] = std::min<std::uint8_t>(geneInfo(static_cast<Gene>(i)).max, 40);
    REQUIRE(validGenome(blob));
    const Genome round = meshGenome(blob);
    for (const Gene gene : {Gene::Teeth, Gene::Claws, sprawlGene(0), sprawlGene(1), sprawlGene(2), Gene::WingCarry, Gene::WingSkin, Gene::TailTip,
                            Gene::TailTipSize}) {
        INFO(geneInfo(gene).name);
        CHECK(round[gene] == 0);
    }
    CHECK(round[Gene::Fierce] == 40);  // (a blob glares too)
}

TEST_CASE("fearsome: words write the new genes only when set, and @gene sets one by name") {
    const CreatureDb& db = gameDb();
    const CreatureDef* drake = db.find("drake");
    REQUIRE(drake);
    const Genome typical = baseGenome(*drake);
    // A creature without them has the word it always had, and that word reads as it always did.
    const std::string old = db.genomeWord(typical);
    CHECK(old.size() == std::string("drake.").size() + kBaseGenes);
    const std::optional<Genome> read = db.parseGenome(old);
    REQUIRE(read);
    CHECK(*read == typical);
    CHECK(tame(*read));
    // Set, the word runs on to the last one that isn't none, and reads back.
    Genome g = typical;
    g[Gene::Claws] = 20;
    const std::string longer = encodeGenes(g);
    CHECK(longer.size() == static_cast<std::size_t>(Gene::Claws) + 1);
    CHECK(longer.substr(0, kBaseGenes) == encodeGenes(typical));
    std::optional<Genome> back = db.parseGenome(db.genomeWord(g));
    REQUIRE(back);
    CHECK(*back == g);
    g[Gene::TailTipSize] = 63, g[Gene::TailTip] = 2, g[Gene::Fierce] = 1;
    CHECK(encodeGenes(g).size() == kGeneCount);
    back = db.parseGenome(db.genomeWord(g));
    REQUIRE(back);
    CHECK(*back == g);

    // By name: a level, or a value on the gene's own scale; several in turn; after a word,
    // before an element.
    const std::optional<Genome> set = db.parseGenome("drake@fierce=40");
    REQUIRE(set);
    CHECK((*set)[Gene::Fierce] == 40);
    CHECK(sameOldGenes(*set, typical));
    const std::optional<Genome> several = db.parseGenome("drake@limb2_sprawl=63@wing_carry=30@tail_tip=2@tail_tip_size=50");
    REQUIRE(several);
    CHECK((*several)[sprawlGene(1)] == 63);
    CHECK((*several)[Gene::WingCarry] == 30);
    CHECK((*several)[Gene::TailTip] == 2);
    CHECK((*several)[Gene::TailTipSize] == 50);
    CHECK((*several)[Gene::Fierce] == 0);
    const std::optional<Genome> valued = db.parseGenome("drake@claws~0.5@teeth~2@plates~0");
    REQUIRE(valued);
    CHECK((*valued)[Gene::Claws] == geneLevel(Gene::Claws, 0.5f));
    CHECK((*valued)[Gene::Teeth] == 63);  // (clamped to the scale)
    CHECK((*valued)[Gene::Plates] == 0);
    const std::optional<Genome> mixed = db.parseGenome(old + "@crown=21:fire");
    REQUIRE(mixed);
    CHECK((*mixed)[Gene::Crown] == 21);
    CHECK(elementsOf(db, *mixed).named == db.elementIndex("fire"));
    // The older genes take it too.
    const std::optional<Genome> big = db.parseGenome("drake@size~1.5");
    REQUIRE(big);
    CHECK(big->value(Gene::Size) == doctest::Approx(1.5f).epsilon(0.03));
    CHECK(tame(*big));
    // What doesn't set a gene says so.
    for (const char* bad : {"drake@fierce=64", "drake@fierce=", "drake@fierce", "drake@=3", "drake@nonsense=3", "drake@tail_tip=4",
                            "drake@tail_tip~0.5", "drake@fierce=-1", "drake@fierce=4x", "drake@fierce~much"}) {
        INFO(std::string(bad));
        std::string error;
        CHECK_FALSE(db.parseGenome(bad, &error));
        CHECK(error.find('@') != std::string::npos);
    }
}

TEST_CASE("fearsome: the data's fierce and menace lines") {
    const std::string body = "\n  spine 0.2x0.2 0.3 0.2x0.2\n";
    const std::string animals = "creature hunter" + body + "  temper aggressive\ncreature fighter" + body + "  temper neutral\ncreature shy" + body +
                                "  temper skittish\ncreature mild" + body + "  temper passive\ncreature farmed" + body +
                                "  temper aggressive\n  settlements near 30 hut\ncreature told" + body + "  temper passive\n  menace 0.7\n";
    const auto parsed = [&](const std::string& block, std::vector<std::string>& errors) {
        CreatureDb db;
        CreatureDb::parse(animals + block, db, errors);
        return db;
    };
    const auto errorsOf = [&](const std::string& block) {
        std::vector<std::string> errors;
        parsed(block, errors);
        return errors;
    };
    {
        std::vector<std::string> errors;
        const CreatureDb db = parsed("world\n  band 0 0.3 1\n  band 1000 0.6 1\n  band 3000 1 1\n  fierce 0 0.4 0.5\n", errors);
        for (const std::string& e : errors) MESSAGE(e);
        REQUIRE(errors.empty());
        // How much of it a family shows: what its line says, else by what it is.
        CHECK(db.find("hunter")->menaceShare() == 1.0f);
        CHECK(db.find("fighter")->menaceShare() == doctest::Approx(0.8f));
        CHECK(db.find("shy")->menaceShare() == doctest::Approx(0.3f));
        CHECK(db.find("mild")->menaceShare() == doctest::Approx(0.2f));
        CHECK(db.find("farmed")->menaceShare() == 0.0f);  // farm animals stay themselves
        CHECK(db.find("told")->menaceShare() == doctest::Approx(0.7f));
        // The wild's fierceness: its value where each band starts, straight lines between,
        // level past the last.
        const WorldRules& w = db.world();
        REQUIRE(w.fierce.size() == 3);
        CHECK(w.fierceAt(-50.0f) == 0.0f);
        CHECK(w.fierceAt(0.0f) == 0.0f);
        CHECK(w.fierceAt(500.0f) == doctest::Approx(0.2f));
        CHECK(w.fierceAt(1000.0f) == doctest::Approx(0.4f));
        CHECK(w.fierceAt(2000.0f) == doctest::Approx(0.45f));
        CHECK(w.fierceAt(3000.0f) == doctest::Approx(0.5f));
        CHECK(w.fierceAt(90000.0f) == doctest::Approx(0.5f));
        float before = 0.0f;
        for (int d = 0; d <= 4000; d += 25) {
            const float at = w.fierceAt(static_cast<float>(d));
            CHECK(at >= before);
            CHECK(at - before < 0.011f);  // no steps
            before = at;
        }
    }
    {
        // Fewer values than bands: level from the last one given. More: the rest mean nothing.
        std::vector<std::string> errors;
        const CreatureDb few = parsed("world\n  band 0 0.3 1\n  band 1000 0.6 1\n  band 3000 1 1\n  fierce 0 0.3\n", errors);
        CHECK(few.world().fierceAt(500.0f) == doctest::Approx(0.15f));
        CHECK(few.world().fierceAt(2500.0f) == doctest::Approx(0.3f));
        const CreatureDb many = parsed("world\n  band 0 0.3 1\n  band 1000 0.6 1\n  fierce 0 0.3 0.9 1\n", errors);
        CHECK(many.world().fierceAt(5000.0f) == doctest::Approx(0.3f));
        // No line, or no bands: the wild is nowhere fierce.
        const CreatureDb none = parsed("world\n  band 0 0.3 1\n  band 1000 0.6 1\n", errors);
        CHECK(none.world().fierce.empty());
        CHECK(none.world().fierceAt(5000.0f) == 0.0f);
        const CreatureDb bare = parsed("", errors);
        CHECK(bare.world().fierceAt(5000.0f) == 0.0f);
        CHECK(errors.empty());
    }
    CHECK(errorsOf("world\n  fierce\n").size() == 1);
    CHECK(errorsOf("world\n  fierce 0 1.5\n").size() == 1);
    CHECK(errorsOf("world\n  fierce 0 lots\n").size() == 1);
    CHECK(errorsOf("world\n  fierce 0 -0.1\n").size() == 1);
    CHECK(errorsOf("creature x" + body + "  menace 2\n").size() == 1);
    CHECK(errorsOf("creature x" + body + "  menace\n").size() == 1);
    CHECK(errorsOf("creature x" + body + "  menace 0.5 1\n").size() == 1);
    CHECK(errorsOf("creature x" + body + "  menace 0.5\n").empty());

    // The game's: nothing in the whole first band, then more band by band, to about the middle
    // of the genes' range far out (the top half is a final evolution's).
    const CreatureDb& db = gameDb();
    const WorldRules& w = db.world();
    REQUIRE(w.bands.size() >= 3);
    REQUIRE(w.fierce.size() == w.bands.size());
    CHECK(w.fierce[0] == 0.0f);
    CHECK(w.fierce[1] == 0.0f);
    CHECK(w.fierceAt(w.bands[1].from) == 0.0f);
    CHECK(w.fierceAt(0.5f * w.bands[1].from) == 0.0f);
    for (std::size_t i = 2; i < w.fierce.size(); ++i) CHECK(w.fierce[i] > w.fierce[i - 1]);
    CHECK(w.fierce.back() >= 0.4f);
    CHECK(w.fierce.back() <= 0.5f);
    CHECK(w.fierceAt(w.bands.back().from + 20000.0f) == w.fierce.back());
    for (const CreatureDef& def : db.species()) {
        INFO(def.id);
        const float share = def.menaceShare();
        CHECK(share >= 0.0f);
        CHECK(share <= 1.0f);
        if (def.settlements == SettlementRule::Near) CHECK(share == 0.0f);
        // Hunters and those that fight back the most, the rest a touch.
        if (def.settlements != SettlementRule::Near && def.menace < 0.0f) {
            CHECK((share >= 0.8f) == (def.temper == Temper::Aggressive || def.temper == Temper::Neutral));
        }
    }
    for (const char* id : {"wolf", "boar", "snake", "drake", "slime", "shroomling"}) CHECK(db.find(id)->menaceShare() >= 0.8f);
    for (const char* id : {"sheep", "rabbit", "deer", "goat", "duck", "lizard"}) CHECK(db.find(id)->menaceShare() <= 0.3f);
    for (const char* id : {"chicken", "cow"}) CHECK(db.find(id)->menaceShare() == 0.0f);
}

TEST_CASE("fearsome: the wild is as it was but for the new genes, and those only past the first band") {
    const CreatureDb& db = gameDb();
    const CreatureDb& was = tameDb();
    REQUIRE(db.size() == was.size());
    REQUIRE(was.world().fierce.empty());
    REQUIRE(was.world().bands.size() == db.world().bands.size());
    REQUIRE(db.world().bands.size() >= 2);
    const float firstBand = db.world().bands[1].from;
    int members = 0, nearMembers = 0, farMembers = 0, fierceFar = 0, farm = 0, own = 0;
    float most = 0.0f;
    std::array<int, 4> shown{};  // far ones with a fierce face, claws, more horns, teeth
    for (const std::uint32_t seed : {1337u, 42u, 7u}) {
        const Vec2 spawn = worldSpawn(seed);
        // The cells round the spawn, and patches along three directions out to 8 km.
        std::vector<std::pair<int, int>> cells;
        const int sx = spawnCellOf(spawn.x), sz = spawnCellOf(spawn.y);
        for (int j = -6; j <= 6; ++j) {
            for (int i = -6; i <= 6; ++i) cells.push_back({sx + i, sz + j});
        }
        for (const Vec2 dir : {Vec2{1.0f, 0.0f}, Vec2{0.0f, 1.0f}, Vec2{-0.7f, -0.7f}}) {
            for (const float out : {1000.0f, 1500.0f, 2400.0f, 3200.0f, 5500.0f, 8000.0f}) {
                const Vec2 at = spawn + dir * out;
                for (int j = -1; j <= 1; ++j) {
                    for (int i = -1; i <= 1; ++i) cells.push_back({spawnCellOf(at.x) + i, spawnCellOf(at.y) + j});
                }
            }
        }
        // (One data's world at a time: worldAnimals keeps the last roster asked for.)
        std::vector<std::vector<SpawnGroup>> now, then;
        for (const auto& [cx, cz] : cells) now.push_back(spawnGroupsInCell(seed, cx, cz, db));
        for (const auto& [cx, cz] : cells) then.push_back(spawnGroupsInCell(seed, cx, cz, was));
        for (std::size_t c = 0; c < cells.size(); ++c) {
            CAPTURE(seed);
            CAPTURE(cells[c].first);
            CAPTURE(cells[c].second);
            // Who spawns where: the same groups of the same families and animals, in the same places.
            REQUIRE(now[c].size() == then[c].size());
            for (std::size_t k = 0; k < now[c].size(); ++k) {
                const SpawnGroup& g = now[c][k];
                const SpawnGroup& t = then[c][k];
                CHECK(g.id == t.id);
                CHECK(g.species == t.species);
                CHECK(g.animal == t.animal);
                CHECK(g.home.x == t.home.x);
                CHECK(g.home.y == t.home.y);
                CHECK(g.roam == t.roam);
                REQUIRE(g.members.size() == t.members.size());
                const CreatureDef& def = db.species()[static_cast<std::size_t>(g.species)];
                const float fromSpawn = engine::length(g.home - spawn);
                for (std::size_t m = 0; m < g.members.size(); ++m) {
                    const SpawnMember& a = g.members[m];
                    const SpawnMember& b = t.members[m];
                    ++members;
                    // The same creature in the same spot, in every gene it had before.
                    CHECK(a.id == b.id);
                    CHECK(a.position.x == b.position.x);
                    CHECK(a.position.y == b.position.y);
                    CHECK(a.yaw == b.yaw);
                    CHECK(sameOldGenes(a.genome, b.genome));
                    CHECK(tame(b.genome));
                    CHECK(validGenome(a.genome));
                    if (g.animal >= 0) ++own;
                    // Near the spawn, and on farms anywhere: exactly the creature it was.
                    if (fromSpawn < firstBand) {
                        ++nearMembers;
                        CHECK(a.genome == b.genome);
                        continue;
                    }
                    if (def.settlements == SettlementRule::Near) {
                        ++farm;
                        CHECK(a.genome == b.genome);
                        continue;
                    }
                    ++farMembers;
                    if (!tame(a.genome)) ++fierceFar;
                    // Farther out only the wild's parts, each to about the middle of its range
                    // at most; the rest are a final evolution's.
                    for (std::size_t i = kBaseGenes; i < kGeneCount; ++i) {
                        const Gene gene = static_cast<Gene>(i);
                        if (!wildGene(gene)) {
                            INFO(geneInfo(gene).name);
                            CHECK(a.genome.genes[i] == 0);
                        }
                    }
                    const float fierce = a.genome.value(Gene::Fierce), claws = a.genome.value(Gene::Claws);
                    most = std::max({most, fierce, claws});
                    CHECK(fierce <= 0.6f);
                    CHECK(claws <= 0.6f);
                    CHECK(a.genome.value(Gene::Crown) <= kWildCrown + 0.01f);  // one more pair of horns at most
                    CHECK(meshGenome(a.genome).value(Gene::Crown) * 3.0f <= 1.0f);  // ...in the model that is drawn too
                    if (a.genome[Gene::Crown] != 0) CHECK(a.genome[Gene::Horns] != 0);  // and only on a horned one
                    CHECK(a.genome.value(Gene::Teeth) <= 0.5f * kWildTeeth + 0.02f);
                    if (a.genome[Gene::Teeth] != 0) {
                        CHECK((def.temper == Temper::Aggressive || a.genome[Gene::Tusks] == static_cast<std::uint8_t>(TuskStyle::Fangs)));
                    }
                    // A family shows its share of it: no more than the wild is fierce there
                    // (an individual a little its own way).
                    const float fair = db.world().fierceAt(fromSpawn + 2.0f * kSpawnCell) * def.menaceShare();
                    if (g.animal < 0) CHECK(fierce <= 1.12f * fair + 0.5f / 63.0f);
                    if (fierce > 0.0f) ++shown[0];
                    if (claws > 0.0f) ++shown[1];
                    if (a.genome[Gene::Crown] != 0) ++shown[2];
                    if (a.genome[Gene::Teeth] != 0) ++shown[3];
                }
            }
        }
    }
    MESSAGE(members << " creatures: " << nearMembers << " in the first band, " << farm << " farm animals farther out, " << farMembers
                    << " wild ones farther out, " << fierceFar << " of them fierce (a face " << shown[0] << ", claws " << shown[1]
                    << ", more horns " << shown[2] << ", teeth " << shown[3] << "); the fiercest at " << most << "; " << own
                    << " are a world's own animals");
    CHECK(nearMembers > 300);
    CHECK(farMembers > 300);
    CHECK(own > 100);
    CHECK(fierceFar > farMembers / 2);
    CHECK(shown[0] > 0);
    CHECK(shown[1] > 0);
    CHECK(shown[2] > 0);
    CHECK(shown[3] > 0);
    CHECK(most > 0.35f);  // far out it does reach about the middle
}

TEST_CASE("fearsome: a world's own animals carry their band's fierceness, and a herd is one animal") {
    const CreatureDb& db = gameDb();
    const CreatureDb& was = tameDb();
    const WorldRules& rules = db.world();
    std::vector<float> byBand(rules.bands.size(), 0.0f);
    std::vector<int> counted(rules.bands.size(), 0);
    for (std::uint32_t seed = 1; seed <= 12; ++seed) {
        const WorldAnimals now = makeWorldAnimals(seed, db);
        const WorldAnimals then = makeWorldAnimals(seed, was);
        REQUIRE(now.animals.size() == then.animals.size());
        for (std::size_t i = 0; i < now.animals.size(); ++i) {
            const WorldAnimal& a = now.animals[i];
            const WorldAnimal& b = then.animals[i];
            INFO("seed " << seed << ": " << a.name);
            // The same animal it was: its name, family, band, where it lives, every older gene.
            CHECK(a.name == b.name);
            CHECK(a.family == b.family);
            CHECK(a.other == b.other);
            CHECK(a.band == b.band);
            CHECK(a.from == b.from);
            CHECK(a.key == b.key);
            CHECK(sameOldGenes(a.genome, b.genome));
            CHECK(tame(b.genome));
            const CreatureDef& def = db.species()[static_cast<std::size_t>(a.family)];
            const auto band = static_cast<std::size_t>(a.band);
            // The first band's are exactly what they were.
            if (a.band == 0) CHECK(a.genome == b.genome);
            for (std::size_t g = kBaseGenes; g < kGeneCount; ++g) {
                if (!wildGene(static_cast<Gene>(g))) CHECK(a.genome.genes[g] == 0);
            }
            // Its fierceness is the wild's in the middle of its band (the last band's: where
            // it starts), by its family's share.
            const float end = band + 1 < rules.bands.size() ? rules.bands[band + 1].from : rules.bands[band].from;
            const float fair = rules.fierceAt(0.5f * (rules.bands[band].from + end)) * def.menaceShare();
            CHECK(a.genome.value(Gene::Fierce) >= 0.88f * fair - 0.5f / 63.0f);
            CHECK(a.genome.value(Gene::Fierce) <= 1.12f * fair + 0.5f / 63.0f);
            CHECK(a.genome.value(Gene::Claws) <= 1.12f * fair + 0.5f / 63.0f);
            if (def.menaceShare() >= 0.8f) byBand[band] += a.genome.value(Gene::Fierce), ++counted[band];
            // A herd is one animal: its members are as fierce as it, a level or two their own way.
            for (int n = 0; n < 6; ++n) {
                const Genome one = wildIndividual(db, a.genome, a.key, seed, idOf(n, 3 - n, n * 5), WildSpot{n, 3 - n, 0, 0.9f});
                for (const Gene gene : {Gene::Fierce, Gene::Claws}) {
                    CHECK(std::abs(static_cast<int>(one[gene]) - static_cast<int>(a.genome[gene])) <= 2);
                    CHECK((one[gene] == 0) == (a.genome[gene] == 0));
                }
                CHECK(one[Gene::Crown] == a.genome[Gene::Crown]);
                CHECK(one[Gene::Teeth] == a.genome[Gene::Teeth]);
                for (std::size_t g = kBaseGenes; g < kGeneCount; ++g) {
                    if (!wildGene(static_cast<Gene>(g))) CHECK(one.genes[g] == 0);
                }
            }
        }
    }
    // Band by band, the animals that fight are fiercer.
    std::string line;
    for (std::size_t b = 0; b < byBand.size(); ++b) {
        REQUIRE(counted[b] > 0);
        byBand[b] /= static_cast<float>(counted[b]);
        line += "  from " + std::to_string(static_cast<int>(rules.bands[b].from)) + " m: " + std::to_string(byBand[b]);
        if (b >= 2) CHECK(byBand[b] > byBand[b - 1]);
    }
    CHECK(byBand[0] == 0.0f);
    CHECK(byBand.back() >= 0.35f);
    CHECK(byBand.back() <= 0.56f);
    MESSAGE("how fierce a face the hunters and fighters of a world's animals have, by band:" << line);
}

TEST_CASE("fearsome: every part grows in from nothing, level by level, on every kind of body") {
    const CreatureDb& db = gameDb();
    const std::array<int, 7> levels = {0, 1, 2, 6, 16, 36, 63};
    struct Part {
        Gene gene;
        TailTipStyle tip;
    };
    std::vector<Part> parts = {{Gene::Fierce, TailTipStyle::None},        {Gene::Teeth, TailTipStyle::None},
                               {Gene::Crown, TailTipStyle::None},         {Gene::ChinSpikes, TailTipStyle::None},
                               {Gene::Claws, TailTipStyle::None},         {Gene::Plates, TailTipStyle::None},
                               {Gene::SpineRun, TailTipStyle::None},      {Gene::TailTipSize, TailTipStyle::Blade},
                               {Gene::TailTipSize, TailTipStyle::Club},   {Gene::TailTipSize, TailTipStyle::Spikes},
                               {sprawlGene(0), TailTipStyle::None},       {sprawlGene(1), TailTipStyle::None},
                               {sprawlGene(2), TailTipStyle::None}};
    std::size_t mostBones = 0;
    float worstStep = 0.0f;
    std::string worstWhere;
    for (const Body body : {Body::Quadruped, Body::Bird, Body::Blob, Body::Most}) {
        Genome base = bare(body);
        // (With horns, where a crown has something to grow beside.)
        if (body == Body::Quadruped || body == Body::Most) base[Gene::Horns] = 1;
        REQUIRE(validGenome(base));
        const CreatureBuild plain = buildCreature(base, db, {}, kCoarse);
        const float size = std::max(plain.shape.height, plain.shape.length), plainArea = meshArea(plain);
        for (const Part& part : parts) {
            struct Step {
                float area;
                Vec3 lo, hi;
            };
            std::vector<Step> steps;
            bool differs = false;
            for (const int level : levels) {
                Genome g = base;
                g[part.gene] = static_cast<std::uint8_t>(level);
                g[Gene::TailTip] = static_cast<std::uint8_t>(part.tip);
                REQUIRE(validGenome(g));
                INFO(std::string(bodyName(body)) << " " << geneInfo(part.gene).name << " " << tailTipStyleName(part.tip) << " at level " << level);
                const CreatureBuild b = buildCreature(g, db, {}, kCoarse);
                checkStands(b);
                CHECK(inwardShare(b) < 0.01f);
                CHECK(sameBones(creatureShape(g), b.shape));
                CHECK(b.rig.size() <= static_cast<std::size_t>(kMaxCreatureBones));
                mostBones = std::max(mostBones, b.rig.size());
                // None of it is the creature as it was, to the vertex.
                if (level == 0) CHECK(sameMesh(b, plain));
                if (level == 63) differs = !sameMesh(b, plain);
                Step s;
                s.area = meshArea(b);
                boundsOf(b, s.lo, s.hi);
                steps.push_back(s);
            }
            // On a body with a muzzle, a tail and legs every one of them shows.
            if (body == Body::Quadruped && part.gene != sprawlGene(2)) CHECK(differs);
            // It grows in: between two levels the model changes by no more than those levels'
            // share of all the gene does (and a little: the skin is meshed anew each time). A
            // crown's and the chin spikes' three pairs come one after another, each over a
            // third of the range, so while a pair grows it grows three levels' worth a level.
            const float pace = part.gene == Gene::Crown || part.gene == Gene::ChinSpikes ? 3.2f : 2.0f;
            const Step& none = steps.front();
            const Step& all = steps.back();
            for (std::size_t i = 1; i < steps.size(); ++i) {
                const float share = static_cast<float>(levels[i] - levels[i - 1]) / 63.0f;
                const Step& a = steps[i - 1];
                const Step& b = steps[i];
                INFO(std::string(bodyName(body)) << " " << geneInfo(part.gene).name << " " << tailTipStyleName(part.tip) << " from level "
                                                 << levels[i - 1] << " to " << levels[i]);
                CHECK(std::fabs(b.area - a.area) <= 0.03f * plainArea + pace * share * std::fabs(all.area - none.area));
                const float moved = std::max(engine::length(b.hi - a.hi), engine::length(b.lo - a.lo));
                const float whole = std::max(engine::length(all.hi - none.hi), engine::length(all.lo - none.lo));
                CHECK(moved <= 0.03f * size + pace * share * whole);
                if (i == 1 && moved / size > worstStep) {
                    worstStep = moved / size;
                    worstWhere = std::string(bodyName(body)) + " " + std::string(geneInfo(part.gene).name);
                }
            }
        }
    }
    MESSAGE("the first level of a part moves a body's bounds by at most " << worstStep << " of its size (" << worstWhere << "); at most "
                                                                           << mostBones << " bones");
    // The budget with jaws that open: one bone more than a body could have before.
    CHECK(1 + kMaxSpineBones + 1 + kMaxTailBones + 2 * kMaxLimbPairs * kMaxLimbSegments + 2 + 1 <= kMaxCreatureBones);
    Genome most = bare(Body::Most);
    most[Gene::Ears] = static_cast<std::uint8_t>(EarStyle::Long);
    for (std::size_t i = kBaseGenes; i < kGeneCount; ++i) most.genes[i] = geneInfo(static_cast<Gene>(i)).max;
    most[Gene::WingSkin] = 0;
    REQUIRE(validGenome(most));
    const CreatureBuild b = buildCreature(most, db, {}, kCoarse);
    CHECK(b.shape.jawBone >= 0);
    CHECK(b.rig.size() == static_cast<std::size_t>(kMaxCreatureBones));
    checkAnimates(b);
    CHECK(inwardShare(b) < 0.01f);
}

TEST_CASE("fearsome: great forms are pure, grow in step by step and are sound, for every family") {
    const CreatureDb& db = gameDb();
    float smallestEye = 1.0f;
    std::size_t mostBones = 0, mostVertices = 0;
    for (int f = 0; f < static_cast<int>(db.size()); ++f) {
        const CreatureDef& def = db.species()[static_cast<std::size_t>(f)];
        for (std::uint32_t seed = 0; seed < 6; ++seed) {
            INFO(def.id << " seed " << seed);
            // A pure function of the family and the seed.
            const Genome great = greatGenome(db, f, seed);
            CHECK(great == greatGenome(db, f, seed));
            CHECK(validGenome(great));
            CHECK(great.family == def.key());
            // None of the way there it is its family's typical creature in one of its looks;
            // all of the way, fierce and bigger.
            const Genome from = greatGenome(db, f, seed, 0.0f);
            CHECK(tame(from));
            CHECK(validGenome(from));
            CHECK(from[Gene::Spine] == baseGenome(def)[Gene::Spine]);
            CHECK(great[Gene::Fierce] == 63);
            CHECK(great.value(Gene::Size) >= 1.28f * from.value(Gene::Size));
            CHECK(greatGenome(db, f, seed, 7.0f) == great);  // (no further than all of it)
            // Step by step every fearsome part and the size only ever grow, a share of the way
            // at a time, and the body's plan stays what it is.
            Genome before = from;
            for (int step = 1; step <= 8; ++step) {
                const Genome g = greatGenome(db, f, seed, static_cast<float>(step) / 8.0f);
                CHECK(validGenome(g));
                CHECK(g == greatGenome(db, f, seed, static_cast<float>(step) / 8.0f));
                for (std::size_t i = kBaseGenes; i < kGeneCount; ++i) {
                    if (geneInfo(static_cast<Gene>(i)).kind != GeneKind::Scalar) continue;
                    CHECK(g.genes[i] >= before.genes[i]);
                    CHECK(g.genes[i] - before.genes[i] <= 9);  // an eighth of the scale and the rounding
                }
                CHECK(g[Gene::Size] >= before[Gene::Size]);
                for (const Gene gene : layoutGenes()) CHECK(g[gene] == from[gene]);
                before = g;
            }
            CHECK(before == great);

            // Built: it stands on its feet, fits the rig, moves through every pose, and its
            // face keeps the rules: eyes that show, big enough, in a color that reads, with no
            // brow, horn or spike over them.
            const auto built = [&](const Genome& genome) {
                const Genome g = meshGenome(genome);
                const CreatureBuild b = buildCreature(g, db, {}, kCoarse);
                checkSound(g, b);
                checkFace(g, b, smallestEye);
                CHECK(facePitch(genome) <= kFaceUp + 2.0f);
                CHECK(facePitch(genome) >= -kFaceDown - 2.0f);
                mostBones = std::max(mostBones, b.rig.size());
                mostVertices = std::max(mostVertices, b.mesh.vertices.size());
            };
            built(great);
            if (seed == 0) {
                for (const float amount : {0.25f, 0.5f, 0.75f}) {
                    INFO("at " << amount << " of the way");
                    built(greatGenome(db, f, seed, amount));
                }
            }
        }
    }
    MESSAGE("great forms: at most " << mostBones << " bones, " << mostVertices << " vertices in a coarse skin; the smallest eye shows "
                                    << smallestEye << " of its creature's bulk (half its height)");
    CHECK(mostBones <= static_cast<std::size_t>(kMaxCreatureBones));

    // A great dragon: wings carried raised in a skin of their own, plates, spines, a tail's
    // end, front legs bent outward more than the hind ones; and its posture by the seed: most
    // carry the chest and the head high on a long neck, some stay long and low.
    const int drake = db.indexOf("drake");
    REQUIRE(drake >= 0);
    const CreatureDef& def = db.species()[static_cast<std::size_t>(drake)];
    const CreatureShape typical = creatureShape(baseGenome(def));
    const int many = 80;
    int low = 0, dark = 0;
    std::set<std::uint8_t> skins, tips;
    float lowest = 1e9f, highest = 0.0f;
    for (std::uint32_t seed = 0; seed < static_cast<std::uint32_t>(many); ++seed) {
        INFO("seed " << seed);
        const Genome g = greatGenome(db, drake, seed);
        CHECK(g[Gene::WingCarry] == 63);
        CHECK(g[Gene::WingSkin] != 0);
        CHECK(g[Gene::Plates] >= 50);
        CHECK(g[Gene::SpineRun] >= 50);
        CHECK(g[Gene::Claws] >= 48);
        CHECK(g[Gene::Teeth] >= 50);
        CHECK(g[Gene::TailTip] != 0);
        CHECK(g[Gene::TailTipSize] >= 40);
        CHECK(g[sprawlGene(1)] > g[sprawlGene(0)]);
        CHECK(g[sprawlGene(0)] > 0);
        CHECK(g[sprawlGene(2)] == 0);
        skins.insert(g[Gene::WingSkin]), tips.insert(g[Gene::TailTip]);
        if (g[Gene::FeetColor] == static_cast<std::uint8_t>(Pal::Black)) ++dark;
        const CreatureShape s = creatureShape(g);
        const float rise = s.head.y / typical.head.y;
        lowest = std::min(lowest, rise), highest = std::max(highest, rise);
        CHECK(rise > 1.0f);  // every one carries its head higher than a drake does
        float neck = 0.0f;    // how steeply its neck rises, degrees
        for (int i = 2; i < 4; ++i) neck += g.value(boneGene(i, BoneGene::Bend));
        if (neck < 45.0f) ++low;
        // Its feet reach the ground under the raised chest, and it is no bone more than the rig holds.
        CHECK(s.legPairs == 2);
        CHECK(s.boundsMin.y > -0.03f);
        CHECK(s.boundsMin.y < 0.05f);
    }
    MESSAGE("great dragons of " << many << " seeds: " << low << " long and low, " << dark << " with black feet, spines and tail tip, "
                                << skins.size() << " wing skins, " << tips.size() << " tail ends; heads " << lowest << " to " << highest
                                << " times as high as a drake's");
    CHECK(low >= many / 10);
    CHECK(low <= many * 45 / 100);
    CHECK(dark >= many * 45 / 100);
    CHECK(dark <= many * 85 / 100);
    CHECK(skins.size() >= 4);
    CHECK(tips.size() == 3);
    CHECK(highest > 1.6f);
}

TEST_CASE("fearsome: the wild's fierce faces keep the face rules, as far as the wild gets") {
    const CreatureDb& db = gameDb();
    float smallest = 1.0f;
    int fierce = 0;
    for (int f = 0; f < static_cast<int>(db.size()); ++f) {
        const CreatureDef& def = db.species()[static_cast<std::size_t>(f)];
        for (int i = 0; i < 4; ++i) {
            INFO(def.id << " " << i);
            // As fierce as the far wilds make its family, and a fierce one of it in every element.
            const Genome g = meshGenome(wildGenome(db, f, 77, idOf(5 * i, i - 2, 13 * i), WildSpot{5 * i, i - 2, (7 * i) % 17, i == 0 ? 0.25f : 0.5f}));
            if (g[Gene::Fierce] != 0) ++fierce;
            const CreatureBuild b = buildCreature(g, db, {}, kCoarse);
            checkSound(g, b);
            checkFace(g, b, smallest);
        }
    }
    MESSAGE(fierce << " fierce faces; the smallest eye shows " << smallest << " of its creature's bulk (half its height)");
    CHECK(fierce >= 3 * (static_cast<int>(db.size()) - 2) - 4);
}

TEST_CASE("fearsome: carried wings stand over the back, off the ground and within the span they are culled by") {
    const CreatureDb& db = gameDb();
    const int drake = db.indexOf("drake");
    REQUIRE(drake >= 0);
    struct Case {
        std::string what;
        Genome genome;
        int level;  // of the carry alone on a drake; -1: a great dragon
    };
    std::vector<Case> cases;
    for (const int level : {0, 8, 16, 32, 48, 63}) {
        Genome g = baseGenome(db.species()[static_cast<std::size_t>(drake)]);
        g[Gene::WingCarry] = static_cast<std::uint8_t>(level);
        cases.push_back({"a drake's wings carried at level " + std::to_string(level), g, level});
    }
    for (const std::uint32_t seed : {1u, 4u, 7u}) cases.push_back({"great dragon " + std::to_string(seed), greatGenome(db, drake, seed), -1});
    float before = -1e9f;
    for (const Case& c : cases) {
        INFO(c.what);
        const CreatureBuild b = buildCreature(meshGenome(c.genome), db, {}, kCoarse);
        const CreatureShape& sh = b.shape;
        const SkeletonLimb* wing = nullptr;
        for (int k = 0; k < sh.limbCount; ++k) {
            if (sh.limbs[static_cast<std::size_t>(k)].kind == LimbKind::Wing) wing = &sh.limbs[static_cast<std::size_t>(k)];
        }
        REQUIRE(wing);
        REQUIRE(wing->membrane);
        REQUIRE(wing->segments == 3);
        CHECK(wing->carry == doctest::Approx(c.level < 0 ? 1.0f : static_cast<float>(c.level) / 63.0f).epsilon(0.04));
        const auto onWing = [&](int bone) {
            for (int i = 0; i < wing->segments; ++i) {
                if (wing->right[static_cast<std::size_t>(i)] == bone || wing->left[static_cast<std::size_t>(i)] == bone) return true;
            }
            return false;
        };
        BoneMatrices transforms, skin;
        struct Reach {
            float out = 0.0f, up = 0.0f, low = 1e9f, wrist = 0.0f;
        };
        const auto reachOf = [&](const CreatureMotion& m) {
            engine::Pose pose;
            animateCreature(sh, b.rig, m, pose);
            poseMatrices(b.rig, pose, transforms, skin);
            Reach r;
            for (const engine::SkinnedVertex& v : b.mesh.vertices) {
                if (!onWing(v.bone)) continue;
                const Vec3 p = engine::skinnedPosition(v, skin);
                r.out = std::max(r.out, std::fabs(p.x)), r.up = std::max(r.up, p.y), r.low = std::min(r.low, p.y);
            }
            // (The wrist: where the hand's bone starts.)
            r.wrist = engine::transformPoint(skin[static_cast<std::size_t>(wing->right[2])], wing->joint[2]).y;
            return r;
        };
        // Standing, at a moment nothing shivers: the wrist rises above the shoulder with every
        // level of the gene, the first levels raising it most, and stands high over it at the top.
        CreatureMotion rest;
        rest.time = 0.0f;
        const Reach standing = reachOf(rest);
        const float raised = standing.wrist - wing->joint[0].y;
        if (c.level >= 0) {
            if (c.level > 0) CHECK(raised > before + 0.01f);
            if (c.level == 32) CHECK(raised > 0.3f * wing->length[1]);  // half way there the sail already stands open
            before = raised;
        }
        if (c.level == 63 || c.level < 0) {
            CHECK(raised > 0.5f * wing->length[1]);
            CHECK(standing.up > sh.height);  // the sail tops the creature
        }
        MESSAGE(c.what << ": the wrist " << raised << " m above the shoulder (a forearm is " << wing->length[1] << "), the wings up to "
                       << standing.up << " (it is " << sh.height << " tall), down to " << standing.low << "; wingSpan " << sh.wingSpan);
        // Whatever it does, the wings stay off the ground and within the span the view culls by.
        std::vector<CreatureMotion> motions;
        for (int i = 0; i < 60; ++i) {
            CreatureMotion m;
            m.time = 0.05f * static_cast<float>(i);
            m.walkPhase = 0.35f * static_cast<float>(i);
            m.walkAmount = i < 20 ? 0.0f : 1.0f;
            m.run = i < 40 ? 0.0f : 1.0f;
            motions.push_back(m);
        }
        for (int i = 0; i <= 4; ++i) {
            const float t = 0.25f * static_cast<float>(i);
            CreatureMotion m;
            m.time = 0.4f;
            m.alert = t, motions.push_back(m);
            m.alert = 0.0f, m.windup = t, motions.push_back(m);
            m.windup = 0.0f, m.strike = t, motions.push_back(m);
            m.strike = 0.0f, m.roar = t, motions.push_back(m);
            m.roar = 0.0f, m.hurt = t, motions.push_back(m);
            m.hurt = 0.0f, m.graze = t, motions.push_back(m);
        }
        Reach all;
        for (const CreatureMotion& m : motions) {
            const Reach r = reachOf(m);
            all.out = std::max(all.out, r.out), all.up = std::max(all.up, r.up), all.low = std::min(all.low, r.low);
        }
        CHECK(all.low > -0.03f);
        CHECK(all.out <= 1.02f * sh.wingSpan);
        CHECK(all.up <= 1.02f * sh.wingSpan);
    }
}

TEST_CASE("fearsome: jaws open on a bone of their own, as wide as the face is fierce, and a roar lifts the head") {
    const CreatureDb& db = gameDb();
    const auto build = [&](const char* word) {
        const std::optional<Genome> g = db.parseGenome(word);
        REQUIRE(g);
        return buildCreature(meshGenome(*g, 1), db, {}, kCoarse);
    };
    const CreatureBuild plain = build("drake");
    CHECK(plain.shape.jawBone == -1);  // today's creatures have none: their rigs are what they were
    const CreatureBuild fierce = build("drake@fierce=63@teeth=63");
    REQUIRE(fierce.shape.jawBone >= 0);
    CHECK(fierce.rig.size() == plain.rig.size() + 1);
    CHECK(fierce.shape.jawBone == static_cast<int>(fierce.rig.size()) - 1);
    const auto jaw = static_cast<std::size_t>(fierce.shape.jawBone);
    CHECK(fierce.rig.bones[jaw].parent == fierce.shape.headBone);
    CHECK(fierce.shape.jawOpen == doctest::Approx(1.0f));
    int riding = 0;
    for (const engine::SkinnedVertex& v : fierce.mesh.vertices) riding += v.bone == jaw ? 1 : 0;
    CHECK(riding > 20);  // the lower jaw and its teeth
    // How wide it opens grows with either gene.
    CHECK(build("drake@teeth=21").shape.jawOpen == doctest::Approx(1.0f / 3.0f));
    CHECK(build("drake@fierce=8").shape.jawOpen == doctest::Approx(8.0f / 63.0f));
    CHECK(build("drake@fierce=8@teeth=40").shape.jawOpen == doctest::Approx(40.0f / 63.0f));
    // No muzzle, or a beak or a bill on it: nothing opens.
    CHECK(build("slime@fierce=63@teeth=63").shape.jawBone == -1);
    CHECK(build("duck@fierce=63@teeth=63").shape.jawBone == -1);
    CHECK(build("chicken@fierce=63@teeth=63").shape.jawBone == -1);

    const auto posed = [&](const CreatureBuild& b, const CreatureMotion& m) {
        engine::Pose pose;
        animateCreature(b.shape, b.rig, m, pose);
        return pose;
    };
    const auto headHeight = [&](const CreatureBuild& b, const CreatureMotion& m) {
        engine::Pose pose;
        animateCreature(b.shape, b.rig, m, pose);
        BoneMatrices transforms, skin;
        poseMatrices(b.rig, pose, transforms, skin);
        return engine::transformPoint(skin[static_cast<std::size_t>(b.shape.headBone)], b.shape.head).y;
    };
    CreatureMotion rest;
    rest.time = 0.3f;
    CHECK(posed(fierce, rest).rotation[jaw].x == 0.0f);
    // A roar: the jaws wide, the head carried higher.
    CreatureMotion roar = rest;
    roar.roar = 1.0f;
    CHECK(posed(fierce, roar).rotation[jaw].x < -0.8f * kJawGape);
    CHECK(posed(fierce, roar).rotation[jaw].x >= -kJawGape);
    CHECK(headHeight(fierce, roar) > headHeight(fierce, rest) + 0.05f * fierce.shape.height);
    // It comes on smoothly.
    float open = 0.0f;
    for (int i = 1; i <= 10; ++i) {
        roar.roar = 0.1f * static_cast<float>(i);
        const float now = -posed(fierce, roar).rotation[jaw].x;
        CHECK(now > open);
        CHECK(now - open < 0.2f * kJawGape);
        open = now;
    }
    // Gathering to strike it opens part of the way, snaps shut in the lunge, and gapes when hit.
    CreatureMotion m = rest;
    m.windup = 1.0f;
    CHECK(posed(fierce, m).rotation[jaw].x == doctest::Approx(-0.7f * kJawGape));
    m.strike = 0.6f;
    CHECK(posed(fierce, m).rotation[jaw].x == 0.0f);
    m = rest, m.hurt = 1.0f;
    CHECK(posed(fierce, m).rotation[jaw].x < -0.3f * kJawGape);
    m.dead = 1.0f;
    CHECK(posed(fierce, m).rotation[jaw].x == 0.0f);
    // A creature without jaws roars with its head and wings alone.
    roar.roar = 1.0f;
    CHECK(headHeight(plain, roar) > headHeight(plain, rest));
}

// Run with: rpglite_tests -tc="fearsome: timing" --no-skip (use a Release build).
TEST_CASE("fearsome: timing" * doctest::skip()) {
    const CreatureDb& db = gameDb();
    const auto time = [&](const std::string& what, const Genome& genome) {
        const Genome g = meshGenome(genome);
        const int builds = 8;
        std::uint64_t start = engine::nowNs();
        std::size_t vertices = 0, bones = 0;
        for (int i = 0; i < builds; ++i) {
            const CreatureBuild b = buildCreature(g, db, {});
            vertices = b.mesh.vertices.size(), bones = b.rig.size();
        }
        const double buildMs = static_cast<double>(engine::nowNs() - start) * 1e-6 / builds;
        const CreatureBuild b = buildCreature(g, db, {});
        engine::Pose pose;
        BoneMatrices transforms, skin;
        const int poses = 20000;
        float sum = 0.0f;
        start = engine::nowNs();
        for (int i = 0; i < poses; ++i) {
            CreatureMotion m;
            m.time = 0.01f * static_cast<float>(i), m.walkPhase = 0.05f * static_cast<float>(i), m.walkAmount = 1.0f, m.run = i % 2 ? 1.0f : 0.0f;
            animateCreature(b.shape, b.rig, m, pose);
            sum += pose.rotation[0].x;
        }
        const double poseUs = static_cast<double>(engine::nowNs() - start) * 1e-3 / poses;
        start = engine::nowNs();
        for (int i = 0; i < poses; ++i) {
            poseMatrices(b.rig, pose, transforms, skin);
            sum += skin[0].m[0];
        }
        const double matrixUs = static_cast<double>(engine::nowNs() - start) * 1e-3 / poses;
        start = engine::nowNs();
        for (int i = 0; i < poses; ++i) sum += creatureShape(g).height;
        const double shapeUs = static_cast<double>(engine::nowNs() - start) * 1e-3 / poses;
        MESSAGE(what << ": " << vertices << " vertices (" << vertices * sizeof(engine::SkinnedVertex) / 1024 << " KB), " << bones << " bones, "
                     << buildMs << " ms to build, " << poseUs << " us to pose + " << matrixUs << " us for its matrices, " << shapeUs
                     << " us for its shape");
        // What the world treats it as: its size, its collision and hit circle, how tall it is
        // to the top of its head (its health bar hangs over that) and how far its wings reach.
        const float size = genome.value(Gene::Size);
        MESSAGE("   in the world: size " << size << ", a circle of " << b.shape.radius * size << " m, " << b.shape.height * size << " m tall, "
                                         << b.shape.length * size << " m long, wings to " << b.shape.wingSpan * size << " m, bounds up to "
                                         << b.shape.boundsMax.y * size << " m");
        CHECK(std::isfinite(sum));
    };
    const int drake = db.indexOf("drake");
    REQUIRE(drake >= 0);
    time("a drake", baseGenome(db.species()[static_cast<std::size_t>(drake)]));
    for (const std::uint32_t seed : {1u, 4u, 7u}) time("a great dragon (seed " + std::to_string(seed) + ")", greatGenome(db, drake, seed));
    for (const char* id : {"wolf", "boar", "fox", "lizard", "sheep"}) {
        const int f = db.indexOf(id);
        REQUIRE(f >= 0);
        time(id, baseGenome(db.species()[static_cast<std::size_t>(f)]));
        time(std::string("a great ") + id, greatGenome(db, f, 1));
    }
    // A far wolf, as fierce as the wild gets.
    const int wolf = db.indexOf("wolf");
    time("a far wolf", wildGenome(db, wolf, 77, idOf(3, 4, 5), WildSpot{3, 4, 0, 0.5f}));
    std::uint64_t start = engine::nowNs();
    const int genomes = 20000;
    std::uint32_t sum = 0;
    for (int i = 0; i < genomes; ++i) sum += greatGenome(db, drake, static_cast<std::uint32_t>(i))[Gene::Size];
    MESSAGE("a great genome: " << static_cast<double>(engine::nowNs() - start) * 1e-3 / genomes << " us");
    CHECK(sum > 0);
    // What each part costs a great dragon in vertices: it without that one.
    const Genome great = meshGenome(greatGenome(db, drake, 1));
    const std::size_t whole = buildCreature(great, db, {}).mesh.vertices.size();
    std::string line;
    for (std::size_t i = kBaseGenes; i < kGeneCount; ++i) {
        const Gene gene = static_cast<Gene>(i);
        if (great[gene] == 0 || gene == Gene::WingSkin || gene == Gene::TailTip) continue;
        Genome without = great;
        without[gene] = 0;
        const std::size_t rest = buildCreature(without, db, {}).mesh.vertices.size();
        line += "  " + std::string(geneInfo(gene).name) + " " + std::to_string(static_cast<long long>(whole) - static_cast<long long>(rest));
    }
    MESSAGE("of a great dragon's " << whole << " vertices:" << line);
}

// Run with: RPGLITE_GENOME=<word> rpglite_tests -tc="genome: body lines" --no-skip
// Prints a genome's body as a family's lines for data/creatures.txt (meters at size 1), so a
// creature found in the Creatures view, or one made by hand from genes, can become a family.
TEST_CASE("genome: body lines" * doctest::skip()) {
    const CreatureDb& db = gameDb();
    const char* word = std::getenv("RPGLITE_GENOME");
    REQUIRE_MESSAGE(word, "set RPGLITE_GENOME to a genome word");
    std::string error;
    const std::optional<Genome> genome = db.parseGenome(word, &error);
    REQUIRE_MESSAGE(genome, error);
    const SkeletonPlan p = skeletonOf(*genome);
    const auto n = [](float v) {
        char text[32];
        std::snprintf(text, sizeof text, "%.3g", static_cast<double>(v));
        return std::string(text);
    };
    std::string line = "  spine " + n(p.rumpWidth) + "x" + n(p.rumpHeight);
    for (int i = 0; i < p.spine; ++i) {
        const SpineBonePlan& b = p.bones[static_cast<std::size_t>(i)];
        line += " " + n(b.length) + "/" + n(b.bend) + " " + n(b.width) + "x" + n(b.height);
    }
    std::printf("%s\n", line.c_str());
    std::printf("  head bend=%s muzzle=%s section=%sx%s nose=%s set=%s\n", n(p.headBend).c_str(), n(p.muzzle).c_str(),
                n(p.muzzleWidth).c_str(), n(p.muzzleHeight).c_str(), n(p.nose).c_str(), n(p.muzzleSet).c_str());
    if (p.tail > 0) {
        line = "  tail " + std::to_string(p.tail) + " length=" + n(p.tailLength) + " raise=" + n(p.tailRaise) + " curl=" + n(p.tailCurl) +
               " flat=" + n(p.tailFlat) + " thick=";
        for (int i = 0; i <= p.tail; ++i) line += (i ? "," : "") + n(p.tailThick[static_cast<std::size_t>(i)]);
        std::printf("%s\n", line.c_str());
    }
    for (int k = 0; k < p.limbs; ++k) {
        const LimbPlan& l = p.limb[static_cast<std::size_t>(k)];
        line = std::string(l.kind == LimbKind::Leg ? "  legs" : l.kind == LimbKind::Arm ? "  arms" : "  wings") + " at=" + std::to_string(l.at) + " length=";
        for (int s = 0; s < l.segments; ++s) line += (s ? "," : "") + n(l.length[static_cast<std::size_t>(s)]);
        line += " thick=";
        for (int s = 0; s <= l.segments; ++s) line += (s ? "," : "") + n(l.thick[static_cast<std::size_t>(s)]);
        if (l.segments > 1) {
            line += " bend=";
            for (int s = 0; s + 1 < l.segments; ++s) line += (s ? "," : "") + n(l.bend[static_cast<std::size_t>(s)]);
        }
        line += " side=" + n(l.side) + " set=" + n(l.set) + " rake=" + n(l.rake) + " foot=" + n(l.foot);
        std::printf("%s\n", line.c_str());
    }
    const CreatureForm form = formOf(*genome);
    std::printf("  (size %s; the genome's own: its parts, colors and coat aren't printed)\n", n(form.size).c_str());
}

// Run with: RPGLITE_DIGEST=<file> rpglite_tests -tc="creatures: model digest" --no-skip
// Writes a line for every creature the game makes today (families' typical models, wild
// individuals as cells spawn them, every world animal of a few seeds, strays and chaos
// creatures): its word's first 146 genes (the genes it had before the fearsome ones), whether
// every later gene is neutral, and hashes of its built model, rig, shape and stats. A change
// that must leave today's creatures alone leaves this file the same, line for line.
TEST_CASE("creatures: model digest" * doctest::skip()) {
    const CreatureDb& db = gameDb();
    const char* path = std::getenv("RPGLITE_DIGEST");
    std::FILE* out = path ? std::fopen(path, "wb") : stdout;
    REQUIRE(out);
    constexpr std::size_t kOldGenes = 146;
    struct Fnv {
        std::uint64_t h = 1469598103934665603ULL;
        void bytes(const void* p, std::size_t n) {
            const auto* b = static_cast<const unsigned char*>(p);
            for (std::size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 1099511628211ULL;
        }
        void f(float v) { bytes(&v, sizeof v); }
        void v3(Vec3 v) { f(v.x), f(v.y), f(v.z); }
        void i(int v) { bytes(&v, sizeof v); }
    };
    const MaterialLookup layers = [](std::string_view name) { return static_cast<int>(engine::hashString(name) % 211U); };
    const auto line = [&](const std::string& tag, const Genome& g, bool build) {
        const std::string word = encodeGenes(g);
        bool neutral = true;
        for (std::size_t i = kOldGenes; i < kGeneCount; ++i) neutral = neutral && g.genes[i] == geneInfo(static_cast<Gene>(i)).neutral;
        const int family = db.indexOfKey(g.family);
        Fnv shape, stats;
        const CreatureShape s = creatureShape(meshGenome(g));
        shape.f(s.height), shape.f(s.length), shape.f(s.radius), shape.f(s.bodyY), shape.f(s.lieDrop), shape.f(s.legLength), shape.f(s.clearance);
        shape.f(s.stride), shape.f(s.graze), shape.v3(s.head), shape.v3(s.forward), shape.v3(s.boundsMin), shape.v3(s.boundsMax);
        shape.i(s.spineBones), shape.i(s.tailBones), shape.i(s.limbCount), shape.i(s.legPairs), shape.i(s.neckFrom), shape.i(s.earR);
        for (const float girth : s.girth) shape.f(girth);
        shape.f(s.move.leg), shape.f(s.move.travel), shape.f(s.move.push), shape.f(s.move.hopHeight), shape.f(s.move.pace), shape.f(s.move.sprawl);
        shape.i(static_cast<int>(s.move.manner));
        for (const float speed : {0.5f, 2.0f, 6.0f}) shape.f(strideAt(s.move, speed));
        if (family >= 0) {
            const CreatureStats c = creatureStats(db, db.species()[static_cast<std::size_t>(family)], g);
            stats.f(c.health), stats.f(c.damage), stats.f(c.walkSpeed), stats.f(c.runSpeed), stats.f(c.defense), stats.f(c.alert), stats.i(c.element);
        }
        std::string model = "-";
        if (build) {
            const CreatureBuild b = buildCreature(meshGenome(g), db, layers);
            Fnv mesh, rig;
            for (const engine::SkinnedVertex& v : b.mesh.vertices) {
                mesh.v3(v.position), mesh.v3(v.normal), mesh.f(v.uv.x), mesh.f(v.uv.y), mesh.f(v.layer);
                mesh.bytes(&v.color, sizeof v.color);
                const unsigned char skin[4] = {v.bone, v.flags, v.bone2, v.weight};
                mesh.bytes(skin, sizeof skin);
            }
            mesh.bytes(b.mesh.indices.data(), b.mesh.indices.size() * sizeof(b.mesh.indices[0]));
            for (std::size_t i = 0; i < b.rig.size(); ++i) {
                rig.v3(b.rig.restPivot(static_cast<int>(i))), rig.i(b.rig.bones[i].parent);
                rig.bytes(b.rig.bones[i].name.data(), b.rig.bones[i].name.size());
            }
            rig.v3(b.face.eye), rig.f(b.face.eyeWidth), rig.f(b.face.eyeHeight), rig.i(static_cast<int>(b.face.eyeColor));
            rig.f(b.shape.wingSpan), rig.f(b.shape.lieDrop), rig.v3(b.shape.boundsMin), rig.v3(b.shape.boundsMax);
            char text[96];
            std::snprintf(text, sizeof text, "v=%zu i=%zu b=%zu m=%016llx r=%016llx", b.mesh.vertices.size(), b.mesh.indices.size(), b.rig.size(),
                          static_cast<unsigned long long>(mesh.h), static_cast<unsigned long long>(rig.h));
            model = text;
        }
        std::fprintf(out, "%s %s.%s n=%d s=%016llx t=%016llx %s\n", tag.c_str(), family >= 0 ? db.species()[static_cast<std::size_t>(family)].id.c_str() : "?",
                     word.substr(0, kOldGenes).c_str(), neutral ? 1 : 0, static_cast<unsigned long long>(shape.h),
                     static_cast<unsigned long long>(stats.h), model.c_str());
    };
    // The families' typical creatures.
    for (const CreatureDef& def : db.species()) line("typical", baseGenome(def), true);
    // Wild individuals, as the cells round each seed's spawn give them (the family's, and the
    // world's own animals among them): every one's genes, every fourth one's model.
    for (const std::uint32_t seed : {1337u, 42u, 7u}) {
        const Vec2 spawn = worldSpawn(seed);
        int count = 0;
        for (const Vec2 off : {Vec2{0.0f, 0.0f}, Vec2{2500.0f, 900.0f}, Vec2{-800.0f, 5200.0f}, Vec2{-6800.0f, -2400.0f}}) {
            const int cx = spawnCellOf(spawn.x + off.x), cz = spawnCellOf(spawn.y + off.y);
            for (int dz = -3; dz <= 3; ++dz) {
                for (int dx = -3; dx <= 3; ++dx) {
                    for (const SpawnGroup& group : spawnGroupsInCell(seed, cx + dx, cz + dz, db)) {
                        for (const SpawnMember& m : group.members) {
                            char tag[96];
                            std::snprintf(tag, sizeof tag, "wild %u %016llx a=%d", seed, static_cast<unsigned long long>(m.id), group.animal);
                            line(tag, m.genome, count++ % 4 == 0);
                        }
                    }
                }
            }
        }
        // The world's own animals.
        const WorldAnimals world = makeWorldAnimals(seed, db);
        for (const WorldAnimal& a : world.animals) {
            char tag[160];
            std::snprintf(tag, sizeof tag, "animal %u %d %s band=%d from=%.0f", seed, a.index, a.name.c_str(), a.band, static_cast<double>(a.from));
            line(tag, a.genome, true);
        }
    }
    // Strays and chaos creatures, as the Creatures view's pages make them.
    for (int family = 0; family < static_cast<int>(db.size()); ++family) {
        for (const float wild : {0.2f, 0.6f, 1.2f, 1.9f}) {
            char tag[64];
            std::snprintf(tag, sizeof tag, "random %.1f", static_cast<double>(wild));
            line(tag, randomGenome(db, family, 0xABCDu + static_cast<std::uint32_t>(family), wild), wild > 0.5f && wild < 1.5f);
        }
        line("chaos", chaosGenome(db, family, 0x77u + static_cast<std::uint32_t>(family)), true);
    }
    if (out != stdout) std::fclose(out);
}
