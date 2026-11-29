#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <chrono>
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
            for (const engine::SkinnedVertex& v : b.mesh.vertices) {
                REQUIRE(v.bone < b.rig.size());
                REQUIRE(v.bone2 < b.rig.size());
            }
            // Feet on the ground, head at the race's height (hats, horns and ears may rise above).
            CHECK(b.shape.boundsMin.y == doctest::Approx(0.0f).epsilon(0.02).scale(1.0));
            CHECK(b.shape.height == doctest::Approx(race.height).epsilon(0.01));
            CHECK(b.shape.boundsMax.y >= race.height * 0.98f);
            CHECK(b.shape.boundsMax.y <= race.height * 1.75f);
            // Narrower than tall, and roughly centered.
            CHECK(b.shape.boundsMax.x - b.shape.boundsMin.x < race.height * 1.4f);
            CHECK(b.shape.boundsMax.x == doctest::Approx(-b.shape.boundsMin.x).epsilon(0.05).scale(1.0));
            // The humanoid bones and sockets are all there.
            const HumanoidBones& bones = b.shape.bones;
            for (const int bone : {bones.root, bones.body, bones.chest, bones.head, bones.armL, bones.armR, bones.forearmL,
                                   bones.forearmR, bones.legL, bones.legR, bones.shinL, bones.shinR, bones.footL,
                                   bones.footR}) {
                CHECK(bone >= 0);
            }
            for (const std::string_view socket : {kSocketRightHand, kSocketLeftHand, kSocketBack, kSocketHeadTop}) {
                CHECK(b.rig.socket(socket) >= 0);
            }
        }
    }
}

TEST_CASE("characters: arms stay attached to the torso however they swing") {
    // The top of each arm is a round cap centered on its shoulder pivot, just inside the
    // torso's edge: however the arm swings, the cap stays around the pivot (blended into
    // the chest), so the shoulder always looks attached.
    const CharacterDb& db = realDb();
    for (const RaceDef& race : db.races()) {
        for (const char* outfit : {"adventurer", "mage", "warrior"}) {
            const CharacterBuild b = buildCharacter(db, defaultAppearance(db, race.id, outfit), kAllMaterials);
            INFO(race.id << " " << outfit);
            const HumanoidBones& bones = b.shape.bones;
            const engine::Vec3 shoulder = b.rig.restPivot(bones.armR);
            const float armR = 0.06f * race.limbs * b.shape.scale;
            // The torso reaches past the pivot at shoulder height.
            float torsoReach = 0.0f;
            for (const engine::SkinnedVertex& v : b.mesh.vertices) {
                const bool torso = (v.bone == bones.body || v.bone == bones.chest) &&
                                   (v.bone2 == bones.body || v.bone2 == bones.chest);
                if (torso && std::fabs(v.position.y - shoulder.y) < 0.02f * b.shape.scale) {
                    torsoReach = std::max(torsoReach, v.position.x);
                }
            }
            CHECK(torsoReach > shoulder.x);
            for (const engine::Vec3 swing : {engine::Vec3{-2.5f, 0.0f, 0.3f}, engine::Vec3{1.5f, 0.0f, 1.2f},
                                             engine::Vec3{0.8f, -0.6f, 0.2f}, engine::Vec3{3.0f, 0.0f, 0.1f}}) {
                engine::Pose pose(b.rig.size());
                pose.rotation[static_cast<std::size_t>(bones.armR)] = swing;
                BoneMatrices transforms{}, skin{};
                poseMatrices(b.rig, pose, transforms, skin);
                for (const engine::SkinnedVertex& v : b.mesh.vertices) {
                    const bool arm = v.bone == bones.armR || v.bone2 == bones.armR;
                    const float rest = engine::length(v.position - shoulder);
                    if (!arm || rest > 0.9f * armR) continue;
                    const engine::Vec3 p = engine::skinnedPosition(v, std::span<const engine::Mat4>(skin.data(), skin.size()));
                    CHECK(engine::length(p - shoulder) < rest * 1.05f + 0.004f);
                }
            }
        }
    }
}

