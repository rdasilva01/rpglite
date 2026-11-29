#include <doctest/doctest.h>

#include <cmath>
#include <vector>

#include "engine/math/scalar.h"
#include "game/play/interaction.h"

using namespace rpg;
using engine::Vec3;

namespace {

Interactable at(float x, float z, float y = 0.0f) {
    Interactable it;
    it.position = {x, y, z};
    return it;
}

constexpr float kFacingNorth = 0.0f;  // yaw 0 faces -Z

}  // namespace

TEST_CASE("interaction: the nearest thing wins, but what the player faces counts as nearer") {
    const Vec3 player{0.0f, 0.0f, 0.0f};
    // 1.0 m ahead beats 0.8 m behind (behind counts 2.5x farther).
    std::vector<Interactable> list{at(0.0f, 0.8f), at(0.0f, -1.0f)};
    CHECK(chooseInteractable(list, player, kFacingNorth, 2.0f) == 1);
    // Facing the other way, the other one wins.
    CHECK(chooseInteractable(list, player, engine::kPi, 2.0f) == 0);
    // Much nearer still wins even behind.
    list = {at(0.0f, 0.3f), at(0.0f, -1.5f)};
    CHECK(chooseInteractable(list, player, kFacingNorth, 2.0f) == 0);
    // To the side counts between ahead and behind.
    list = {at(1.0f, 0.0f), at(0.0f, -1.2f)};
    CHECK(chooseInteractable(list, player, kFacingNorth, 2.0f) == 1);
    // Right underfoot counts as ahead.
    list = {at(0.05f, 0.1f), at(0.0f, -0.5f)};
    CHECK(chooseInteractable(list, player, kFacingNorth, 2.0f) == 0);
}

TEST_CASE("interaction: things out of range or far above and below don't count") {
    const Vec3 player{10.0f, 5.0f, 10.0f};
    std::vector<Interactable> list{at(10.0f, 7.5f), at(10.0f, 9.0f, 5.0f + kMaxHeightDifference + 0.5f)};
    CHECK(chooseInteractable(list, player, kFacingNorth, 2.0f) == -1);
    CHECK(chooseInteractable({}, player, kFacingNorth, 2.0f) == -1);
    list.push_back(at(10.5f, 9.0f, 5.5f));
    CHECK(chooseInteractable(list, player, kFacingNorth, 2.0f) == 2);
}

TEST_CASE("interaction: sources gather candidates, and E goes to the right source with its id") {
    Interactions interactions;
    std::uint64_t usedA = 0, usedB = 0;
    const int a = interactions.add({"a",
                                    [](Vec3, float, std::vector<Interactable>& out) {
                                        Interactable it = at(0.0f, -1.5f);
                                        it.id = 11;
                                        it.verb = "Open";
                                        out.push_back(it);
                                    },
                                    [&](const Interactable& t) { usedA = t.id; }});
    const int b = interactions.add({"b",
                                    [](Vec3 center, float radius, std::vector<Interactable>& out) {
                                        CHECK(radius >= Interactions::kRange);
                                        Interactable it = at(center.x, center.z - 0.5f);
                                        it.id = 22;
                                        out.push_back(it);
                                    },
                                    [&](const Interactable& t) { usedB = t.id; }});
    CHECK(a == 0);
    CHECK(b == 1);
    CHECK_FALSE(interactions.interact());  // no target yet

    interactions.update({0.0f, 0.0f, 0.0f}, kFacingNorth);
    REQUIRE(interactions.target());
    CHECK(interactions.target()->source == b);
    CHECK(interactions.target()->id == 22);
    CHECK(interactions.interact());
    CHECK(usedB == 22);
    CHECK(usedA == 0);

    // Out of a's range, b's thing is still there; clear() drops the target.
    interactions.update({0.0f, 0.0f, 5.0f}, kFacingNorth);
    REQUIRE(interactions.target());
    CHECK(interactions.target()->id == 22);
    interactions.clear();
    CHECK_FALSE(interactions.target());
    CHECK_FALSE(interactions.interact());
}
