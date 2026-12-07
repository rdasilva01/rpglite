#include "game/creatures/skeleton.h"

#include <algorithm>
#include <cmath>
#include <string>

#include "engine/math/scalar.h"

namespace rpg {

using engine::Vec3;

namespace {

// Directions in the plane the spine lies in: `pitch` radians up from straight ahead, and
// the up that goes with it.
Vec3 heading(float pitch) {
    return {0.0f, std::sin(pitch), -std::cos(pitch)};
}
Vec3 above(float pitch) {
    return {0.0f, std::cos(pitch), std::sin(pitch)};
}

// A limb's joints from its root, in the plane it bends in (x = 0), its bends scaled by
// `fold` and the line from its root to its end turned `rake` ahead of straight down.
struct LimbShape {
    std::array<Vec3, kMaxLimbSegments + 1> joint;
    std::array<float, kMaxLimbSegments - 1> bend{};
    float drop = 0.0f;
};
LimbShape limbShape(const LimbPlan& l, int segments, float fold, bool least) {
    LimbShape out;
    float angle[kMaxLimbSegments] = {};
    for (int i = 1; i < segments; ++i) {
        float b = l.bend[static_cast<std::size_t>(i - 1)];
        if (least && std::fabs(b) < 8.0f) b = b < 0.0f ? -8.0f : 8.0f;
        b = std::clamp(b * fold, -150.0f, 150.0f);
        out.bend[static_cast<std::size_t>(i - 1)] = b;
        angle[i] = angle[i - 1] - engine::radians(b);
    }
    float ahead = 0.0f, down = 0.0f;
    for (int i = 0; i < segments; ++i) {
        const float length = std::max(l.length[static_cast<std::size_t>(i)], 0.01f);
        ahead += length * std::sin(angle[i]), down += length * std::cos(angle[i]);
    }
    const float turn = engine::radians(l.rake) - std::atan2(ahead, down);
    Vec3 p;
    for (int i = 0; i < segments; ++i) {
        const float a = angle[i] + turn, length = std::max(l.length[static_cast<std::size_t>(i)], 0.01f);
        p += Vec3{0.0f, -std::cos(a), -std::sin(a)} * length;
        out.joint[static_cast<std::size_t>(i + 1)] = p;
    }
    out.drop = -p.y;
    return out;
}

// A leg as it stands: limbShape, and for a sprawled one (LimbPlan::sprawl) folded as far as
// that asks, turned about its own line from root to foot so its first joint points out to
// the side, and tipped out. `pole` is where that joint points from the line, at rest.
LimbShape legShape(const LimbPlan& l, int segments, float fold, bool least, Vec3* pole = nullptr) {
    LimbShape shape = limbShape(l, segments, fold, least);
    const float s = l.kind == LimbKind::Leg ? engine::clamp(l.sprawl, 0.0f, 1.0f) : 0.0f;
    if (s <= 0.0f || segments < 2) return shape;
    float total = 0.0f;
    for (int i = 0; i < segments; ++i) total += std::max(l.length[static_cast<std::size_t>(i)], 0.01f);
    const float want = (1.0f - kSprawlFold * s) * total;
    if (length(shape.joint[static_cast<std::size_t>(segments)]) > want) {
        float straight = fold, folded = std::max(30.0f, 2.0f * fold);
        for (int i = 0; i < 28; ++i) {
            const float mid = 0.5f * (straight + folded);
            (length(limbShape(l, segments, mid, true).joint[static_cast<std::size_t>(segments)]) > want ? straight : folded) = mid;
        }
        shape = limbShape(l, segments, 0.5f * (straight + folded), true);
    }
    const Vec3 end = shape.joint[static_cast<std::size_t>(segments)];
    const Vec3 chord = length(end) > 1e-5f ? normalize(end) : Vec3{0.0f, -1.0f, 0.0f};
    Vec3 lean = shape.joint[1] - chord * dot(shape.joint[1], chord);
    lean = length(lean) > 1e-5f ? normalize(lean) : Vec3{0.0f, 0.0f, 1.0f};
    // About the chord, the way that takes the first joint outward (+x on the right side).
    const Vec3 axis = dot(cross(chord, lean), Vec3{1.0f, 0.0f, 0.0f}) > 0.0f ? chord : chord * -1.0f;
    const float turn = kSprawlTurn * s, tilt = kSprawlTilt * s;
    const float ct = std::cos(turn), st = std::sin(turn), cl = std::cos(tilt), sl = std::sin(tilt);
    const auto placed = [&](Vec3 v) {
        v = v * ct + cross(axis, v) * st + axis * (dot(axis, v) * (1.0f - ct));
        return Vec3{v.x * cl - v.y * sl, v.x * sl + v.y * cl, v.z};
    };
    for (int i = 1; i <= segments; ++i) shape.joint[static_cast<std::size_t>(i)] = placed(shape.joint[static_cast<std::size_t>(i)]);
    shape.drop = -shape.joint[static_cast<std::size_t>(segments)].y;
    if (pole) *pole = normalize(placed(lean));
    return shape;
}

}  // namespace

Skeleton buildSkeleton(const SkeletonPlan& plan) {
    Skeleton sk;
    const int n = std::clamp(plan.spine, 1, kMaxSpineBones);
    const int tailBones = std::clamp(plan.tail, 0, kMaxTailBones);
    const int pairs = std::clamp(plan.limbs, 0, kMaxLimbPairs);

    // The spine from the rump at the origin; everything is lifted onto its feet below.
    std::vector<Vec3> joint(static_cast<std::size_t>(n + 1));
    std::vector<float> pitch(static_cast<std::size_t>(n));
    float turned = 0.0f;
    for (int i = 0; i < n; ++i) {
        const SpineBonePlan& bone = plan.bones[static_cast<std::size_t>(i)];
        turned += engine::radians(bone.bend);
        pitch[static_cast<std::size_t>(i)] = turned;
        joint[static_cast<std::size_t>(i + 1)] = joint[static_cast<std::size_t>(i)] + heading(turned) * std::max(bone.length, 0.01f);
    }
    const auto width = [&](int i) { return std::max(i == 0 ? plan.rumpWidth : plan.bones[static_cast<std::size_t>(i - 1)].width, 0.005f); };
    const auto height = [&](int i) { return std::max(i == 0 ? plan.rumpHeight : plan.bones[static_cast<std::size_t>(i - 1)].height, 0.005f); };
    const auto jointUp = [&](int i) {
        return above(0.5f * (pitch[static_cast<std::size_t>(std::max(i - 1, 0))] + pitch[static_cast<std::size_t>(std::min(i, n - 1))]));
    };

    // Limbs: where each hangs, and how high its legs hold the body.
    struct Limb {
        Vec3 hip;
        LimbShape shape;
        int at = 0, segments = 1;
        float sole = 0.0f;
        Vec3 pole{0.0f, 0.0f, -1.0f};
    };
    std::array<Limb, kMaxLimbPairs> limb;
    float stand = 1e9f;
    Vec3 feet;
    int legs = 0;
    for (int k = 0; k < pairs; ++k) {
        const LimbPlan& l = plan.limb[static_cast<std::size_t>(k)];
        Limb& out = limb[static_cast<std::size_t>(k)];
        out.at = std::clamp(l.at, 0, n);
        out.segments = std::clamp(l.segments, 1, kMaxLimbSegments);
        out.hip = joint[static_cast<std::size_t>(out.at)] + Vec3{l.side * width(out.at), 0.0f, 0.0f} + jointUp(out.at) * (l.set * height(out.at));
        out.shape = legShape(l, out.segments, 1.0f, false, &out.pole);
        out.sole = 0.8f * std::max(l.thick[static_cast<std::size_t>(out.segments)], 0.005f);
        if (l.kind != LimbKind::Leg) continue;
        stand = std::min(stand, out.shape.drop + out.sole - out.hip.y);
        feet += out.hip + out.shape.joint[static_cast<std::size_t>(out.segments)];
        ++legs;
    }
    float middle = 0.0f;
    if (legs == 0) {
        // No legs: it rests on its belly.
        stand = -1e9f;
        float front = 1e9f, back = -1e9f;
        for (int i = 0; i <= n; ++i) {
            stand = std::max(stand, 0.8f * height(i) - joint[static_cast<std::size_t>(i)].y);
            front = std::min(front, joint[static_cast<std::size_t>(i)].z), back = std::max(back, joint[static_cast<std::size_t>(i)].z);
        }
        middle = 0.5f * (front + back);
    } else {
        middle = feet.z / static_cast<float>(legs);
        // Legs longer than their hip is high fold further, the way they already bend.
        for (int k = 0; k < pairs; ++k) {
            const LimbPlan& l = plan.limb[static_cast<std::size_t>(k)];
            Limb& out = limb[static_cast<std::size_t>(k)];
            if (l.kind != LimbKind::Leg) continue;
            const float target = stand + out.hip.y - out.sole;
            if (out.shape.drop <= target + 1e-4f || out.segments < 2) continue;
            float straight = 0.0f, folded = 30.0f;
            for (int i = 0; i < 28; ++i) {
                const float mid = 0.5f * (straight + folded);
                (legShape(l, out.segments, mid, true).drop > target ? straight : folded) = mid;
            }
            out.shape = legShape(l, out.segments, 0.5f * (straight + folded), true, &out.pole);
        }
    }
    // With a leg that sprawls: how far every leg would stand folded if none did.
    std::array<float, kMaxLimbPairs> plainFold;
    plainFold.fill(-1.0f);
    bool sprawls = false;
    for (int k = 0; k < pairs; ++k) {
        const LimbPlan& l = plan.limb[static_cast<std::size_t>(k)];
        sprawls = sprawls || (l.kind == LimbKind::Leg && l.sprawl > 0.0f && limb[static_cast<std::size_t>(k)].segments >= 2);
    }
    if (sprawls) {
        std::array<LimbShape, kMaxLimbPairs> plain;
        float plainStand = 1e9f;
        for (int k = 0; k < pairs; ++k) {
            const LimbPlan& l = plan.limb[static_cast<std::size_t>(k)];
            const Limb& in = limb[static_cast<std::size_t>(k)];
            if (l.kind != LimbKind::Leg) continue;
            plain[static_cast<std::size_t>(k)] = limbShape(l, in.segments, 1.0f, false);
            plainStand = std::min(plainStand, plain[static_cast<std::size_t>(k)].drop + in.sole - in.hip.y);
        }
        for (int k = 0; k < pairs; ++k) {
            const LimbPlan& l = plan.limb[static_cast<std::size_t>(k)];
            const Limb& in = limb[static_cast<std::size_t>(k)];
            if (l.kind != LimbKind::Leg) continue;
            LimbShape& shape = plain[static_cast<std::size_t>(k)];
            const float target = plainStand + in.hip.y - in.sole;
            if (shape.drop > target + 1e-4f && in.segments >= 2) {
                float straight = 0.0f, folded = 30.0f;
                for (int i = 0; i < 28; ++i) {
                    const float mid = 0.5f * (straight + folded);
                    (limbShape(l, in.segments, mid, true).drop > target ? straight : folded) = mid;
                }
                shape = limbShape(l, in.segments, 0.5f * (straight + folded), true);
            }
            float full = 0.0f;
            for (int i = 0; i < in.segments; ++i) full += std::max(l.length[static_cast<std::size_t>(i)], 0.01f);
            plainFold[static_cast<std::size_t>(k)] = engine::clamp(1.0f - length(shape.joint[static_cast<std::size_t>(in.segments)]) / full, 0.0f, 1.0f);
        }
    }
    const Vec3 lift{0.0f, stand, -middle};
    for (Vec3& j : joint) j += lift;

    // The head: the skull is the spine's last joint, the muzzle grows forward out of it.
    const float facing = pitch[static_cast<std::size_t>(n - 1)] + engine::radians(plan.headBend);
    sk.forward = heading(facing), sk.up = above(facing);
    sk.skull = joint[static_cast<std::size_t>(n)];
    sk.skullWidth = width(n), sk.skullHeight = height(n), sk.skullLength = std::min(width(n), height(n));
    sk.muzzleHeight = std::max(plan.muzzleHeight, 0.005f);
    const float muzzleWidth = std::max(plan.muzzleWidth, 0.005f);
    const float tip = std::max(plan.nose, 0.1f);
    const Vec3 muzzleRoot = sk.skull + sk.forward * (0.7f * sk.skullLength) + sk.up * (plan.muzzleSet * sk.skullHeight);
    sk.nose = sk.skull + sk.forward * std::max(sk.skullLength + plan.muzzle - std::min(muzzleWidth, sk.muzzleHeight) * tip, 0.5f * sk.skullLength) +
              sk.up * (plan.muzzleSet * sk.skullHeight);

    // The rig: root -> spine -> head; root -> tail; limbs under the bone that ends where they hang.
    const auto add = [&](const std::string& name, int parent, Vec3 at) {
        return sk.rig.addBone(name, parent, parent < 0 ? at : at - sk.rig.restPivot(parent));
    };
    sk.root = add("root", -1, joint[0]);
    sk.spineBones = n;
    for (int i = 0; i < n; ++i) {
        sk.spine[static_cast<std::size_t>(i)] = add("spine_" + std::to_string(i + 1), i == 0 ? sk.root : sk.spine[static_cast<std::size_t>(i - 1)],
                                                    joint[static_cast<std::size_t>(i)]);
    }
    sk.head = add("head", sk.spine[static_cast<std::size_t>(n - 1)], sk.skull);
    sk.joints = joint;
    sk.pitch = pitch[0];

    // Chain 0: the spine, the nape (where the skin passes to the head bone), the skull, the muzzle.
    SkinChain body;
    for (int i = 0; i < n; ++i) {
        body.joints.push_back({joint[static_cast<std::size_t>(i)], width(i), height(i)});
        body.bones.push_back(sk.spine[static_cast<std::size_t>(i)]);
    }
    {
        const Vec3 from = joint[static_cast<std::size_t>(n - 1)];
        const float neck = length(sk.skull - from);
        const float t = 1.0f - std::min(0.85f * sk.skullLength, 0.5f * neck) / std::max(neck, 1e-4f);
        body.joints.push_back({lerp(from, sk.skull, t), engine::lerp(width(n - 1), width(n), t), engine::lerp(height(n - 1), height(n), t)});
        body.bones.push_back(sk.head);
        sk.napeAt = static_cast<float>(n), sk.skullAt = static_cast<float>(n + 1);
        body.joints.push_back({sk.skull, width(n), height(n)});
        if (plan.muzzle > 0.01f) {
            body.bones.push_back(sk.head);
            body.joints.push_back({muzzleRoot, muzzleWidth, sk.muzzleHeight});
            body.bones.push_back(sk.head);
            body.joints.push_back({sk.nose, muzzleWidth * tip, sk.muzzleHeight * tip});
        }
    }
    body.blend = 0.0f;
    sk.chains.push_back(std::move(body));

    // The tail, out of the top of the rump.
    if (tailBones > 0) {
        SkinChain tail;
        tail.side = {-1.0f, 0.0f, 0.0f};
        float q = -pitch[0] + engine::radians(plan.tailRaise);
        const auto back = [](float a) { return Vec3{0.0f, std::sin(a), std::cos(a)}; };
        Vec3 at = joint[0] + back(-pitch[0]) * (0.55f * std::min(width(0), height(0))) + above(pitch[0]) * (0.25f * height(0));
        const float each = std::max(plan.tailLength, 0.02f) / static_cast<float>(tailBones);
        sk.tailBones = tailBones;
        for (int i = 0; i <= tailBones; ++i) {
            const float thick = std::max(plan.tailThick[static_cast<std::size_t>(i)], 0.004f);
            tail.joints.push_back({at, thick * std::max(plan.tailFlat, 0.1f), thick});
            sk.tailJoints.push_back(at);
            if (i == tailBones) break;
            sk.tail[static_cast<std::size_t>(i)] = add("tail_" + std::to_string(i + 1), i == 0 ? sk.root : sk.tail[static_cast<std::size_t>(i - 1)], at);
            tail.bones.push_back(sk.tail[static_cast<std::size_t>(i)]);
            at += back(q) * each;
            q += engine::radians(plan.tailCurl);
        }
        tail.blend = 0.6f * std::min(tail.joints[0].w, tail.joints[0].h);
        sk.tailChain = static_cast<int>(sk.chains.size());
        sk.chains.push_back(std::move(tail));
    }

    // The limbs: the right one of each pair, and its twin's bones.
    sk.mirror.clear();
    std::vector<std::pair<int, int>> twins;
    for (int k = 0; k < pairs; ++k) {
        const LimbPlan& l = plan.limb[static_cast<std::size_t>(k)];
        const Limb& in = limb[static_cast<std::size_t>(k)];
        SkeletonLimb out;
        out.kind = l.kind, out.segments = in.segments, out.at = in.at;
        out.parent = in.at == 0 ? sk.root : sk.spine[static_cast<std::size_t>(in.at - 1)];
        out.membrane = l.kind == LimbKind::Wing && l.membrane;
        if (!out.membrane) out.bend = in.shape.bend;
        if (l.kind == LimbKind::Leg && in.segments >= 2 && l.sprawl > 0.0f) out.sprawl = engine::clamp(l.sprawl, 0.0f, 1.0f), out.pole = in.pole;
        if (l.kind == LimbKind::Wing) out.carry = engine::clamp(l.carry, 0.0f, 1.0f);
        if (l.kind == LimbKind::Leg) out.fold = plainFold[static_cast<std::size_t>(k)];
        out.sole = in.sole;
        // Arms hang a little out from the body. Wings lie folded along it: from the shoulder
        // back along the spine there, a little out and down, their joints bending up or down.
        const float splay = l.kind == LimbKind::Arm ? engine::radians(14.0f) : 0.0f;
        const Vec3 hip = in.hip + lift;
        const float here = 0.5f * (pitch[static_cast<std::size_t>(std::max(in.at - 1, 0))] + pitch[static_cast<std::size_t>(std::min(in.at, n - 1))]);
        const Vec3 along = normalize(heading(here) * -1.0f + Vec3{0.22f, 0.0f, 0.0f} - above(here) * 0.12f);
        const Vec3 over = normalize(above(here) - along * dot(above(here), along));
        SkinChain chain;
        chain.paired = true;
        chain.smooth = 0.5f;
        // A wing of skin folds like a screen instead, level: straight back from the shoulder,
        // and with three segments the forearm doubled forward again to beside the shoulder
        // and the hand back over it (a Z seen from above, shut: forearm and hand lie on one
        // line, so folded they are one bar and nothing shows between them).
        // It hangs upright from that level arm, so its leaves stand out past the widest the
        // body gets beside the folded wing, as deep as it hangs there (kFoldDeep of the hand's
        // length): its hinges are where its leaves are, and it lies on the flank, not in it.
        // The shoulder itself stays on the body where the wing hangs: with an arm before the
        // hand, the upper arm slants out from there to its elbow, clear of the ribs between.
        // And it folds away on its own body: a wing whose folded hand would end past the
        // rump (a stray's, on a body shorter than its family's) is that much smaller, all of
        // it, so no folded wing lies along the tail like a plank.
        std::array<Vec3, kMaxLimbSegments + 1> folded{};
        float fit = 1.0f;
        if (out.membrane) {
            constexpr float kFoldDeep = 0.26f, kFitLeast = 0.4f;
            {
                float back = 0.0f;
                for (int i = 0; i < in.segments; ++i) back += (in.segments == 3 && i == 1 ? -1.0f : 1.0f) * std::max(l.length[static_cast<std::size_t>(i)], 0.01f);
                const float room = joint[0].z + 0.55f * std::min(width(0), height(0)) - hip.z;
                if (back > room) fit = std::max(room / back, kFitLeast);
                // (A wing that is carried raised needn't fold away: that eases with its carriage.)
                fit = engine::lerp(fit, 1.0f, engine::clamp(l.carry, 0.0f, 1.0f));
            }
            const auto segment = [&](int i) { return std::max(l.length[static_cast<std::size_t>(i)], 0.01f) * fit; };
            // (The body's half width beside the wing: at the spine's sections, and halfway between them.)
            struct Beside {
                float back = 0.0f, wide = 0.0f;
            };
            std::array<Beside, 2 * kMaxSpineBones + 1> flank;
            int flanks = 0;
            float reach = 0.0f;  // (how far back the folded wing ends: its hand's tip)
            for (int i = 0; i < in.segments; ++i) reach += (in.segments == 3 && i == 1 ? -1.0f : 1.0f) * segment(i);
            const float deep = kFoldDeep * segment(in.segments - 1), half = kWingArmFlat * std::max(l.thick[0], 0.004f);
            float wide = 0.0f;
            for (int j = 0; j < 2 * n + 1; ++j) {
                const int a = j / 2, b = std::min((j + 1) / 2, n);
                const Vec3 at = (joint[static_cast<std::size_t>(a)] + joint[static_cast<std::size_t>(b)]) * 0.5f;
                if (at.z < hip.z - 0.02f || at.z > hip.z + std::max(reach, segment(0)) + 0.02f) continue;
                const float w = 0.5f * (width(a) + width(b)), h = 0.5f * (height(a) + height(b));
                Beside beside{at.z - hip.z, 0.0f};
                for (const float down : {0.0f, 0.5f, 1.0f}) {
                    const float r = (hip.y - deep * down - at.y) / h;
                    if (std::fabs(r) < 1.0f) beside.wide = std::max(beside.wide, w * std::sqrt(1.0f - r * r));
                }
                flank[static_cast<std::size_t>(flanks++)] = beside;
                wide = std::max(wide, beside.wide);
            }
            const float leaf = std::max(hip.x, wide + half);  // where the arm lies, past its elbow
            float root = leaf;
            if (in.segments >= 2) {
                const float r = (hip.y - joint[static_cast<std::size_t>(in.at)].y) / height(in.at);
                root = std::max(hip.x, (std::fabs(r) < 1.0f ? width(in.at) * std::sqrt(1.0f - r * r) : 0.0f) + half);
                for (int j = 0; j < flanks; ++j) {  // (the ribs between its shoulder and its elbow: it lies on them)
                    const float t = flank[static_cast<std::size_t>(j)].back / segment(0);
                    if (t > 0.0f && t < 0.95f) root = std::max(root, (flank[static_cast<std::size_t>(j)].wide - leaf * t) / (1.0f - t));
                }
                root = std::clamp(root, leaf - 0.7f * segment(0), leaf);
            }
            for (int i = 0; i < in.segments; ++i) {
                Vec3 run{0.0f, 0.0f, 1.0f};
                if (i == 0) {
                    run = Vec3{leaf - root, 0.0f, std::sqrt(segment(0) * segment(0) - (leaf - root) * (leaf - root))} * (1.0f / segment(0));
                } else if (in.segments == 3 && i == 1) {
                    run = Vec3{0.0f, 0.0f, -1.0f};
                }
                folded[static_cast<std::size_t>(i + 1)] = folded[static_cast<std::size_t>(i)] + run * segment(i);
            }
            const Vec3 shoulder{root, hip.y, hip.z};
            for (Vec3& j : folded) j += shoulder;
        }
        for (int i = 0; i <= in.segments; ++i) {
            const Vec3 p = in.shape.joint[static_cast<std::size_t>(i)];
            out.joint[static_cast<std::size_t>(i)] = out.membrane               ? folded[static_cast<std::size_t>(i)]
                                                     : l.kind == LimbKind::Wing ? hip + along * -p.y + over * -p.z
                                                     : out.sprawl > 0.0f        ? hip + p
                                                                                : hip + Vec3{-p.y * std::sin(splay), p.y * std::cos(splay), p.z};
            const float thick = std::max(l.thick[static_cast<std::size_t>(i)], 0.004f);
            chain.joints.push_back({out.joint[static_cast<std::size_t>(i)], thick, thick});
        }
        for (int i = 0; i < in.segments; ++i) {
            out.length[static_cast<std::size_t>(i)] = std::max(l.length[static_cast<std::size_t>(i)], 0.01f) * fit;
            out.thick[static_cast<std::size_t>(i)] = std::max(l.thick[static_cast<std::size_t>(i)], 0.004f);
            const std::string name = "limb" + std::to_string(k + 1) + "_" + std::to_string(i + 1);
            const int parentR = i == 0 ? out.parent : out.right[static_cast<std::size_t>(i - 1)];
            const int parentL = i == 0 ? out.parent : out.left[static_cast<std::size_t>(i - 1)];
            const Vec3 at = out.joint[static_cast<std::size_t>(i)];
            out.right[static_cast<std::size_t>(i)] = add(name + "_r", parentR, at);
            out.left[static_cast<std::size_t>(i)] = add(name + "_l", parentL, {-at.x, at.y, at.z});
            twins.emplace_back(out.right[static_cast<std::size_t>(i)], out.left[static_cast<std::size_t>(i)]);
            chain.bones.push_back(out.right[static_cast<std::size_t>(i)]);
        }
        out.thick[static_cast<std::size_t>(in.segments)] = std::max(l.thick[static_cast<std::size_t>(in.segments)], 0.004f);
        // A paw or a hand: the limb's end, rounded out ahead of its last joint.
        const float end = std::max(l.thick[static_cast<std::size_t>(in.segments)], 0.004f);
        if (l.foot > 0.05f && l.kind != LimbKind::Wing) {
            const float round = end * std::max(l.foot, 0.3f);
            const Vec3 last = out.joint[static_cast<std::size_t>(in.segments)];
            out.footLength = l.kind == LimbKind::Leg ? 1.5f * round : 0.7f * round;
            const Vec3 toe = l.kind == LimbKind::Leg ? Vec3{last.x, 0.75f * round, last.z - out.footLength}
                                                     : last + normalize(last - out.joint[static_cast<std::size_t>(in.segments - 1)]) * out.footLength;
            chain.joints.push_back({toe, 1.1f * round, round});
            chain.bones.push_back(out.right[static_cast<std::size_t>(in.segments - 1)]);
        }
        chain.blend = 0.5f * std::max(l.thick[0], 0.004f);
        // A wing isn't part of the skin: the builder makes it of its own pieces on these bones.
        if (l.kind != LimbKind::Wing) {
            out.chain = static_cast<int>(sk.chains.size());
            sk.chains.push_back(std::move(chain));
        }
        if (l.kind == LimbKind::Leg) {
            if (sk.legPairs == 0) sk.legLength = hip.y;
            ++sk.legPairs;
        }
        sk.limbs.push_back(out);
    }
    sk.mirror.resize(sk.rig.size());
    for (std::size_t i = 0; i < sk.mirror.size(); ++i) sk.mirror[i] = static_cast<int>(i);
    for (const auto& [r, l] : twins) sk.mirror[static_cast<std::size_t>(r)] = l, sk.mirror[static_cast<std::size_t>(l)] = r;
    return sk;
}

}  // namespace rpg
