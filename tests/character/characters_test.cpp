#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <utility>
#include <set>
#include <string>
#include <vector>

#include "engine/anim/rig.h"
#include "engine/core/file.h"
#include "engine/math/scalar.h"
#include "engine/proc/material_library.h"
#include "game/character/appearance.h"
#include "game/character/character_anim.h"
#include "game/character/character_builder.h"
#include "game/character/character_db.h"
#include "game/palette.h"

using namespace rpg;

namespace {

struct Parsed {
    bool ok = false;
    CharacterDb db;
    std::vector<std::string> errors;
};

Parsed parse(std::string_view text) {
    Parsed p;
    p.ok = CharacterDb::parse(text, p.db, p.errors);
    return p;
}

const CharacterDb& realDb() {
    static const Parsed p = [] {
        const std::optional<std::string> text = engine::readTextFile(RPGLITE_ASSET_DIR "/data/characters.txt");
        return text ? parse(*text) : Parsed{};
    }();
    return p.db;
}

// Every material gets a layer: the builder then takes the textured paths.
const MaterialLookup kAllMaterials = [](std::string_view) { return 0; };

constexpr const char* kMinimal = R"(
hairstyle short
  piece cap
  piece tuft size=1.2
race human
  name Human
  height 1.45
  skin PeachLight Peach
  eyes Black
  hair hair_brown
class adventurer
  name Adventurer
  chest tunic main=tunic trim=Blue accent=Rose
  feet shoes main=Dirt
)";

}  // namespace

TEST_CASE("characters: the parser reads races, features, hair styles, classes and roles") {
    const Parsed p = parse(R"(
hairstyle spiky   # comment
  name Spiky
  piece cap
  piece spikes count=5 length=1.5
race cat
  name Catfolk
  height 1.4
  proportions head=1.1 legs=0.9 width=0.95
  weight 2.5
  skin Cream PeachLight
  blush Pink
  eyes Moss Ochre
  hair hair_ginger hair_cream
  styles spiky
  feature ears cat paint=hair accent=Pink
  feature tail cat size=1.2 chance=0.5 paint=hair
class mage
  name Mage
  head wizard_hat main=robe_violet trim=Yellow
  chest robe main=robe_violet length=1.1
role villager
  name Villager
  chest tunic main=cloth_sky|cloth_mint|Rose trim=Cream
  chest dress main=cloth_pink chance=0.5
  legs none
)");
    for (const std::string& e : p.errors) INFO(e);
    REQUIRE(p.ok);
    const RaceDef* cat = p.db.race("cat");
    REQUIRE(cat);
    CHECK(cat->name == "Catfolk");
    CHECK(cat->height == doctest::Approx(1.4f));
    CHECK(cat->head == doctest::Approx(1.1f));
    CHECK(cat->legs == doctest::Approx(0.9f));
    CHECK(cat->torsoWidth == doctest::Approx(0.95f));
    CHECK(cat->weight == doctest::Approx(2.5f));
    CHECK(cat->skins == std::vector<Pal>{Pal::Cream, Pal::PeachLight});
    CHECK(cat->hairColors == std::vector<std::string>{"hair_ginger", "hair_cream"});
    REQUIRE(cat->features.size() == 2);
    CHECK(cat->features[0].kind == FeatureKind::Ears);
    CHECK(cat->features[0].shape == static_cast<int>(EarShape::Cat));
    CHECK(cat->features[0].paint == Dye::hair());
    CHECK(cat->features[0].accent == Dye::ofColor(Pal::Pink));
    CHECK(cat->features[1].size == doctest::Approx(1.2f));
    CHECK(cat->features[1].chance == doctest::Approx(0.5f));

    const HairStyleDef* spiky = p.db.hairStyle("spiky");
    REQUIRE(spiky);
    REQUIRE(spiky->pieces.size() == 2);
    CHECK(spiky->pieces[1].kind == HairPieceKind::Spikes);
    CHECK(spiky->pieces[1].count == 5);
    CHECK(spiky->pieces[1].length == doctest::Approx(1.5f));

    const OutfitDef* mage = p.db.outfit("mage");
    REQUIRE(mage);
    CHECK_FALSE(mage->role);
    CHECK(mage->slots[static_cast<std::size_t>(Slot::Head)][0].kind == PieceKind::WizardHat);
    CHECK(mage->slots[static_cast<std::size_t>(Slot::Chest)][0].length == doctest::Approx(1.1f));
    const OutfitDef* villager = p.db.outfit("villager");
    REQUIRE(villager);
    CHECK(villager->role);
    const auto& chest = villager->slots[static_cast<std::size_t>(Slot::Chest)];
    REQUIRE(chest.size() == 2);
    CHECK(chest[0].main == std::vector<Dye>{Dye::ofMaterial("cloth_sky"), Dye::ofMaterial("cloth_mint"), Dye::ofColor(Pal::Rose)});
    CHECK(chest[1].chance == doctest::Approx(0.5f));
    CHECK(p.db.classes().size() == 1);
    CHECK(p.db.roles().size() == 1);
}

