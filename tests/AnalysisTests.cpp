#include "TestHelpers.h"

#include <unfurl/BandLayout.h>
#include <unfurl/Decibels.h>
#include <unfurl/SpectralAnalyser.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <limits>

using Catch::Matchers::WithinAbs;

namespace
{
    unfurl::SpectralAnalyser::Config config (double rate = 48000.0, std::size_t fft = 2048)
    {
        unfurl::SpectralAnalyser::Config c;
        c.sampleRate = rate;
        c.fftSize = fft;
        return c;
    }

    /** Pushes a whole signal and returns each band's frame levels averaged in the power
        domain over every frame (the reference values are expectations, not single frames). */
    std::vector<double> averageDensities (unfurl::SpectralAnalyser& analyser, const std::vector<float>& signal)
    {
        const auto bands = analyser.layout().numBands();
        std::vector<double> sum (bands, 0.0);
        int frames = 0;
        const auto hop = analyser.hopSize();

        for (std::size_t i = 0; i + hop <= signal.size(); i += hop)
        {
            if (analyser.push (signal.data() + i, hop) > 0)
            {
                for (std::size_t b = 0; b < bands; ++b)
                    sum[b] += std::pow (10.0, analyser.frameLevels()[b] / 10.0);
                ++frames;
            }
        }

        for (auto& s : sum)
            s /= frames;

        return sum;
    }
}

TEST_CASE ("Bands are evenly spaced on the ERB-rate scale across the range", "[analysis][bands]")
{
    unfurl::BandLayout layout;
    layout.prepare (48000.0, 2048, {});

    REQUIRE (layout.numBands() == 32);
    REQUIRE_THAT (layout.centreHz (0), WithinAbs (20.0, 0.01));
    REQUIRE_THAT (layout.centreHz (31), WithinAbs (20000.0, 1.0));

    const auto step = unfurl::BandLayout::hzToErbRate (layout.centreHz (1)) - unfurl::BandLayout::hzToErbRate (layout.centreHz (0));

    for (std::size_t b = 1; b < layout.numBands(); ++b)
    {
        REQUIRE (layout.centreHz (b) > layout.centreHz (b - 1));
        const auto d = unfurl::BandLayout::hzToErbRate (layout.centreHz (b)) - unfurl::BandLayout::hzToErbRate (layout.centreHz (b - 1));
        REQUIRE_THAT (d, WithinAbs (step, 1.0e-3));
    }

    // Glasberg and Moore's ERB-rate at 1 kHz is about 15.6.
    REQUIRE_THAT (unfurl::BandLayout::hzToErbRate (1000.0f), WithinAbs (15.62, 0.05));
    REQUIRE_THAT (unfurl::BandLayout::erbRateToHz (unfurl::BandLayout::hzToErbRate (3150.0f)), WithinAbs (3150.0, 0.5));
}

TEST_CASE ("BandLayout rejects invalid or inverted sample rates", "[analysis][bands]")
{
    unfurl::BandLayout layout;
    REQUIRE_THROWS (layout.prepare (0.0, 2048, {}));
    REQUIRE_THROWS (layout.prepare (-48000.0, 2048, {}));
    REQUIRE_THROWS (layout.prepare (40.0, 2048, {}));
    REQUIRE_THROWS (layout.prepare (std::numeric_limits<double>::quiet_NaN(), 2048, {}));
    REQUIRE_THROWS (layout.prepare (std::numeric_limits<double>::infinity(), 2048, {}));
}