TEST_CASE("characters: the feet stand on the ground at rest, soles flat and toes forward") {
    const CharacterDb& db = realDb();
    for (const RaceDef& race : db.races()) {
        for (const OutfitDef& outfit : db.outfits()) {
            const CharacterBuild b = buildCharacter(db, defaultAppearance(db, race.id, outfit.id), kAllMaterials);
            INFO(race.id << " " << outfit.id);
            for (const int foot : {b.shape.bones.footL, b.shape.bones.footR}) {
                const engine::Vec3 ankle = b.rig.restPivot(foot);
                float lowest = 1e9f, toe = 1e9f, heel = -1e9f;
                int flat = 0;
                for (const engine::SkinnedVertex& v : b.mesh.vertices) {
                    if (v.bone != foot) continue;
                    lowest = std::min(lowest, v.position.y);
                    toe = std::min(toe, v.position.z);
                    heel = std::max(heel, v.position.z);
                    flat += v.position.y < 0.004f * b.shape.scale;
                }
                CHECK(lowest == doctest::Approx(0.0f).epsilon(0.003).scale(1.0));  // on the ground, not in it
                CHECK(flat >= 3);                                                     // a sole, not a point
                CHECK(toe < ankle.z - 0.08f * b.shape.scale);                         // toes forward
                CHECK(heel > ankle.z);
                CHECK(ankle.y == doctest::Approx(b.shape.limbs.ankle).epsilon(0.001).scale(1.0));
            }
            // Thigh and shin meet the ankle at rest, the leg hanging straight.
            const engine::Vec3 hip = b.rig.restPivot(b.shape.bones.legR);
            const engine::Vec3 knee = b.rig.restPivot(b.shape.bones.shinR);
            CHECK(hip.y - knee.y == doctest::Approx(b.shape.limbs.thigh).epsilon(0.001));
            CHECK(hip.x == doctest::Approx(knee.x));
            CHECK(hip.y == doctest::Approx(b.shape.hipHeight).epsilon(0.001));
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
    // Standing: arms splay out symmetrically, elbows soft.
    const engine::Vec3 armR = pose.rotation[static_cast<std::size_t>(b.shape.bones.armR)];
    const engine::Vec3 armL = pose.rotation[static_cast<std::size_t>(b.shape.bones.armL)];
    CHECK(armR.z > 0.1f);
    CHECK(armL.z == doctest::Approx(-armR.z));
    CHECK(pose.rotation[static_cast<std::size_t>(b.shape.bones.forearmR)].x > 0.1f);
    // At the left heel strike the left leg reaches forward and the right trails.
    CharacterMotion walk;
    walk.walkAmount = 1.0f;
    walk.speed = 1.5f;
    animateCharacter(b.shape, b.rig, walk, pose);
    const float legL = pose.rotation[static_cast<std::size_t>(b.shape.bones.legL)].x;
    const FeetPlacement feet = feetOf(b.shape, b.rig, pose);
    CHECK(legL > 0.3f);
    CHECK(feet.ankle[0].z < feet.ankle[1].z - 0.5f * b.shape.hipHeight);
    CHECK(pose.rootOffset.y < 0.0f);  // the hips dip as the stride opens, so the feet stay down
    // The tail sways over time.
    CharacterMotion later = still;
    later.time = 0.7f;
    engine::Pose other;
    animateCharacter(b.shape, b.rig, later, other);
    const std::size_t tail = static_cast<std::size_t>(b.shape.bones.tail[1]);
    CHECK(other.rotation[tail].y != doctest::Approx(standing.rotation[tail].y));
    // An attack layer on the right arm only (the forearm comes along).
    engine::Pose swing(b.rig.size());
    swing.rotation[static_cast<std::size_t>(b.shape.bones.armR)] = {-2.0f, 0.0f, 0.4f};
    swing.rotation[static_cast<std::size_t>(b.shape.bones.forearmR)] = {0.3f, 0.0f, 0.0f};
    engine::Pose layered = pose;
    engine::blendPose(layered, swing, 1.0f, rightArmMask(b.rig, b.shape.bones));
    CHECK(layered.rotation[static_cast<std::size_t>(b.shape.bones.armR)].x == doctest::Approx(-2.0f));
    CHECK(layered.rotation[static_cast<std::size_t>(b.shape.bones.forearmR)].x == doctest::Approx(0.3f));
    CHECK(layered.rotation[static_cast<std::size_t>(b.shape.bones.legL)].x == doctest::Approx(legL));
}

namespace {

// A foot's sole points in a pose (model space, moved by `travel` meters forward of where
// the character started, so planted points should stay put): the heel and the ball, as
// the animation rolls the foot about them.
struct Sole {
    engine::Vec3 heel, ball;
};
std::array<Sole, 2> soles(const CharacterBuild& b, const engine::Pose& pose, float travel = 0.0f) {
    const FeetPlacement feet = feetOf(b.shape, b.rig, pose);
    const LimbMeasures& l = b.shape.limbs;
    std::array<Sole, 2> out;
    for (std::size_t i = 0; i < 2; ++i) {
        const auto at = [&](engine::Vec3 local) {
            engine::Vec3 p = feet.ankle[i] + engine::transformDir(feet.frame[i], local);
            p.z -= travel;
            return p;
        };
        out[i] = {at({0.0f, -l.ankle, 0.8f * l.heel}), at({0.0f, -l.ankle, -0.6f * l.toe})};
    }
    return out;
}
float lowest(const Sole& s) {
    return std::min(s.heel.y, s.ball.y);
}

engine::Vec3 rotationOf(const engine::Pose& pose, int bone) {
    return pose.rotation[static_cast<std::size_t>(bone)];
}
engine::Vec3 scaleOf(const engine::Pose& pose, int bone) {
    return pose.scale[static_cast<std::size_t>(bone)];
}

// How far each foot's planted sole points slide over two cycles of a gait (meters, the
// worst step between samples, and the worst over one stance), and what the feet do.
struct GaitCheck {
    float worstStep = 0.0f;
    float worstSlide = 0.0f;
    float lowestSole = 1e9f;  // below 0: in the ground
    float highestLift = 0.0f;
    float maxBothUp = 0.0f;   // the highest both feet were off the ground at once (a flight)
    float minOneDown = 1e9f;  // the worst moment for the lower foot (a walk always has one down)
};
GaitCheck checkGait(const CharacterBuild& b, float speed, float run, float sprint) {
    GaitCheck c;
    const float stride = strideFor(speed, b.shape.hipHeight);
    constexpr int kSamples = 256;
    const float down = 0.0015f * b.shape.scale;
    std::array<engine::Vec3, 2> heelAt{}, ballAt{};
    std::array<bool, 2> heelDown{}, ballDown{};
    std::array<float, 2> slide{};
    engine::Pose pose;
    for (int i = 0; i <= kSamples; ++i) {
        CharacterMotion m;
        m.walkAmount = 1.0f;
        m.speed = speed;
        m.stride = stride;
        m.run = run;
        m.sprint = sprint;
        m.walkPhase = 2.0f * engine::kTwoPi * static_cast<float>(i) / kSamples;
        animateCharacter(b.shape, b.rig, m, pose);
        const std::array<Sole, 2> s = soles(b, pose, m.walkPhase / engine::kTwoPi * stride);
        c.minOneDown = std::min(c.minOneDown, std::min(lowest(s[0]), lowest(s[1])));
        c.maxBothUp = std::max(c.maxBothUp, std::min(lowest(s[0]), lowest(s[1])));
        for (std::size_t f = 0; f < 2; ++f) {
            c.lowestSole = std::min(c.lowestSole, lowest(s[f]));
            c.highestLift = std::max(c.highestLift, lowest(s[f]));
            const bool heel = s[f].heel.y < down, ball = s[f].ball.y < down;
            float moved = 0.0f;
            if (heel && heelDown[f]) moved = std::max(moved, engine::length(s[f].heel - heelAt[f]));
            if (ball && ballDown[f]) moved = std::max(moved, engine::length(s[f].ball - ballAt[f]));
            slide[f] = heel || ball ? slide[f] + moved : 0.0f;
            c.worstStep = std::max(c.worstStep, moved);
            c.worstSlide = std::max(c.worstSlide, slide[f]);
            heelAt[f] = s[f].heel;
            ballAt[f] = s[f].ball;
            heelDown[f] = heel;
            ballDown[f] = ball;
        }
    }
    return c;
}

}  // namespace

TEST_CASE("animation: planted feet don't slide through the walk, the run and the sprint, for every race") {
    const CharacterDb& db = realDb();
    for (const RaceDef& race : db.races()) {
        const CharacterBuild b = buildCharacter(db, defaultAppearance(db, race.id, "adventurer"), kAllMaterials);
        const float k = b.shape.scale;
        {
            INFO(race.id << " walk");
            const GaitCheck walk = checkGait(b, 1.5f, 0.0f, 0.0f);
            CHECK(walk.worstSlide < 0.012f * k);           // planted: the soles stay put
            CHECK(walk.lowestSole > -0.006f * k);          // never in the ground
            CHECK(walk.minOneDown < 0.006f * k);           // always a foot down
            CHECK(walk.highestLift > 0.025f * k);          // the swinging foot lifts...
            CHECK(walk.highestLift < 0.12f * b.shape.height);  // ...not too high
        }
        {
            INFO(race.id << " run");
            const GaitCheck run = checkGait(b, 5.0f, 1.0f, 0.0f);
            CHECK(run.worstSlide < 0.02f * k);
            CHECK(run.lowestSole > -0.008f * k);
            CHECK(run.maxBothUp > 0.012f * k);  // a flight between steps
            CHECK(run.highestLift > 0.08f * k);  // high knees, heels kicking up
        }
        {
            INFO(race.id << " sprint");
            const GaitCheck sprint = checkGait(b, 9.0f, 1.0f, 1.0f);
            CHECK(sprint.worstSlide < 0.03f * k);
            CHECK(sprint.lowestSole > -0.01f * k);
        }
    }
}

TEST_CASE("animation: the combat stance and the idle stand on bent knees, both feet down") {
    const CharacterDb& db = realDb();
    for (const RaceDef& race : db.races()) {
        INFO(race.id);
        const CharacterBuild b = buildCharacter(db, defaultAppearance(db, race.id, "adventurer"), kAllMaterials);
        engine::Pose pose;
        for (const float ready : {0.0f, 1.0f}) {
            CharacterMotion m;
            m.ready = ready;
            m.time = 2.0f;
            animateCharacter(b.shape, b.rig, m, pose);
            const std::array<Sole, 2> s = soles(b, pose);
            for (const Sole& sole : s) {
                CHECK(std::fabs(sole.heel.y) < 0.004f * b.shape.scale);
                CHECK(std::fabs(sole.ball.y) < 0.004f * b.shape.scale);
            }
            CHECK(rotationOf(pose, b.shape.bones.shinL).x < 0.0f);  // never locked straight
        }
        const std::array<Sole, 2> s = soles(b, pose);
        CHECK(s[0].heel.z < s[1].heel.z - 0.05f * b.shape.height);  // the left foot ahead
        CHECK(rotationOf(pose, b.shape.bones.shinL).x < -0.3f);      // knees bent
        CHECK(rotationOf(pose, b.shape.bones.shinR).x < -0.3f);
    }
}

TEST_CASE("animation: feet stand on slopes, the pelvis low enough for the downhill leg") {
    const CharacterDb& db = realDb();
    const CharacterBuild b = buildCharacter(db, defaultAppearance(db, "human", "adventurer"), kAllMaterials);
    // Up to the right and ahead (model space: x right, z back).
    const FootGround slope = [](float x, float z) { return 0.3f * x - 0.25f * z; };
    engine::Pose pose;
    CharacterMotion idle;
    animateCharacter(b.shape, b.rig, idle, pose, slope);
    for (const Sole& sole : soles(b, pose)) {
        CHECK(sole.heel.y - slope(sole.heel.x, sole.heel.z) == doctest::Approx(0.0f).epsilon(0.004).scale(1.0));
        CHECK(sole.ball.y - slope(sole.ball.x, sole.ball.z) == doctest::Approx(0.0f).epsilon(0.004).scale(1.0));
    }
    // The uphill (right) knee bends more than the downhill one.
    CHECK(rotationOf(pose, b.shape.bones.shinR).x < rotationOf(pose, b.shape.bones.shinL).x - 0.1f);
    // Walking up it, the planted foot is on the slope's surface.
    for (int i = 0; i < 16; ++i) {
        CharacterMotion walk;
        walk.walkAmount = 1.0f;
        walk.speed = 1.5f;
        walk.walkPhase = engine::kTwoPi * static_cast<float>(i) / 16.0f;
        animateCharacter(b.shape, b.rig, walk, pose, slope);
        const std::array<Sole, 2> s = soles(b, pose);
        float closest = 1e9f;
        for (const Sole& sole : s) {
            closest = std::min({closest, sole.heel.y - slope(sole.heel.x, sole.heel.z), sole.ball.y - slope(sole.ball.x, sole.ball.z)});
        }
        CHECK(closest == doctest::Approx(0.0f).epsilon(0.006).scale(1.0));
    }
}

TEST_CASE("animation: layers that move the hips keep the feet planted, spins carry them round") {
    const CharacterDb& db = realDb();
    const CharacterBuild b = buildCharacter(db, defaultAppearance(db, "human", "warrior"), kAllMaterials);
    const HumanoidBones& bones = b.shape.bones;
    engine::Pose base;
    FeetPlacement feet;
    CharacterMotion ready;
    ready.ready = 1.0f;
    animateCharacter(b.shape, b.rig, ready, base, {}, &feet);
    const FeetPlacement before = feetOf(b.shape, b.rig, base);
    for (int i = 0; i < 2; ++i) {
        CHECK(engine::length(before.ankle[static_cast<std::size_t>(i)] - feet.ankle[static_cast<std::size_t>(i)]) < 0.002f);
    }
    // A crouch and a lean forward: the knees bend, the feet stay.
    engine::Pose pose = base;
    pose.rootOffset += engine::Vec3{0.0f, -0.08f, -0.05f} * b.shape.scale;
    keepFeet(b.shape, b.rig, base, feet, pose, {1.0f, 1.0f});
    const FeetPlacement crouched = feetOf(b.shape, b.rig, pose);
    for (std::size_t i = 0; i < 2; ++i) CHECK(engine::length(crouched.ankle[i] - feet.ankle[i]) < 0.003f);
    CHECK(rotationOf(pose, bones.shinL).x < rotationOf(base, bones.shinL).x - 0.1f);
    // A half turn of the pelvis: the feet turn round with it, the legs uncrossed.
    pose = base;
    pose.rotation[static_cast<std::size_t>(bones.root)].y += engine::kPi;
    keepFeet(b.shape, b.rig, base, feet, pose, {1.0f, 1.0f});
    const FeetPlacement turned = feetOf(b.shape, b.rig, pose);
    CHECK(turned.ankle[0].x > 0.0f);  // the left foot is on the other side now
    CHECK(turned.ankle[1].x < 0.0f);
    // A leg the layer keys keeps the layer's angle, but doesn't sink into the ground.
    pose = base;
    pose.rootOffset.y -= 0.1f * b.shape.scale;
    keepFeet(b.shape, b.rig, base, feet, pose, {1.0f, 0.0f});
    CHECK(feetOf(b.shape, b.rig, pose).ankle[1].y > b.shape.limbs.ankle - 0.003f);
}

TEST_CASE("animation: a run leans and twists more than a walk, the arms swept back; a stroll stays calm") {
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
    const engine::Pose stroll = at(0.0f, 0.0f, 0.0f);
    const engine::Pose run = at(1.0f, 0.0f, 0.0f);
    const engine::Pose sprint = at(1.0f, 1.0f, 0.0f);
    // Leaning forward (negative x) more and more.
    CHECK(rotationOf(stroll, bones.body).x > -0.12f);
    CHECK(rotationOf(run, bones.body).x < rotationOf(stroll, bones.body).x - 0.08f);
    CHECK(rotationOf(sprint, bones.body).x < rotationOf(run, bones.body).x - 0.05f);
    // Strolling, the arms swing opposite the legs, the elbows soft; running, both sweep
    // back, straighter.
    const float strollArm = rotationOf(stroll, bones.armR).x - rotationOf(stroll, bones.armL).x;
    CHECK(strollArm > 0.2f);
    CHECK(rotationOf(stroll, bones.forearmR).x < 0.8f);
    CHECK(rotationOf(run, bones.armR).x < -0.6f);
    CHECK(rotationOf(run, bones.armL).x < -0.6f);
    CHECK(rotationOf(run, bones.forearmR).x < rotationOf(stroll, bones.forearmR).x);
    // Shoulders turn against the hips.
    const float hips = rotationOf(run, bones.root).y;
    const float shoulders = hips + rotationOf(run, bones.body).y + rotationOf(run, bones.chest).y;
    CHECK(hips < 0.0f);
    CHECK(shoulders > 0.05f);
    // The head stays steady: it takes back most of the twist.
    CHECK(std::fabs(shoulders + rotationOf(run, bones.head).y) < 0.5f * std::fabs(shoulders));
    // Squash and stretch: short over a planted foot, tall in the flight.
    float shortest = 2.0f, tallest = 0.0f;
    for (int i = 0; i < 32; ++i) {
        const float y = scaleOf(at(1.0f, 0.0f, engine::kTwoPi * static_cast<float>(i) / 32.0f), bones.body).y;
        shortest = std::min(shortest, y);
        tallest = std::max(tallest, y);
    }
    CHECK(shortest < 0.985f);
    CHECK(tallest > 1.015f);
    // Overlapping action: the elbows and the spine aren't in lockstep with the legs (their
    // extremes come a beat later).
    const engine::Pose later = at(0.0f, 0.0f, engine::kTwoPi * 0.08f);
    CHECK(rotationOf(later, bones.armR).x > rotationOf(stroll, bones.armR).x - 0.02f);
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
    CHECK(soles(b, pose)[0].heel.z < -0.15f * b.shape.hipHeight);  // a foot planted ahead
    CHECK(rotationOf(pose, bones.body).x > 0.0f);                   // leaning back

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
    CHECK(rotationOf(pose, bones.legL).x > 0.6f);   // tucked
    CHECK(rotationOf(pose, bones.shinL).x < -0.8f);
    const float tucked = rotationOf(pose, bones.legL).x;
    CharacterMotion falling = apex;
    falling.verticalSpeed = -9.0f;
    animateCharacter(b.shape, b.rig, falling, pose);
    CHECK(rotationOf(pose, bones.legL).x < tucked - 0.3f);  // reaching down
    CHECK(rotationOf(pose, bones.armR).z > 1.0f);           // arms up for balance

    CharacterMotion landing;
    landing.land = 1.0f;
    animateCharacter(b.shape, b.rig, landing, pose);
    CHECK(pose.rootOffset.y < -0.08f * b.shape.hipHeight);  // sunk
    CHECK(scaleOf(pose, bones.body).y < 1.0f);
    for (const Sole& sole : soles(b, pose)) CHECK(std::fabs(lowest(sole)) < 0.004f);  // ...with the feet still on the ground
}

TEST_CASE("characters: vertex counts" * doctest::skip()) {
    // rpglite_tests -tc="characters: vertex counts" --no-skip: the mesh size of every race in
    // every class and of a sample of villagers (a town shows ~40 of them).
    const CharacterDb& db = realDb();
    std::size_t total = 0, count = 0, most = 0, bones = 0;
    for (const RaceDef& race : db.races()) {
        for (const OutfitDef& outfit : db.outfits()) {
            const CharacterBuild b = buildCharacter(db, defaultAppearance(db, race.id, outfit.id), kAllMaterials);
            bones = std::max(bones, b.rig.size());
            total += b.mesh.vertices.size();
            most = std::max(most, b.mesh.vertices.size());
            ++count;
            if (outfit.id == "adventurer") {
                MESSAGE(race.id << " adventurer: " << b.mesh.vertices.size() << " vertices, " << b.mesh.indices.size() / 3
                                << " triangles, " << b.rig.size() << " bones");
            }
        }
    }
    MESSAGE("every race x outfit: " << total / count << " vertices on average, " << most << " at most; " << bones
                                     << " bones at most");
    std::size_t villagers = 0, triangles = 0;
    for (std::uint32_t seed = 1; seed <= 100; ++seed) {
        const CharacterBuild b = buildCharacter(db, randomAppearance(db, seed, "villager"), kAllMaterials);
        villagers += b.mesh.vertices.size();
        triangles += b.mesh.indices.size() / 3;
    }
    MESSAGE("villagers: " << villagers / 100 << " vertices, " << triangles / 100 << " triangles on average");
}

TEST_CASE("animation: timing" * doctest::skip()) {
    const CharacterDb& db = realDb();
    const CharacterBuild b = buildCharacter(db, defaultAppearance(db, "catfolk", "warrior"), kAllMaterials);
    const FootGround slope = [](float x, float z) { return 0.1f * x - 0.05f * z; };
    engine::Pose pose;
    BoneMatrices transforms{}, skin{};
    constexpr int kRuns = 20000;
    float sink = 0.0f;
    const auto time = [&](const char* what, auto&& body) {
        const auto start = std::chrono::steady_clock::now();
        for (int i = 0; i < kRuns; ++i) body(i);
        const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count() / kRuns;
        MESSAGE(std::string(what) << ": " << us << " us");
    };
    time("walk, flat", [&](int i) {
        CharacterMotion m;
        m.walkAmount = 1.0f;
        m.speed = 1.5f;
        m.walkPhase = 0.01f * static_cast<float>(i);
        animateCharacter(b.shape, b.rig, m, pose);
        sink += pose.rootOffset.y;
    });
    time("walk, slope", [&](int i) {
        CharacterMotion m;
        m.walkAmount = 1.0f;
        m.speed = 1.5f;
        m.walkPhase = 0.01f * static_cast<float>(i);
        animateCharacter(b.shape, b.rig, m, pose, slope);
        sink += pose.rootOffset.y;
    });
    time("pose matrices", [&](int) {
        poseMatrices(b.rig, pose, transforms, skin);
        sink += skin[3].m[0];
    });
    CHECK(sink != 12345.0f);
}
