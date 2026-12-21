// Stability: the engine driven the way hosts and testers drive it, not the way the
// behaviour tests do. Every control moved at random while audio plays, at every common
// sample rate and many block sizes, with hostile input. Nothing may blow up, go silent for
// good or stop producing finite samples.

#include "ProgrammeMaterial.h"
#include "TestHelpers.h"

#include <unfurl/ToneShaper.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <random>

namespace
{
    unfurl::ToneShaperParameters randomParameters (std::mt19937& rng)
    {
        const auto u = [&] { return static_cast<float> (rng() % 100001) / 100000.0f; };
        unfurl::ToneShaperParameters p;
        p.amount = u();
        p.handles = { u() * 12.0f - 6.0f, u() * 12.0f - 6.0f, u() * 12.0f - 6.0f, u() * 12.0f - 6.0f };
        p.squashDb = u() * 12.0f;
        p.squashCharacter = u();
        p.colour = u() < 0.3f ? 0.0f : u();
        p.speed = static_cast<unfurl::Speed> (rng() % 3);
        p.speedFine = u() * 2.0f - 1.0f;
        p.quality = static_cast<unfurl::Quality> (rng() % 3);
        p.stereo = static_cast<unfurl::StereoMode> (rng() % 5);
        p.focusLowHz = 20.0f * std::pow (100.0f, u());
        p.focusHighHz = std::max (p.focusLowHz * 1.5f, 500.0f * std::pow (40.0f, u()));
        p.mix = u();
        p.outputDb = u() * 48.0f - 24.0f;
        p.autoGain = rng() % 2 == 0;
        p.delta = rng() % 5 == 0;
        return p;
    }

    struct Watch
    {
        bool finite = true;
        double peak = 0.0;

        void check (const float* data, std::size_t n)
        {
            for (std::size_t i = 0; i < n; ++i)
            {
                finite &= std::isfinite (data[i]);
                peak = std::max (peak, static_cast<double> (std::abs (data[i])));
            }
        }
    };
}

TEST_CASE ("Every control moved at random while playing, at every rate and block size", "[stability]")
{
    const auto rate = GENERATE (44100.0, 48000.0, 88200.0, 96000.0, 192000.0);
    const auto channels = GENERATE (1, 2);

    std::mt19937 rng (static_cast<unsigned> (rate) + static_cast<unsigned> (channels));
    unfurl::ToneShaper shaper;
    const int maxBlock = 2048;
    shaper.prepare (rate, maxBlock, channels);
    shaper.reset();

    const auto seconds = 12.0;
    auto left = testing::programme::mix (rate, seconds);
    auto right = testing::programme::drums (rate, seconds, 7);
    Watch watch;

    std::size_t i = 0;
    while (i < left.size())
    {
        // Odd block sizes, sometimes 1 sample, sometimes more than prepared for.
        const std::size_t sizes[] = { 1, 7, 32, 64, 100, 511, 512, 1024, 2048, 4096 };
        const auto n = std::min (sizes[rng() % std::size (sizes)], left.size() - i);

        if (rng() % 4 == 0)
            shaper.setParameters (randomParameters (rng));

        float* ch[] = { left.data() + i, right.data() + i };
        shaper.process (ch, channels, static_cast<int> (n));
        watch.check (left.data() + i, n);
        if (channels == 2)
            watch.check (right.data() + i, n);

        i += n;
    }

    INFO ("rate " << rate << ", channels " << channels << ", peak " << watch.peak);
    REQUIRE (watch.finite);
    // Output up to +24 dB, boosts and Colour make-up: loud is allowed, runaway isn't.
    REQUIRE (watch.peak < 200.0);
}

TEST_CASE ("Hostile input: silence, DC, full-scale square, tiny values", "[stability]")
{
    const auto quality = GENERATE (unfurl::Quality::lowLatency, unfurl::Quality::normal, unfurl::Quality::high);
    const auto kind = GENERATE (0, 1, 2, 3);

    unfurl::ToneShaper shaper;
    shaper.prepare (48000.0, 512, 2);
    unfurl::ToneShaperParameters p;
    p.amount = 1.0f;
    p.squashDb = 12.0f;
    p.colour = 1.0f;
    p.quality = quality;
    p.autoGain = true;
    shaper.setParameters (p);
    shaper.reset();

    const std::size_t length = 48000 * 4;
    std::vector<float> left (length), right (length);
    for (std::size_t i = 0; i < length; ++i)
    {
        float v = 0.0f;
        switch (kind)
        {
            case 0: v = 0.0f; break;                                        // silence
            case 1: v = 0.5f; break;                                        // DC
            case 2: v = (i / 50) % 2 == 0 ? 1.0f : -1.0f; break;            // 480 Hz full-scale square
            case 3: v = 1.0e-30f * ((i % 2 == 0) ? 1.0f : -1.0f); break;    // far below audibility
        }
        left[i] = right[i] = v;
    }

    Watch watch;
    for (std::size_t i = 0; i < length; i += 512)
    {
        const auto n = std::min<std::size_t> (512, length - i);
        float* ch[] = { left.data() + i, right.data() + i };
        shaper.process (ch, 2, static_cast<int> (n));
        watch.check (left.data() + i, n);
        watch.check (right.data() + i, n);
    }

    INFO ("input kind " << kind << ", peak " << watch.peak);
    REQUIRE (watch.finite);
    REQUIRE (watch.peak < 40.0);

    if (kind == 0)
        REQUIRE (watch.peak == 0.0);
}

