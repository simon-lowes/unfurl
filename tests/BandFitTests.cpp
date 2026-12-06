#include "TestHelpers.h"

#include <unfurl/BandFit.h>
#include <unfurl/BandLayout.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

using Catch::Matchers::WithinAbs;

namespace
{
    constexpr double rate = 48000.0;
    constexpr std::size_t fftSize = 2048;
    constexpr double frameRate = rate / (fftSize / 4);

    unfurl::BandLayout layout()
    {
        unfurl::BandLayout l;
        l.prepare (rate, fftSize, {});
        return l;
    }

    /** What gainsDb do to each band of a spectrum, read as the analysis reads it (dB). */
    std::vector<float> realised (const unfurl::BandLayout& l, const std::vector<float>& powers, const std::vector<float>& gainsDb)
    {
        std::vector<float> binDb (l.numBins()), after (powers.size()), in (l.numBands()), out (l.numBands()), r (l.numBands());
        l.bandGainsToBinGains (gainsDb.data(), binDb.data());
        for (std::size_t k = 0; k < powers.size(); ++k)
            after[k] = powers[k] * std::pow (10.0f, 0.1f * binDb[k]);
        l.binPowersToBandDensities (powers.data(), in.data());
        l.binPowersToBandDensities (after.data(), out.data());
        for (std::size_t b = 0; b < r.size(); ++b)
            r[b] = 10.0f * std::log10 (out[b] / in[b]);
        return r;
    }

    /** A spectrum flat in density (power per bin equal) with one bin's power raised by gainDb. */
    std::vector<float> flatWithPeak (const unfurl::BandLayout& l, float hz, float gainDb)
    {
        std::vector<float> p (l.numBins(), 1.0f);
        p[static_cast<std::size_t> (std::round (hz / l.binWidthHz()))] *= std::pow (10.0f, 0.1f * gainDb);
        return p;
    }

    /** The band whose centre is nearest a frequency. */
    std::size_t bandNear (const unfurl::BandLayout& l, float hz)
    {
        std::size_t best = 0;
        for (std::size_t b = 1; b < l.numBands(); ++b)
            if (std::abs (l.centreHz (b) - hz) < std::abs (l.centreHz (best) - hz))
                best = b;
        return best;
    }

    std::size_t settleFrames() { return static_cast<std::size_t> (20.0 * unfurl::BandFit::settleSeconds * frameRate); }
}

TEST_CASE ("Band fit: on a flat spectrum, a frame's realised gains are the gains set wherever the curve is straight", "[bandfit]")
{
    const auto l = layout();
    unfurl::BandFit fit;
    fit.prepare (l, frameRate);

    // A constant curve is realised exactly in every band.
    const std::vector<float> flat (l.numBins(), 1.0f);
    std::vector<float> gains (l.numBands(), -4.0f), r (l.numBands());
    fit.realisedOnFrame (flat.data(), gains.data(), r.data());
    for (std::size_t b = 0; b < l.numBands(); ++b)
        REQUIRE_THAT (r[b], WithinAbs (-4.0, 1.0e-3));

    // So is a straight ramp (on the ERB-rate scale), away from the ends where it is held flat:
    // a band reads its triangle, symmetric about its centre.
    for (std::size_t b = 0; b < l.numBands(); ++b)
        gains[b] = 0.5f * static_cast<float> (b);
    fit.realisedOnFrame (flat.data(), gains.data(), r.data());
    for (std::size_t b = 4; b + 4 < l.numBands(); ++b)
        CHECK_THAT (r[b], WithinAbs (gains[b], 0.1));
}

TEST_CASE ("Band fit: a band whose energy sits near a neighbour's centre realises little of its gain, and the fit makes up much of it", "[bandfit]")
{
    const auto l = layout();

    // A strong partial between band b and band b + 1, much nearer b + 1, over a quiet floor.
    const auto b = bandNear (l, 350.0f);
    const auto hz = l.centreHz (b) + 0.85f * (l.centreHz (b + 1) - l.centreHz (b));
    const auto spectrum = flatWithPeak (l, hz, 30.0f);

    // Short-term gains of 0 dB, and a trim of +6 dB in band b only.
    const std::vector<float> raw (l.numBands(), 0.0f);
    std::vector<float> trim (l.numBands(), 0.0f);
    trim[b] = 6.0f;

    // Without the fit, band b reads well under +6 dB.
    const auto plain = realised (l, spectrum, trim);
    REQUIRE (plain[b] < 3.0f);

    unfurl::BandFit fit;
    fit.prepare (l, frameRate);
    for (int i = 0; i < 50; ++i)
        fit.addFrame (spectrum.data());

    std::vector<float> out (l.numBands());
    for (std::size_t i = 0; i < settleFrames(); ++i)
        fit.apply (raw.data(), trim.data(), nullptr, nullptr, out.data());

    // With it, band b reads closer to +6 dB, the correction never passes its limit or, for a
    // band so weakly tied to its own gain, much more than 1.6 times what the trim lacked.
    const auto fitted = realised (l, spectrum, out);
    CHECK (fitted[b] > plain[b] + 1.0f);
    CHECK (fitted[b] <= 6.0f + 0.05f);
    for (const auto c : fit.correctionDb())
        CHECK (std::abs (c) <= unfurl::BandFit::maxCorrectionDb);
    CHECK (fit.correctionDb()[b] <= 1.6f * (6.0f - plain[b]) + 0.01f);

    // The bands well away from it keep their gains.
    for (std::size_t k = 0; k < l.numBands(); ++k)
        if (k + 3 < b || k > b + 4)
            CHECK_THAT (out[k], WithinAbs (0.0, 0.05));
}

