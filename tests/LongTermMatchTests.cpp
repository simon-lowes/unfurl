#include "TestHelpers.h"

#include <unfurl/GainComputer.h>
#include <unfurl/LongTermMatch.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <vector>

using Catch::Matchers::WithinAbs;

namespace
{
    constexpr std::size_t numBands = 16;
    constexpr double frameRate = 100.0;

    unfurl::LongTermMatch prepared (float amount)
    {
        unfurl::LongTermMatch m;
        m.prepare (std::vector<float> (numBands, 100.0f), frameRate);
        m.setWindow (4.0);
        m.setAmount (amount);
        return m;
    }

    std::size_t warmUpFrames() { return static_cast<std::size_t> (std::round (unfurl::LongTermMatch::warmUpSeconds * frameRate)); }

    /** A balance whose band 3 alternates between loud and quiet each frame. */
    std::vector<float> frame (std::size_t i)
    {
        std::vector<float> db (numBands, -60.0f);
        db[3] = (i % 2 == 0) ? -40.0f : -70.0f;
        return db;
    }

    /** Gains that follow the level, as short-term gains do: band 3 is cut hardest when it is
        loudest. */
    std::vector<float> followingGains (std::size_t i)
    {
        std::vector<float> g (numBands, 0.0f);
        g[3] = (i % 2 == 0) ? -8.0f : 2.0f;
        return g;
    }
}

TEST_CASE ("Long-term match makes the power-averaged change land where Amount asks", "[longterm]")
{
    auto m = prepared (1.0f);
    const std::vector<float> target (numBands, -60.0f);

    for (std::size_t i = 0; i < warmUpFrames() + 2000; ++i)
        m.process (frame (i).data(), followingGains (i).data(), target.data());

    // What Amount asks for on the long-term balance: a second gain computer on it.
    std::vector<float> longTerm (numBands, -60.0f);
    longTerm[3] = static_cast<float> (10.0 * std::log10 (0.5 * (std::pow (10.0, -4.0) + std::pow (10.0, -7.0))));
    unfurl::GainComputer aim;
    aim.prepare (std::vector<float> (numBands, 100.0f));
    aim.setAmount (1.0f);
    aim.process (longTerm.data(), target.data());

    // What the gains with the trim make of band 3, averaged in power.
    double in = 0.0, out = 0.0;
    for (std::size_t i = 0; i < 2; ++i)
    {
        const auto p = std::pow (10.0, frame (i)[3] / 10.0);
        in += p;
        out += p * std::pow (10.0, (followingGains (i)[3] + m.trimDb()[3]) / 10.0);
    }

    REQUIRE_THAT (10.0 * std::log10 (out / in), WithinAbs (aim.gainsDb()[3], 0.05));
    // Without the trim the following gains would have cut band 3 by about 7.6 dB in power,
    // far past what was asked for.
    REQUIRE (std::abs (m.trimDb()[3]) > 1.0f);
}

TEST_CASE ("Long-term match does nothing at Amount 0 or before it has warmed up", "[longterm]")
{
    const std::vector<float> target (numBands, -60.0f);

    SECTION ("Amount 0")
    {
        auto m = prepared (0.0f);
        const std::vector<float> none (numBands, 0.0f);
        for (std::size_t i = 0; i < warmUpFrames() + 500; ++i)
        {
            m.process (frame (i).data(), none.data(), target.data());
            for (auto t : m.trimDb())
                REQUIRE (t == 0.0f);
        }
    }

    SECTION ("Warm-up")
    {
        auto m = prepared (1.0f);
        for (std::size_t i = 0; i < warmUpFrames(); ++i)
        {
            m.process (frame (i).data(), followingGains (i).data(), target.data());
            for (auto t : m.trimDb())
                REQUIRE (t == 0.0f);
        }

        m.process (frame (0).data(), followingGains (0).data(), target.data());
        REQUIRE (m.trimDb()[3] != 0.0f);

        // And a reset starts the warm-up again.
        m.reset();
        m.process (frame (0).data(), followingGains (0).data(), target.data());
        for (auto t : m.trimDb())
            REQUIRE (t == 0.0f);
    }
}

TEST_CASE ("Long-term match leaves gains that already land on the aim alone", "[longterm]")
{
    // A steady balance, and the gains a gain computer gives it: nothing to correct.
    auto m = prepared (0.7f);
    std::vector<float> levels (numBands), target (numBands, -60.0f);
    for (std::size_t b = 0; b < numBands; ++b)
        levels[b] = -50.0f - 1.5f * static_cast<float> (b);

    unfurl::GainComputer gc;
    gc.prepare (std::vector<float> (numBands, 100.0f));
    gc.setAmount (0.7f);
    gc.process (levels.data(), target.data());

    for (std::size_t i = 0; i < warmUpFrames() + 300; ++i)
        m.process (levels.data(), gc.gainsDb().data(), target.data());

    for (auto t : m.trimDb())
        REQUIRE_THAT (t, WithinAbs (0.0, 1.0e-3));
}