TEST_CASE("characters: each bad line is reported with its number") {
    const Parsed p = parse(R"(hairstyle short
  piece cap
  piece curls
race human
  height tall
  skin PeachLight Purple
  eyes Black
  hair hair_brown
  feature ears floppy
  feature wings fairy size=99
  styles short long
  wobble 3
class warrior
  head padded main=metal
  chest tunic main=Not_A_Color
  legs pants colour=Rose
race human
)");
    CHECK_FALSE(p.ok);
    const auto has = [&](const char* prefix) {
        return std::any_of(p.errors.begin(), p.errors.end(), [&](const std::string& e) { return e.rfind(prefix, 0) == 0; });
    };
    CHECK(has("line 3: unknown hair piece 'curls'"));
    CHECK(has("line 5: expected a height"));
    CHECK(has("line 6: unknown color 'Purple'"));
    CHECK(has("line 9: unknown ears shape 'floppy'"));
    CHECK(has("line 10: expected a size"));
    CHECK(has("line 11: race 'human' names hair style 'long'"));
    CHECK(has("line 12: unknown race key 'wobble'"));
    CHECK(has("line 14: 'padded' goes in the chest slot, not head"));
    CHECK(has("line 15: bad paint 'Not_A_Color'"));
    CHECK(has("line 16: unknown piece key 'colour'"));
    CHECK(has("line 17: race 'human' is defined twice"));
}

TEST_CASE("characters: data/characters.txt parses, and every material it names exists") {
    const std::optional<std::string> text = engine::readTextFile(RPGLITE_ASSET_DIR "/data/characters.txt");
    REQUIRE(text);
    const Parsed p = parse(*text);
    for (const std::string& e : p.errors) INFO(e);
    REQUIRE(p.ok);
    CHECK(p.db.races().size() >= 8);
    CHECK(p.db.hairStyles().size() >= 6);
    CHECK(p.db.classes().size() >= 5);
    for (const char* role : {"villager", "farmer", "vendor", "guard", "innkeeper", "woodcutter", "hermit"}) {
        const OutfitDef* o = p.db.outfit(role);
        CHECK_MESSAGE(o, role);
        if (o) CHECK(o->role);
    }
    for (const char* c : {"adventurer", "warrior", "mage", "ranger", "rogue", "cleric"}) CHECK_MESSAGE(p.db.outfit(c), c);

    const std::optional<std::string> materialsText = engine::readTextFile(RPGLITE_ASSET_DIR "/data/materials.txt");
    REQUIRE(materialsText);
    engine::MaterialLibrary library;
    std::vector<std::string> errors;
    REQUIRE(engine::parseMaterialLibrary(*materialsText, [](std::string_view name) { return findColor(name); }, library,
                                         errors));
    std::set<std::string> materials;
    for (const auto& m : library.materials) materials.insert(m.name);
    for (const std::string& name : p.db.materials()) CHECK_MESSAGE(materials.contains(name), name);
}

