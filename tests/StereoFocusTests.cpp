#include "SpectrumHelpers.h"

#include <unfurl/Biquad.h>
#include <unfurl/ToneShaper.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>

using Catch::Matchers::WithinAbs;

namespace
{
    constexpr double rate = 48000.0;

    std::vector<float> withPeak (std::vector<float> signal, double hz, double gainDb)
    {
        unfurl::Biquad bq;
        bq.setCoefficients (unfurl::Biquad::peak (rate, hz, 1.4, gainDb));
        bq.process (signal.data(), signal.size());
        return signal;
    }

    void renderStereo (unfurl::ToneShaper& shaper, std::vector<float>& left, std::vector<float>& right)
    {
        for (std::size_t i = 0; i < left.size(); i += 512)
        {
            float* ch[] = { left.data() + i, right.data() + i };
            shaper.process (ch, 2, static_cast<int> (std::min<std::size_t> (512, left.size() - i)));
        }
    }

    unfurl::ToneShaperParameters params (unfurl::StereoMode mode, float amount = 1.0f)
    {
        unfurl::ToneShaperParameters p;
        p.stereo = mode;
        p.amount = amount;
        p.speed = unfurl::Speed::fast;
        return p;
    }

    float gainAt (const unfurl::AdaptiveCore& core, float hz)
    {
        return core.bandGainsDb()[testing::nearestBand (core.layout().centresHz(), hz)];
    }

    /** How much deeper the gain at hz is than the gains an octave and a half either side. */
    float relativeCut (const unfurl::AdaptiveCore& core, float hz)
    {
        return gainAt (core, hz) - 0.5f * (gainAt (core, hz / 2.8f) + gainAt (core, hz * 2.8f));
    }
}

TEST_CASE ("Left and right are shaped each on its own", "[stereo]")
{
    unfurl::ToneShaper shaper;
    shaper.prepare (rate, 512, 2);
    shaper.setParameters (params (unfurl::StereoMode::leftRight));
    shaper.reset();

    auto left = withPeak (testing::pinkNoise (static_cast<std::size_t> (rate * 6), 1, 0.25f), 1000.0, 7.0);
    auto right = testing::pinkNoise (left.size(), 2, 0.25f);
    renderStereo (shaper, left, right);

    REQUIRE (relativeCut (shaper.activePath().core (0), 1000.0f) < -2.5f);
    REQUIRE (std::abs (relativeCut (shaper.activePath().core (1), 1000.0f)) < 1.0f);
}

TEST_CASE ("Mid and side are shaped each on its own", "[stereo]")
{
    unfurl::ToneShaper shaper;
    shaper.prepare (rate, 512, 2);
    shaper.setParameters (params (unfurl::StereoMode::midSide));
    shaper.reset();

    // A bump in the mid only: the same bumped noise in both channels, plus uncorrelated noise.
    const auto mid = withPeak (testing::pinkNoise (static_cast<std::size_t> (rate * 6), 3, 0.25f), 2000.0, 8.0);
    const auto side = testing::pinkNoise (mid.size(), 4, 0.1f);
    auto left = mid, right = mid;
    for (std::size_t i = 0; i < mid.size(); ++i)
    {
        left[i] += side[i];
        right[i] -= side[i];
    }

    renderStereo (shaper, left, right);
    REQUIRE (relativeCut (shaper.activePath().core (0), 2000.0f) < -2.5f);
    REQUIRE (std::abs (relativeCut (shaper.activePath().core (1), 2000.0f)) < 1.0f);
}

TEST_CASE ("Every stereo mode is transparent at Amount 0", "[stereo]")
{
    const auto mode = GENERATE (unfurl::StereoMode::linked, unfurl::StereoMode::leftRight, unfurl::StereoMode::midSide,
                                unfurl::StereoMode::midOnly, unfurl::StereoMode::sideOnly);
    const auto quality = GENERATE (unfurl::Quality::lowLatency, unfurl::Quality::normal);

    unfurl::ToneShaper shaper;
    shaper.prepare (rate, 512, 2);
    auto p = params (mode, 0.0f);
    p.quality = quality;
    shaper.setParameters (p);
    shaper.reset();

    const auto inLeft = testing::pinkNoise (static_cast<std::size_t> (rate * 2), 5, 0.3f);
    const auto inRight = testing::pinkNoise (inLeft.size(), 6, 0.3f);
    auto left = inLeft, right = inRight;
    renderStereo (shaper, left, right);

    const auto latency = static_cast<std::size_t> (shaper.latencySamples());
    for (std::size_t i = 0; i + latency < left.size(); ++i)
    {
        REQUIRE_THAT (left[i + latency], WithinAbs (inLeft[i], 1.0e-5));
        REQUIRE_THAT (right[i + latency], WithinAbs (inRight[i], 1.0e-5));
    }
}

