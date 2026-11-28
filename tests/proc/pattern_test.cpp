#include <doctest/doctest.h>

#include <cmath>
#include <string>

#include "engine/proc/pattern.h"

using namespace engine;

namespace {

constexpr int kSize = 32;
constexpr std::uint32_t kSeed = 1234;

PatternSample at(const Pattern& p, int x, int y) {
    return samplePattern(p, x, y, kSize, kSeed);
}

}  // namespace

TEST_CASE("patterns: every kind has a unique name that round-trips through findPattern") {
    for (int i = 0; i < kPatternKindCount; ++i) {
        const auto kind = static_cast<PatternKind>(i);
        const PatternInfo& info = patternInfo(kind);
        CAPTURE(info.name);
        CHECK(info.kind == kind);
        REQUIRE(findPattern(info.name).has_value());
        CHECK(*findPattern(info.name) == kind);
    }
    CHECK_FALSE(findPattern("nope").has_value());
}

TEST_CASE("patterns: every kind is deterministic, repeats every tile, and keeps value in [0, 1]") {
    for (int i = 0; i < kPatternKindCount; ++i) {
        const Pattern p = defaultPattern(static_cast<PatternKind>(i));
        CAPTURE(patternInfo(p.kind).name);
        for (int y = 0; y < kSize; ++y) {
            for (int x = 0; x < kSize; ++x) {
                const PatternSample s = at(p, x, y);
                REQUIRE(s.value >= 0.0f);
                REQUIRE(s.value <= 1.0f);
                const PatternSample again = at(p, x, y);
                REQUIRE(s.ink == again.ink);
                REQUIRE(s.value == again.value);
                const PatternSample shifted = at(p, x + kSize, y - kSize);
                REQUIRE(s.ink == shifted.ink);
                REQUIRE(s.value == shifted.value);
            }
        }
    }
}

TEST_CASE("patterns: each non-solid kind has both ink and non-ink pixels with defaults") {
    for (int i = 0; i < kPatternKindCount; ++i) {
        const Pattern p = defaultPattern(static_cast<PatternKind>(i));
        if (p.kind == PatternKind::Solid) continue;
        CAPTURE(patternInfo(p.kind).name);
        int ink = 0;
        for (int y = 0; y < kSize; ++y)
            for (int x = 0; x < kSize; ++x) ink += at(p, x, y).ink ? 1 : 0;
        CHECK(ink > 0);
        CHECK(ink < kSize * kSize);
    }
}

TEST_CASE("bricks: mortar on the top row and left column of each brick, odd rows offset by half") {
    Pattern p = defaultPattern(PatternKind::Bricks);  // w=8 h=4 mortar=1
    CHECK(at(p, 3, 0).ink);   // top mortar line
    CHECK(at(p, 0, 2).ink);   // left mortar of the first brick in row 0
    CHECK_FALSE(at(p, 3, 2).ink);
    CHECK(at(p, 4, 6).ink);   // row 1 is shifted by w/2 = 4
    CHECK_FALSE(at(p, 0, 6).ink);
    // Pixels in the same brick share one value.
    CHECK(at(p, 2, 1).value == at(p, 6, 3).value);
}

TEST_CASE("checker and stripes put ink where expected") {
    const Pattern checker = defaultPattern(PatternKind::Checker);  // size=4
    CHECK_FALSE(at(checker, 0, 0).ink);
    CHECK(at(checker, 4, 0).ink);
    CHECK(at(checker, 0, 4).ink);
    CHECK_FALSE(at(checker, 4, 4).ink);

    Pattern stripes = defaultPattern(PatternKind::Stripes);  // period=8 width=2 dir=h
    CHECK(at(stripes, 5, 1).ink);
    CHECK_FALSE(at(stripes, 5, 2).ink);
    stripes.params[2] = static_cast<float>(PatternDir::Vertical);
    CHECK(at(stripes, 1, 5).ink);
    CHECK_FALSE(at(stripes, 2, 5).ink);
}

TEST_CASE("noise tiles without a seam: the jump across the tile edge is like any other step") {
    const Pattern p = defaultPattern(PatternKind::Noise);
    float interiorMax = 0.0f;
    float seamMax = 0.0f;
    for (int y = 0; y < kSize; ++y) {
        for (int x = 0; x + 1 < kSize; ++x) {
            interiorMax = std::max(interiorMax, std::fabs(at(p, x + 1, y).value - at(p, x, y).value));
        }
        seamMax = std::max(seamMax, std::fabs(at(p, 0, y).value - at(p, kSize - 1, y).value));
    }
    CHECK(seamMax <= interiorMax * 1.01f);
}

TEST_CASE("the pattern seed changes the result") {
    Pattern a = defaultPattern(PatternKind::Cells);
    Pattern b = a;
    b.seed = 99;
    int differences = 0;
    for (int y = 0; y < kSize; ++y)
        for (int x = 0; x < kSize; ++x) differences += at(a, x, y).ink != at(b, x, y).ink ? 1 : 0;
    CHECK(differences > 0);
}