TEST_CASE("characters: every race in every class builds, standing on the ground at the race's height") {
    const CharacterDb& db = realDb();
    REQUIRE_FALSE(db.empty());
    for (const RaceDef& race : db.races()) {
        for (const OutfitDef& outfit : db.outfits()) {
            const Appearance a = defaultAppearance(db, race.id, outfit.id);
            const CharacterBuild b = buildCharacter(db, a, kAllMaterials);
            INFO(race.id << " " << outfit.id);
            REQUIRE(b.mesh.vertices.size() > 500);
            REQUIRE(b.mesh.indices.size() % 3 == 0);
            CHECK(b.rig.size() <= static_cast<std::size_t>(kMaxCharacterBones));
            for (const std::uint32_t i : b.mesh.indices) REQUIRE(i < b.mesh.vertices.size());
            for (const engine::SkinnedVertex& v : b.mesh.vertices) REQUIRE(v.bone < b.rig.size());
            // Feet on the ground, head at the race's height (hats, horns and ears may rise above).
            CHECK(b.shape.boundsMin.y == doctest::Approx(0.0f).epsilon(0.02).scale(1.0));
            CHECK(b.shape.height == doctest::Approx(race.height).epsilon(0.01));
            CHECK(b.shape.boundsMax.y >= race.height * 0.98f);
            CHECK(b.shape.boundsMax.y <= race.height * 1.75f);
            // Narrower than tall, and roughly centered.
            CHECK(b.shape.boundsMax.x - b.shape.boundsMin.x < race.height * 1.4f);
            CHECK(b.shape.boundsMax.x == doctest::Approx(-b.shape.boundsMin.x).epsilon(0.05).scale(1.0));
            // The humanoid bones and sockets are all there.
            for (const int bone : {b.shape.bones.root, b.shape.bones.body, b.shape.bones.head, b.shape.bones.armL,
                                   b.shape.bones.armR, b.shape.bones.legL, b.shape.bones.legR}) {
                CHECK(bone >= 0);
            }
            for (const std::string_view socket : {kSocketRightHand, kSocketLeftHand, kSocketBack, kSocketHeadTop}) {
                CHECK(b.rig.socket(socket) >= 0);
            }
        }
    }
}

TEST_CASE("characters: arms stay attached to the torso however they swing") {
    // Each arm turns around a ball centered on its shoulder pivot, so the joint never
    // moves; the ball must reach into the torso.
    const CharacterDb& db = realDb();
    for (const RaceDef& race : db.races()) {
        for (const char* outfit : {"adventurer", "mage", "warrior"}) {
            const CharacterBuild b = buildCharacter(db, defaultAppearance(db, race.id, outfit), kAllMaterials);
            const engine::Vec3 shoulder = b.rig.restPivot(b.shape.bones.armR);
            float nearestTorso = 1e9f;
            for (const engine::SkinnedVertex& v : b.mesh.vertices) {
                if (v.bone == b.shape.bones.body) nearestTorso = std::min(nearestTorso, engine::length(v.position - shoulder));
            }
            INFO(race.id << " " << outfit);
            CHECK(nearestTorso < 0.075f * race.limbs * b.shape.scale);
        }
    }
}

TEST_CASE("characters: features follow the race, mirrored on both sides") {
    const CharacterDb& db = realDb();
    const auto build = [&](const char* race) { return buildCharacter(db, defaultAppearance(db, race, "adventurer"), kAllMaterials); };
    const CharacterBuild human = build("human");
    CHECK(human.shape.bones.earL < 0);
    CHECK(human.shape.bones.tail[0] < 0);
    CHECK_FALSE(human.shape.hasTail);
    const CharacterBuild cat = build("catfolk");
    CHECK(cat.shape.hasTail);
    CHECK(cat.shape.bones.tail[2] >= 0);
    CHECK(cat.shape.bones.earL >= 0);
    // The ears are mirror images.
    const engine::Vec3 l = cat.rig.restPivot(cat.shape.bones.earL), r = cat.rig.restPivot(cat.shape.bones.earR);
    CHECK(l.x == doctest::Approx(-r.x));
    CHECK(l.y == doctest::Approx(r.y));
    const CharacterBuild dragon = build("dragonkin");
    CHECK(dragon.shape.hasWings);
    CHECK(dragon.shape.wings == WingShape::Dragon);
    CHECK(dragon.shape.tail == TailShape::Lizard);
    // Dwarves are short and wide, elves tall.
    const CharacterBuild dwarf = build("dwarf"), elf = build("elf");
    CHECK(dwarf.shape.height < human.shape.height);
    CHECK(elf.shape.height > human.shape.height);
    CHECK(dwarf.shape.radius > human.shape.radius);
}