TEST_CASE ("Mid only leaves the side alone, side only leaves the mid alone", "[stereo]")
{
    const auto midOnly = GENERATE (true, false);

    unfurl::ToneShaper shaper;
    shaper.prepare (rate, 512, 2);
    auto p = params (midOnly ? unfurl::StereoMode::midOnly : unfurl::StereoMode::sideOnly);
    p.handles.presence = 6.0f;
    shaper.setParameters (p);
    shaper.reset();

    const auto inLeft = testing::pinkNoise (static_cast<std::size_t> (rate * 4), 7, 0.3f);
    const auto inRight = testing::pinkNoise (inLeft.size(), 8, 0.3f);
    auto left = inLeft, right = inRight;
    renderStereo (shaper, left, right);

    const auto latency = static_cast<std::size_t> (shaper.latencySamples());
    double untouched = 0.0, shaped = 0.0, reference = 0.0;

    for (std::size_t i = static_cast<std::size_t> (rate); i + latency < left.size(); ++i)
    {
        const auto inMid = 0.5 * (inLeft[i] + inRight[i]), inSide = 0.5 * (inLeft[i] - inRight[i]);
        const auto outMid = 0.5 * (left[i + latency] + right[i + latency]), outSide = 0.5 * (left[i + latency] - right[i + latency]);
        const auto dPassed = midOnly ? outSide - inSide : outMid - inMid;
        const auto dShaped = midOnly ? outMid - inMid : outSide - inSide;
        untouched += dPassed * dPassed;
        shaped += dShaped * dShaped;
        reference += inMid * inMid;
    }

    REQUIRE (10.0 * std::log10 (untouched / reference + 1.0e-30) < -100.0);
    REQUIRE (10.0 * std::log10 (shaped / reference) > -30.0);
}

TEST_CASE ("Focus confines the shaping to its range", "[focus]")
{
    const auto input = withPeak (testing::pinkNoise (static_cast<std::size_t> (rate * 6), 9, 0.25f), 1000.0, 7.0);

    const auto gainsWith = [&] (float low, float high)
    {
        unfurl::ToneShaper shaper;
        shaper.prepare (rate, 512, 1);
        auto p = params (unfurl::StereoMode::linked);
        p.focusLowHz = low;
        p.focusHighHz = high;
        p.squashDb = 6.0f;
        shaper.setParameters (p);
        shaper.reset();

        auto x = input;
        for (std::size_t i = 0; i < x.size(); i += 512)
        {
            float* ch[] = { x.data() + i };
            shaper.process (ch, 1, static_cast<int> (std::min<std::size_t> (512, x.size() - i)));
        }
        return shaper.activePath().core();
    };

    // Focused on the bump: it is cut, and nothing well outside the range is touched.
    {
        const auto& core = gainsWith (300.0f, 3000.0f);
        REQUIRE (relativeCut (core, 1000.0f) < -2.5f);
        for (std::size_t b = 0; b < core.layout().numBands(); ++b)
        {
            const auto hz = core.layout().centreHz (b);
            if (hz < 300.0f / 1.42f || hz > 3000.0f * 1.42f)
                REQUIRE_THAT (core.bandGainsDb()[b], WithinAbs (0.0, 1.0e-6));
        }
    }

    // Focused away from it: the bump is left alone.
    {
        const auto& core = gainsWith (4000.0f, 20000.0f);
        REQUIRE_THAT (gainAt (core, 1000.0f), WithinAbs (0.0, 1.0e-6));
        REQUIRE_THAT (gainAt (core, 100.0f), WithinAbs (0.0, 1.0e-6));
    }
}

