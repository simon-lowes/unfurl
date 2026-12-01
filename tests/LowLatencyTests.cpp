#include "SpectrumHelpers.h"

#include <unfurl/Biquad.h>
#include <unfurl/FilterBank.h>
#include <unfurl/ToneShaper.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>

using Catch::Matchers::WithinAbs;

namespace
{
    std::vector<float> render (unfurl::ToneShaper& shaper, std::vector<float> signal, int blockSize = 256)
    {
        for (std::size_t i = 0; i < signal.size(); i += static_cast<std::size_t> (blockSize))
        {
            float* ch[] = { signal.data() + i };
            shaper.process (ch, 1, static_cast<int> (std::min<std::size_t> (static_cast<std::size_t> (blockSize), signal.size() - i)));
        }
        return signal;
    }

    std::vector<float> withPeak (std::vector<float> signal, double rate, double hz, double gainDb)
    {
        unfurl::Biquad bq;
        bq.setCoefficients (unfurl::Biquad::peak (rate, hz, 1.4, gainDb));
        bq.process (signal.data(), signal.size());
        return signal;
    }
}

TEST_CASE ("The filter bank hits smooth band gains at the band centres", "[lowlatency][filterbank]")
{
    const auto rate = GENERATE (44100.0, 48000.0, 96000.0);

    unfurl::BandLayout layout;
    layout.prepare (rate, 2048, {});
    unfurl::FilterBankDesign design;
    design.prepare (rate, layout);

    // Smooth curves of the kind the gain computer makes: a tilt, a bump, a dip.
    for (int shape = 0; shape < 3; ++shape)
    {
        std::vector<float> bands (layout.numBands()), filters (layout.numBands());
        for (std::size_t b = 0; b < bands.size(); ++b)
        {
            const auto x = static_cast<float> (b) / static_cast<float> (bands.size() - 1);
            bands[b] = shape == 0 ? -6.0f + 12.0f * x
                     : shape == 1 ? 9.0f * std::exp (-std::pow ((x - 0.5f) / 0.15f, 2.0f))
                                  : -12.0f * std::exp (-std::pow ((x - 0.3f) / 0.1f, 2.0f)) + 4.0f * x;
        }

        design.solve (bands.data(), filters.data());

        for (std::size_t b = 0; b < bands.size(); ++b)
        {
            INFO ("rate " << rate << ", shape " << shape << ", band " << b << " at " << layout.centreHz (b) << " Hz");
            REQUIRE_THAT (design.responseAtCentre (b, filters.data()), WithinAbs (bands[b], 0.25));
        }

        // Between centres it follows the interpolated curve closely too (a little less so
        // between the two lowest, widest-spaced bands).
        for (double hz = 25.0; hz < std::min (18000.0, rate * 0.35); hz *= 1.07)
        {
            INFO ("rate " << rate << ", shape " << shape << " at " << hz << " Hz");
            REQUIRE_THAT (design.responseAt (hz, filters.data()),
                          WithinAbs (layout.interpolate (bands.data(), static_cast<float> (hz)), hz < 50.0 ? 2.0 : 1.0));
        }
    }
}

TEST_CASE ("Low latency reports and has no latency", "[lowlatency][latency]")
{
    unfurl::ToneShaper shaper;
    shaper.prepare (48000.0, 256, 1);
    unfurl::ToneShaperParameters p;
    p.quality = unfurl::Quality::lowLatency;
    p.amount = 0.0f;
    shaper.setParameters (p);
    shaper.reset();

    REQUIRE (shaper.latencySamples() == 0);

    // At Amount 0 the filters stay out of the way entirely: output is input, sample for sample.
    const auto input = testing::pinkNoise (48000, 3, 0.3f);
    const auto out = render (shaper, input);
    for (std::size_t i = 0; i < input.size(); ++i)
        REQUIRE (out[i] == input[i]);
}

TEST_CASE ("Low latency shaping is minimum phase: no delay to speak of", "[lowlatency][latency]")
{
    unfurl::ToneShaper shaper;
    shaper.prepare (48000.0, 256, 1);
    unfurl::ToneShaperParameters p;
    p.quality = unfurl::Quality::lowLatency;
    p.amount = 1.0f;
    shaper.setParameters (p);
    shaper.reset();

    const auto input = withPeak (testing::pinkNoise (48000 * 4, 5, 0.25f), 48000.0, 1000.0, 6.0);
    const auto out = render (shaper, input);

    // Cross-correlation over the last two seconds peaks at a lag of a sample or two at most.
    int bestLag = -1;
    double best = -1.0e30;
    for (int lag = 0; lag < 64; ++lag)
    {
        double c = 0.0;
        for (std::size_t i = 96000; i < input.size(); ++i)
            c += static_cast<double> (input[i - static_cast<std::size_t> (lag)]) * out[i];
        if (c > best)
            best = c, bestLag = lag;
    }

    REQUIRE (bestLag <= 2);
}