TEST_CASE ("Long-term match stays within its range", "[longterm]")
{
    auto m = prepared (1.0f);
    std::vector<float> target (numBands, -60.0f);
    target[10] = -20.0f; // far above anything there: the trim must stop at its limit

    for (std::size_t i = 0; i < warmUpFrames() + 2000; ++i)
        m.process (frame (i).data(), followingGains (i).data(), target.data());

    for (auto t : m.trimDb())
    {
        REQUIRE (t <= unfurl::LongTermMatch::maxTrimDb);
        REQUIRE (t >= -unfurl::LongTermMatch::maxTrimDb);
    }
}

TEST_CASE ("Long-term match ignores non-finite frames and doesn't allocate", "[longterm][realtime]")
{
    auto m = prepared (1.0f);
    const std::vector<float> target (numBands, -60.0f);
    for (std::size_t i = 0; i < warmUpFrames() + 100; ++i)
        m.process (frame (i).data(), followingGains (i).data(), target.data());

    const auto before = m.trimDb();
    auto bad = frame (0);
    bad[5] = std::nanf ("");
    auto badGains = followingGains (0);
    badGains[2] = INFINITY;

    const auto good = frame (0), goodGains = followingGains (0);
    const auto other = frame (1), otherGains = followingGains (1);

    {
        testing::AllocationCounter counter;
        m.process (bad.data(), goodGains.data(), target.data());
        m.process (good.data(), badGains.data(), target.data());

        for (std::size_t i = 0; i < 50; ++i)
        {
            m.process (good.data(), goodGains.data(), target.data());
            m.process (other.data(), otherGains.data(), target.data());
        }
        REQUIRE (counter.count() == 0);
    }

    // The two bad frames changed nothing.
    auto check = prepared (1.0f);
    for (std::size_t i = 0; i < warmUpFrames() + 100; ++i)
        check.process (frame (i).data(), followingGains (i).data(), target.data());
    check.process (bad.data(), goodGains.data(), target.data());
    check.process (good.data(), badGains.data(), target.data());
    REQUIRE (check.trimDb() == before);

    for (auto t : m.trimDb())
        REQUIRE (std::isfinite (t));
}

TEST_CASE ("Long-term match with full reach may trim beyond maxTrimDb, within the guard", "[longterm][fullreach]")
{
    // Half the bands 20 dB louder than the other half against a flat target, and gains that
    // did nothing: the aim cuts the loud half and lifts the quiet half, and the power-keeping
    // offset puts the quiet half's change well past maxTrimDb. Only full reach may follow it.
    const std::vector<float> target (numBands, -60.0f);
    std::vector<float> levels (numBands, -60.0f);
    for (std::size_t b = 0; b < numBands / 2; ++b)
        levels[b] = -40.0f;
    const std::vector<float> none (numBands, 0.0f);

    const auto widestTrim = [&] (bool reach)
    {
        auto m = prepared (1.0f);
        m.setFullReach (reach);
        for (std::size_t i = 0; i < warmUpFrames() + 500; ++i)
            m.process (levels.data(), none.data(), target.data());

        auto widest = 0.0f;
        for (auto t : m.trimDb())
        {
            REQUIRE (t <= unfurl::GainComputer::fullReachGuardDb);
            REQUIRE (t >= -unfurl::GainComputer::fullReachGuardDb);
            widest = std::max (widest, std::abs (t));
        }
        return widest;
    };

    CHECK (widestTrim (false) <= unfurl::LongTermMatch::maxTrimDb);
    CHECK (widestTrim (true) > unfurl::LongTermMatch::maxTrimDb + 3.0f);
}

TEST_CASE ("Long-term match with Precise lands each band on its own aim, not a blur of its neighbours'", "[longterm][precise]")
{
    // A steady balance, flat but for band 6 sitting 6 dB high; the short-term gains do nothing.
    std::vector<float> levels (numBands, -60.0f);
    levels[6] = -54.0f;
    const std::vector<float> target (numBands, -60.0f);
    const std::vector<float> none (numBands, 0.0f);

    auto smooth = prepared (1.0f);
    auto fine = prepared (1.0f);
    fine.setPrecise (true);

    for (std::size_t i = 0; i < warmUpFrames() + 1000; ++i)
    {
        smooth.process (levels.data(), none.data(), target.data());
        fine.process (levels.data(), none.data(), target.data());
    }

    // Precise: band 6 is trimmed 6 dB below the rest, and its neighbours exactly as the rest.
    const auto& t = fine.trimDb();
    REQUIRE_THAT (t[6] - t[0], WithinAbs (-6.0, 0.01));
    REQUIRE_THAT (t[5] - t[0], WithinAbs (0.0, 0.01));
    REQUIRE_THAT (t[7] - t[0], WithinAbs (0.0, 0.01));

    // Smoothed (the default): the cut spreads into the neighbours and band 6 gets well under 6 dB.
    const auto& u = smooth.trimDb();
    REQUIRE (u[6] - u[0] > -4.0f);
    REQUIRE (u[5] - u[0] < -0.5f);
}
