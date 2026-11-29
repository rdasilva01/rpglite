#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <vector>

#include "engine/anim/rig.h"
#include "engine/core/file.h"
#include "engine/math/scalar.h"
#include "game/character/appearance.h"
#include "game/character/character_anim.h"
#include "game/character/character_builder.h"
#include "game/character/character_db.h"
#include "game/character/face.h"
#include "game/character/head_shape.h"
#include "game/player/player_controller.h"

using namespace rpg;
using engine::Vec3;

namespace {

const CharacterDb& faceDb() {
    static const CharacterDb db = [] {
        CharacterDb d;
        std::vector<std::string> errors;
        if (const std::optional<std::string> text = engine::readTextFile(RPGLITE_ASSET_DIR "/data/characters.txt")) {
            CharacterDb::parse(*text, d, errors);
        }
        return d;
    }();
    return db;
}

const MaterialLookup kAllMaterials = [](std::string_view) { return 0; };

// The blinks of a seed over `seconds`: when each starts (the eyes begin to close).
std::vector<float> blinkStarts(std::uint32_t seed, float seconds) {
    std::vector<float> starts;
    bool closed = false;
    for (float t = 0.0f; t < seconds; t += 1.0f / 240.0f) {
        const bool now = blinkAt(t, seed) > 0.0f;
        if (now && !closed) starts.push_back(t);
        closed = now;
    }
    return starts;
}

Vec3 scaleOf(const engine::Pose& pose, int bone) {
    return pose.scale[static_cast<std::size_t>(bone)];
}

std::vector<int> faceBones(const HumanoidBones& b) {
    return {b.eyes, b.eyesShut, b.eyesSqueezed, b.eyesX, b.browL, b.browR, b.mouth};
}

// Every triangle of a mesh faces the way its vertices' normals say (counter-clockwise from
// outside), apart from the zero-area ones at poles.
void checkOutward(const engine::MeshData& m) {
    int wrong = 0, total = 0;
    for (std::size_t i = 0; i + 2 < m.indices.size(); i += 3) {
        const engine::LitVertex& a = m.vertices[m.indices[i]];
        const engine::LitVertex& b = m.vertices[m.indices[i + 1]];
        const engine::LitVertex& c = m.vertices[m.indices[i + 2]];
        const Vec3 n = engine::cross(b.position - a.position, c.position - a.position);
        if (engine::length(n) < 1e-9f) continue;
        ++total;
        if (engine::dot(n, a.normal + b.normal + c.normal) <= 0.0f) ++wrong;
    }
    CHECK(total > 0);
    CHECK(wrong == 0);
}

}  // namespace

TEST_CASE("face: blinks every few seconds, briefly, out of step for each seed, the same every time") {
    std::set<int> firstBlinks;
    for (std::uint32_t seed = 1; seed <= 12; ++seed) {
        INFO("seed " << seed);
        const std::vector<float> starts = blinkStarts(seed, 120.0f);
        CHECK(starts.size() >= 22);  // a slot of 4 s holds one, sometimes two
        CHECK(starts.size() <= 40);
        for (std::size_t i = 1; i < starts.size(); ++i) {
            CHECK(starts[i] - starts[i - 1] >= 0.2f);   // a double blink at the closest
            CHECK(starts[i] - starts[i - 1] <= 7.5f);   // never a long stare
        }
        // Each blink is short: shut for well under a fifth of a second.
        float longest = 0.0f, run = 0.0f;
        for (float t = 0.0f; t < 60.0f; t += 1.0f / 240.0f) {
            run = blinkAt(t, seed) > 0.0f ? run + 1.0f / 240.0f : 0.0f;
            longest = std::max(longest, run);
            CHECK(blinkAt(t, seed) >= 0.0f);
            CHECK(blinkAt(t, seed) <= 1.0f);
            CHECK(blinkAt(t, seed) == blinkAt(t, seed));
        }
        CHECK(longest < 0.2f);
        firstBlinks.insert(static_cast<int>(starts.front() * 10.0f));
    }
    // Twelve characters don't blink in lockstep.
    CHECK(firstBlinks.size() >= 8);
    int together = 0, apart = 0;
    for (float t = 0.0f; t < 120.0f; t += 1.0f / 60.0f) {
        const bool a = blinkAt(t, 7) > 0.5f, b = blinkAt(t, 8) > 0.5f;
        together += a && b;
        apart += a != b;
    }
    CHECK(apart > 10 * together);
}

