#include "TestHelpers.h"

#include <unfurl/TargetCurve.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>

using Catch::Matchers::WithinAbs;

TEST_CASE ("Target files parse numbers, comments and blank lines", "[target]")
{
    const auto points = unfurl::TargetCurve::parse ("# a comment\n\n100 -1.5\n  1000\t-3 # trailing\r\n1e4 -6.25\n");
    REQUIRE (points.size() == 3);
    REQUIRE_THAT (points[0].hz, WithinAbs (100.0, 1.0e-6));
    REQUIRE_THAT (points[0].db, WithinAbs (-1.5, 1.0e-6));
    REQUIRE_THAT (points[1].db, WithinAbs (-3.0, 1.0e-6));
    REQUIRE_THAT (points[2].hz, WithinAbs (10000.0, 1.0e-3));
    REQUIRE_THAT (points[2].db, WithinAbs (-6.25, 1.0e-6));
}

TEST_CASE ("Target files refuse what they can't use", "[target]")
{
    REQUIRE_THROWS (unfurl::TargetCurve::parse ("100 0\n"));
    REQUIRE_THROWS (unfurl::TargetCurve::parse ("100 0\n50 1\n"));
    REQUIRE_THROWS (unfurl::TargetCurve::parse ("100 0\n200 x\n"));
    REQUIRE_THROWS (unfurl::TargetCurve::parse ("100 0\n200 1 2\n"));
    REQUIRE_THROWS (unfurl::TargetCurve::parse ("100 0\n200,5 1\n"));
    REQUIRE_THROWS (unfurl::TargetCurve::parse ("-100 0\n200 1\n"));
}

TEST_CASE ("The built-in base target is a pink slope with gentle extremes", "[target]")
{
    const auto& base = unfurl::TargetCurve::defaultBase();
    REQUIRE (base.size() >= 10);
    REQUIRE (base.front().hz <= 20.0f);
    REQUIRE (base.back().hz >= 20000.0f);

    // Between 100 Hz and 10 kHz it falls 3 dB an octave, as pink noise does.
    for (float hz = 100.0f; hz <= 10000.0f; hz *= 1.5f)
    {
        const auto expected = unfurl::TargetCurve::readBase (base, 1000.0f) - 10.0f * std::log10 (hz / 1000.0f);
        REQUIRE_THAT (unfurl::TargetCurve::readBase (base, hz), WithinAbs (expected, 0.3));
    }

    // Below the bass and above the top it shelves away from the slope.
    const auto pinkAt = [&] (float hz) { return unfurl::TargetCurve::readBase (base, 1000.0f) - 10.0f * std::log10 (hz / 1000.0f); };
    REQUIRE (unfurl::TargetCurve::readBase (base, 25.0f) < pinkAt (25.0f) - 3.0f);
    REQUIRE (unfurl::TargetCurve::readBase (base, 18000.0f) < pinkAt (18000.0f) - 1.0f);
}

TEST_CASE ("The base reads between points on a log-frequency axis and holds at the ends", "[target]")
{
    const std::vector<unfurl::TargetCurve::Point> base { { 100.0f, 0.0f }, { 1000.0f, -10.0f } };
    REQUIRE_THAT (unfurl::TargetCurve::readBase (base, std::sqrt (100.0f * 1000.0f)), WithinAbs (-5.0, 1.0e-4));
    REQUIRE_THAT (unfurl::TargetCurve::readBase (base, 10.0f), WithinAbs (0.0, 1.0e-6));
    REQUIRE_THAT (unfurl::TargetCurve::readBase (base, 5000.0f), WithinAbs (-10.0, 1.0e-6));
}

TEST_CASE ("Each handle bends its own region of the target", "[target][handles]")
{
    unfurl::BandLayout layout;
    layout.prepare (48000.0, 2048, {});
    unfurl::TargetCurve curve;
    curve.prepare (layout);
    const auto flat = curve.bandsDb();

    const auto offsetAt = [&] (float hz)
    {
        std::size_t best = 0;
        for (std::size_t b = 0; b < layout.numBands(); ++b)
            if (std::abs (std::log (layout.centreHz (b) / hz)) < std::abs (std::log (layout.centreHz (best) / hz)))
                best = b;
        return curve.bandsDb()[best] - flat[best];
    };

    unfurl::TargetHandles h;
    h.weight = 6.0f;
    curve.setHandles (h);
    REQUIRE (offsetAt (30.0f) > 5.5f);
    REQUIRE (offsetAt (110.0f) > 2.5f);
    REQUIRE (offsetAt (1000.0f) < 0.5f);

    h = {};
    h.body = -6.0f;
    curve.setHandles (h);
    REQUIRE (offsetAt (350.0f) < -5.0f);
    REQUIRE (offsetAt (60.0f) > -1.0f);
    REQUIRE (offsetAt (3000.0f) > -0.1f);

    h = {};
    h.presence = 6.0f;
    curve.setHandles (h);
    REQUIRE (offsetAt (3000.0f) > 5.0f);
    REQUIRE (offsetAt (300.0f) < 0.5f);
    REQUIRE (offsetAt (15000.0f) < 1.0f);

    h = {};
    h.air = 6.0f;
    curve.setHandles (h);
    REQUIRE (offsetAt (18000.0f) > 5.0f);
    REQUIRE (offsetAt (1000.0f) < 0.2f);

    // Out-of-range handles are clamped to +-6 dB.
    h = {};
    h.air = 20.0f;
    curve.setHandles (h);
    REQUIRE (offsetAt (19000.0f) < 6.01f);

    // The display's reading matches the bands at their centres.
    h = { 2.0f, -1.0f, 3.0f, -4.0f };
    curve.setHandles (h);
    for (std::size_t b = 0; b < layout.numBands(); ++b)
        REQUIRE_THAT (curve.at (layout.centreHz (b)), WithinAbs (curve.bandsDb()[b], 1.0e-3));
}
