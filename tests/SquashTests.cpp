#include "SpectrumHelpers.h"

#include <unfurl/Biquad.h>
#include <unfurl/Squash.h>
#include <unfurl/ToneShaper.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>

using Catch::Matchers::WithinAbs;

namespace
{
    constexpr double rate = 48000.0;

    /** Pink noise with bursts of band-limited noise (2 to 4.5 kHz), 12 dB above the
        noise's own level in that band, 60 ms long, every half second. */
    std::vector<float> burstySignal (std::size_t length, std::vector<bool>* inBurst = nullptr)
    {
        auto signal = testing::pinkNoise (length, 21, 0.2f);
        auto bursts = testing::whiteNoise (length, 22, 0.25f);

        unfurl::Biquad hp1, hp2, lp1, lp2;
        hp1.setCoefficients (unfurl::Biquad::highPass (rate, 2000.0));
        hp2.setCoefficients (unfurl::Biquad::highPass (rate, 2000.0));
        lp1.setCoefficients (unfurl::Biquad::lowPass (rate, 4500.0));
        lp2.setCoefficients (unfurl::Biquad::lowPass (rate, 4500.0));

        if (inBurst != nullptr)
            inBurst->assign (length, false);

        for (std::size_t i = 0; i < length; ++i)
        {
            auto b = lp2.process (lp1.process (hp2.process (hp1.process (bursts[i]))));
            const auto phase = i % static_cast<std::size_t> (rate * 0.5);
            const auto on = phase < static_cast<std::size_t> (rate * 0.06);
            signal[i] += on ? b : 0.0f;

            if (inBurst != nullptr)
                (*inBurst)[i] = on;
        }

        return signal;
    }

    struct BandLevels
    {
        double during = 0.0, between = 0.0;   // dB, in the burst band
    };

    /** The burst band's level during the bursts and between them. */
    BandLevels burstBandLevels (const std::vector<float>& signal, const std::vector<bool>& inBurst, std::size_t skip)
    {
        unfurl::Biquad hp1, hp2, lp1, lp2;
        hp1.setCoefficients (unfurl::Biquad::highPass (rate, 2200.0));
        hp2.setCoefficients (unfurl::Biquad::highPass (rate, 2200.0));
        lp1.setCoefficients (unfurl::Biquad::lowPass (rate, 4000.0));
        lp2.setCoefficients (unfurl::Biquad::lowPass (rate, 4000.0));

        double on = 0.0, off = 0.0;
        std::size_t onCount = 0, offCount = 0;

        for (std::size_t i = 0; i < signal.size(); ++i)
        {
            const double x = lp2.process (lp1.process (hp2.process (hp1.process (signal[i]))));
            if (i < skip)
                continue;
            if (inBurst[i])
                on += x * x, ++onCount;
            else
                off += x * x, ++offCount;
        }

        return { 10.0 * std::log10 (on / static_cast<double> (onCount)), 10.0 * std::log10 (off / static_cast<double> (offCount)) };
    }

    struct Run
    {
        std::vector<float> output;
        double deepestOutsideDb = 0.0;   // most reduction Squash put on a band away from the bursts
        double deepestInsideDb = 0.0;
    };

    Run render (const std::vector<float>& input, float squashDb, float character)
    {
        unfurl::ToneShaper shaper;
        shaper.prepare (rate, 512, 1);
        unfurl::ToneShaperParameters p;
        p.amount = 0.0f;
        p.squashDb = squashDb;
        p.squashCharacter = character;
        shaper.setParameters (p);
        shaper.reset();

        const auto centres = testing::bandCentres (rate);
        Run run;
        run.output = input;

        for (std::size_t i = 0; i < input.size(); i += 512)
        {
            float* ch[] = { run.output.data() + i };
            shaper.process (ch, 1, static_cast<int> (std::min<std::size_t> (512, input.size() - i)));

            if (static_cast<double> (i) < rate)
                continue;

            // Inside: the bursts' band. Outside: well clear of it and its filters' skirts.
            const auto& squash = shaper.activeSpectral().core().squashDb();
            for (std::size_t b = 0; b < squash.size(); ++b)
            {
                if (centres[b] > 1800.0f && centres[b] < 5000.0f)
                    run.deepestInsideDb = std::min (run.deepestInsideDb, static_cast<double> (squash[b]));
                else if (centres[b] < 800.0f || centres[b] > 9000.0f)
                    run.deepestOutsideDb = std::min (run.deepestOutsideDb, static_cast<double> (squash[b]));
            }
        }

        const auto latency = static_cast<std::size_t> (shaper.latencySamples());
        run.output.erase (run.output.begin(), run.output.begin() + static_cast<std::ptrdiff_t> (latency));
        return run;
    }
}

TEST_CASE ("Squash leaves steady levels alone", "[squash]")
{
    unfurl::Squash squash;
    squash.prepare (std::vector<float> (8, 1000.0f), 10.0f, 100.0);
    squash.setRange (12.0f);
    squash.setCharacter (1.0f);

    const std::vector<float> frame { -40.0f, -42.0f, -45.0f, -50.0f, -52.0f, -55.0f, -60.0f, -70.0f };

    for (int i = 0; i < 500; ++i)
        squash.process (frame.data());

    for (auto r : squash.reductionDb())
        REQUIRE_THAT (r, WithinAbs (0.0, 1.0e-6));
}