TEST_CASE ("Band fit: with nothing heard yet, out of focus, or in an empty band it adds nothing", "[bandfit]")
{
    const auto l = layout();
    unfurl::BandFit fit;
    fit.prepare (l, frameRate);

    std::vector<float> raw (l.numBands(), 0.0f), trim (l.numBands(), 0.0f), out (l.numBands());
    for (std::size_t b = 0; b < l.numBands(); ++b)
    {
        raw[b] = static_cast<float> (b % 3) - 1.0f;
        trim[b] = b % 2 == 0 ? 5.0f : -5.0f;
    }

    // Nothing heard: out = raw + trim.
    fit.apply (raw.data(), trim.data(), nullptr, nullptr, out.data());
    for (std::size_t b = 0; b < l.numBands(); ++b)
        REQUIRE (out[b] == raw[b] + trim[b]);

    // Focus 0 everywhere: neither the trim nor any correction reaches the gains.
    const auto spectrum = flatWithPeak (l, 1000.0f, 20.0f);
    fit.addFrame (spectrum.data());
    const std::vector<float> noFocus (l.numBands(), 0.0f);
    for (std::size_t i = 0; i < 200; ++i)
        fit.apply (raw.data(), trim.data(), noFocus.data(), nullptr, out.data());
    for (std::size_t b = 0; b < l.numBands(); ++b)
        REQUIRE (out[b] == raw[b]);

    // A silent spectrum: every band is empty, so no correction.
    unfurl::BandFit silent;
    silent.prepare (l, frameRate);
    const std::vector<float> zero (l.numBins(), 0.0f);
    silent.addFrame (zero.data());
    for (std::size_t i = 0; i < 200; ++i)
        silent.apply (raw.data(), trim.data(), nullptr, nullptr, out.data());
    for (const auto c : silent.correctionDb())
        REQUIRE (c == 0.0f);

    // Non-finite input is ignored rather than spread.
    std::vector<float> bad (l.numBins(), 1.0f);
    bad[10] = std::nanf ("");
    unfurl::BandFit guarded;
    guarded.prepare (l, frameRate);
    guarded.addFrame (bad.data());
    guarded.apply (raw.data(), trim.data(), nullptr, nullptr, out.data());
    for (std::size_t b = 0; b < l.numBands(); ++b)
        REQUIRE (out[b] == raw[b] + trim[b]);
}

TEST_CASE ("Band fit: reset forgets the spectrum and the correction", "[bandfit]")
{
    const auto l = layout();
    unfurl::BandFit fit;
    fit.prepare (l, frameRate);
    const auto b = bandNear (l, 350.0f);
    const auto spectrum = flatWithPeak (l, l.centreHz (b + 1) - 5.0f, 30.0f);
    std::vector<float> raw (l.numBands(), 0.0f), trim (l.numBands(), 0.0f), out (l.numBands());
    trim[b] = 6.0f;
    fit.addFrame (spectrum.data());
    for (int i = 0; i < 100; ++i)
        fit.apply (raw.data(), trim.data(), nullptr, nullptr, out.data());
    REQUIRE (std::abs (fit.correctionDb()[b]) > 0.5f);

    fit.reset();
    for (const auto c : fit.correctionDb())
        REQUIRE (c == 0.0f);
    fit.apply (raw.data(), trim.data(), nullptr, nullptr, out.data());
    REQUIRE (out[b] == 6.0f);
}

TEST_CASE ("Band fit does not allocate while it runs", "[bandfit][realtime]")
{
    const auto l = layout();
    unfurl::BandFit fit;
    fit.prepare (l, frameRate);
    const auto spectrum = flatWithPeak (l, 700.0f, 20.0f);
    std::vector<float> raw (l.numBands(), 1.0f), trim (l.numBands(), 2.0f), out (l.numBands()), r (l.numBands());

    testing::AllocationCounter counter;
    for (int i = 0; i < 100; ++i)
    {
        fit.addFrame (spectrum.data());
        fit.realisedOnFrame (spectrum.data(), raw.data(), r.data());
        fit.apply (raw.data(), trim.data(), nullptr, nullptr, out.data());
    }
    REQUIRE (counter.count() == 0);
}
