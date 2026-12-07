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

namespace
{
    namespace ms = unfurl::measure;
    constexpr double rate = 48000.0;

    std::vector<float> withBump (std::vector<float> signal)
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

    unfurl::ToneShaperParameters params (unfurl::Quality quality, unfurl::Phase phase, bool clean, float amount)
    {
        unfurl::ToneShaperParameters p;
        p.quality = quality;
        p.phase = phase;
        p.clean = clean;
        p.amount = amount;
        return p;
    }

    /** THD+N of a 1 kHz sine over 2 s ending 0.5 s before the end (as tools/measure). */
    double sineThdn (const unfurl::ToneShaperParameters& p)
    {
        const auto sine = testing::sine (static_cast<std::size_t> (rate * 4), 1000.0, rate, 0.25f);
        const auto out = ms::render ({ sine }, rate, p)[0];
        const auto end = out.end() - static_cast<std::ptrdiff_t> (rate * 0.5);
        return ms::thdPlusNoiseDb (ms::Signal (end - static_cast<std::ptrdiff_t> (rate * 2.0), end), 1000.0, rate);
    }
}

TEST_CASE ("Clean defaults to off, as earlier betas played", "[clean]")
{
    REQUIRE_FALSE (unfurl::ToneShaperParameters {}.clean);

    unfurl::SpectralProcessor sp;
    REQUIRE_FALSE (sp.isClean());
}

TEST_CASE ("Clean with no gain is still a pure delay of the FFT size", "[clean][latency]")
{
    const auto quality = GENERATE (unfurl::Quality::normal, unfurl::Quality::high);
    const auto phase = GENERATE (unfurl::Phase::linear, unfurl::Phase::minimum);

    const auto input = testing::pinkNoise (static_cast<std::size_t> (rate * 2), 3, 0.3f);
    auto p = params (quality, phase, true, 0.0f);
    p.handles = { 6.0f, -6.0f, 6.0f, -6.0f };
    const auto out = ms::render ({ input }, rate, p, 480, false)[0];

    REQUIRE (nullDepth (input, out, static_cast<std::size_t> (unfurl::ToneShaper::latencyFor (quality, rate))) < -120.0);
}

TEST_CASE ("Clean leaves no hop-rate sidebands on a steady tone", "[clean][behaviour][scorecard]")
{
    // The standard square-root Hann pair makes a zero-phase gain curve a filter that varies
    // with the hop (sidebands about 85 dB down); Clean's frames add up to one fixed filter.
    const auto quality = GENERATE (unfurl::Quality::normal, unfurl::Quality::high);
    const auto phase = GENERATE (unfurl::Phase::linear, unfurl::Phase::minimum);

    const auto standard = sineThdn (params (quality, phase, false, 0.5f));
    const auto clean = sineThdn (params (quality, phase, true, 0.5f));

    INFO ("THD+N standard " << standard << " dB, Clean " << clean << " dB");
    REQUIRE (standard > -95.0);
    REQUIRE (clean < -120.0);
}

TEST_CASE ("Clean keeps the magnitude the standard frame applies", "[clean][behaviour]")
{
    const auto quality = GENERATE (unfurl::Quality::normal, unfurl::Quality::high);

    const auto input = withBump (testing::pinkNoise (static_cast<std::size_t> (rate * 6), 4, 0.25f));
    const auto standard = testing::bandLevels (ms::render ({ input }, rate, params (quality, unfurl::Phase::linear, false, 1.0f))[0], rate, 2.0);
    const auto clean = testing::bandLevels (ms::render ({ input }, rate, params (quality, unfurl::Phase::linear, true, 1.0f))[0], rate, 2.0);
    const auto centres = testing::bandCentres (rate);

    double worst = 0.0;
    for (std::size_t b = 0; b < centres.size(); ++b)
        if (centres[b] >= 40.0f && centres[b] <= 16000.0f)
            worst = std::max (worst, std::abs (standard[b] - clean[b]));

    INFO ("largest band difference " << worst << " dB");
    REQUIRE (worst < 0.25);
}

TEST_CASE ("Clean minimum phase still rings after a click, not before it", "[clean][behaviour]")
{
    const auto quality = GENERATE (unfurl::Quality::normal, unfurl::Quality::high);

    auto noise = withBump (testing::pinkNoise (static_cast<std::size_t> (rate * 4), 7, 0.1f));
    auto clicked = noise;
    const auto at = static_cast<std::size_t> (3.0 * rate);
    clicked[at] += 0.1f;

    auto p = params (quality, unfurl::Phase::minimum, true, 1.0f);
    p.speed = unfurl::Speed::slow;
    const auto a = ms::render ({ noise }, rate, p)[0];
    const auto b = ms::render ({ clicked }, rate, p)[0];

    const auto from = at - static_cast<std::size_t> (0.2 * rate);
    const auto to = at + static_cast<std::size_t> (0.2 * rate);
    ms::Signal h (to - from);
    for (std::size_t i = from; i < to; ++i)
        h[i - from] = b[i] - a[i];
    const auto figures = ms::impulseFigures (h, at - from, rate);

    INFO ("pre-ringing " << figures.preRingEnergyDb << " dB");
    REQUIRE (figures.preRingEnergyDb < -54.0);
    REQUIRE (figures.preRingMs == 0.0);
}

TEST_CASE ("Switching Clean while running fades, neither allocates nor bursts, and Low latency ignores it", "[clean][realtime][switch]")
{
    unfurl::ToneShaper shaper;
    shaper.prepare (rate, 512, 2);
    auto p = params (unfurl::Quality::normal, unfurl::Phase::linear, false, 1.0f);
    shaper.setParameters (p);

    auto left = testing::pinkNoise (48000 * 4, 1, 0.3f);
    auto right = testing::pinkNoise (48000 * 4, 2, 0.3f);
    const auto dryPeak = std::max (*std::max_element (left.begin(), left.end()), *std::max_element (right.begin(), right.end()));

    testing::AllocationCounter counter;
    float peak = 0.0f;

    for (std::size_t i = 0; i + 512 <= left.size(); i += 512)
    {
        p.clean = (i / 16384) % 2 == 1;
        p.phase = (i / 32768) % 2 == 0 ? unfurl::Phase::linear : unfurl::Phase::minimum;
        shaper.setParameters (p);
        float* ch[] = { left.data() + i, right.data() + i };
        shaper.process (ch, 2, 512);
        for (std::size_t k = i; k < i + 512; ++k)
            peak = std::max ({ peak, std::abs (left[k]), std::abs (right[k]) });
    }

    REQUIRE (counter.count() == 0);
    REQUIRE (std::isfinite (peak));
    REQUIRE (peak < 2.0f * dryPeak);

    // In Low latency the switch changes nothing heard: no fade, the output sample for sample.
    unfurl::ToneShaper a, b;
    for (auto* s : { &a, &b })
        s->prepare (rate, 512, 1);
    auto q = params (unfurl::Quality::lowLatency, unfurl::Phase::linear, false, 1.0f);
    a.setParameters (q);
    b.setParameters (q);

    auto x = testing::pinkNoise (48000, 5, 0.3f);
    auto y = x;
    for (std::size_t i = 0; i + 512 <= x.size(); i += 512)
    {
        q.clean = i >= 12288;
        b.setParameters (q);
        float* cx[] = { x.data() + i };
        float* cy[] = { y.data() + i };
        a.process (cx, 1, 512);
        b.process (cy, 1, 512);
    }

    REQUIRE (x == y);
}