TEST_CASE ("Auto-gain matches the processed loudness to the input's", "[autogain]")
{
    const auto input = testing::pinkNoise (static_cast<std::size_t> (rate * 12), 10, 0.2f);

    const auto loudnessChange = [&] (bool autoGain)
    {
        unfurl::ToneShaper shaper;
        shaper.prepare (rate, 512, 1);
        auto p = params (unfurl::StereoMode::linked);
        p.handles = { 0.0f, 0.0f, 6.0f, 6.0f };
        p.outputDb = 0.0f;
        p.colour = 0.6f;
        p.autoGain = autoGain;
        shaper.setParameters (p);
        shaper.reset();

        auto x = input;
        for (std::size_t i = 0; i < x.size(); i += 512)
        {
            float* ch[] = { x.data() + i };
            shaper.process (ch, 1, static_cast<int> (std::min<std::size_t> (512, x.size() - i)));
        }

        // K-weighted, as auto-gain measures, over the last four seconds.
        const auto weigh = [] (std::vector<float> s)
        {
            unfurl::Biquad shelf, hp;
            shelf.setCoefficients (unfurl::Biquad::highShelf (rate, 1500.0, 4.0));
            hp.setCoefficients (unfurl::Biquad::highPass (rate, 38.0, 0.5));
            for (auto& v : s)
                v = hp.process (shelf.process (v));
            return s;
        };

        const auto latency = static_cast<std::size_t> (shaper.latencySamples());
        const auto from = static_cast<std::size_t> (rate * 8);
        const auto a = weigh (input), b = weigh (x);
        return testing::toDb (testing::rms (b.data() + from + latency, b.size() - from - latency) / testing::rms (a.data() + from, b.size() - from - latency));
    };

    const auto without = loudnessChange (false);
    const auto with = loudnessChange (true);
    INFO ("loudness change " << without << " dB without auto-gain, " << with << " dB with");
    REQUIRE (std::abs (without) > 1.0);
    REQUIRE (std::abs (with) < 0.5);
}

TEST_CASE ("Delta plus dry nulls against the output", "[delta]")
{
    const auto quality = GENERATE (unfurl::Quality::lowLatency, unfurl::Quality::normal);
    const auto colour = GENERATE (0.0f, 0.5f);

    const auto input = withPeak (testing::pinkNoise (static_cast<std::size_t> (rate * 4), 11, 0.25f), 1500.0, 6.0);

    const auto render = [&] (bool delta, float amount, float mix)
    {
        unfurl::ToneShaper shaper;
        shaper.prepare (rate, 512, 1);
        auto p = params (unfurl::StereoMode::linked, amount);
        p.quality = quality;
        p.colour = colour;
        p.mix = mix;
        p.squashDb = 4.0f;
        p.delta = delta;
        shaper.setParameters (p);
        shaper.reset();

        auto x = input;
        for (std::size_t i = 0; i < x.size(); i += 512)
        {
            float* ch[] = { x.data() + i };
            shaper.process (ch, 1, static_cast<int> (std::min<std::size_t> (512, x.size() - i)));
        }
        return x;
    };

    const auto output = render (false, 0.8f, 1.0f);
    const auto delta = render (true, 0.8f, 1.0f);
    const auto dry = render (false, 0.8f, 0.0f);   // the dry exactly as the output hears it

    double residual = 0.0, reference = 0.0;
    for (std::size_t i = 0; i < output.size(); ++i)
    {
        const double r = delta[i] + dry[i] - output[i];
        residual += r * r;
        reference += static_cast<double> (output[i]) * output[i];
    }

    REQUIRE (10.0 * std::log10 (residual / reference + 1.0e-30) < -100.0);

    // And at Amount 0 with Colour off there is nothing to hear in Delta.
    if (colour == 0.0f)
    {
        const auto silent = render (true, 0.0f, 1.0f);
        double peak = 0.0;
        for (std::size_t i = 4096; i < silent.size(); ++i)
            peak = std::max (peak, static_cast<double> (std::abs (silent[i])));
        REQUIRE (peak < 1.0e-5);
    }
}

namespace
{
    /** Renders a bumped left and a plain right through L/R (or M/S) at a link amount and
        returns the largest band-gain difference between the two channels' cores, over the
        frames of the last two seconds. */
    float largestChannelDifference (unfurl::Quality quality, unfurl::StereoMode mode, float link)
    {
        unfurl::ToneShaper shaper;
        shaper.prepare (rate, 512, 2);
        auto p = params (mode);
        p.quality = quality;
        p.stereoLink = link;
        shaper.setParameters (p);
        shaper.reset();

        auto left = withPeak (testing::pinkNoise (static_cast<std::size_t> (rate * 4), 1, 0.25f), 1000.0, 7.0);
        auto right = withPeak (testing::pinkNoise (left.size(), 2, 0.25f), 4000.0, -6.0);

        float largest = 0.0f;
        for (std::size_t i = 0; i < left.size(); i += 512)
        {
            float* ch[] = { left.data() + i, right.data() + i };
            shaper.process (ch, 2, static_cast<int> (std::min<std::size_t> (512, left.size() - i)));

            if (i < left.size() / 2)
                continue;

            const auto& a = shaper.activePath().core (0).bandGainsDb();
            const auto& b = shaper.activePath().core (1).bandGainsDb();
            for (std::size_t k = 0; k < a.size(); ++k)
                largest = std::max (largest, std::abs (a[k] - b[k]));
        }
        return largest;
    }
}