TEST_CASE ("A band that jumps is turned down by its excess over the threshold, times 1 - 1/ratio", "[squash]")
{
    unfurl::Squash squash;
    squash.prepare (std::vector<float> (16, 1000.0f), 10.0f, 100.0);
    squash.setRange (12.0f);
    squash.setCharacter (0.5f);

    std::vector<float> frame (16, -50.0f);
    for (int i = 0; i < 2000; ++i)
        squash.process (frame.data());

    frame[8] = -38.0f;   // a 12 dB jump
    squash.process (frame.data());

    // 1000 Hz bands of 10 Hz bins: about 133 degrees of freedom, a spread of 0.53 dB.
    const auto spread = 4.34f * std::sqrt (2.0f / (2.0f * 1000.0f / 15.0f));
    const auto expected = -(12.0f - squash.thresholdDb() - unfurl::Squash::spreadWeight * spread) * (1.0f - 1.0f / squash.ratio());
    REQUIRE_THAT (squash.reductionDb()[8], WithinAbs (expected, 0.25));

    // Its neighbours take part a little; bands further away not at all.
    REQUIRE (squash.reductionDb()[7] < 0.0f);
    REQUIRE (squash.reductionDb()[7] > squash.reductionDb()[8]);
    REQUIRE_THAT (squash.reductionDb()[3], WithinAbs (0.0, 1.0e-6));
    REQUIRE_THAT (squash.reductionDb()[13], WithinAbs (0.0, 1.0e-6));

    // Back down, it recovers with its release.
    frame[8] = -50.0f;
    for (int i = 0; i < 100; ++i)
        squash.process (frame.data());

    REQUIRE (squash.reductionDb()[8] > -0.1f);
}

TEST_CASE ("Squash's range limits the reduction and 0 turns it off", "[squash]")
{
    unfurl::Squash squash;
    squash.prepare (std::vector<float> (4, 1000.0f), 10.0f, 100.0);
    squash.setCharacter (1.0f);

    std::vector<float> frame (4, -60.0f);
    for (int i = 0; i < 2000; ++i)
        squash.process (frame.data());

    squash.setRange (5.0f);
    frame[1] = -20.0f;
    squash.process (frame.data());
    REQUIRE_THAT (squash.reductionDb()[1], WithinAbs (-5.0, 1.0e-4));

    squash.setRange (0.0f);
    for (int i = 0; i < 200; ++i)
        squash.process (frame.data());
    for (auto r : squash.reductionDb())
        REQUIRE (r > -0.001f);
}

TEST_CASE ("Character runs from gentle to firm", "[squash]")
{
    unfurl::Squash squash;
    squash.prepare (std::vector<float> (4, 1000.0f), 10.0f, 100.0);

    squash.setCharacter (0.0f);
    REQUIRE_THAT (squash.ratio(), WithinAbs (1.5, 1.0e-4));
    REQUIRE_THAT (squash.thresholdDb(), WithinAbs (6.0, 1.0e-4));

    squash.setCharacter (1.0f);
    REQUIRE_THAT (squash.ratio(), WithinAbs (8.0, 1.0e-3));
    REQUIRE_THAT (squash.thresholdDb(), WithinAbs (2.0, 1.0e-4));
}

TEST_CASE ("Transient-heavy material is tamed in its band without pumping the rest", "[squash][behaviour]")
{
    std::vector<bool> inBurst;
    const auto input = burstySignal (static_cast<std::size_t> (rate * 10), &inBurst);
    const auto skip = static_cast<std::size_t> (rate * 2);

    const auto off = render (input, 0.0f, 0.5f);
    const auto on = render (input, 12.0f, 0.8f);

    const auto before = burstBandLevels (off.output, inBurst, skip);
    const auto after = burstBandLevels (on.output, inBurst, skip);
    const auto tamed = before.during - after.during;
    const auto between = before.between - after.between;

    INFO ("bursts stand " << before.during - before.between << " dB above the noise; turned down by " << tamed
                          << " dB during them and " << between << " dB between; deepest reduction in the burst band "
                          << on.deepestInsideDb << " dB, elsewhere " << on.deepestOutsideDb << " dB");

    // The STFT's 43 ms frames smear a 60 ms hit, so the average over the hit comes down
    // less than its peak; the gap between hits recovers within the 150 ms release.
    REQUIRE (before.during - before.between > 6.0);
    REQUIRE (tamed > 2.0);
    REQUIRE (tamed - between > 1.0);
    REQUIRE (on.deepestInsideDb < -4.0);

    // No pumping: bands away from the bursts are never turned down by more than half a dB.
    REQUIRE (on.deepestOutsideDb > -0.5);

    // And with Squash off nothing moves at all.
    REQUIRE_THAT (off.deepestInsideDb, WithinAbs (0.0, 1.0e-6));
}

TEST_CASE ("Steady noise is never squashed", "[squash][behaviour]")
{
    const auto run = render (testing::pinkNoise (static_cast<std::size_t> (rate * 6), 4, 0.3f), 12.0f, 1.0f);
    REQUIRE (run.deepestInsideDb > -0.5);
    REQUIRE (run.deepestOutsideDb > -0.5);
}

TEST_CASE ("Squash off leaves the output exactly as before", "[squash][behaviour]")
{
    const auto input = burstySignal (static_cast<std::size_t> (rate * 3));

    unfurl::ToneShaper a, b;
    for (auto* s : { &a, &b })
    {
        s->prepare (rate, 512, 1);
        unfurl::ToneShaperParameters p;
        p.amount = 0.7f;
        p.squashCharacter = s == &a ? 0.0f : 1.0f;
        s->setParameters (p);
        s->reset();
    }

    auto x = input, y = input;
    for (std::size_t i = 0; i < input.size(); i += 512)
    {
        const auto n = static_cast<int> (std::min<std::size_t> (512, input.size() - i));
        float* cx[] = { x.data() + i };
        float* cy[] = { y.data() + i };
        a.process (cx, 1, n);
        b.process (cy, 1, n);
    }

    for (std::size_t i = 0; i < x.size(); ++i)
        REQUIRE (x[i] == y[i]);
}
