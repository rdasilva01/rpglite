#include <doctest/doctest.h>

#include <chrono>
#include <cstdlib>
#include <string>
#include <vector>

#include "creature_pictures.h"
#include "engine/platform/screenshot.h"
#include "game/creatures/creature_skin.h"
#include "game/creatures/skeleton.h"
#include "game/palette.h"

using namespace rpg;
using engine::Vec3;

namespace {

SkinPaint flat(Pal pal) {
    const engine::Rgb8 c = color(pal);
    return {{c.r, c.g, c.b, 255}, -1, 0.5f};
}

// A fox written out by hand: four spine bones (loin, chest, neck, head), a bushy tail of
// four, hind legs of three segments (knee forward, hock back) and front legs of two.
SkeletonPlan foxPlan() {
    SkeletonPlan p;
    p.spine = 4;
    p.rumpWidth = 0.105f, p.rumpHeight = 0.115f;
    p.bones[0] = {0.2f, 4.0f, 0.09f, 0.095f};
    p.bones[1] = {0.2f, -6.0f, 0.115f, 0.14f};
    p.bones[2] = {0.12f, 50.0f, 0.08f, 0.085f};
    p.bones[3] = {0.12f, 8.0f, 0.15f, 0.118f};
    p.headBend = -64.0f;
    p.muzzle = 0.15f, p.muzzleWidth = 0.088f, p.muzzleHeight = 0.07f, p.nose = 0.4f, p.muzzleSet = -0.32f;
    p.tail = 4, p.tailLength = 0.52f, p.tailRaise = -22.0f, p.tailCurl = 9.0f;
    p.tailThick = {0.04f, 0.085f, 0.1f, 0.08f, 0.022f};
    p.limbs = 2;
    p.limb[0] = {LimbKind::Leg, 0, 3, 0.5f, -0.35f, {0.15f, 0.15f, 0.1f}, {0.085f, 0.05f, 0.032f, 0.03f}, {48.0f, -62.0f}, 0.0f, 1.0f};
    p.limb[1] = {LimbKind::Leg, 2, 2, 0.5f, -0.45f, {0.17f, 0.17f, 0.1f}, {0.07f, 0.042f, 0.032f, 0.03f}, {-14.0f, 0.0f}, 0.0f, 1.0f};
    return p;
}

// The fox's colors on its chains: a cream underside, bib and muzzle, dark stockings, a white tail tip.
std::vector<SkinPaint> foxPaints(Skeleton& sk) {
    sk.chains[0].zones = {{0.0f, 0, 1}, {sk.skullAt + 0.75f, 1, -1}};
    sk.chains[0].belly = 2.15f;
    if (sk.tailChain >= 0) sk.chains[static_cast<std::size_t>(sk.tailChain)].zones = {{0.0f, 0, -1}, {3.1f, 1, -1}};
    for (const SkeletonLimb& limb : sk.limbs) {
        sk.chains[static_cast<std::size_t>(limb.chain)].zones = {{0.0f, 0, -1}, {static_cast<float>(limb.segments) - 0.9f, 2, -1}};
    }
    return {flat(Pal::Peach), flat(Pal::Cream), flat(Pal::Umber)};
}

// Very different bodies from the same code.
// A long spine on short legs, with a long tail.
SkeletonPlan longPlan() {
    SkeletonPlan p;
    p.spine = 5;
    p.rumpWidth = 0.075f, p.rumpHeight = 0.075f;
    p.bones[0] = {0.2f, 3.0f, 0.085f, 0.085f};
    p.bones[1] = {0.2f, 4.0f, 0.085f, 0.09f};
    p.bones[2] = {0.2f, -5.0f, 0.09f, 0.095f};
    p.bones[3] = {0.14f, 18.0f, 0.065f, 0.07f};
    p.bones[4] = {0.1f, 6.0f, 0.085f, 0.075f};
    p.headBend = -30.0f;
    p.muzzle = 0.13f, p.muzzleWidth = 0.06f, p.muzzleHeight = 0.045f, p.nose = 0.55f, p.muzzleSet = -0.25f;
    p.tail = 4, p.tailLength = 0.7f, p.tailRaise = -8.0f, p.tailCurl = 6.0f;
    p.tailThick = {0.055f, 0.05f, 0.04f, 0.028f, 0.014f};
    p.limbs = 2;
    p.limb[0] = {LimbKind::Leg, 0, 2, 0.75f, -0.4f, {0.075f, 0.075f, 0.05f}, {0.05f, 0.035f, 0.03f, 0.03f}, {40.0f, 0.0f}, 0.0f, 1.2f};
    p.limb[1] = {LimbKind::Leg, 3, 2, 0.75f, -0.4f, {0.075f, 0.075f, 0.05f}, {0.05f, 0.035f, 0.03f, 0.03f}, {-40.0f, 0.0f}, 0.0f, 1.2f};
    return p;
}
// An upright biped with arms and a stub of a tail.
SkeletonPlan bipedPlan() {
    SkeletonPlan p;
    p.spine = 3;
    p.rumpWidth = 0.13f, p.rumpHeight = 0.12f;
    p.bones[0] = {0.16f, 78.0f, 0.14f, 0.13f};
    p.bones[1] = {0.16f, 6.0f, 0.11f, 0.1f};
    p.bones[2] = {0.14f, 4.0f, 0.15f, 0.14f};
    p.headBend = -84.0f;
    p.muzzle = 0.07f, p.muzzleWidth = 0.08f, p.muzzleHeight = 0.065f, p.nose = 0.7f, p.muzzleSet = -0.35f;
    p.tail = 2, p.tailLength = 0.16f, p.tailRaise = 30.0f, p.tailCurl = 20.0f;
    p.tailThick = {0.05f, 0.045f, 0.025f, 0.02f, 0.02f};
    p.limbs = 2;
    p.limb[0] = {LimbKind::Leg, 0, 2, 0.55f, 0.0f, {0.17f, 0.17f, 0.1f}, {0.085f, 0.06f, 0.045f, 0.04f}, {22.0f, 0.0f}, 0.0f, 1.3f};
    p.limb[1] = {LimbKind::Arm, 2, 2, 0.95f, 0.1f, {0.13f, 0.12f, 0.1f}, {0.055f, 0.042f, 0.036f, 0.03f}, {-30.0f, 0.0f}, 12.0f, 1.2f};
    return p;
}
// Three pairs of legs under a level spine.
SkeletonPlan sixLegPlan() {
    SkeletonPlan p;
    p.spine = 4;
    p.rumpWidth = 0.15f, p.rumpHeight = 0.13f;
    p.bones[0] = {0.22f, -3.0f, 0.13f, 0.11f};
    p.bones[1] = {0.2f, 3.0f, 0.14f, 0.12f};
    p.bones[2] = {0.2f, 4.0f, 0.11f, 0.1f};
    p.bones[3] = {0.1f, 10.0f, 0.12f, 0.1f};
    p.headBend = -24.0f;
    p.muzzle = 0.06f, p.muzzleWidth = 0.08f, p.muzzleHeight = 0.06f, p.nose = 0.7f, p.muzzleSet = -0.3f;
    p.tail = 1, p.tailLength = 0.1f, p.tailRaise = 10.0f;
    p.tailThick = {0.07f, 0.03f, 0.02f, 0.02f, 0.02f};
    p.limbs = 3;
    p.limb[0] = {LimbKind::Leg, 0, 2, 0.85f, -0.2f, {0.15f, 0.2f, 0.1f}, {0.06f, 0.04f, 0.03f, 0.03f}, {55.0f, 0.0f}, -14.0f, 1.0f};
    p.limb[1] = {LimbKind::Leg, 1, 2, 0.9f, -0.2f, {0.15f, 0.2f, 0.1f}, {0.06f, 0.04f, 0.03f, 0.03f}, {55.0f, 0.0f}, 0.0f, 1.0f};
    p.limb[2] = {LimbKind::Leg, 2, 2, 0.85f, -0.2f, {0.15f, 0.2f, 0.1f}, {0.06f, 0.04f, 0.03f, 0.03f}, {55.0f, 0.0f}, 14.0f, 1.0f};
    return p;
}
// No limbs at all: it lies on its belly and rears its front end.
SkeletonPlan serpentPlan() {
    SkeletonPlan p;
    p.spine = 5;
    p.rumpWidth = 0.07f, p.rumpHeight = 0.06f;
    p.bones[0] = {0.22f, 0.0f, 0.08f, 0.068f};
    p.bones[1] = {0.22f, 0.0f, 0.085f, 0.07f};
    p.bones[2] = {0.2f, 28.0f, 0.08f, 0.066f};
    p.bones[3] = {0.18f, 40.0f, 0.07f, 0.06f};
    p.bones[4] = {0.12f, -10.0f, 0.095f, 0.07f};
    p.headBend = -64.0f;
    p.muzzle = 0.08f, p.muzzleWidth = 0.075f, p.muzzleHeight = 0.05f, p.nose = 0.7f, p.muzzleSet = -0.1f;
    p.tail = 4, p.tailLength = 0.7f, p.tailRaise = 0.0f, p.tailCurl = 0.0f;
    p.tailThick = {0.055f, 0.05f, 0.04f, 0.026f, 0.012f};
    return p;
}
// One bone, no limbs, no muzzle: a blob.
SkeletonPlan blobPlan() {
    SkeletonPlan p;
    p.spine = 1;
    p.rumpWidth = 0.2f, p.rumpHeight = 0.17f;
    p.bones[0] = {0.1f, 0.0f, 0.22f, 0.2f};
    p.muzzle = 0.0f;
    return p;
}

// One row of a sheet: the skeleton with its section rings and the skin over it, from the
// side and from three quarters.
void row(pictures::Canvas& canvas, int top, int cell, const Skeleton& sk, const CreatureSkin& skin) {
    Vec3 lo, hi;
    skin.mesh.bounds(lo, hi);
    const float yaws[2] = {-1.5708f, -2.25f};
    const float pitches[2] = {0.0f, 0.2f};
    for (int v = 0; v < 2; ++v) {
        pictures::View view;
        view.yaw = yaws[v], view.pitch = pitches[v];
        view.top = top, view.size = cell;
        view.left = (2 * v) * cell;
        view.fit(lo, hi);
        const pictures::Rgba8 ghost{226, 221, 212, 255};
        pictures::fill(canvas, view, skin.mesh, &ghost);
        pictures::bones(canvas, view, sk);
        view.left = (2 * v + 1) * cell;
        pictures::fill(canvas, view, skin.mesh);
        pictures::ink(canvas, view);
    }
}

}  // namespace