TEST_CASE("characters: appearances are pure functions of their seed, and vary") {
    const CharacterDb& db = realDb();
    std::set<std::string> races, hair;
    for (std::uint32_t seed = 1; seed <= 200; ++seed) {
        const Appearance a = randomAppearance(db, seed, "villager");
        const Appearance b = randomAppearance(db, seed, "villager");
        CHECK(a.race == b.race);
        CHECK(a.skin == b.skin);
        CHECK(a.hairStyle == b.hairStyle);
        CHECK(a.variation == b.variation);
        CHECK(a.variation != 0);
        races.insert(a.race);
        hair.insert(a.hairColor);
        // The race allows what was picked.
        const RaceDef* race = db.race(a.race);
        REQUIRE(race);
        CHECK(std::find(race->skins.begin(), race->skins.end(), a.skin) != race->skins.end());
        if (!race->hairStyles.empty()) {
            CHECK(std::find(race->hairStyles.begin(), race->hairStyles.end(), a.hairStyle) != race->hairStyles.end());
        }
    }
    CHECK(races.size() >= 8);
    CHECK(hair.size() >= 8);
    // Humans are the most common villagers (the highest weight).
    int humans = 0;
    for (std::uint32_t seed = 1; seed <= 400; ++seed) humans += randomAppearance(db, seed, "villager").race == "human";
    CHECK(humans > 60);
}

TEST_CASE("characters: outfits resolve options, and equipment replaces pieces slot by slot") {
    const Parsed p = parse(kMinimal);
    REQUIRE(p.ok);
    Appearance a = defaultAppearance(p.db, "human", "adventurer");
    Outfit worn = resolveOutfit(p.db, a);
    CHECK(worn[static_cast<std::size_t>(Slot::Chest)].kind == PieceKind::Tunic);
    CHECK(worn[static_cast<std::size_t>(Slot::Chest)].main == Dye::ofMaterial("tunic"));
    CHECK(worn[static_cast<std::size_t>(Slot::Feet)].kind == PieceKind::Shoes);
    CHECK(worn[static_cast<std::size_t>(Slot::Head)].kind == PieceKind::None);

    OutfitPiece helmet;
    helmet.kind = PieceKind::Helmet;
    helmet.main = {Dye::ofMaterial("metal")};
    a.equipment[static_cast<std::size_t>(Slot::Head)] = helmet;
    OutfitPiece barefoot;  // kind None: takes the shoes off
    a.equipment[static_cast<std::size_t>(Slot::Feet)] = barefoot;
    worn = resolveOutfit(p.db, a);
    CHECK(worn[static_cast<std::size_t>(Slot::Head)].kind == PieceKind::Helmet);
    CHECK(worn[static_cast<std::size_t>(Slot::Feet)].kind == PieceKind::None);
    CHECK(worn[static_cast<std::size_t>(Slot::Chest)].kind == PieceKind::Tunic);

    // A helmet adds geometry; it builds without materials (flat colors) too.
    const CharacterBuild plain = buildCharacter(p.db, defaultAppearance(p.db, "human", "adventurer"), {});
    const CharacterBuild armored = buildCharacter(p.db, a, {});
    CHECK(armored.mesh.vertices.size() > plain.mesh.vertices.size());

    // Villager options: all picked from the lists.
    const CharacterDb& db = realDb();
    std::set<std::string> chests;
    for (std::uint32_t seed = 1; seed <= 100; ++seed) {
        const Outfit o = resolveOutfit(db, randomAppearance(db, seed, "villager"));
        chests.insert(std::string(pieceKindName(o[static_cast<std::size_t>(Slot::Chest)].kind)));
    }
    CHECK(chests.size() >= 3);
}

TEST_CASE("characters: animation walks, breathes and keeps the rig's size") {
    const CharacterDb& db = realDb();
    const CharacterBuild b = buildCharacter(db, defaultAppearance(db, "catfolk", "warrior"), kAllMaterials);
    engine::Pose pose;
    CharacterMotion still;
    animateCharacter(b.shape, b.rig, still, pose);
    const engine::Pose standing = pose;
    CHECK(pose.rotation.size() == b.rig.size());
    // Standing: arms splay out symmetrically.
    const engine::Vec3 armR = pose.rotation[static_cast<std::size_t>(b.shape.bones.armR)];
    const engine::Vec3 armL = pose.rotation[static_cast<std::size_t>(b.shape.bones.armL)];
    CHECK(armR.z > 0.1f);
    CHECK(armL.z == doctest::Approx(-armR.z));
    // Mid-stride the legs swing opposite ways.
    CharacterMotion walk;
    walk.walkAmount = 1.0f;
    walk.walkPhase = engine::kPi * 0.5f;
    animateCharacter(b.shape, b.rig, walk, pose);
    const float legL = pose.rotation[static_cast<std::size_t>(b.shape.bones.legL)].x;
    const float legR = pose.rotation[static_cast<std::size_t>(b.shape.bones.legR)].x;
    CHECK(legL > 0.45f);
    CHECK(legR == doctest::Approx(-legL));
    CHECK(pose.rootOffset.y < 0.0f);  // the hips dip as the stride opens, so the feet stay down
    // The tail sways over time.
    CharacterMotion later = still;
    later.time = 0.7f;
    engine::Pose other;
    animateCharacter(b.shape, b.rig, later, other);
    const std::size_t tail = static_cast<std::size_t>(b.shape.bones.tail[1]);
    CHECK(other.rotation[tail].y != doctest::Approx(standing.rotation[tail].y));
    // An attack layer on the right arm only.
    engine::Pose swing(b.rig.size());
    swing.rotation[static_cast<std::size_t>(b.shape.bones.armR)] = {-2.0f, 0.0f, 0.4f};
    engine::Pose layered = pose;
    engine::blendPose(layered, swing, 1.0f, rightArmMask(b.rig, b.shape.bones));
    CHECK(layered.rotation[static_cast<std::size_t>(b.shape.bones.armR)].x == doctest::Approx(-2.0f));
    CHECK(layered.rotation[static_cast<std::size_t>(b.shape.bones.legL)].x == doctest::Approx(legL));
}