TEST_CASE("face: a talking mouth opens and closes by syllable, with pauses, and stays shut otherwise") {
    int open = 0, shut = 0, pauses = 0;
    float most = 0.0f;
    for (float t = 0.0f; t < 10.0f; t += 1.0f / 60.0f) {
        const float m = chatterAt(t, 42);
        CHECK(m >= 0.0f);
        CHECK(m <= 1.0f);
        most = std::max(most, m);
        open += m > 0.3f;
        shut += m < 0.05f;
    }
    for (int k = 0; k < 70; ++k) pauses += chatterAt((static_cast<float>(k) + 0.5f) / 7.2f, 42) == 0.0f;
    CHECK(most > 0.8f);
    CHECK(open > 150);
    CHECK(shut > 60);
    CHECK(pauses >= 3);
    CHECK(pauses <= 25);
    // Not speaking: the mouth stays shut whatever the clock.
    CharacterMotion quiet;
    for (float t = 0.0f; t < 5.0f; t += 0.1f) {
        quiet.time = t;
        CHECK(faceOf(quiet).mouth == 0.0f);
    }
    CharacterMotion talking;
    talking.speak = 1.0f;
    float opened = 0.0f;
    for (float t = 0.0f; t < 2.0f; t += 1.0f / 60.0f) {
        talking.time = t;
        opened = std::max(opened, faceOf(talking).mouth);
    }
    CHECK(opened > 0.5f);
}

TEST_CASE("face: poseFace shows one set of eyes at a time, opens the mouth and turns the brows") {
    const CharacterBuild b = buildCharacter(faceDb(), defaultAppearance(faceDb(), "human", "adventurer"), kAllMaterials);
    const HumanoidBones& bn = b.shape.bones;
    const auto pose = [&](const FaceState& f) {
        engine::Pose p(b.rig.size());
        poseFace(bn, f, p);
        return p;
    };
    const auto shown = [](Vec3 s) { return s.x > 0.0f && s.y > 0.0f && s.z > 0.0f; };
    {  // At rest: open eyes, the mouth shut.
        const engine::Pose p = pose({});
        CHECK(scaleOf(p, bn.eyes).y == doctest::Approx(1.0f));
        CHECK_FALSE(shown(scaleOf(p, bn.eyesShut)));
        CHECK_FALSE(shown(scaleOf(p, bn.eyesSqueezed)));
        CHECK_FALSE(shown(scaleOf(p, bn.eyesX)));
        CHECK_FALSE(shown(scaleOf(p, bn.mouth)));
    }
    {  // Closing: squashed; shut: the arcs instead.
        FaceState f;
        f.blink = 0.3f;
        CHECK(scaleOf(pose(f), bn.eyes).y < 0.8f);
        CHECK(scaleOf(pose(f), bn.eyes).y > 0.0f);
        f.blink = 1.0f;
        const engine::Pose p = pose(f);
        CHECK_FALSE(shown(scaleOf(p, bn.eyes)));
        CHECK(shown(scaleOf(p, bn.eyesShut)));
    }
    {  // Hurt: > <, an open mouth, the brows up at the middle.
        FaceState f;
        f.squeeze = 1.0f;
        f.blink = 1.0f;
        const engine::Pose p = pose(f);
        CHECK(shown(scaleOf(p, bn.eyesSqueezed)));
        CHECK_FALSE(shown(scaleOf(p, bn.eyes)));
        CHECK_FALSE(shown(scaleOf(p, bn.eyesShut)));
        CHECK(shown(scaleOf(p, bn.mouth)));
        CHECK(p.rotation[static_cast<std::size_t>(bn.browR)].z < 0.0f);
    }
    {  // Knocked out: X over everything.
        FaceState f;
        f.knockedOut = true;
        f.squeeze = 1.0f;
        const engine::Pose p = pose(f);
        CHECK(shown(scaleOf(p, bn.eyesX)));
        CHECK_FALSE(shown(scaleOf(p, bn.eyesSqueezed)));
        CHECK_FALSE(shown(scaleOf(p, bn.eyes)));
    }
    {  // Determined: the brows' inner ends come down, mirrored.
        FaceState f;
        f.frown = 1.0f;
        const engine::Pose p = pose(f);
        const Vec3 r = p.rotation[static_cast<std::size_t>(bn.browR)], l = p.rotation[static_cast<std::size_t>(bn.browL)];
        CHECK(r.z > 0.2f);
        CHECK(l.z == doctest::Approx(-r.z));
        // The right brow's inner end (toward the middle) goes down.
        BoneMatrices transforms{}, skin{};
        poseMatrices(b.rig, p, transforms, skin);
        float innerRest = 1e9f, innerPosed = 0.0f;
        for (const engine::SkinnedVertex& v : b.mesh.vertices) {
            if (v.bone != bn.browR || v.position.x > 0.09f * b.shape.scale) continue;
            if (v.position.y < innerRest) {
                innerRest = v.position.y;
                innerPosed = engine::skinnedPosition(v, std::span<const engine::Mat4>(skin.data(), skin.size())).y;
            }
        }
        CHECK(innerRest < 1e8f);
        CHECK(innerPosed < innerRest - 0.004f * b.shape.scale);
    }
}

