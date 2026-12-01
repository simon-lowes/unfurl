#include "SpectrumHelpers.h"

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
    /** Runs a mono signal through a ToneShaper in blocks of blockSize. */
    std::vector<float> render (unfurl::ToneShaper& shaper, std::vector<float> signal, int blockSize = 512)
    {
        for (std::size_t i = 0; i < signal.size(); i += static_cast<std::size_t> (blockSize))
        {
            float* ch[] = { signal.data() + i };
            shaper.process (ch, 1, static_cast<int> (std::min<std::size_t> (static_cast<std::size_t> (blockSize), signal.size() - i)));
        }
        return signal;
    }

    std::vector<float> withPeak (std::vector<float> signal, double rate, double hz, double gainDb, double q = 1.4)
    {
        unfurl::Biquad bq;
        bq.setCoefficients (unfurl::Biquad::peak (rate, hz, q, gainDb));
        bq.process (signal.data(), signal.size());
        return signal;
    }

    /** The null between two signals, in dB below the reference's RMS. */
    double nullDepth (const std::vector<float>& reference, const std::vector<float>& test, std::size_t offset, std::size_t from)
    {
        double diff = 0.0, ref = 0.0;
        for (std::size_t i = from; i + offset < test.size(); ++i)
        {
            const double d = static_cast<double> (test[i + offset]) - reference[i];
            diff += d * d;
            ref += static_cast<double> (reference[i]) * reference[i];
        }
        return 10.0 * std::log10 (std::max (diff, 1.0e-40) / ref);
    }

    unfurl::ToneShaperParameters params (float amount)
    {
        unfurl::ToneShaperParameters p;
        p.amount = amount;
        p.speed = unfurl::Speed::fast;
        return p;
    }
}

TEST_CASE ("FFT sizes follow the quality and sample rate", "[apply]")
{
    REQUIRE (unfurl::ToneShaper::fftSizeFor (unfurl::Quality::normal, 44100.0) == 2048);
    REQUIRE (unfurl::ToneShaper::fftSizeFor (unfurl::Quality::normal, 48000.0) == 2048);
    REQUIRE (unfurl::ToneShaper::fftSizeFor (unfurl::Quality::high, 48000.0) == 4096);
    REQUIRE (unfurl::ToneShaper::fftSizeFor (unfurl::Quality::normal, 96000.0) == 4096);
    REQUIRE (unfurl::ToneShaper::fftSizeFor (unfurl::Quality::high, 192000.0) == 16384);
    REQUIRE (unfurl::ToneShaper::fftSizeFor (unfurl::Quality::normal, 22050.0) == 1024);
}

TEST_CASE ("With no gain the spectral path is a pure delay of the FFT size", "[apply][latency]")
{
    const auto fftSize = GENERATE (std::size_t { 512 }, std::size_t { 2048 }, std::size_t { 4096 });

    unfurl::SpectralProcessor sp;
    sp.prepare (48000.0, fftSize);
    sp.setAmount (0.0f);

    const auto input = testing::whiteNoise (fftSize * 12, 9, 0.3f);
    auto output = input;

    for (std::size_t i = 0; i < output.size(); i += 333)
    {
        float* ch[] = { output.data() + i };
        sp.process (ch, 1, std::min<std::size_t> (333, output.size() - i));
    }

    REQUIRE (sp.latency() == fftSize);

    for (std::size_t i = 0; i < fftSize; ++i)
        REQUIRE_THAT (output[i], WithinAbs (0.0, 1.0e-7));

    REQUIRE (nullDepth (input, output, fftSize, 0) < -100.0);
}

TEST_CASE ("Reported latency equals measured latency in every quality", "[apply][latency]")
{
    const auto rate = GENERATE (44100.0, 48000.0, 96000.0);
    const auto quality = GENERATE (unfurl::Quality::normal, unfurl::Quality::high);

    unfurl::ToneShaper shaper;
    shaper.prepare (rate, 512, 1);
    auto p = params (0.0f);
    p.quality = quality;
    shaper.setParameters (p);
    shaper.reset();

    std::vector<float> impulse (static_cast<std::size_t> (shaper.latencySamples()) * 3, 0.0f);
    impulse[100] = 1.0f;
    const auto out = render (shaper, impulse);

    const auto peak = static_cast<int> (std::max_element (out.begin(), out.end(), [] (float a, float b) { return std::abs (a) < std::abs (b); }) - out.begin());
    INFO ("rate " << rate << ", latency " << shaper.latencySamples());
    REQUIRE (peak - 100 == shaper.latencySamples());
    REQUIRE_THAT (out[static_cast<std::size_t> (peak)], WithinAbs (1.0, 1.0e-5));
}

