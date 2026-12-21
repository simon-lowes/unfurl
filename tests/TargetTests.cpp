#include "TestHelpers.h"

#include <unfurl/TargetCurve.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <limits>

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
    REQUIRE_THROWS (unfurl::TargetCurve::parse ("100 1e300\n200 0\n"));
    REQUIRE_THROWS (unfurl::TargetCurve::parse ("100 0\n1e300 0\n"));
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

TEST_CASE ("Universal is the built-in base, and the profiles are their own curves", "[target][profile]")
{
    using unfurl::TargetCurve;
    using unfurl::TargetProfile;

    // Universal is exactly the curve every earlier session used.
    REQUIRE (&TargetCurve::profileBase (TargetProfile::universal) == &TargetCurve::defaultBase());

    const auto& universal = TargetCurve::defaultBase();
    const auto& vocal = TargetCurve::profileBase (TargetProfile::vocal);
    const auto& bass = TargetCurve::profileBase (TargetProfile::bass);
    const auto read = [] (const std::vector<TargetCurve::Point>& base, float hz) { return TargetCurve::readBase (base, hz); };
    const auto shape = [&] (const std::vector<TargetCurve::Point>& base, float hz) { return read (base, hz) - read (base, 300.0f); };

    // Vocal: steps aside below the lowest sung notes and sits darker than Universal above
    // 1 kHz; unchanged in between.
    CHECK (shape (vocal, 40.0f) < shape (universal, 40.0f) - 10.0f);
    CHECK_THAT (shape (vocal, 400.0f), WithinAbs (shape (universal, 400.0f), 0.3));
    CHECK (shape (vocal, 4000.0f) < shape (universal, 4000.0f) - 5.0f);
    CHECK (shape (vocal, 8000.0f) < shape (vocal, 2000.0f) - 8.0f);

    // Bass: Universal through its fundamentals, rolling away above them.
    for (const auto hz : { 40.0f, 100.0f, 250.0f })
        CHECK_THAT (shape (bass, hz), WithinAbs (shape (universal, hz), 0.05));
    CHECK (shape (bass, 4000.0f) < shape (universal, 4000.0f) - 15.0f);
    for (float hz = 500.0f; hz < 20000.0f; hz *= 1.25f)
        CHECK (read (bass, hz * 1.25f) < read (bass, hz));

    // Drums: steps aside below the kick, a shallow dip between the drums' fundamentals and
    // the wires' and cymbals' noise, and a brighter top than Universal.
    const auto& drums = TargetCurve::profileBase (TargetProfile::drums);
    CHECK (shape (drums, 20.0f) < shape (universal, 20.0f) - 5.0f);
    for (const auto hz : { 63.0f, 100.0f, 2000.0f })
        CHECK_THAT (read (drums, hz) - read (drums, 100.0f), WithinAbs (read (universal, hz) - read (universal, 100.0f), 0.3));
    CHECK_THAT (read (drums, 500.0f) - read (universal, 500.0f) - (read (drums, 100.0f) - read (universal, 100.0f)), WithinAbs (-2.0, 0.2));
    const auto lift = [&] (float hz) { return read (drums, hz) - read (universal, hz) - (read (drums, 2000.0f) - read (universal, 2000.0f)); };
    CHECK_THAT (lift (8000.0f), WithinAbs (3.0, 0.3));
    CHECK_THAT (lift (16000.0f), WithinAbs (3.5, 0.3));
    for (float hz = 100.0f; hz < 20000.0f; hz *= 1.25f)
        CHECK (read (drums, hz * 1.25f) < read (drums, hz));
}

TEST_CASE ("Switching the profile changes the target, keeps the handles and doesn't allocate", "[target][profile][realtime]")
{
    using unfurl::TargetProfile;

    unfurl::BandLayout layout;
    layout.prepare (48000.0, 2048, {});
    unfurl::TargetCurve curve;
    curve.prepare (layout);
    unfurl::TargetHandles handles;
    handles.presence = 3.0f;
    curve.setHandles (handles);
    const auto universal = curve.bandsDb();

    {
        testing::AllocationCounter counter;
        curve.setProfile (TargetProfile::bass);
        curve.setProfile (TargetProfile::drums);
        REQUIRE (curve.profile() == TargetProfile::drums);
        curve.setProfile (TargetProfile::vocal);
        REQUIRE (counter.count() == 0);
    }

    REQUIRE (curve.profile() == TargetProfile::vocal);
    REQUIRE (curve.bandsDb() != universal);
    for (std::size_t b = 0; b < layout.numBands(); ++b)
    {
        const auto hz = layout.centreHz (b);
        const auto expected = unfurl::TargetCurve::readBase (unfurl::TargetCurve::profileBase (TargetProfile::vocal), hz)
                              + 3.0f * unfurl::TargetCurve::handleShape (2, hz);
        REQUIRE_THAT (curve.bandsDb()[b], WithinAbs (expected, 1.0e-3));
        REQUIRE_THAT (curve.at (hz), WithinAbs (curve.bandsDb()[b], 1.0e-3));
    }

    // Back to Universal: exactly as before; anything out of range is Universal too.
    curve.setProfile (TargetProfile::universal);
    REQUIRE (curve.bandsDb() == universal);
    curve.setProfile (static_cast<TargetProfile> (7));
    REQUIRE (curve.profile() == TargetProfile::universal);
    REQUIRE (curve.bandsDb() == universal);
}

TEST_CASE ("handleShape rejects out-of-range handles and non-finite frequencies", "[target][handles]")
{
    REQUIRE (unfurl::TargetCurve::handleShape (-1, 1000.0f) == 0.0f);
    REQUIRE (unfurl::TargetCurve::handleShape (4, 1000.0f) == 0.0f);
    REQUIRE (unfurl::TargetCurve::handleShape (99, 1000.0f) == 0.0f);
    REQUIRE (unfurl::TargetCurve::handleShape (0, std::numeric_limits<float>::quiet_NaN()) == 0.0f);
    REQUIRE (unfurl::TargetCurve::handleShape (2, std::numeric_limits<float>::infinity()) == 0.0f);
}

TEST_CASE ("setCapturedBase before prepare is real-time safe and kept across prepare", "[target][capture][realtime]")
{
    unfurl::TargetCurve curve;
    const unfurl::TargetCurve::Point tilt[] { { 20.0f, 8.0f }, { 20000.0f, -8.0f } };

    {
        testing::AllocationCounter counter;
        curve.setProfile (unfurl::TargetProfile::captured);
        curve.setCapturedBase (nullptr, 0);
        REQUIRE_FALSE (curve.hasCapturedBase());
        REQUIRE (std::isfinite (curve.at (1000.0f)));

        curve.setCapturedBase (tilt, 2);
        REQUIRE (curve.hasCapturedBase());
        REQUIRE_THAT (curve.at (20.0f), WithinAbs (8.0, 1.0e-4));
        REQUIRE (counter.count() == 0);
    }

    unfurl::BandLayout layout;
    layout.prepare (48000.0, 2048, {});
    curve.prepare (layout);
    REQUIRE (curve.hasCapturedBase());
    REQUIRE (curve.bandsDb().front() > curve.bandsDb().back() + 10.0f);

    {
        testing::AllocationCounter counter;
        curve.setCapturedBase (nullptr, 0);
        REQUIRE_FALSE (curve.hasCapturedBase());
        REQUIRE (counter.count() == 0);
    }
}
