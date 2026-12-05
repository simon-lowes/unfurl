#include "MeasureCore.h"
#include "SpectrumHelpers.h"
#include "TestHelpers.h"

#include <unfurl/Biquad.h>
#include <unfurl/SpectralProcessor.h>
#include <unfurl/ToneShaper.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>

using Catch::Matchers::WithinAbs;

namespace
{
    namespace ms = unfurl::measure;

    std::vector<float> withBump (std::vector<float> signal, double rate)
    {
        unfurl::Biquad bq;
        bq.setCoefficients (unfurl::Biquad::peak (rate, 1000.0, 1.4, 6.0));
        bq.process (signal.data(), signal.size());
        return signal;
    }

    double nullDepth (const std::vector<float>& reference, const std::vector<float>& test, std::size_t offset)
    {
        double diff = 0.0, ref = 0.0;
        for (std::size_t i = 0; i + offset < test.size(); ++i)
        {
            const double d = static_cast<double> (test[i + offset]) - reference[i];
            diff += d * d;
            ref += static_cast<double> (reference[i]) * reference[i];
        }
        return 10.0 * std::log10 (std::max (diff, 1.0e-40) / ref);
    }

    unfurl::ToneShaperParameters params (unfurl::Quality quality, unfurl::Phase phase, float amount)
    {
        unfurl::ToneShaperParameters p;
        p.quality = quality;
        p.phase = phase;
        p.amount = amount;
        return p;
    }

    /** What a click adds to the processed output, from 0.2 s before it to 0.2 s after,
        with the click 20 dB under the noise's peaks so it barely moves the gains. */
    ms::ImpulseFigures clickResponse (unfurl::Quality quality, unfurl::Phase phase)
    {
        constexpr double rate = 48000.0;
        auto noise = withBump (testing::pinkNoise (static_cast<std::size_t> (rate * 4), 7, 0.1f), rate);
        auto clicked = noise;
        const auto at = static_cast<std::size_t> (3.0 * rate);
        clicked[at] += 0.1f;

        auto p = params (quality, phase, 1.0f);
        p.speed = unfurl::Speed::slow;
        const auto a = ms::render ({ noise }, rate, p)[0];
        const auto b = ms::render ({ clicked }, rate, p)[0];

        const auto from = at - static_cast<std::size_t> (0.2 * rate);
        const auto to = at + static_cast<std::size_t> (0.2 * rate);
        ms::Signal h (to - from);
        for (std::size_t i = from; i < to; ++i)
            h[i - from] = b[i] - a[i];
        return ms::impulseFigures (h, at - from, rate);
    }
}

TEST_CASE ("Phase defaults to linear, as earlier betas played", "[phase]")
{
    REQUIRE (unfurl::ToneShaperParameters {}.phase == unfurl::Phase::linear);

    unfurl::SpectralProcessor sp;
    REQUIRE_FALSE (sp.isMinimumPhase());
}

TEST_CASE ("Minimum phase with no gain is still a pure delay of the FFT size", "[phase][latency]")
{
    const auto quality = GENERATE (unfurl::Quality::normal, unfurl::Quality::high);
    constexpr double rate = 48000.0;

    const auto input = testing::pinkNoise (static_cast<std::size_t> (rate * 2), 3, 0.3f);
    auto p = params (quality, unfurl::Phase::minimum, 0.0f);
    p.handles = { 6.0f, -6.0f, 6.0f, -6.0f };
    const auto out = ms::render ({ input }, rate, p, 480, false)[0];

    REQUIRE (nullDepth (input, out, static_cast<std::size_t> (unfurl::ToneShaper::latencyFor (quality, rate))) < -100.0);
}

TEST_CASE ("Minimum phase keeps the magnitude linear phase applies", "[phase][behaviour]")
{
    const auto quality = GENERATE (unfurl::Quality::normal, unfurl::Quality::high);
    constexpr double rate = 48000.0;

    const auto input = withBump (testing::pinkNoise (static_cast<std::size_t> (rate * 6), 4, 0.25f), rate);
    const auto linear = testing::bandLevels (ms::render ({ input }, rate, params (quality, unfurl::Phase::linear, 1.0f))[0], rate, 2.0);
    const auto minimum = testing::bandLevels (ms::render ({ input }, rate, params (quality, unfurl::Phase::minimum, 1.0f))[0], rate, 2.0);
    const auto centres = testing::bandCentres (rate);

    double worst = 0.0;
    for (std::size_t b = 0; b < centres.size(); ++b)
        if (centres[b] >= 40.0f && centres[b] <= 16000.0f)
            worst = std::max (worst, std::abs (linear[b] - minimum[b]));

    INFO ("largest band difference " << worst << " dB");
    REQUIRE (worst < 0.25);
}

TEST_CASE ("Minimum phase rings after a click, not before it", "[phase][behaviour]")
{
    const auto quality = GENERATE (unfurl::Quality::normal, unfurl::Quality::high);

    const auto linear = clickResponse (quality, unfurl::Phase::linear);
    const auto minimum = clickResponse (quality, unfurl::Phase::minimum);

    // What still arrives before the click with minimum phase is not the filter ringing (the
    // filters are causal) but the frame's gains moving because the frame holds the click,
    // which reaches the whole frame; it is the same in either phase.
    INFO ("pre-ringing: linear " << linear.preRingEnergyDb << " dB, minimum " << minimum.preRingEnergyDb << " dB");
    REQUIRE (linear.preRingEnergyDb > -40.0);
    REQUIRE (minimum.preRingEnergyDb < -54.0);
    REQUIRE (minimum.preRingEnergyDb < linear.preRingEnergyDb - 25.0);
    REQUIRE (minimum.preRingMs == 0.0);
}

TEST_CASE ("Switching phase while running neither allocates nor upsets the output", "[phase][realtime]")
{
    unfurl::ToneShaper shaper;
    shaper.prepare (48000.0, 512, 2);
    auto p = params (unfurl::Quality::high, unfurl::Phase::linear, 1.0f);
    shaper.setParameters (p);

    auto left = testing::pinkNoise (48000 * 2, 1, 0.3f);
    auto right = testing::pinkNoise (48000 * 2, 2, 0.3f);

    testing::AllocationCounter counter;
    float peak = 0.0f;

    for (std::size_t i = 0; i + 512 <= left.size(); i += 512)
    {
        p.phase = (i / 4096) % 2 == 0 ? unfurl::Phase::linear : unfurl::Phase::minimum;
        shaper.setParameters (p);
        float* ch[] = { left.data() + i, right.data() + i };
        shaper.process (ch, 2, 512);
        for (std::size_t k = i; k < i + 512; ++k)
            peak = std::max ({ peak, std::abs (left[k]), std::abs (right[k]) });
    }

    REQUIRE (counter.count() == 0);
    REQUIRE (std::isfinite (peak));
    REQUIRE (peak < 2.0f);
}
