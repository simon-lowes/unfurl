#include "ProgrammeMaterial.h"
#include "SpectrumHelpers.h"

#include <unfurl/AdaptiveCore.h>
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

TEST_CASE ("Shelves from precomputed trig are the cookbook's shelves exactly", "[lowlatency][filterbank]")
{
    for (const auto rate : { 44100.0, 48000.0, 96000.0 })
        for (const auto hz : { 30.0, 180.0, 15000.0 })
            for (const auto gain : { -30.0, -7.25, 0.0, 0.5, 12.0, 30.0 })
            {
                const auto w = 2.0 * unfurl::pi * hz / rate;
                const auto low = unfurl::Biquad::lowShelf (rate, hz, gain, 0.9);
                const auto lowAt = unfurl::Biquad::lowShelfAt (std::cos (w), std::sin (w), gain, 0.9);
                const auto high = unfurl::Biquad::highShelf (rate, hz, gain, 0.9);
                const auto highAt = unfurl::Biquad::highShelfAt (std::cos (w), std::sin (w), gain, 0.9);

                INFO (rate << " Hz rate, " << hz << " Hz, " << gain << " dB");
                REQUIRE (low.b0 == lowAt.b0);
                REQUIRE (low.b1 == lowAt.b1);
                REQUIRE (low.b2 == lowAt.b2);
                REQUIRE (low.a1 == lowAt.a1);
                REQUIRE (low.a2 == lowAt.a2);
                REQUIRE (high.b0 == highAt.b0);
                REQUIRE (high.b1 == highAt.b1);
                REQUIRE (high.b2 == highAt.b2);
                REQUIRE (high.a1 == highAt.a1);
                REQUIRE (high.a2 == highAt.a2);
            }
}

TEST_CASE ("Filter bank channels run in step give exactly what separate passes give", "[lowlatency][filterbank]")
{
    const auto rate = 48000.0;
    const int hop = 256;

    unfurl::BandLayout layout;
    layout.prepare (rate, 1024, {});
    unfurl::FilterBankDesign design;
    design.prepare (rate, layout);
    const auto n = design.numFilters();

    unfurl::FilterBankChannel left, right, pairLeft, pairRight;
    for (auto* c : { &left, &right, &pairLeft, &pairRight })
        c->prepare (design, hop);

    auto l = testing::programme::mix (rate, 1.0);
    auto r = testing::programme::drums (rate, 1.0, 7);
    r.resize (l.size());
    auto pl = l, pr = r;

    REQUIRE (pairLeft.inStepWith (pairRight));

    // New targets every hop (gliding most of the time), in awkward block sizes.
    std::vector<float> bands (n), filters (n);
    std::size_t at = 0, sinceTargets = 0;
    int frame = 0;
    const std::size_t blocks[] = { 1, 37, 256, 5, 511, 16, 100 };

    for (std::size_t k = 0; at < l.size(); ++k)
    {
        if (sinceTargets == 0)
        {
            for (std::size_t b = 0; b < n; ++b)
                bands[b] = 8.0f * std::sin (0.3f * static_cast<float> (b) + 0.7f * static_cast<float> (frame));
            design.solve (bands.data(), filters.data());
            for (auto* c : { &left, &right, &pairLeft, &pairRight })
                c->setTargets (filters.data());
            ++frame;
        }

        const auto len = std::min ({ blocks[k % std::size (blocks)], l.size() - at, static_cast<std::size_t> (hop) - sinceTargets });

        left.process (l.data() + at, len);
        right.process (r.data() + at, len);

        REQUIRE (pairLeft.inStepWith (pairRight));
        pairLeft.processInStep (pl.data() + at, pairRight, pr.data() + at, len);

        at += len;
        sinceTargets = (sinceTargets + len) % static_cast<std::size_t> (hop);
    }

    REQUIRE (pl == l);
    REQUIRE (pr == r);
    REQUIRE (pairRight.currentGains() == right.currentGains());

    // Channels told different things are no longer in step, and are run separately.
    bands.assign (n, 3.0f);
    design.solve (bands.data(), filters.data());
    pairLeft.setTargets (filters.data());
    REQUIRE_FALSE (pairLeft.inStepWith (pairRight));
}

TEST_CASE ("Low latency stereo: linked and unlinked channels match one-channel renders", "[lowlatency][stereo]")
{
    // Linked channels are filtered in step (FilterBankChannel::processInStep); identical
    // channels must come out identical, and L/R must give each channel its own mono render.
    const auto rate = 48000.0;
    const auto signal = testing::programme::mix (rate, 2.0);

    for (const auto mode : { unfurl::StereoMode::linked, unfurl::StereoMode::leftRight })
    {
        unfurl::ToneShaper stereo;
        stereo.prepare (rate, 256, 2);
        auto p = stereo.parameters();
        p.quality = unfurl::Quality::lowLatency;
        p.stereo = mode;
        p.amount = 1.0f;
        stereo.setParameters (p);

        auto a = signal, b = signal;
        for (std::size_t i = 0; i < a.size(); i += 256)
        {
            float* ch[] = { a.data() + i, b.data() + i };
            stereo.process (ch, 2, static_cast<int> (std::min<std::size_t> (256, a.size() - i)));
        }

        unfurl::ToneShaper mono;
        mono.prepare (rate, 256, 1);
        mono.setParameters (p);
        const auto expected = render (mono, signal);

        INFO ("stereo mode " << static_cast<int> (mode));
        REQUIRE (a == b);
        REQUIRE (a == expected);
    }
}