TEST_CASE ("Band gains interpolate to bins and hold flat beyond the ends", "[analysis][bands]")
{
    unfurl::BandLayout layout;
    layout.prepare (44100.0, 1024, {});

    std::vector<float> bandGains (layout.numBands(), 3.0f), binGains (layout.numBins());
    layout.bandGainsToBinGains (bandGains.data(), binGains.data());

    for (auto g : binGains)
        REQUIRE_THAT (g, WithinAbs (3.0, 1.0e-5));

    for (std::size_t b = 0; b < layout.numBands(); ++b)
        bandGains[b] = static_cast<float> (b);

    for (std::size_t b = 0; b < layout.numBands(); ++b)
        REQUIRE_THAT (layout.interpolate (bandGains.data(), layout.centreHz (b)), WithinAbs (static_cast<double> (b), 1.0e-3));

    layout.bandGainsToBinGains (bandGains.data(), binGains.data());
    REQUIRE_THAT (binGains.front(), WithinAbs (0.0, 1.0e-6));
    REQUIRE_THAT (binGains.back(), WithinAbs (31.0, 1.0e-6));

    for (std::size_t k = 1; k < binGains.size(); ++k)
        REQUIRE (binGains[k] >= binGains[k - 1] - 1.0e-5f);
}

TEST_CASE ("White noise reads as a flat density of 2 s^2 / fs in every band", "[analysis][reference]")
{
    const auto rate = GENERATE (44100.0, 48000.0, 96000.0);
    const auto fft = rate > 50000.0 ? std::size_t { 4096 } : std::size_t { 2048 };
    const float sigma = 0.1f;

    unfurl::SpectralAnalyser analyser;
    analyser.prepare (config (rate, fft));

    const auto noise = testing::whiteNoise (static_cast<std::size_t> (rate * 20.0), 11, sigma);
    const auto densities = averageDensities (analyser, noise);
    const auto expectedDb = 10.0 * std::log10 (2.0 * sigma * sigma / rate);

    for (std::size_t b = 0; b < densities.size(); ++b)
    {
        INFO ("band " << b << " at " << analyser.layout().centreHz (b) << " Hz, rate " << rate);
        REQUIRE_THAT (10.0 * std::log10 (densities[b]), WithinAbs (expectedDb, 1.0));
    }
}

TEST_CASE ("A sine's power lands in its band and sums to A^2 / 2", "[analysis][reference]")
{
    const auto frequency = GENERATE (100.0, 1000.0, 5000.0);
    const float amplitude = 0.5f;

    unfurl::SpectralAnalyser analyser;
    analyser.prepare (config());
    const auto& layout = analyser.layout();

    const auto tone = testing::sine (48000 * 2, frequency, 48000.0, amplitude);
    const auto densities = averageDensities (analyser, tone);

    double total = 0.0;
    std::size_t loudest = 0;

    for (std::size_t b = 0; b < densities.size(); ++b)
    {
        total += densities[b] * layout.bandwidthHz (b);
        if (densities[b] > densities[loudest])
            loudest = b;
    }

    INFO ("sine at " << frequency << " Hz");
    REQUIRE_THAT (10.0 * std::log10 (total), WithinAbs (10.0 * std::log10 (amplitude * amplitude / 2.0), 0.2));

    // The loudest band is the one whose triangle peaks nearest the tone.
    const auto erb = unfurl::BandLayout::hzToErbRate (static_cast<float> (frequency));
    std::size_t nearest = 0;
    for (std::size_t b = 0; b < layout.numBands(); ++b)
        if (std::abs (unfurl::BandLayout::hzToErbRate (layout.centreHz (b)) - erb)
            < std::abs (unfurl::BandLayout::hzToErbRate (layout.centreHz (nearest)) - erb))
            nearest = b;

    REQUIRE (loudest == nearest);

    // Bands two away from the tone hold almost nothing.
    for (std::size_t b = 0; b < densities.size(); ++b)
        if (b + 2 <= loudest || b >= loudest + 2)
            REQUIRE (densities[b] * layout.bandwidthHz (b) < total * 1.0e-3);
}