namespace {

// Where each foot's sole is in a pose (model space): the point under the leg's pivot at
// rest, carried by the leg's skinning matrix.
std::pair<engine::Vec3, engine::Vec3> feet(const CharacterBuild& b, const engine::Pose& pose) {
    BoneMatrices transforms{}, skin{};
    poseMatrices(b.rig, pose, transforms, skin);
    const auto sole = [&](int bone) {
        const engine::Vec3 pivot = b.rig.restPivot(bone);
        const engine::Vec4 p = skin[static_cast<std::size_t>(bone)] * engine::Vec4{pivot.x, 0.0f, pivot.z, 1.0f};
        return engine::Vec3{p.x, p.y, p.z};
    };
    return {sole(b.shape.bones.legL), sole(b.shape.bones.legR)};
}

engine::Vec3 rotationOf(const engine::Pose& pose, int bone) {
    return pose.rotation[static_cast<std::size_t>(bone)];
}
engine::Vec3 scaleOf(const engine::Pose& pose, int bone) {
    return pose.scale[static_cast<std::size_t>(bone)];
}

}  // namespace

TEST_CASE("animation: the feet stay planted through the walk and the combat stance, for every race") {
    const CharacterDb& db = realDb();
    for (const RaceDef& race : db.races()) {
        INFO(race.id);
        const CharacterBuild b = buildCharacter(db, defaultAppearance(db, race.id, "adventurer"), kAllMaterials);
        engine::Pose pose;
        for (int i = 0; i < 16; ++i) {
            CharacterMotion walk;
            walk.walkAmount = 1.0f;
            walk.speed = 1.5f;
            walk.walkPhase = engine::kTwoPi * static_cast<float>(i) / 16.0f;
            animateCharacter(b.shape, b.rig, walk, pose);
            const auto [l, r] = feet(b, pose);
            CHECK(std::fabs(std::min(l.y, r.y)) < 0.02f);  // one foot on the ground, none in it
            CHECK(std::max(l.y, r.y) < 0.12f * b.shape.height);  // the free foot lifts, not too high
        }
        CharacterMotion ready;
        ready.ready = 1.0f;
        animateCharacter(b.shape, b.rig, ready, pose);
        const auto [l, r] = feet(b, pose);
        CHECK(std::fabs(std::min(l.y, r.y)) < 0.02f);
        CHECK(l.z < r.z - 0.05f * b.shape.height);   // the left foot ahead
        CHECK(scaleOf(pose, b.shape.bones.legL).y < 0.96f);  // knees bent
    }
}