TEST_CASE("face: every race has the face bones on its head, its parts unoutlined, within the bone limit") {
    const CharacterDb& db = faceDb();
    for (const RaceDef& race : db.races()) {
        for (const OutfitDef& outfit : db.outfits()) {
            const CharacterBuild b = buildCharacter(db, defaultAppearance(db, race.id, outfit.id), kAllMaterials);
            INFO(race.id << " " << outfit.id);
            CHECK(b.rig.size() <= static_cast<std::size_t>(kMaxCharacterBones));
            const HumanoidBones& bn = b.shape.bones;
            for (const int bone : faceBones(bn)) {
                REQUIRE(bone >= 0);
                CHECK(b.rig.bones[static_cast<std::size_t>(bone)].parent == bn.head);
            }
            std::set<int> used;
            for (const engine::SkinnedVertex& v : b.mesh.vertices) {
                const std::vector<int> face = faceBones(bn);
                if (std::find(face.begin(), face.end(), static_cast<int>(v.bone)) == face.end()) continue;
                used.insert(v.bone);
                CHECK((v.flags & engine::kVertexNoOutline) != 0);
            }
            CHECK(used.size() == 7);  // every face bone holds a part
            // A blink collapses the open eyes; the closed ones show where they were.
            engine::Pose p(b.rig.size());
            FaceState shut;
            shut.blink = 1.0f;
            poseFace(bn, shut, p);
            BoneMatrices transforms{}, skin{};
            poseMatrices(b.rig, p, transforms, skin);
            const std::span<const engine::Mat4> skins(skin.data(), skin.size());
            Vec3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
            float closedSpread = 0.0f;
            for (const engine::SkinnedVertex& v : b.mesh.vertices) {
                const Vec3 at = engine::skinnedPosition(v, skins);
                if (v.bone == bn.eyes) {
                    lo = {std::min(lo.x, at.x), std::min(lo.y, at.y), std::min(lo.z, at.z)};
                    hi = {std::max(hi.x, at.x), std::max(hi.y, at.y), std::max(hi.z, at.z)};
                }
                if (v.bone == bn.eyesShut) closedSpread = std::max(closedSpread, std::fabs(at.x));
            }
            CHECK(engine::length(hi - lo) < 1e-5f);
            CHECK(closedSpread > 0.1f * b.shape.scale);
        }
    }
    // The fullest rig the data allows: ears, a ponytail, a cape, wings and a tail.
    CharacterDb db2 = faceDb();
    RaceDef everything = *db.race("catfolk");
    everything.id = "everything";
    for (const RaceDef& r : db.races()) {
        for (const Feature& f : r.features) {
            if (f.kind == FeatureKind::Wings) everything.features.push_back(f);
        }
    }
    db2.addRace(everything);
    Appearance a = defaultAppearance(db2, "everything", "warrior");
    a.hairStyle = "ponytail";
    const CharacterBuild most = buildCharacter(db2, a, kAllMaterials);
    CHECK(most.shape.bones.wingR >= 0);
    CHECK(most.shape.bones.tail[2] >= 0);
    CHECK(most.shape.bones.hair >= 0);
    CHECK(most.shape.bones.cape >= 0);
    CHECK(most.rig.size() <= static_cast<std::size_t>(kMaxCharacterBones));
}