TEST_CASE ("Pink noise falls 3 dB an octave across the bands", "[analysis][reference]")
{
    unfurl::SpectralAnalyser analyser;
    analyser.prepare (config());
    const auto& layout = analyser.layout();

    const auto noise = testing::pinkNoise (48000 * 30, 5, 0.3f);
    const auto densities = averageDensities (analyser, noise);

    // Compare every band from 60 Hz to 15 kHz against the 1 kHz-ish band.
    std::size_t reference = 0;
    for (std::size_t b = 0; b < layout.numBands(); ++b)
        if (std::abs (layout.centreHz (b) - 1000.0f) < std::abs (layout.centreHz (reference) - 1000.0f))
            reference = b;

    for (std::size_t b = 0; b < layout.numBands(); ++b)
    {
        const auto hz = layout.centreHz (b);
        if (hz < 60.0f || hz > 15000.0f)
            continue;

        const auto measured = 10.0 * std::log10 (densities[b] / densities[reference]);
        const auto expected = -10.0 * std::log10 (static_cast<double> (hz) / layout.centreHz (reference));
        INFO ("band " << b << " at " << hz << " Hz");
        REQUIRE_THAT (measured, WithinAbs (expected, 1.0));
    }
}

TEST_CASE ("Two tones show up in their own bands at their own levels", "[analysis][reference]")
{
    unfurl::SpectralAnalyser analyser;
    analyser.prepare (config());
    const auto& layout = analyser.layout();

    auto signal = testing::sine (48000 * 2, 250.0, 48000.0, 0.5f);
    const auto quieter = testing::sine (48000 * 2, 4000.0, 48000.0, 0.05f);
    for (std::size_t i = 0; i < signal.size(); ++i)
        signal[i] += quieter[i];

    const auto densities = averageDensities (analyser, signal);

    // Sum each tone's power over its neighbourhood of bands.
    const auto powerAround = [&] (float hz)
    {
        double p = 0.0;
        for (std::size_t b = 0; b < layout.numBands(); ++b)
            if (std::abs (unfurl::BandLayout::hzToErbRate (layout.centreHz (b)) - unfurl::BandLayout::hzToErbRate (hz)) < 3.0f)
                p += densities[b] * layout.bandwidthHz (b);
        return 10.0 * std::log10 (p);
    };

    REQUIRE_THAT (powerAround (250.0f), WithinAbs (10.0 * std::log10 (0.125), 0.2));
    REQUIRE_THAT (powerAround (4000.0f), WithinAbs (10.0 * std::log10 (0.00125), 0.2));
}

TEST_CASE ("Frames come every quarter FFT, whatever the block size", "[analysis]")
{
    unfurl::SpectralAnalyser a, b;
    a.prepare (config());
    b.prepare (config());

    const auto noise = testing::whiteNoise (48000, 3, 0.2f);

    REQUIRE (a.push (noise.data(), noise.size()) == static_cast<int> ((noise.size() - 2048) / 512 + 1));

    int framesB = 0;
    for (std::size_t i = 0; i < noise.size(); i += 37)
        framesB += b.push (noise.data() + i, std::min<std::size_t> (37, noise.size() - i));

    REQUIRE (framesB == static_cast<int> ((noise.size() - 2048) / 512 + 1));

    for (std::size_t band = 0; band < a.levels().size(); ++band)
        REQUIRE_THAT (a.levels()[band], WithinAbs (b.levels()[band], 1.0e-4));
}

TEST_CASE ("Channels analysed together add their powers", "[analysis]")
{
    unfurl::SpectralAnalyser stereo, mono;
    stereo.prepare (config());
    mono.prepare (config());
    mono.setTimes ({ 0.0f, 0.0f });
    stereo.setTimes ({ 0.0f, 0.0f });

    const auto left = testing::whiteNoise (16384, 1, 0.1f);
    const std::vector<float> right (left.size(), 0.0f);
    const float* channels[] = { left.data(), right.data() };

    stereo.push (channels, 2, left.size());
    mono.push (left.data(), left.size());

    // Half the channels silent: the mean power, and so every band, is 3 dB lower.
    for (std::size_t b = 0; b < mono.levels().size(); ++b)
        REQUIRE_THAT (stereo.levels()[b], WithinAbs (mono.levels()[b] - 10.0 * std::log10 (2.0), 1.0e-3));
}