TEST_CASE ("Low latency is within tolerance of Normal on steady signals", "[lowlatency][behaviour]")
{
    const double rate = 48000.0;
    const auto amount = GENERATE (0.5f, 1.0f);
    const auto which = GENERATE (0, 1, 2);

    auto input = testing::pinkNoise (static_cast<std::size_t> (rate * 8), 7, 0.25f);
    if (which == 1)
        input = withPeak (input, rate, 1000.0, 6.0);
    if (which == 2)
        input = withPeak (withPeak (input, rate, 120.0, -6.0), rate, 6000.0, 5.0);

    const auto run = [&] (unfurl::Quality quality)
    {
        unfurl::ToneShaper shaper;
        shaper.prepare (rate, 256, 1);
        unfurl::ToneShaperParameters p;
        p.quality = quality;
        p.amount = amount;
        p.handles = { 1.0f, -2.0f, 2.0f, 0.0f };
        shaper.setParameters (p);
        shaper.reset();
        const auto out = render (shaper, input);
        const std::vector<float> aligned (out.begin() + shaper.latencySamples(), out.end());
        return testing::bandLevels (aligned, rate, 3.0);
    };

    const auto normal = run (unfurl::Quality::normal);
    const auto low = run (unfurl::Quality::lowLatency);
    const auto centres = testing::bandCentres (rate);

    for (std::size_t b = 0; b < normal.size(); ++b)
    {
        if (centres[b] < 40.0f || centres[b] > 16000.0f)
            continue;
        INFO ("signal " << which << ", Amount " << amount << ", band " << b << " at " << centres[b] << " Hz");
        REQUIRE_THAT (low[b], WithinAbs (normal[b], 1.0));
    }
}

TEST_CASE ("Low latency gain changes glide without clicks", "[lowlatency]")
{
    // A steady sine in quiet noise, with Body flung between -6 and +6 dB every 100 ms.
    auto input = testing::sine (48000 * 2, 440.0, 48000.0, 0.3f);
    const auto noise = testing::pinkNoise (input.size(), 2, 0.05f);
    for (std::size_t i = 0; i < input.size(); ++i)
        input[i] += noise[i];

    const auto run = [&] (bool fling)
    {
        unfurl::ToneShaper shaper;
        shaper.prepare (48000.0, 256, 1);
        unfurl::ToneShaperParameters p;
        p.quality = unfurl::Quality::lowLatency;
        p.amount = 1.0f;
        p.speed = unfurl::Speed::fast;
        shaper.setParameters (p);
        shaper.reset();

        auto signal = input;
        for (std::size_t i = 0; i < signal.size(); i += 256)
        {
            p.handles.body = fling ? (((i / 4800) % 2 == 0) ? 6.0f : -6.0f) : 0.0f;
            shaper.setParameters (p);
            float* ch[] = { signal.data() + i };
            shaper.process (ch, 1, static_cast<int> (std::min<std::size_t> (256, signal.size() - i)));
        }
        return signal;
    };

    // A click is broadband: above 10 kHz, where Body changes nothing, the flung run's loudest
    // moment must be no louder than the steady run's.
    const auto highPeak = [] (const std::vector<float>& x)
    {
        unfurl::Biquad a, b;
        a.setCoefficients (unfurl::Biquad::highPass (48000.0, 10000.0));
        b.setCoefficients (unfurl::Biquad::highPass (48000.0, 10000.0));
        double peak = 0.0;
        for (std::size_t i = 0; i < x.size(); ++i)
        {
            const auto y = b.process (a.process (x[i]));
            if (i > 24000)
                peak = std::max (peak, static_cast<double> (std::abs (y)));
        }
        return peak;
    };

    REQUIRE (highPeak (run (true)) < 1.25 * highPeak (run (false)));
}

TEST_CASE ("Low latency does not allocate while it runs", "[lowlatency][realtime]")
{
    unfurl::ToneShaper shaper;
    shaper.prepare (48000.0, 256, 2);
    unfurl::ToneShaperParameters p;
    p.quality = unfurl::Quality::lowLatency;
    p.amount = 1.0f;
    p.squashDb = 6.0f;
    shaper.setParameters (p);

    auto left = testing::pinkNoise (48000, 1, 0.3f), right = testing::pinkNoise (48000, 2, 0.3f);

    testing::AllocationCounter counter;
    for (std::size_t i = 0; i + 256 <= left.size(); i += 256)
    {
        float* ch[] = { left.data() + i, right.data() + i };
        shaper.process (ch, 2, 256);
    }
    REQUIRE (counter.count() == 0);
}
