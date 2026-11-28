#include "engine/core/fixed_timestep.h"

#include <doctest/doctest.h>

using engine::FixedTimestep;

TEST_CASE("FixedTimestep: a frame exactly one tick long yields exactly one tick") {
    FixedTimestep ts(1000);
    for (int i = 0; i < 1000; ++i) {
        REQUIRE(ts.advance(1000) == 1);
    }
    CHECK(ts.totalTicks() == 1000);
    CHECK(ts.alpha() == doctest::Approx(0.0));
}

TEST_CASE("FixedTimestep: partial frames accumulate and alpha tracks the remainder") {
    FixedTimestep ts(1000);
    CHECK(ts.advance(400) == 0);
    CHECK(ts.alpha() == doctest::Approx(0.4));
    CHECK(ts.advance(400) == 0);
    CHECK(ts.alpha() == doctest::Approx(0.8));
    CHECK(ts.advance(400) == 1);
    CHECK(ts.alpha() == doctest::Approx(0.2));
}

TEST_CASE("FixedTimestep: a long frame produces several ticks") {
    FixedTimestep ts(1000);
    CHECK(ts.advance(3500) == 3);
    CHECK(ts.alpha() == doctest::Approx(0.5));
}

TEST_CASE("FixedTimestep: stalls are clamped to maxFrameNs") {
    FixedTimestep ts(1000, 5000);
    CHECK(ts.advance(1'000'000) == 5);
    CHECK(ts.alpha() == doctest::Approx(0.0));
}

TEST_CASE("FixedTimestep: a zero-length frame yields no ticks") {
    FixedTimestep ts(1000);
    CHECK(ts.advance(0) == 0);
    CHECK(ts.totalTicks() == 0);
}

TEST_CASE("FixedTimestep: 60 Hz over one second of 60 Hz frames is 60 ticks") {
    FixedTimestep ts(engine::tickNsForRate(60));
    int ticks = 0;
    for (int i = 0; i < 60; ++i) {
        ticks += ts.advance(engine::tickNsForRate(60));
    }
    CHECK(ticks == 60);
}

TEST_CASE("FixedTimestep: 60 Hz over one second of 125 Hz frames is 60 ticks") {
    FixedTimestep ts(engine::tickNsForRate(60));
    int ticks = 0;
    for (int i = 0; i < 125; ++i) {
        ticks += ts.advance(8'000'000);
    }
    CHECK(ticks == 60);
}