// Not a check: with RPGLITE_PICTURES=<dir> it draws skeletons and their skins there.
TEST_CASE("creatures: skeleton pictures" * doctest::skip()) {
    const char* dir = std::getenv("RPGLITE_PICTURES");
    if (!dir) return;
    constexpr int kCell = 440;
    const auto build = [&](const SkeletonPlan& plan, const char* name, Skeleton& sk, CreatureSkin& skin, bool fox) {
        sk = buildSkeleton(plan);
        std::vector<SkinPaint> paints = {flat(Pal::Mint), flat(Pal::Cream), flat(Pal::Forest)};
        if (fox) {
            paints = foxPaints(sk);
        } else {
            sk.chains[0].zones = {{0.0f, 0, 1}};
            for (const SkeletonLimb& limb : sk.limbs) {
                sk.chains[static_cast<std::size_t>(limb.chain)].zones = {{0.0f, 0, -1}, {static_cast<float>(limb.segments) - 0.5f, 2, -1}};
            }
        }
        const auto start = std::chrono::steady_clock::now();
        skin.build(sk.chains, paints, sk.mirror);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        MESSAGE(std::string(name) << ": " << sk.rig.size() << " bones, " << skin.stats.vertices << " vertices, " << skin.stats.triangles << " triangles, cell "
                     << skin.stats.cell << " m, " << skin.stats.samples << " samples, " << ms << " ms");
    };
    {
        Skeleton sk;
        CreatureSkin skin;
        build(foxPlan(), "fox", sk, skin, true);
        pictures::Canvas canvas(4 * kCell, kCell, {244, 240, 230, 255});
        row(canvas, 0, kCell, sk, skin);
        CHECK(engine::savePng(std::string(dir) + "/fox_skeleton.png", canvas.image));
    }
    {
        const SkeletonPlan plans[] = {longPlan(), bipedPlan(), sixLegPlan(), serpentPlan(), blobPlan()};
        const char* names[] = {"long spine, short legs", "upright biped with arms", "three leg pairs", "no limbs", "one bone"};
        constexpr int kSmall = 360;
        pictures::Canvas canvas(4 * kSmall, 5 * kSmall, {244, 240, 230, 255});
        for (int i = 0; i < 5; ++i) {
            Skeleton sk;
            CreatureSkin skin;
            build(plans[i], names[i], sk, skin, false);
            row(canvas, i * kSmall, kSmall, sk, skin);
        }
        CHECK(engine::savePng(std::string(dir) + "/skeleton_sheet.png", canvas.image));
    }
}