TEST_CASE("face: the player squeezes its eyes shut when hurt, and shows X eyes once defeated") {
    const CharacterBuild b = buildCharacter(faceDb(), defaultAppearance(faceDb(), "human", "adventurer"), kAllMaterials);
    const HumanoidBones& bn = b.shape.bones;
    PlayerController pc;
    pc.assignModel(b);
    pc.place({}, 0.0f);
    const GroundFn flat = [](float, float) { return 0.0f; };
    std::vector<CharacterInstance> out;
    const auto step = [&](float seconds) {
        for (int i = 0; i < static_cast<int>(seconds * 60.0f); ++i) {
            pc.beginTick();
            pc.move({}, 0.0f, 1.0f / 60.0f, flat, {});
            pc.tickStatus(1.0f / 60.0f);
        }
        out.clear();
        pc.collect(1.0f, {}, flat, out);
    };
    step(0.2f);
    CHECK(scaleOf(pc.pose(), bn.eyesSqueezed).x == 0.0f);
    pc.beginTick();
    pc.hurt(10.0f, {0.0f, 0.0f, 1.0f}, 0.0f, false);
    pc.tickStatus(1.0f / 60.0f);
    out.clear();
    pc.collect(1.0f, {}, flat, out);
    CHECK(scaleOf(pc.pose(), bn.eyesSqueezed).x > 0.0f);
    CHECK(scaleOf(pc.pose(), bn.mouth).y > 0.0f);
    step(0.8f);  // gone a moment later
    CHECK(scaleOf(pc.pose(), bn.eyesSqueezed).x == 0.0f);
    // In a fight the brows come down.
    PlayerPoseLayers fighting;
    fighting.ready = 1.0f;
    out.clear();
    pc.collect(1.0f, fighting, flat, out);
    CHECK(pc.pose().rotation[static_cast<std::size_t>(bn.browR)].z > 0.2f);
    // Defeated: X eyes.
    pc.beginTick();
    pc.hurt(1000.0f, {0.0f, 0.0f, 1.0f}, 0.0f, false);
    step(0.5f);
    CHECK_FALSE(pc.alive());
    CHECK(scaleOf(pc.pose(), bn.eyesX).x > 0.0f);
    CHECK(scaleOf(pc.pose(), bn.eyes).x == 0.0f);
}

TEST_CASE("head: the skull is wider than tall, full in the cheeks, narrow at the chin") {
    const HeadShape head{{0.0f, 1.0f, 0.0f}, 1.0f};
    const float wide = head.radius({1.0f, 0.0f, 0.0f}), tall = head.radius({0.0f, 1.0f, 0.0f});
    CHECK(wide > tall);
    // The face is wider at the cheeks than at the chin.
    const auto halfWidthAt = [&](float y) {
        float most = 0.0f;
        for (float x = 0.0f; x < 0.5f; x += 0.002f) {
            const Vec3 d = head.frontDir(x, y);
            const Vec3 p = head.point(d);
            if (std::fabs(p.x - x) < 0.003f && std::fabs(p.y - y) < 0.003f) most = x;
        }
        return most;
    };
    const float cheeks = halfWidthAt(0.88f), chin = halfWidthAt(0.73f);
    CHECK(cheeks > 0.3f);
    CHECK(chin < 0.8f * cheeks);
    // frontDir finds the skin in front of a point of the face.
    const Vec3 p = head.point(head.frontDir(0.12f, 0.95f));
    CHECK(p.x == doctest::Approx(0.12f).epsilon(0.002));
    CHECK(p.y == doctest::Approx(0.95f).epsilon(0.002));
    CHECK(p.z < -0.2f);
    // Normals point out.
    for (float psi = -3.0f; psi < 3.1f; psi += 0.5f) {
        for (float theta = 0.2f; theta < 3.0f; theta += 0.4f) {
            const Vec3 d = headDir(psi, theta);
            CHECK(engine::dot(head.normal(d), d) > 0.5f);
        }
    }
}