TEST_CASE ("Amount 0 nulls against the input", "[apply][behaviour]")
{
    unfurl::ToneShaper shaper;
    shaper.prepare (48000.0, 512, 1);
    auto p = params (0.0f);
    p.handles = { 6.0f, -6.0f, 6.0f, -6.0f };
    shaper.setParameters (p);
    shaper.reset();

    const auto input = testing::pinkNoise (48000 * 3, 2, 0.3f);
    const auto out = render (shaper, input, 480);
    REQUIRE (nullDepth (input, out, static_cast<std::size_t> (shaper.latencySamples()), 0) < -100.0);
}

TEST_CASE ("Mix 0 is the dry signal, latency compensated", "[apply][behaviour]")
{
    unfurl::ToneShaper shaper;
    shaper.prepare (48000.0, 512, 1);
    auto p = params (1.0f);
    p.mix = 0.0f;
    shaper.setParameters (p);
    shaper.reset();

    const auto input = withPeak (testing::pinkNoise (48000 * 2, 3, 0.3f), 48000.0, 1000.0, 8.0);
    const auto out = render (shaper, input);
    REQUIRE (nullDepth (input, out, static_cast<std::size_t> (shaper.latencySamples()), 0) < -120.0);
}

TEST_CASE ("Output gain scales the output", "[apply][behaviour]")
{
    unfurl::ToneShaper shaper;
    shaper.prepare (48000.0, 512, 1);
    auto p = params (0.0f);
    p.outputDb = -6.0f;
    shaper.setParameters (p);
    shaper.reset();

    const auto input = testing::whiteNoise (48000, 3, 0.3f);
    const auto out = render (shaper, input);
    const auto latency = static_cast<std::size_t> (shaper.latencySamples());
    const auto ratio = testing::rms (out.data() + latency, out.size() - latency) / testing::rms (input.data(), input.size() - latency);
    REQUIRE_THAT (testing::toDb (ratio), WithinAbs (-6.0, 0.05));
}

TEST_CASE ("Pink noise with a 6 dB bump gets a cut there", "[apply][behaviour]")
{
    const double rate = 48000.0;
    const auto centres = testing::bandCentres (rate);
    const auto bumpBand = testing::nearestBand (centres, 1000.0f);

    unfurl::ToneShaper shaper;
    shaper.prepare (rate, 512, 1);
    shaper.setParameters (params (1.0f));
    shaper.reset();

    const auto input = withPeak (testing::pinkNoise (static_cast<std::size_t> (rate * 8), 4, 0.25f), rate, 1000.0, 6.0);
    const auto out = render (shaper, input);

    // The gain the engine settled on has its deepest cut in the mid-range at the bump.
    const auto& gains = shaper.activePath().core().bandGainsDb();
    const auto bandAt = [&] (float hz) { return testing::nearestBand (centres, hz); };
    REQUIRE (gains[bumpBand] < -2.5f);
    REQUIRE (gains[bumpBand] < gains[bandAt (250.0f)] - 2.0f);
    REQUIRE (gains[bumpBand] < gains[bandAt (4000.0f)] - 2.0f);

    // And the output's bump, measured against its neighbours an octave and a half away, is
    // less than half what it was.
    const auto latency = static_cast<std::size_t> (shaper.latencySamples());
    const std::vector<float> aligned (out.begin() + static_cast<std::ptrdiff_t> (latency), out.end());
    const auto before = testing::bandLevels (input, rate, 2.0);
    const auto after = testing::bandLevels (aligned, rate, 2.0);

    const auto bump = [&] (const std::vector<double>& levels)
    {
        const auto lo = bandAt (350.0f), hi = bandAt (2900.0f);
        // Pink noise falls 3 dB an octave: compare against the neighbours' straight line.
        const auto expected = levels[lo] + (levels[hi] - levels[lo])
                                * std::log (1000.0 / centres[lo]) / std::log (static_cast<double> (centres[hi]) / centres[lo]);
        return levels[bumpBand] - expected;
    };

    INFO ("bump before " << bump (before) << " dB, after " << bump (after) << " dB");
    REQUIRE (bump (before) > 4.0);
    REQUIRE (bump (after) < bump (before) * 0.5);
}

