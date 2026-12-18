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

namespace
{
    // What Capture learns from two channels played through ToneShaper in host-sized blocks.
    std::vector<unfurl::TargetCurve::Point> liveCapture (const std::vector<float>& left, const std::vector<float>& right, double sampleRate)
    {
        constexpr int block = 512;
        unfurl::ToneShaper shaper;
        shaper.prepare (sampleRate, block, 2);
        unfurl::ToneShaperParameters p;
        p.capturing = true;
        shaper.setParameters (p);

        std::vector<float> l (block), r (block);
        float* io[] { l.data(), r.data() };
        for (std::size_t i = 0; i < left.size(); i += block)
        {
            const auto n = std::min<std::size_t> (block, left.size() - i);
            std::copy_n (left.begin() + static_cast<std::ptrdiff_t> (i), n, l.begin());
            std::copy_n (right.begin() + static_cast<std::ptrdiff_t> (i), n, r.begin());
            shaper.process (io, 2, static_cast<int> (n));
        }

        p.capturing = false;
        shaper.setParameters (p);
        std::fill (l.begin(), l.end(), 0.0f);
        std::fill (r.begin(), r.end(), 0.0f);
        shaper.process (io, 2, block);

        std::vector<unfurl::TargetCurve::Point> points (unfurl::TargetCurve::maxCapturedPoints);
        points.resize (shaper.capturedTarget (points.data(), points.size()));
        return points;
    }

    // What ReferenceCapture learns from the same two channels, handed over in pieces.
    std::vector<unfurl::TargetCurve::Point> fileCapture (const std::vector<float>& left, const std::vector<float>& right,
                                                         double sampleRate, std::size_t piece, std::size_t workBlock)
    {
        unfurl::ReferenceCapture capture;
        capture.prepare (sampleRate, 2, workBlock);
        for (std::size_t i = 0; i < left.size(); i += piece)
        {
            const float* channels[] { left.data() + i, right.data() + i };
            capture.push (channels, 2, std::min (piece, left.size() - i));
        }

        std::vector<unfurl::TargetCurve::Point> points (unfurl::TargetCurve::maxCapturedPoints);
        points.resize (capture.finish (points.data(), points.size()));
        return points;
    }
} // namespace

TEST_CASE ("Capture from a file learns exactly what Capture learns from the same audio played through", "[capture][file]")
{
    for (const auto sampleRate : { 44100.0, 48000.0, 96000.0 })
    {
        const auto left = testing::programme::mix (sampleRate, 4.0);
        auto right = testing::programme::vocal (sampleRate, 4.0);
        right.resize (left.size(), 0.0f);

        const auto live = liveCapture (left, right, sampleRate);
        REQUIRE (live.size() == 32);

        // The pieces a file is read in, and the size the capture works in, change nothing.
        for (const auto [piece, work] : { std::pair<std::size_t, std::size_t> { 65536, 65536 }, { 65536, 4096 }, { 1000, 333 }, { 7, 512 } })
        {
            const auto file = fileCapture (left, right, sampleRate, piece, work);
            REQUIRE (file.size() == live.size());
            for (std::size_t b = 0; b < live.size(); ++b)
            {
                REQUIRE (file[b].hz == live[b].hz);
                REQUIRE (file[b].db == live[b].db);
            }
        }
    }
}

TEST_CASE ("Capture from a file needs a second of sound and takes any number of channels", "[capture][file]")
{
    const auto shortNoise = testing::pinkNoise (static_cast<std::size_t> (rate * 0.5), 3, 0.3f);
    const float* one[] { shortNoise.data() };
    unfurl::ReferenceCapture capture;
    capture.prepare (rate, 1, 4096);
    capture.push (one, 1, shortNoise.size());
    std::array<unfurl::TargetCurve::Point, unfurl::TargetCurve::maxCapturedPoints> points {};
    REQUIRE (capture.finish (points.data(), points.size()) == 0);

    // Six identical channels: the same curve as one.
    const auto noise = testing::pinkNoise (static_cast<std::size_t> (rate * 3.0), 5, 0.3f);
    const float* six[] { noise.data(), noise.data(), noise.data(), noise.data(), noise.data(), noise.data() };
    unfurl::ReferenceCapture wide, mono;
    wide.prepare (rate, 6, 4096);
    mono.prepare (rate, 1, 4096);
    wide.push (six, 6, noise.size());
    mono.push (six, 1, noise.size());
    std::array<unfurl::TargetCurve::Point, unfurl::TargetCurve::maxCapturedPoints> a {}, b {};
    const auto count = wide.finish (a.data(), a.size());
    REQUIRE (count == 32);
    REQUIRE (mono.finish (b.data(), b.size()) == count);
    for (std::size_t i = 0; i < count; ++i)
        REQUIRE_THAT (a[i].db, WithinAbs (b[i].db, 1.0e-4));
    REQUIRE (wide.secondsHeard() > 2.5);
}