TEST_CASE("head: shells sit off the skull with closed edges, locks and curtains face outward") {
    const HeadShape head{{0.0f, 0.0f, 0.0f}, 1.0f};
    const engine::Surface s = engine::flatSurface({200, 150, 100, 255});
    HeadShell cap;
    cap.top = [](float) { return 0.0f; };
    cap.bottom = [](float psi) { return 1.0f + 0.5f * std::fabs(psi) / engine::kPi; };
    cap.lift = [](float, float t) { return lipLift(t, 0.03f, 0.1f, 0.005f); };
    cap.rows = shellRows(10, 4, 0.1f);
    const engine::MeshData m = buildShell(head, cap, s);
    checkOutward(m);
    // Inside the lip it stands 3 cm off the skin; its edge ends under the skin.
    CHECK(lipLift(0.5f, 0.03f, 0.1f, 0.005f) == doctest::Approx(0.03f));
    CHECK(lipLift(1.0f, 0.03f, 0.1f, 0.005f) == doctest::Approx(-0.005f));
    for (const engine::LitVertex& v : m.vertices) {
        const float r = engine::length(v.position);
        CHECK(r > head.radius(engine::normalize(v.position)) - 0.006f);
    }

    const LockKnot knots[] = {{{0.0f, 0.3f, -0.1f}, {0.0f, 0.0f, -1.0f}, 0.05f, 0.02f},
                              {{0.0f, 0.1f, -0.32f}, {0.0f, 0.2f, -1.0f}, 0.06f, 0.02f},
                              {{0.02f, -0.1f, -0.34f}, {0.0f, 0.0f, -1.0f}, 0.01f, 0.01f}};
    const LockMesh lock = buildLock(knots, s, 10, 10);
    checkOutward(lock.mesh);
    REQUIRE(lock.along.size() == lock.mesh.vertices.size());
    CHECK(lock.along.front() == 0.0f);
    CHECK(lock.along.back() == 1.0f);

    std::vector<CurtainColumn> columns;
    for (int j = 0; j < 6; ++j) {
        const float x = -0.2f + 0.08f * static_cast<float>(j);
        const float t = j == 0 || j == 5 ? 0.0f : 0.02f;
        columns.push_back({{{x, 0.0f, 0.3f}, {x, -0.2f, 0.32f}, {x, -0.5f, 0.3f}}, {{0, 0, 1}, {0, 0, 1}, {0, 0, 1}}, {t, t, t}});
    }
    checkOutward(buildCurtain(columns, s, 4));
}

TEST_CASE("characters: haircolor lines give brow colors") {
    CharacterDb db;
    std::vector<std::string> errors;
    CHECK(CharacterDb::parse(R"(haircolor hair_pink brows=Rose
haircolor hair_mint shade=Forest
hairstyle short
  piece cap
race human
  name Human
  skin PeachLight
  eyes Black
  hair hair_pink
class adventurer
  name Adventurer
)",
                             db, errors) == false);
    CHECK(db.browColor("hair_pink") == Pal::Rose);
    CHECK(db.browColor("hair_unknown") == Pal::Umber);
    REQUIRE(errors.size() == 1);
    CHECK(errors.front().rfind("line 2:", 0) == 0);
    // The real data names a brow color for every hair color a race uses.
    for (const RaceDef& race : faceDb().races()) {
        for (const std::string& hair : race.hairColors) {
            INFO(race.id << " " << hair);
            const bool named = faceDb().browColor(hair) != Pal::Umber || hair == "hair_brown" || hair == "hair_auburn";
            CHECK(named);
        }
    }
}