TEST_CASE ("The handles move the output's balance the way they say", "[apply][behaviour][handles]")
{
    const double rate = 48000.0;
    const auto centres = testing::bandCentres (rate);
    const auto input = testing::pinkNoise (static_cast<std::size_t> (rate * 6), 6, 0.25f);

    const auto levelsWith = [&] (unfurl::TargetHandles handles)
    {
        unfurl::ToneShaper shaper;
        shaper.prepare (rate, 512, 1);
        auto p = params (1.0f);
        p.handles = handles;
        shaper.setParameters (p);
        shaper.reset();
        const auto out = render (shaper, input);
        const std::vector<float> aligned (out.begin() + shaper.latencySamples(), out.end());
        return testing::bandLevels (aligned, rate, 2.0);
    };

    const auto neutral = levelsWith ({});
    const auto band = [&] (float hz) { return testing::nearestBand (centres, hz); };
    const auto lift = [&] (const std::vector<double>& levels, float hz, float reference)
    {
        return (levels[band (hz)] - neutral[band (hz)]) - (levels[band (reference)] - neutral[band (reference)]);
    };

    REQUIRE (lift (levelsWith ({ 6.0f, 0.0f, 0.0f, 0.0f }), 60.0f, 1500.0f) > 3.0);
    REQUIRE (lift (levelsWith ({ 0.0f, 6.0f, 0.0f, 0.0f }), 350.0f, 4000.0f) > 3.0);
    REQUIRE (lift (levelsWith ({ 0.0f, 0.0f, 6.0f, 0.0f }), 3000.0f, 300.0f) > 3.0);
    REQUIRE (lift (levelsWith ({ 0.0f, 0.0f, 0.0f, -6.0f }), 14000.0f, 1000.0f) < -3.0);
}

TEST_CASE ("Gains don't depend on the input's level", "[apply][behaviour]")
{
    const double rate = 48000.0;
    const auto loud = withPeak (testing::pinkNoise (static_cast<std::size_t> (rate * 4), 8, 0.3f), rate, 2500.0, 6.0);
    auto quiet = loud;
    for (auto& s : quiet)
        s *= 0.01f;

    const auto gainsFor = [&] (const std::vector<float>& signal)
    {
        unfurl::ToneShaper shaper;
        shaper.prepare (rate, 512, 1);
        shaper.setParameters (params (0.8f));
        shaper.reset();
        render (shaper, signal);
        return shaper.activePath().core().bandGainsDb();
    };

    const auto a = gainsFor (loud);
    const auto b = gainsFor (quiet);

    for (std::size_t i = 0; i < a.size(); ++i)
        REQUIRE_THAT (a[i], WithinAbs (b[i], 0.05));
}

TEST_CASE ("Silence leaves the gains alone and makes no noise", "[apply][behaviour]")
{
    unfurl::ToneShaper shaper;
    shaper.prepare (48000.0, 512, 1);
    shaper.setParameters (params (1.0f));
    shaper.reset();

    const auto out = render (shaper, std::vector<float> (48000, 0.0f));

    for (auto s : out)
        REQUIRE_THAT (s, WithinAbs (0.0, 0.0));

    for (auto g : shaper.activePath().core().bandGainsDb())
        REQUIRE_THAT (g, WithinAbs (0.0, 0.0));
}

TEST_CASE ("Stereo channels are linked: the same gains for both", "[apply]")
{
    unfurl::ToneShaper shaper;
    shaper.prepare (48000.0, 512, 2);
    shaper.setParameters (params (1.0f));
    shaper.reset();

    const auto noise = withPeak (testing::pinkNoise (48000 * 3, 1, 0.3f), 48000.0, 800.0, 6.0);
    auto left = noise, right = noise;
    for (auto& s : right)
        s *= 0.5f;

    for (std::size_t i = 0; i < left.size(); i += 512)
    {
        float* ch[] = { left.data() + i, right.data() + i };
        shaper.process (ch, 2, static_cast<int> (std::min<std::size_t> (512, left.size() - i)));
    }

    // Right is left at half the level, so it stays exactly that after linked processing.
    for (std::size_t i = 0; i < left.size(); ++i)
        REQUIRE_THAT (right[i], WithinAbs (left[i] * 0.5f, 1.0e-5));
}

TEST_CASE ("Linked stereo shapes each channel by both channels' balance", "[apply]")
{
    // The right channel has a bump of its own; linked, it changes how the left is shaped
    // too, so the left differs from the left shaped on its own.
    const auto left = withPeak (testing::pinkNoise (48000 * 3, 1, 0.3f), 48000.0, 800.0, 6.0);
    const auto right = withPeak (testing::pinkNoise (48000 * 3, 2, 0.3f), 48000.0, 3000.0, 12.0);

    unfurl::ToneShaper linked, alone;
    linked.prepare (48000.0, 512, 2);
    alone.prepare (48000.0, 512, 1);
    linked.setParameters (params (1.0f));
    alone.setParameters (params (1.0f));
    linked.reset();
    alone.reset();

    auto l = left, r = right, mono = left;
    for (std::size_t i = 0; i < l.size(); i += 512)
    {
        const auto n = static_cast<int> (std::min<std::size_t> (512, l.size() - i));
        float* both[] = { l.data() + i, r.data() + i };
        float* one[] = { mono.data() + i };
        linked.process (both, 2, n);
        alone.process (one, 1, n);
    }

    double difference = 0.0;
    for (std::size_t i = 48000; i < l.size(); ++i)
        difference += static_cast<double> (l[i] - mono[i]) * (l[i] - mono[i]);

    const auto rmsDifference = std::sqrt (difference / static_cast<double> (l.size() - 48000));
    REQUIRE (rmsDifference > 0.1 * testing::rms (mono.data() + 48000, mono.size() - 48000));
}

