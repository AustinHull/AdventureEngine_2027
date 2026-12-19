#include <adventure/core/FixedTimestep.h>

#include <doctest/doctest.h>

using ae::FixedTimestep;

TEST_CASE("FixedTimestep runs one step per step-length frame") {
    FixedTimestep fixed(1.0 / 60.0);
    for (int i = 0; i < 100; ++i) {
        CHECK(fixed.advance(1.0 / 60.0) == 1);
    }
    CHECK(fixed.alpha() == doctest::Approx(0.0).epsilon(1e-6));
}

TEST_CASE("FixedTimestep carries leftover time to later frames") {
    FixedTimestep fixed(0.010);  // 10 ms steps
    CHECK(fixed.advance(0.004) == 0);
    CHECK(fixed.alpha() == doctest::Approx(0.4));
    CHECK(fixed.advance(0.004) == 0);
    CHECK(fixed.advance(0.004) == 1);  // 12 ms in total: one step, 2 ms left
    CHECK(fixed.alpha() == doctest::Approx(0.2));
}

TEST_CASE("FixedTimestep runs several steps for a slow frame") {
    FixedTimestep fixed(0.010);
    CHECK(fixed.advance(0.035) == 3);
    CHECK(fixed.alpha() == doctest::Approx(0.5));
}

TEST_CASE("FixedTimestep drops the backlog after a very long frame") {
    FixedTimestep fixed(0.010, 8);
    CHECK(fixed.advance(2.0) == 8);  // not 200
    CHECK(fixed.alpha() == 0.0f);
    CHECK(fixed.advance(0.010) == 1);  // and it doesn't keep catching up afterwards
}

TEST_CASE("FixedTimestep ignores negative time") {
    FixedTimestep fixed(0.010);
    CHECK(fixed.advance(-1.0) == 0);
    CHECK(fixed.advance(0.010) == 1);
}
