//
// Script transition tweens (setCoord / setScale / setRotate).
//
// Ported from the reference EmoteTween and emoteEase
// (out/upstream/krkrsdl3/plugins/emoteplayer/emotephysics.h:23-44). The player
// used to store the target and drop `time`/`easing` on the floor, so a script
// call with a transition jumped instead of easing. These cases pin the three
// semantics that make the difference observable: a zero duration applies
// immediately, sampling is clamped at both ends, and the sign of the easing
// picks accelerate vs. decelerate.
//
#include <cmath>
#include <limits>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "EmoteTween.h"

using Catch::Approx;
using motion::detail::emoteEase;
using motion::detail::EmoteTween;

TEST_CASE("tween starts at the current value and lands on the target",
          "[motionplayer][tween]") {
    EmoteTween tween;
    tween.set(/*current*/ 2.0, /*target*/ 10.0, /*tick*/ 100.0,
              /*time*/ 60.0, /*ease*/ 0.0);

    CHECK(tween.value(100.0) == Approx(2.0));
    CHECK(tween.value(130.0) == Approx(6.0)); // linear midpoint
    CHECK(tween.value(160.0) == Approx(10.0));
    // Sampling past the end clamps instead of extrapolating.
    CHECK(tween.value(1000.0) == Approx(10.0));
}

TEST_CASE("tween reports completion at the end of the duration",
          "[motionplayer][tween]") {
    EmoteTween tween;
    tween.set(0.0, 1.0, 100.0, 60.0, 0.0);

    CHECK_FALSE(tween.done(159.0));
    CHECK(tween.done(160.0));
    CHECK(tween.done(200.0));
}

TEST_CASE("a zero duration applies the target immediately",
          "[motionplayer][tween]") {
    EmoteTween tween;
    tween.set(5.0, 9.0, 100.0);
    CHECK(tween.value(100.0) == Approx(9.0));
    CHECK(tween.done(100.0));

    // Negative, NaN and infinite times all collapse to "no transition";
    // an unusable duration must not stretch the tween forever.
    EmoteTween negative;
    negative.set(5.0, 9.0, 100.0, -3.0, 0.0);
    CHECK(negative.duration == Approx(0.0));
    CHECK(negative.value(100.0) == Approx(9.0));

    const double nan = std::numeric_limits<double>::quiet_NaN();
    EmoteTween notANumber;
    notANumber.set(5.0, 9.0, 100.0, nan, 0.0);
    CHECK(notANumber.duration == Approx(0.0));
    CHECK(notANumber.value(100.0) == Approx(9.0));

    EmoteTween infinite;
    infinite.set(5.0, 9.0, 100.0, std::numeric_limits<double>::infinity(), 0.0);
    CHECK(infinite.duration == Approx(0.0));
    CHECK(infinite.value(100.0) == Approx(9.0));
}

TEST_CASE("positive easing accelerates and negative easing decelerates",
          "[motionplayer][tween]") {
    // Reference: exponent = easing >= 0 ? 1 + easing : 1 / (1 - easing).
    CHECK(emoteEase(0.5, 0.0) == Approx(0.5)); // linear
    CHECK(emoteEase(0.5, 1.0) == Approx(0.25)); // t^2, slower start
    CHECK(emoteEase(0.5, -1.0) == Approx(std::sqrt(0.5)));

    // Endpoints are fixed regardless of the easing.
    CHECK(emoteEase(0.0, 3.0) == Approx(0.0));
    CHECK(emoteEase(1.0, 3.0) == Approx(1.0));
    // Input outside 0..1 is clamped, matching the reference.
    CHECK(emoteEase(-1.0, 0.0) == Approx(0.0));
    CHECK(emoteEase(2.0, 0.0) == Approx(1.0));

    EmoteTween accelerating;
    accelerating.set(0.0, 10.0, 0.0, 100.0, 1.0);
    CHECK(accelerating.value(50.0) == Approx(2.5));

    EmoteTween decelerating;
    decelerating.set(0.0, 10.0, 0.0, 100.0, -1.0);
    CHECK(decelerating.value(50.0) == Approx(10.0 * std::sqrt(0.5)));
}

TEST_CASE("re-arming mid-flight starts from the sampled value",
          "[motionplayer][tween]") {
    // The reference passes the current property value as `from` on every
    // set(), so a second call during a transition retargets smoothly instead
    // of restarting from the original value.
    EmoteTween tween;
    tween.set(0.0, 10.0, 0.0, 100.0, 0.0);
    const double mid = tween.value(50.0);
    CHECK(mid == Approx(5.0));

    tween.set(mid, 0.0, 50.0, 100.0, 0.0);
    CHECK(tween.value(50.0) == Approx(5.0));
    CHECK(tween.value(100.0) == Approx(2.5));
    CHECK(tween.value(150.0) == Approx(0.0));
}

TEST_CASE("an unarmed tween is inert until a script call arms it",
          "[motionplayer][tween]") {
    EmoteTween tween;
    CHECK_FALSE(tween.armed);
    CHECK(tween.done(0.0));

    tween.set(0.0, 3.0, 0.0, 10.0, 0.0);
    CHECK(tween.armed);
    CHECK_FALSE(tween.done(5.0));

    tween.reset();
    CHECK_FALSE(tween.armed);
    CHECK(tween.to == Approx(0.0));
    CHECK(tween.done(0.0));
}