TEST_CASE ("Changing quality or stereo mode while running fades rather than clicks", "[apply][switch]")
{
    for (const auto change : { 0, 1, 2 })
    {
        INFO ("change " << change);
        unfurl::ToneShaper shaper;
        shaper.prepare (48000.0, 512, 2);
        auto p = params (0.0f);
        shaper.setParameters (p);
        shaper.reset();

        // A steady 1 kHz tone; a second in, the setting changes.
        const auto length = std::size_t { 48000 * 3 };
        std::vector<float> left (length), right (length);
        for (std::size_t i = 0; i < length; ++i)
            left[i] = right[i] = 0.5f * static_cast<float> (std::sin (2.0 * 3.14159265358979 * 1000.0 * static_cast<double> (i) / 48000.0));
        const auto input = left;

        for (std::size_t i = 0; i < length; i += 512)
        {
            if (i == 48128)
            {
                if (change == 0) p.quality = unfurl::Quality::high;
                if (change == 1) p.quality = unfurl::Quality::lowLatency;
                if (change == 2) p.stereo = unfurl::StereoMode::midSide;
                shaper.setParameters (p);
            }

            float* ch[] = { left.data() + i, right.data() + i };
            shaper.process (ch, 2, static_cast<int> (std::min<std::size_t> (512, length - i)));
        }

        // No step bigger than the tone's own (0.5 * 2 pi * 1000 / 48000 = 0.065 a sample).
        auto biggestStep = 0.0f;
        for (std::size_t i = 1; i < length; ++i)
            biggestStep = std::max (biggestStep, std::abs (left[i] - left[i - 1]));
        REQUIRE (biggestStep < 0.07f);

        // It goes quiet for the switch...
        auto quietest = 1.0f;
        for (std::size_t i = 48128; i < 48128 + 4096 + 2048; ++i)
            quietest = std::min (quietest, std::abs (left[i]) + std::abs (left[i - 1]));
        REQUIRE (quietest < 1.0e-3f);

        // ...then is the tone again, delayed by the new latency.
        const auto latency = static_cast<std::size_t> (shaper.latencySamples());
        for (std::size_t i = 48000 * 2; i < length; ++i)
            REQUIRE_THAT (left[i], WithinAbs (input[i - latency], 1.0e-4));
    }
}

TEST_CASE ("Switching quality changes the latency and keeps running", "[apply][latency]")
{
    unfurl::ToneShaper shaper;
    shaper.prepare (48000.0, 512, 1);
    auto p = params (0.5f);
    shaper.setParameters (p);
    REQUIRE (shaper.latencySamples() == 2048);

    p.quality = unfurl::Quality::high;
    shaper.setParameters (p);
    REQUIRE (shaper.latencySamples() == 4096);

    const auto out = render (shaper, testing::whiteNoise (48000, 1, 0.1f));
    REQUIRE (testing::rms (out.data() + 8192, out.size() - 8192) > 0.01);
}

TEST_CASE ("The tone shaper does not allocate while it runs", "[apply][realtime]")
{
    unfurl::ToneShaper shaper;
    shaper.prepare (48000.0, 512, 2);
    auto p = params (1.0f);
    shaper.setParameters (p);

    auto left = testing::pinkNoise (48000, 1, 0.3f);
    auto right = testing::pinkNoise (48000, 2, 0.3f);

    testing::AllocationCounter counter;

    for (std::size_t i = 0; i + 512 <= left.size(); i += 512)
    {
        p.amount = static_cast<float> (i % 7) / 7.0f;
        p.handles.body = static_cast<float> (i % 5) - 2.0f;
        p.quality = static_cast<unfurl::Quality> ((i / 4096) % 3);
        p.stereo = static_cast<unfurl::StereoMode> ((i / 6144) % 5);
        shaper.setParameters (p);
        float* ch[] = { left.data() + i, right.data() + i };
        shaper.process (ch, 2, 512);
    }

    REQUIRE (counter.count() == 0);
}