TEST_CASE ("The filter cascade gives exactly what one whole pass per filter gives", "[lowlatency][filterbank]")
{
    // runCascade() overlaps the filters' recursions; every filter must still see the same
    // samples in the same order, so the output and the filters' state are equal to the bit,
    // for any number of filters and any block length (including those it runs plainly).
    const auto rate = 48000.0;
    const auto input = testing::programme::mix (rate, 0.05);

    for (std::size_t count : { 0, 1, 3, 4, 5, 8, 11, 32 })
        for (std::size_t len : { 1, 2, 3, 4, 7, 16, 37 })
        {
            std::vector<unfurl::Biquad> serialA (count), serialB (count), alone (count), pairA (count), pairB (count);
            for (std::size_t j = 0; j < count; ++j)
            {
                const auto hz = std::min (60.0 * std::pow (1.6, static_cast<double> (j)), 20000.0);
                const auto c = unfurl::Biquad::peak (rate, hz, 1.2, 9.0 * std::sin (static_cast<double> (j) + 0.5));
                const auto d = unfurl::Biquad::peak (rate, hz * 1.1, 0.8, -6.0 * std::cos (static_cast<double> (j)));
                serialA[j].setCoefficients (c);
                alone[j].setCoefficients (c);
                pairA[j].setCoefficients (c);
                serialB[j].setCoefficients (d);
                pairB[j].setCoefficients (d);
            }

            const std::vector<float> a (input.begin(), input.begin() + 300);
            const std::vector<float> b (input.rbegin(), input.rbegin() + 300);
            auto refA = a, refB = b, outAlone = a, outA = a, outB = b;

            // Block after block, so the state each carries forward is compared as well.
            for (std::size_t at = 0; at + len <= a.size(); at += len)
            {
                for (auto& f : serialA)
                    f.process (refA.data() + at, len);
                for (auto& f : serialB)
                    f.process (refB.data() + at, len);

                unfurl::runCascade (alone.data(), count, outAlone.data() + at, len);
                unfurl::runCascadeInStep (pairA.data(), outA.data() + at, pairB.data(), outB.data() + at, count, len);
            }

            CAPTURE (count, len);
            REQUIRE (outAlone == refA);
            REQUIRE (outA == refA);
            REQUIRE (outB == refB);
        }
}

TEST_CASE ("Turning the per-bin gains off changes nothing else the core works out", "[lowlatency][core]")
{
    // The low-latency path never reads bin gains, so its cores skip them
    // (AdaptiveCore::setBinGainsWanted); every band figure must be the same to the bit.
    const auto rate = 48000.0;
    const std::size_t fft = 1024;
    std::vector<float> hann (fft);
    for (std::size_t i = 0; i < fft; ++i)
        hann[i] = static_cast<float> (0.5 - 0.5 * std::cos (2.0 * unfurl::pi * static_cast<double> (i) / static_cast<double> (fft)));

    for (const bool longTerm : { false, true })
    {
        unfurl::AdaptiveCore with, without;
        for (auto* c : { &with, &without })
        {
            c->prepare (rate, fft, {}, hann.data());
            c->setSquash (6.0f, 0.5f);
            c->setLongTermMatch (longTerm);
            c->setFullReach (longTerm);
            c->setBandFit (longTerm);
        }
        without.setBinGainsWanted (false);

        std::vector<float> spectrum (fft + 2);   // bins 0 to N/2, interleaved re/im
        unsigned seed = 1;
        for (int frame = 0; frame < 300; ++frame)
        {
            for (std::size_t k = 0; k < spectrum.size(); ++k)
            {
                seed = seed * 1664525u + 1013904223u;
                const auto tilt = 1.0f / (1.0f + static_cast<float> (k / 2));
                spectrum[k] = tilt * (static_cast<float> (seed >> 8) / 16777216.0f - 0.5f) * (1.0f + 0.8f * std::sin (0.05f * static_cast<float> (frame)));
            }

            for (auto* c : { &with, &without })
            {
                c->beginFrame();
                c->addSpectrum (spectrum.data(), 1.0f);
                c->update();
            }

            REQUIRE (with.bandGainsDb() == without.bandGainsDb());
            REQUIRE (with.balanceGainsDb() == without.balanceGainsDb());
            REQUIRE (with.levels() == without.levels());
        }

        // Skipped bin gains keep their starting values (no gain).
        REQUIRE (std::all_of (without.binGains().begin(), without.binGains().end(), [] (float g) { return g == 1.0f; }));
        REQUIRE_FALSE (with.binGains() == without.binGains());
    }
}