TEST_CASE ("Stereo link pulls the two channels' gains together", "[stereo][link]")
{
    const auto quality = GENERATE (unfurl::Quality::lowLatency, unfurl::Quality::normal, unfurl::Quality::high);
    const auto mode = GENERATE (unfurl::StereoMode::leftRight, unfurl::StereoMode::midSide);
    INFO ("quality " << static_cast<int> (quality) << ", mode " << static_cast<int> (mode));

    const auto apart = largestChannelDifference (quality, mode, 0.0f);
    REQUIRE (apart > 1.5f);   // the bumps make the channels want different gains

    // Each core's own gains don't depend on the link (it analyses the input, not the
    // output), so a link of a share leaves that share less of the difference.
    REQUIRE_THAT (largestChannelDifference (quality, mode, 0.5f), WithinAbs (0.5 * apart, 1.0e-3));
    REQUIRE_THAT (largestChannelDifference (quality, mode, 0.75f), WithinAbs (0.25 * apart, 1.0e-3));
    REQUIRE (largestChannelDifference (quality, mode, 1.0f) == 0.0f);
}

TEST_CASE ("Stereo link at 100 % gives both channels the same EQ", "[stereo][link]")
{
    const auto quality = GENERATE (unfurl::Quality::lowLatency, unfurl::Quality::normal, unfurl::Quality::high);
    INFO ("quality " << static_cast<int> (quality));

    unfurl::ToneShaper shaper;
    shaper.prepare (rate, 512, 2);
    auto p = params (unfurl::StereoMode::leftRight);
    p.quality = quality;
    p.stereoLink = 1.0f;
    shaper.setParameters (p);
    shaper.reset();

    // Different balances, so unlinked the two would get different gains.
    auto left = withPeak (testing::pinkNoise (static_cast<std::size_t> (rate * 3), 5, 0.25f), 1500.0, 8.0);
    auto right = withPeak (testing::pinkNoise (left.size(), 6, 0.25f), 300.0, -8.0);
    const auto dryLeft = left, dryRight = right;
    renderStereo (shaper, left, right);

    // The left on both channels, the right 6 dB down: with the same gains on both (an exact
    // halving commutes with every step), the right comes out exactly half the left.
    unfurl::ToneShaper same;
    same.prepare (rate, 512, 2);
    same.setParameters (p);
    same.reset();
    auto a = dryLeft, b = dryRight;
    for (std::size_t i = 0; i < a.size(); ++i)
        b[i] = 0.5f * a[i];
    renderStereo (same, a, b);

    double worst = 0.0;
    for (std::size_t i = 0; i < a.size(); ++i)
        worst = std::max (worst, static_cast<double> (std::abs (b[i] - 0.5f * a[i])));
    REQUIRE (worst < 1.0e-6);

    // And the bumped pair did get one EQ: its gains are the same on both channels.
    const auto& g0 = shaper.activePath().core (0).bandGainsDb();
    const auto& g1 = shaper.activePath().core (1).bandGainsDb();
    REQUIRE (std::equal (g0.begin(), g0.end(), g1.begin()));
}

TEST_CASE ("Stereo link changes nothing where the channels aren't analysed apart", "[stereo][link]")
{
    const auto quality = GENERATE (unfurl::Quality::lowLatency, unfurl::Quality::normal);
    const auto mode = GENERATE (unfurl::StereoMode::linked, unfurl::StereoMode::midOnly, unfurl::StereoMode::sideOnly);
    INFO ("quality " << static_cast<int> (quality) << ", mode " << static_cast<int> (mode));

    const auto render = [&] (float link)
    {
        unfurl::ToneShaper shaper;
        shaper.prepare (rate, 512, 2);
        auto p = params (mode);
        p.quality = quality;
        p.stereoLink = link;
        shaper.setParameters (p);
        shaper.reset();
        auto left = withPeak (testing::pinkNoise (static_cast<std::size_t> (rate * 2), 7, 0.25f), 1000.0, 7.0);
        auto right = testing::pinkNoise (left.size(), 8, 0.25f);
        renderStereo (shaper, left, right);
        left.insert (left.end(), right.begin(), right.end());
        return left;
    };

    REQUIRE (render (0.0f) == render (1.0f));
}
