#include "MeasureCore.h"
#include "ProgrammeMaterial.h"
#include "TestHelpers.h"

#include <unfurl/TargetCapture.h>
#include <unfurl/ToneShaper.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <array>
#include <cmath>

using Catch::Matchers::WithinAbs;

namespace
{
    constexpr double rate = 48000.0;

    std::vector<unfurl::TargetCurve::Point> captureOf (const std::vector<float>& signal, double sampleRate = rate)
    {
        unfurl::TargetCapture capture;
        capture.prepare (sampleRate);
        for (std::size_t i = 0; i < signal.size(); i += 512)
            capture.push (signal.data() + i, std::min<std::size_t> (512, signal.size() - i));

        std::vector<unfurl::TargetCurve::Point> points (unfurl::TargetCapture::maxPoints);
        points.resize (capture.finish (points.data(), points.size()));
        return points;
    }

    float readAt (const std::vector<unfurl::TargetCurve::Point>& points, float hz)
    {
        return unfurl::TargetCurve::readBase (points, hz);
    }
} // namespace

TEST_CASE ("A capture of pink noise is a pink slope", "[capture]")
{
    const auto points = captureOf (testing::pinkNoise (static_cast<std::size_t> (rate * 4.0), 7, 0.3f));
    REQUIRE (points.size() == 32);

    for (std::size_t i = 1; i < points.size(); ++i)
        REQUIRE (points[i].hz > points[i - 1].hz);

    // Power density falls 3 dB an octave; within a dB between 100 Hz and 10 kHz.
    const auto at1k = readAt (points, 1000.0f);
    for (const auto hz : { 100.0f, 300.0f, 3000.0f, 10000.0f })
        REQUIRE_THAT (readAt (points, hz) - at1k, WithinAbs (-3.0 * std::log2 (hz / 1000.0f), 1.0));
}

TEST_CASE ("A capture needs a second of sound, and silence doesn't count", "[capture]")
{
    REQUIRE (captureOf (testing::pinkNoise (static_cast<std::size_t> (rate * 0.5), 3, 0.3f)).empty());
    REQUIRE (captureOf (std::vector<float> (static_cast<std::size_t> (rate * 4.0), 0.0f)).empty());

    // Two seconds of silence then two of noise: the same curve as the noise alone.
    auto noise = testing::pinkNoise (static_cast<std::size_t> (rate * 2.0), 5, 0.3f);
    auto padded = std::vector<float> (static_cast<std::size_t> (rate * 2.0), 0.0f);
    padded.insert (padded.end(), noise.begin(), noise.end());
    const auto alone = captureOf (noise), afterSilence = captureOf (padded);
    REQUIRE (alone.size() == afterSilence.size());
    for (std::size_t i = 0; i < alone.size(); ++i)
        REQUIRE_THAT (afterSilence[i].db, WithinAbs (alone[i].db, 0.5));
}

TEST_CASE ("A captured curve's empty bands stop 30 dB under its median", "[capture]")
{
    // A 1 kHz sine: one band has nearly everything, the rest next to nothing.
    const auto points = captureOf (testing::sine (static_cast<std::size_t> (rate * 3.0), 1000.0, rate, 0.5f));
    REQUIRE_FALSE (points.empty());

    for (const auto& p : points)
        REQUIRE (p.db >= -unfurl::TargetCapture::floorBelowMedianDb - 1.0e-3f);
}

TEST_CASE ("The Captured profile is Universal until a curve is set, and keeps it through prepare", "[capture][target]")
{
    unfurl::BandLayout layout;
    layout.prepare (rate, 2048, {});
    unfurl::TargetCurve target;
    target.prepare (layout);

    target.setProfile (unfurl::TargetProfile::universal);
    const auto universal = target.bandsDb();
    target.setProfile (unfurl::TargetProfile::captured);
    REQUIRE_FALSE (target.hasCapturedBase());
    REQUIRE (target.bandsDb() == universal);

    const unfurl::TargetCurve::Point tilt[] { { 20.0f, 10.0f }, { 20000.0f, -10.0f } };
    target.setCapturedBase (tilt, 2);
    REQUIRE (target.hasCapturedBase());
    REQUIRE (target.bandsDb().front() > target.bandsDb().back() + 15.0f);
    REQUIRE_THAT (target.at (632.0f), WithinAbs (0.0, 0.1));

    // Other profiles don't see it.
    target.setProfile (unfurl::TargetProfile::universal);
    REQUIRE (target.bandsDb() == universal);

    // Prepared again (a new rate or block size): still there.
    unfurl::BandLayout other;
    other.prepare (rate * 2.0, 4096, {});
    target.prepare (other);
    target.setProfile (unfurl::TargetProfile::captured);
    REQUIRE (target.hasCapturedBase());
    REQUIRE (target.bandsDb().front() > target.bandsDb().back() + 15.0f);

    // Malformed (frequencies not rising, not finite, too few): Universal instead.
    const unfurl::TargetCurve::Point backwards[] { { 1000.0f, 0.0f }, { 100.0f, 1.0f } };
    target.setCapturedBase (backwards, 2);
    REQUIRE_FALSE (target.hasCapturedBase());
    const unfurl::TargetCurve::Point notANumber[] { { 100.0f, NAN }, { 1000.0f, 1.0f } };
    target.setCapturedBase (tilt, 2);
    target.setCapturedBase (notANumber, 2);
    REQUIRE_FALSE (target.hasCapturedBase());
    target.setCapturedBase (tilt, 1);
    REQUIRE_FALSE (target.hasCapturedBase());
    target.setCapturedBase (nullptr, 0);
    REQUIRE_FALSE (target.hasCapturedBase());

    target.setProfile (unfurl::TargetProfile::universal);
    const auto universalThere = target.bandsDb();
    target.setProfile (unfurl::TargetProfile::captured);
    REQUIRE (target.bandsDb() == universalThere);
}