TEST_CASE ("A burst of NaN or infinity doesn't break the engine for good", "[stability]")
{
    const auto quality = GENERATE (unfurl::Quality::lowLatency, unfurl::Quality::normal, unfurl::Quality::high);
    const auto bad = GENERATE (std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity());

    unfurl::ToneShaper shaper;
    shaper.prepare (48000.0, 512, 2);
    unfurl::ToneShaperParameters p;
    p.amount = 0.8f;
    p.squashDb = 6.0f;
    p.colour = 0.5f;
    p.autoGain = true;
    p.quality = quality;
    shaper.setParameters (p);
    shaper.reset();

    auto left = testing::pinkNoise (48000 * 6, 3, 0.2f);
    auto right = testing::pinkNoise (left.size(), 4, 0.2f);

    // Half a second in, a block of garbage, as a misbehaving host or upstream plug-in sends.
    for (std::size_t i = 24000; i < 24512; ++i)
        left[i] = right[i] = bad;

    for (std::size_t i = 0; i < left.size(); i += 512)
    {
        float* ch[] = { left.data() + i, right.data() + i };
        shaper.process (ch, 2, static_cast<int> (std::min<std::size_t> (512, left.size() - i)));
    }

    // The last two seconds are finite and carry signal again.
    Watch tail;
    const auto from = left.size() - 96000;
    tail.check (left.data() + from, 96000);
    tail.check (right.data() + from, 96000);
    REQUIRE (tail.finite);
    REQUIRE (testing::rms (left.data() + from, 96000) > 0.01);
}

TEST_CASE ("Preparing again, at another rate or block size, mid-stream", "[stability]")
{
    unfurl::ToneShaper shaper;
    std::mt19937 rng (5);
    auto signal = testing::pinkNoise (48000, 9, 0.2f);
    Watch watch;

    for (int round = 0; round < 12; ++round)
    {
        const double rates[] = { 44100.0, 48000.0, 96000.0 };
        const int blocks[] = { 32, 256, 1024 };
        shaper.prepare (rates[round % 3], blocks[rng() % 3], 2);
        shaper.setParameters (randomParameters (rng));

        auto left = signal, right = signal;
        for (std::size_t i = 0; i + 300 <= left.size(); i += 300)
        {
            float* ch[] = { left.data() + i, right.data() + i };
            shaper.process (ch, 2, 300);
        }
        watch.check (left.data(), left.size());

        if (round % 4 == 3)
            shaper.reset();
    }

    REQUIRE (watch.finite);
}

TEST_CASE ("A burst of extreme finite floats never latches Steady level or auto-gain to NaN", "[stability]")
{
    unfurl::ToneShaper shaper;
    shaper.prepare (48000.0, 512, 2);
    unfurl::ToneShaperParameters p;
    p.amount = 0.8f;
    p.squashDb = 6.0f;
    p.colour = 0.5f;
    p.autoGain = true;
    p.steadyLevel = true;
    p.stereo = unfurl::StereoMode::midSide;
    shaper.setParameters (p);
    shaper.reset();

    auto left = testing::pinkNoise (48000 * 4, 3, 0.2f);
    auto right = testing::pinkNoise (left.size(), 4, 0.2f);
    for (std::size_t i = 24000; i < 24512; ++i)
        left[i] = right[i] = (i % 2 == 0) ? 1.0e38f : -1.0e38f;

    for (std::size_t i = 0; i < left.size(); i += 512)
    {
        float* ch[] = { left.data() + i, right.data() + i };
        shaper.process (ch, 2, static_cast<int> (std::min<std::size_t> (512, left.size() - i)));
    }

    Watch tail;
    const auto from = left.size() - 48000;
    tail.check (left.data() + from, 48000);
    tail.check (right.data() + from, 48000);
    REQUIRE (tail.finite);
    REQUIRE (testing::rms (left.data() + from, 48000) > 0.01);
}

TEST_CASE ("DelayLine clamps delay when prepare shrinks capacity", "[stability][delay]")
{
    unfurl::DelayLine d;
    d.prepare (64);
    d.setDelay (48);
    REQUIRE (d.getDelay() == 48);

    d.prepare (8);
    REQUIRE (d.getDelay() == 8);

    for (int i = 1; i <= 20; ++i)
    {
        const auto y = d.process (static_cast<float> (i));
        REQUIRE (std::isfinite (y));
        if (i > 8)
            REQUIRE (y == static_cast<float> (i - 8));
    }
}

TEST_CASE ("ToneShaper and Colour tolerate invalid sample rates safely", "[stability]")
{
    for (const double badRate : { 0.0, -48000.0, 40.0, std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity() })
    {
        unfurl::ToneShaper shaper;
        shaper.prepare (badRate, 256, 2);
        std::vector<float> l (256, 0.1f), r (256, -0.1f);
        float* ch[] = { l.data(), r.data() };
        shaper.process (ch, 2, 256);
        for (float s : l)
            REQUIRE (std::isfinite (s));
    }
}
