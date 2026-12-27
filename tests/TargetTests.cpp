#include "TestHelpers.h"

#include <unfurl/TargetCurve.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>
#include <utility>

using Catch::Matchers::WithinAbs;

namespace
{
    // The published mean spectrum of 12,345 popular-music tracks (Elowsson and Friberg, AES
    // Convention Paper 9762, 2017): Eq. 5, with p1 negative, up to log bin 100, and Eq. 6
    // above, in dB at bin x = 1 + 60 log2 (f / 30 Hz). Defined from 30 Hz to 15.7 kHz.
    double mixFitSlope (double x) { return x <= 100.0 ? 2.0 * -0.000907 * x + 0.256 : 2.0 * -0.000183 * x + 0.0213; }

    double mixEquation (double hz)
    {
        const auto x = 1.0 + 60.0 * std::log2 (hz / 30.0);
        return x <= 100.0 ? -0.000907 * x * x + 0.256 * x - 32.942
                          : -0.000183 * x * x + 0.0213 * x - 16.735;
    }

    // Outside the data: the fit's tangent (in log frequency) at the edge it is beyond.
    double mixExtrapolated (double hz)
    {
        const auto edge = hz < 30.0 ? 30.0 : 15700.0;
        const auto x = 1.0 + 60.0 * std::log2 (hz / 30.0), x0 = 1.0 + 60.0 * std::log2 (edge / 30.0);
        return mixEquation (edge) + mixFitSlope (x0) * (x - x0);
    }
}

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

    // Universal is exactly the curve every earlier session used, point for point.
    REQUIRE (&TargetCurve::profileBase (TargetProfile::universal) == &TargetCurve::defaultBase());
    {
        const TargetCurve::Point before[] {
            { 20.0f, -5.5f }, { 25.0f, -3.6f }, { 31.5f, -2.1f }, { 40.0f, -1.0f }, { 50.0f, -0.4f }, { 63.0f, 0.0f },
            { 80.0f, -1.0f }, { 100.0f, -2.0f }, { 125.0f, -3.0f }, { 160.0f, -4.1f }, { 200.0f, -5.0f }, { 250.0f, -6.0f },
            { 315.0f, -7.0f }, { 400.0f, -8.0f }, { 500.0f, -9.0f }, { 630.0f, -10.0f }, { 800.0f, -11.0f },
            { 1000.0f, -12.0f }, { 1250.0f, -13.0f }, { 1600.0f, -14.1f }, { 2000.0f, -15.0f }, { 2500.0f, -16.0f },
            { 3150.0f, -17.0f }, { 4000.0f, -18.0f }, { 5000.0f, -19.0f }, { 6300.0f, -20.0f }, { 8000.0f, -21.0f },
            { 10000.0f, -22.1f }, { 12500.0f, -23.3f }, { 16000.0f, -25.0f }, { 20000.0f, -27.5f }
        };
        const auto& now = TargetCurve::defaultBase();
        REQUIRE (now.size() == std::size (before));
        for (std::size_t i = 0; i < now.size(); ++i)
        {
            REQUIRE_THAT (now[i].hz, WithinAbs (before[i].hz, 1.0e-3));
            REQUIRE_THAT (now[i].db, WithinAbs (before[i].db, 1.0e-6));
        }
    }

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

    // Full mix: leaner below about 90 Hz and much darker at the top than Universal; it rises
    // to 94 Hz and falls from there ever more steeply.
    const auto& mix = TargetCurve::profileBase (TargetProfile::mix);
    CHECK (shape (mix, 40.0f) < shape (universal, 40.0f) - 10.0f);
    CHECK (shape (mix, 10000.0f) < shape (universal, 10000.0f) - 10.0f);
    for (float hz = 20.0f; hz < 94.0f; hz *= 1.1f)
        CHECK (read (mix, hz) < read (mix, std::min (hz * 1.1f, 94.13f)));
    for (float hz = 94.13f; hz < 20000.0f; hz *= 1.25f)
        CHECK (read (mix, hz * 1.25f) < read (mix, hz));
    for (float hz = 125.0f; hz <= 8000.0f; hz *= 2.0f)
        CHECK (read (mix, hz) - read (mix, hz * 2.0f) > read (mix, hz / 2.0f) - read (mix, hz));
}