TEST_CASE ("Capturing listens without changing what is heard", "[capture]")
{
    const auto mix = testing::programme::mix (rate, 4.0);
    unfurl::measure::Channels input { mix, mix };

    unfurl::ToneShaperParameters plain;
    plain.amount = 0.8f;
    auto listening = plain;
    listening.capturing = true;

    const auto a = unfurl::measure::render (input, rate, plain);
    const auto b = unfurl::measure::render (input, rate, listening);
    REQUIRE (a == b);
}

TEST_CASE ("A captured reference becomes the Captured target and pulls other audio towards it", "[capture]")
{
    const auto reference = testing::programme::mix (rate, 6.0);
    const auto source = testing::programme::vocal (rate, 12.0);

    unfurl::ToneShaper shaper;
    shaper.prepare (rate, 512, 2);
    unfurl::ToneShaperParameters p;
    p.capturing = true;
    shaper.setParameters (p);

    std::vector<float> l (512), r (512);
    float* io[] { l.data(), r.data() };
    for (std::size_t i = 0; i + 512 <= reference.size(); i += 512)
    {
        std::copy_n (reference.begin() + static_cast<std::ptrdiff_t> (i), 512, l.begin());
        std::copy_n (reference.begin() + static_cast<std::ptrdiff_t> (i), 512, r.begin());
        shaper.process (io, 2, 512);
    }

    REQUIRE (shaper.capturedSerial() == 0);
    REQUIRE (shaper.secondsCaptured() > 5.0);

    p.capturing = false;
    shaper.setParameters (p);
    shaper.process (io, 2, 512);
    REQUIRE (shaper.capturedSerial() == 1);

    std::vector<unfurl::TargetCurve::Point> curve (unfurl::TargetCurve::maxCapturedPoints);
    curve.resize (shaper.capturedTarget (curve.data(), curve.size()));
    REQUIRE (curve.size() == 32);

    // A second engine given the curve, as a session load would, with Captured chosen.
    unfurl::ToneShaperParameters matched;
    matched.amount = 1.0f;
    matched.profile = unfurl::TargetProfile::captured;

    unfurl::ToneShaper other;
    other.prepare (rate, 256, 1);
    other.setCapturedTarget (curve.data(), curve.size());
    other.setParameters (matched);

    std::vector<float> out (source);
    for (std::size_t i = 0; i < out.size(); i += 256)
    {
        float* block[] { out.data() + i };
        other.process (block, 1, static_cast<int> (std::min<std::size_t> (256, out.size() - i)));
    }

    const auto centres = unfurl::measure::bandCentres (rate);
    const auto referenceBands = unfurl::measure::longTermBands (reference, rate, 1.0);
    const auto dryBands = unfurl::measure::longTermBands (source, rate, 3.0);
    const auto wetBands = unfurl::measure::longTermBands (out, rate, 3.0);

    const auto before = unfurl::measure::targetError (dryBands, referenceBands, centres, &dryBands);
    const auto after = unfurl::measure::targetError (wetBands, referenceBands, centres, &dryBands);
    REQUIRE (after < 0.8 * before);
}

TEST_CASE ("Capturing a curve, finishing it and setting one never allocate", "[capture][realtime]")
{
    const auto mix = testing::programme::mix (rate, 2.0);

    unfurl::ToneShaper shaper;
    shaper.prepare (rate, 512, 2);
    unfurl::ToneShaperParameters p;
    p.capturing = true;
    shaper.setParameters (p);

    std::vector<float> l (512), r (512);
    float* io[] { l.data(), r.data() };
    std::array<unfurl::TargetCurve::Point, unfurl::TargetCurve::maxCapturedPoints> curve {};
    std::size_t allocations = 0;

    {
        testing::AllocationCounter counter;
        for (std::size_t i = 0; i + 512 <= mix.size(); i += 512)
        {
            std::copy_n (mix.begin() + static_cast<std::ptrdiff_t> (i), 512, l.begin());
            std::copy_n (mix.begin() + static_cast<std::ptrdiff_t> (i), 512, r.begin());
            shaper.process (io, 2, 512);
        }

        p.capturing = false;
        shaper.setParameters (p);
        shaper.process (io, 2, 512);
        const auto count = shaper.capturedTarget (curve.data(), curve.size());
        shaper.setCapturedTarget (curve.data(), count);
        shaper.setCapturedTarget (nullptr, 0);
        allocations = counter.count();
    }

    REQUIRE (allocations == 0);
    REQUIRE (shaper.capturedSerial() == 1);
}