namespace
{
    std::vector<unfurl::TargetCurve::Point> averageOf (const std::vector<std::vector<unfurl::TargetCurve::Point>>& curves)
    {
        std::vector<unfurl::TargetCurve::Point> points (unfurl::TargetCapture::maxPoints);
        points.resize (unfurl::averageCapturedCurves (curves, points.data(), points.size()));
        return points;
    }
} // namespace

TEST_CASE ("Several captured curves average into one target", "[capture]")
{
    const auto pink = captureOf (testing::pinkNoise (static_cast<std::size_t> (rate * 4.0), 7, 0.3f));
    const auto mix = captureOf (testing::programme::mix (rate, 6.0));
    REQUIRE (pink.size() == 32);
    REQUIRE (mix.size() == 32);

    SECTION ("One curve comes back exactly as it went in")
    {
        const auto one = averageOf ({ mix });
        REQUIRE (one.size() == mix.size());
        for (std::size_t i = 0; i < mix.size(); ++i)
        {
            REQUIRE (one[i].hz == mix[i].hz);
            REQUIRE (one[i].db == mix[i].db);
        }
    }

    SECTION ("Empty curves are skipped, and none at all makes no curve")
    {
        REQUIRE (averageOf ({}).empty());
        REQUIRE (averageOf ({ {}, {} }).empty());
        const auto withEmpty = averageOf ({ {}, mix, {} });
        REQUIRE (withEmpty.size() == mix.size());
        for (std::size_t i = 0; i < mix.size(); ++i)
            REQUIRE (withEmpty[i].db == mix[i].db);
    }

    SECTION ("Two curves: the mean of their shapes, whatever their levels")
    {
        auto louder = mix;
        for (auto& p : louder)
            p.db += 20.0f;
        const auto both = averageOf ({ pink, louder });
        REQUIRE (both.size() == 32);

        // The plain mean of the two (both have their median at 0), its median taken out.
        std::vector<float> mean;
        for (std::size_t i = 0; i < 32; ++i)
            mean.push_back (0.5f * (pink[i].db + mix[i].db));
        auto sorted = mean;
        std::nth_element (sorted.begin(), sorted.begin() + 16, sorted.end());
        for (std::size_t i = 0; i < 32; ++i)
        {
            REQUIRE (both[i].hz == pink[i].hz);
            REQUIRE_THAT (both[i].db, WithinAbs (mean[i] - sorted[16], 1.0e-4));
        }

        // Order makes no difference.
        const auto other = averageOf ({ louder, pink });
        for (std::size_t i = 0; i < 32; ++i)
            REQUIRE_THAT (other[i].db, WithinAbs (both[i].db, 1.0e-4));
    }

    SECTION ("A curve with fewer points is read at the other's band centres")
    {
        // A lower-rate reference has fewer bands; a straight line in log frequency reads
        // back as the same line.
        std::vector<unfurl::TargetCurve::Point> line;
        for (const auto hz : { 100.0f, 1000.0f, 10000.0f })
            line.push_back ({ hz, -3.0f * std::log2 (hz / 1000.0f) });
        const auto both = averageOf ({ line, pink });
        REQUIRE (both.size() == pink.size());

        // The line, held flat past its ends, averaged with pink: compare one in-range point.
        const auto i = static_cast<std::size_t> (std::distance (pink.begin(), std::find_if (pink.begin(), pink.end(), [] (const auto& p) { return p.hz > 900.0f; })));
        const auto lineAt = -3.0f * std::log2 (pink[i].hz / 1000.0f);
        const auto twice = averageOf ({ line, line, pink, pink });
        REQUIRE_THAT (twice[i].db, WithinAbs (both[i].db, 1.0e-4));
        REQUIRE (std::abs (both[i].db - 0.5f * (lineAt + pink[i].db)) < 3.0f); // up to the result's median shift
    }

    SECTION ("The average is floored 30 dB under its median, as a capture is")
    {
        const auto sine = captureOf (testing::sine (static_cast<std::size_t> (rate * 3.0), 1000.0, rate, 0.5f));
        const auto both = averageOf ({ sine, sine, mix });
        for (const auto& p : both)
            REQUIRE (p.db >= -unfurl::TargetCapture::floorBelowMedianDb - 1.0e-3f);
    }
}