TEST_CASE ("The Full mix target is the published mean spectrum of popular music", "[target][profile]")
{
    using unfurl::TargetCurve;

    // targets/mix.target parses: the nominal third octaves from 20 Hz to 20 kHz, plus 30 Hz
    // and 15.7 kHz (where the paper's data end) and 94.13 Hz (at the join of its two fits).
    const auto& mix = TargetCurve::profileBase (unfurl::TargetProfile::mix);
    REQUIRE (mix.size() == 34);
    REQUIRE_THAT (mix.front().hz, WithinAbs (20.0, 1.0e-6));
    REQUIRE_THAT (mix.back().hz, WithinAbs (20000.0, 1.0e-3));

    // Every point from 30 Hz to 15.7 kHz is the equation, with Eq. 5's p1 negative, to its
    // two decimals; outside them, each fit's end slope continued.
    std::size_t inData = 0;
    for (const auto& p : mix)
    {
        INFO (p.hz << " Hz");
        const auto hz = static_cast<double> (p.hz);
        if (hz >= 30.0 && hz <= 15700.0)
        {
            CHECK_THAT (p.db, WithinAbs (mixEquation (hz), 0.01));
            ++inData;
        }
        else
        {
            CHECK_THAT (p.db, WithinAbs (mixExtrapolated (hz), 0.01));
        }
    }
    CHECK (inData == 30);

    // Where the fits meet, at bin 100 (94.15 Hz; the 94.13 Hz point is on Eq. 5's side), Eq. 6
    // agrees with it within 0.03 dB: only p1 negative makes them meet (+0.000907 gives +1.73).
    CHECK_THAT (TargetCurve::readBase (mix, 94.13f), WithinAbs (-0.000183 * 1.0e4 + 0.0213 * 100.0 - 16.735, 0.03));

    // Read between its points, as the engine reads every target (log-frequency
    // interpolation), it follows the equation within 0.15 dB from 30 Hz to 15.7 kHz: a
    // straight line between third octaves leaves at most about 0.1 dB, near 35 Hz.
    double worst = 0.0;
    for (double hz = 30.0; hz <= 15700.0; hz *= 1.001)
        worst = std::max (worst, std::abs (static_cast<double> (TargetCurve::readBase (mix, static_cast<float> (hz))) - mixEquation (hz)));
    CHECK (worst < 0.15);

    // Its slope, read over a third of an octave about each centre, is the paper's Table 1
    // (dB an octave, from the derivative of Eq. 6).
    const std::pair<float, double> table1[] { { 200.0f, -2.350 }, { 400.0f, -3.668 }, { 800.0f, -4.985 },
                                              { 1600.0f, -6.303 }, { 3200.0f, -7.621 }, { 6400.0f, -8.938 } };
    for (const auto& [centre, slope] : table1)
    {
        const auto above = centre * std::pow (2.0f, 1.0f / 6.0f), below = centre * std::pow (2.0f, -1.0f / 6.0f);
        const auto read = 3.0 * static_cast<double> (TargetCurve::readBase (mix, above) - TargetCurve::readBase (mix, below));
        INFO (centre << " Hz");
        CHECK_THAT (read, WithinAbs (slope, 0.05));
    }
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
    const auto middle = layout.numBands() / 2;
    float mixBands = 0.0f;

    {
        testing::AllocationCounter counter;
        curve.setProfile (TargetProfile::bass);
        curve.setProfile (TargetProfile::drums);
        REQUIRE (curve.profile() == TargetProfile::drums);
        curve.setProfile (TargetProfile::mix);
        REQUIRE (curve.profile() == TargetProfile::mix);
        mixBands = curve.bandsDb()[middle];
        curve.setProfile (TargetProfile::vocal);
        REQUIRE (counter.count() == 0);
    }

    // Full mix was its own curve, with the handles on it.
    REQUIRE_THAT (mixBands, WithinAbs (unfurl::TargetCurve::readBase (unfurl::TargetCurve::profileBase (TargetProfile::mix), layout.centreHz (middle))
                                           + 3.0f * unfurl::TargetCurve::handleShape (2, layout.centreHz (middle)),
                                       1.0e-3));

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