TEST_CASE("animation: a run leans, pumps and twists more than a walk; a stroll stays calm") {
    const CharacterDb& db = realDb();
    const CharacterBuild b = buildCharacter(db, defaultAppearance(db, "human", "adventurer"), kAllMaterials);
    const HumanoidBones& bones = b.shape.bones;
    const auto at = [&](float run, float sprint, float phase) {
        CharacterMotion m;
        m.walkAmount = 1.0f;
        m.speed = run > 0.0f ? 5.0f + 4.0f * sprint : 1.5f;
        m.run = run;
        m.sprint = sprint;
        m.walkPhase = phase;
        engine::Pose pose;
        animateCharacter(b.shape, b.rig, m, pose);
        return pose;
    };
    const engine::Pose stroll = at(0.0f, 0.0f, engine::kPi * 0.5f);
    const engine::Pose run = at(1.0f, 0.0f, engine::kPi * 0.5f);
    const engine::Pose sprint = at(1.0f, 1.0f, engine::kPi * 0.5f);
    // Leaning forward (negative x) more and more.
    CHECK(rotationOf(stroll, bones.body).x > -0.12f);
    CHECK(rotationOf(run, bones.body).x < rotationOf(stroll, bones.body).x - 0.08f);
    CHECK(rotationOf(sprint, bones.body).x < rotationOf(run, bones.body).x - 0.05f);
    // Arms pump opposite the legs, wider when running.
    const float strollArm = rotationOf(stroll, bones.armR).x - rotationOf(stroll, bones.armL).x;
    const float runArm = rotationOf(run, bones.armR).x - rotationOf(run, bones.armL).x;
    CHECK(strollArm > 0.2f);
    CHECK(runArm > strollArm + 0.3f);
    // Shoulders turn against the hips.
    CHECK(rotationOf(run, bones.root).y < 0.0f);
    CHECK(rotationOf(run, bones.body).y > -rotationOf(run, bones.root).y);
    // A run has a flight phase: at the open stride the body is up off the planted height.
    const auto [l, r] = feet(b, run);
    CHECK(std::min(l.y, r.y) > 0.01f);
    // ...and squashes and stretches: tall in the air, short over the planted foot.
    CHECK(scaleOf(run, bones.body).y > 1.0f);
    CHECK(scaleOf(at(1.0f, 0.0f, 0.0f), bones.body).y < 1.0f);
}

TEST_CASE("animation: turns bank, stops plant, jumps crouch, stretch and tuck, landings squash") {
    const CharacterDb& db = realDb();
    const CharacterBuild b = buildCharacter(db, defaultAppearance(db, "bunnyfolk", "adventurer"), kAllMaterials);
    const HumanoidBones& bones = b.shape.bones;
    engine::Pose pose;
    CharacterMotion turning;
    turning.walkAmount = 1.0f;
    turning.run = 1.0f;
    turning.speed = 5.0f;
    turning.turn = 1.0f;  // turning left
    animateCharacter(b.shape, b.rig, turning, pose);
    CHECK(rotationOf(pose, bones.root).z > 0.1f);  // leaning left, into the turn
    CHECK(pose.rootOffset.x < 0.0f);               // over the feet, not swinging them out

    CharacterMotion braking;
    braking.walkAmount = 0.5f;
    braking.speed = 2.0f;
    braking.accel = -1.0f;
    animateCharacter(b.shape, b.rig, braking, pose);
    CHECK(rotationOf(pose, bones.legL).x > 0.25f);  // a foot planted ahead
    CHECK(rotationOf(pose, bones.body).x > 0.0f);   // leaning back

    CharacterMotion takeoff;
    takeoff.takeoff = 1.0f;
    animateCharacter(b.shape, b.rig, takeoff, pose);
    CHECK(scaleOf(pose, bones.body).y < 1.0f);  // the first frames crouch
    takeoff.takeoff = 0.5f;
    takeoff.air = 1.0f;
    takeoff.verticalSpeed = 7.0f;
    animateCharacter(b.shape, b.rig, takeoff, pose);
    CHECK(scaleOf(pose, bones.body).y > 1.05f);  // then stretch
    CharacterMotion apex;
    apex.air = 1.0f;
    animateCharacter(b.shape, b.rig, apex, pose);
    CHECK(rotationOf(pose, bones.legL).x > 0.6f);    // tucked
    CHECK(scaleOf(pose, bones.legL).y < 0.85f);
    CharacterMotion falling = apex;
    falling.verticalSpeed = -9.0f;
    animateCharacter(b.shape, b.rig, falling, pose);
    CHECK(rotationOf(pose, bones.legL).x < 0.6f);    // reaching down
    CHECK(rotationOf(pose, bones.armR).z > 1.0f);    // arms up for balance

    CharacterMotion landing;
    landing.land = 1.0f;
    animateCharacter(b.shape, b.rig, landing, pose);
    CHECK(pose.rootOffset.y < -0.08f * b.shape.hipHeight);  // sunk
    CHECK(scaleOf(pose, bones.body).y < 1.0f);
    const auto [l, r] = feet(b, pose);
    CHECK(std::fabs(std::min(l.y, r.y)) < 0.02f);  // ...with the feet still on the ground
}