TEST_CASE ("Smoothing across frequency spreads a tone into its neighbours", "[analysis]")
{
    unfurl::SpectralAnalyser sharp, smooth;
    sharp.prepare (config());
    smooth.prepare (config());
    smooth.setFrequencySmoothing (1.0f);

    const auto tone = testing::sine (16384, 1000.0, 48000.0, 0.5f);
    sharp.push (tone.data(), tone.size());
    smooth.push (tone.data(), tone.size());

    const auto& a = sharp.frameLevels();
    const auto& b = smooth.frameLevels();
    const auto peak = static_cast<std::size_t> (std::max_element (a.begin(), a.end()) - a.begin());

    REQUIRE (b[peak] < a[peak]);
    REQUIRE (b[peak + 3] > a[peak + 3]);
}

TEST_CASE ("Levels follow with their attack and release times", "[analysis][follower]")
{
    unfurl::LevelFollower follower;
    const double frameRate = 100.0;
    follower.prepare (1, frameRate);
    follower.setTimes (0.1f, 0.5f);
    follower.setGate (-200.0f);

    const float quiet = -40.0f, loud = -20.0f;
    follower.process (&quiet);
    REQUIRE_THAT (follower.levels()[0], WithinAbs (quiet, 1.0e-6));

    // After the attack time a step has come 1 - 1/e of the way.
    for (int i = 0; i < 10; ++i)
        follower.process (&loud);

    REQUIRE_THAT (follower.levels()[0], WithinAbs (quiet + 20.0 * (1.0 - std::exp (-1.0)), 0.05));

    for (int i = 0; i < 500; ++i)
        follower.process (&loud);

    for (int i = 0; i < 50; ++i)
        follower.process (&quiet);

    REQUIRE_THAT (follower.levels()[0], WithinAbs (loud - 20.0 * (1.0 - std::exp (-1.0)), 0.05));
}

TEST_CASE ("Levels hold below the gate", "[analysis][follower]")
{
    unfurl::LevelFollower follower;
    follower.prepare (2, 100.0);
    follower.setTimes (0.01f, 0.01f);
    follower.setGate (-80.0f);

    const float loud[] = { -30.0f, -40.0f };
    const float silent[] = { -150.0f, -150.0f };

    REQUIRE_FALSE (follower.process (silent));
    REQUIRE_FALSE (follower.hasLevels());
    REQUIRE (follower.process (loud));

    for (int i = 0; i < 100; ++i)
        REQUIRE_FALSE (follower.process (silent));

    REQUIRE_THAT (follower.levels()[0], WithinAbs (-30.0, 1.0e-6));
    REQUIRE_THAT (follower.levels()[1], WithinAbs (-40.0, 1.0e-6));
}

TEST_CASE ("Speeds order from fast to slow and fine control scales them", "[analysis]")
{
    const auto fast = unfurl::analysisTimes (unfurl::Speed::fast, 0.0f);
    const auto medium = unfurl::analysisTimes (unfurl::Speed::medium, 0.0f);
    const auto slow = unfurl::analysisTimes (unfurl::Speed::slow, 0.0f);

    REQUIRE (fast.attackSeconds < medium.attackSeconds);
    REQUIRE (medium.attackSeconds < slow.attackSeconds);
    REQUIRE (fast.releaseSeconds > fast.attackSeconds);

    const auto faster = unfurl::analysisTimes (unfurl::Speed::medium, 1.0f);
    const auto slower = unfurl::analysisTimes (unfurl::Speed::medium, -1.0f);
    REQUIRE_THAT (faster.attackSeconds * std::pow (2.0f, 1.5f), WithinAbs (medium.attackSeconds, 1.0e-5));
    REQUIRE_THAT (slower.attackSeconds, WithinAbs (medium.attackSeconds * std::pow (2.0f, 1.5f), 1.0e-5));
}

TEST_CASE ("The analyser does not allocate while it runs", "[analysis][realtime]")
{
    unfurl::SpectralAnalyser analyser;
    analyser.prepare (config());
    const auto noise = testing::whiteNoise (8192, 4, 0.1f);

    testing::AllocationCounter counter;
    for (std::size_t i = 0; i < noise.size(); i += 256)
        analyser.push (noise.data() + i, std::min<std::size_t> (256, noise.size() - i));
    REQUIRE (counter.count() == 0);
}
