#include "TestHelpers.h"

#include <unfurl/GainComputer.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

using Catch::Matchers::WithinAbs;

namespace
{
    void prepare (unfurl::GainComputer& gc, std::size_t bands = 32)
    {
        gc.prepare (std::vector<float> (bands, 100.0f));
    }

    /** The power a gain curve leaves a balance with, relative to before, in dB. */
    double powerChangeDb (const std::vector<float>& measuredDb, const std::vector<float>& gainsDb)
    {
        double before = 0.0, after = 0.0;
        for (std::size_t b = 0; b < measuredDb.size(); ++b)
        {
            before += std::pow (10.0, measuredDb[b] / 10.0);
            after += std::pow (10.0, (measuredDb[b] + gainsDb[b]) / 10.0);
        }
        return 10.0 * std::log10 (after / before);
    }

    std::vector<float> slope (std::size_t bands, float start, float step)
    {
        std::vector<float> v (bands);
        for (std::size_t b = 0; b < bands; ++b)
            v[b] = start + step * static_cast<float> (b);
        return v;
    }
}

TEST_CASE ("A balance matching the target's shape, at any level, needs no gain", "[gain]")
{
    unfurl::GainComputer gc;
    prepare (gc);
    gc.setAmount (1.0f);

    const auto target = slope (32, -10.0f, -0.7f);
    auto measured = target;
    for (auto& m : measured)
        m -= 37.0f;

    gc.process (measured.data(), target.data());

    for (auto g : gc.gainsDb())
        REQUIRE_THAT (g, WithinAbs (0.0, 1.0e-4));
}

TEST_CASE ("A band above the target is cut, scaled by Amount", "[gain]")
{
    unfurl::GainComputer gc;
    prepare (gc);

    const auto target = slope (32, 0.0f, -1.0f);
    auto measured = target;
    measured[15] += 6.0f;
    measured[16] += 6.0f;

    gc.setAmount (1.0f);
    gc.process (measured.data(), target.data());
    const auto full = gc.gainsDb();

    REQUIRE (full[15] < -3.0f);
    REQUIRE (full[16] < -3.0f);
    REQUIRE (full[15] < full[5] - 3.0f);
    REQUIRE (full[16] < full[28] - 3.0f);
    REQUIRE (std::abs (full[5]) < 1.0f);
    REQUIRE (std::abs (full[28]) < 1.0f);

    gc.setAmount (0.5f);
    gc.process (measured.data(), target.data());
    REQUIRE (gc.gainsDb()[15] > full[15]);
    REQUIRE (gc.gainsDb()[15] < full[15] * 0.25f);

    gc.setAmount (0.0f);
    gc.process (measured.data(), target.data());
    for (auto g : gc.gainsDb())
        REQUIRE_THAT (g, WithinAbs (0.0, 1.0e-6));
}

TEST_CASE ("Gains are clamped, cutting further than they boost", "[gain]")
{
    unfurl::GainComputer gc;
    prepare (gc);
    gc.setAmount (1.0f);

    const std::vector<float> target (32, 0.0f);
    std::vector<float> measured (32, 0.0f);
    for (std::size_t b = 0; b < 8; ++b)
        measured[b] = 30.0f;
    for (std::size_t b = 24; b < 32; ++b)
        measured[b] = -20.0f;

    gc.process (measured.data(), target.data());

    const auto [lo, hi] = std::minmax_element (gc.gainsDb().begin(), gc.gainsDb().end());
    REQUIRE (*lo >= -unfurl::GainComputer::maxCutDb - 1.0e-4f);
    REQUIRE (*hi <= unfurl::GainComputer::maxBoostDb + 1.0e-4f);

    // The deviations are 30 dB down and 20 dB up: the curve spans the clamps, not more.
    REQUIRE (*hi - *lo > 9.0f);
    REQUIRE (*hi - *lo <= unfurl::GainComputer::maxCutDb + unfurl::GainComputer::maxBoostDb + 1.0e-3f);
}

TEST_CASE ("Gains are smoothed across bands, never a one-band notch", "[gain]")
{
    unfurl::GainComputer gc;
    prepare (gc);
    gc.setAmount (1.0f);

    const std::vector<float> target (32, 0.0f);
    std::vector<float> measured (32, 0.0f);
    measured[16] = 8.0f;

    gc.process (measured.data(), target.data());
    const auto& g = gc.gainsDb();

    // The cut is spread: neighbours take part, and it is shallower than the deviation.
    REQUIRE (g[16] < g[5] - 1.0f);
    REQUIRE (g[16] > g[5] - 8.0f);
    REQUIRE (g[15] < g[5] - 0.5f);
    REQUIRE (g[17] < g[5] - 0.5f);
    REQUIRE (g[14] < g[5]);
    REQUIRE (g[15] > g[16]);
}

TEST_CASE ("The gain curve keeps the signal's power", "[gain]")
{
    unfurl::GainComputer gc;
    prepare (gc);
    gc.setAmount (0.8f);

    const auto target = slope (32, 0.0f, -1.0f);
    auto measured = slope (32, 10.0f, -2.0f);
    measured[6] += 9.0f;

    gc.process (measured.data(), target.data());
    REQUIRE (std::abs (powerChangeDb (measured, gc.gainsDb())) < 0.05);

    // Bass-heavy: lots to cut where the power is, little to gain where it isn't.
    for (std::size_t b = 0; b < 32; ++b)
        measured[b] = b < 10 ? 0.0f : -50.0f;

    gc.process (measured.data(), target.data());
    REQUIRE (std::abs (powerChangeDb (measured, gc.gainsDb())) < 0.05);
}

TEST_CASE ("Bands far below the target aren't boosted into noise", "[gain]")
{
    unfurl::GainComputer gc;
    prepare (gc);
    gc.setAmount (1.0f);

    const std::vector<float> target (32, 0.0f);
    std::vector<float> measured (32, 0.0f);
    for (std::size_t b = 26; b < 32; ++b)
        measured[b] = -70.0f;

    gc.process (measured.data(), target.data());

    // The empty top bands get no more than the overall make-up gain the curve carries.
    const auto& g = gc.gainsDb();
    REQUIRE (g[31] <= g[10] + 0.1f);
}

namespace
{
    /** How far band 28's gain moves while bands 0-3 jump 12 dB for a dozen frames (about a
        kick's length), with the given level smoothing; also returns the gains after the
        burst has been held for a long time. */
    std::pair<float, std::vector<float>> burstSwing (float smoothing)
    {
        unfurl::GainComputer gc;
        prepare (gc);
        gc.setAmount (1.0f);
        gc.setLevelSmoothing (smoothing);

        const auto target = slope (32, 0.0f, -1.0f);
        const auto quiet = slope (32, 0.0f, -1.0f);
        auto loud = quiet;
        for (std::size_t b = 0; b < 4; ++b)
            loud[b] += 12.0f;

        gc.process (quiet.data(), target.data());
        const auto before = gc.gainsDb()[28];

        float swing = 0.0f;
        for (int frame = 0; frame < 12; ++frame)
        {
            gc.process (loud.data(), target.data());
            swing = std::max (swing, std::abs (gc.gainsDb()[28] - before));
        }

        for (int frame = 0; frame < 3000; ++frame)
            gc.process (loud.data(), target.data());

        return { swing, gc.gainsDb() };
    }
}

TEST_CASE ("Level smoothing keeps a short burst in one region from moving the others", "[gain][steady]")
{
    // Off (the default, as before): the power-keeping offset follows each frame, so the
    // burst moves the top band's gain at once.
    const auto [plainSwing, plainHeld] = burstSwing (0.0f);
    REQUIRE (plainSwing > 1.0f);

    // A 1.5 s time constant at about 94 frames a second, as AdaptiveCore sets it.
    const auto [steadySwing, steadyHeld] = burstSwing (std::exp (-1.0f / (1.5f * 93.75f)));
    REQUIRE (steadySwing < 0.15f * plainSwing);

    // Held long enough, it settles where the unsmoothed offset is.
    for (std::size_t b = 0; b < 32; ++b)
        REQUIRE_THAT (steadyHeld[b], WithinAbs (plainHeld[b], 0.01));
}

TEST_CASE ("Level smoothing starts afresh after a reset", "[gain][steady]")
{
    unfurl::GainComputer smoothed, plain;
    prepare (smoothed);
    prepare (plain);
    smoothed.setAmount (0.8f);
    plain.setAmount (0.8f);
    smoothed.setLevelSmoothing (0.999f);

    const auto target = slope (32, 0.0f, -1.0f);
    auto measured = slope (32, 10.0f, -2.0f);
    measured[6] += 9.0f;

    // The first frame after a reset is taken as it is, so it matches the unsmoothed result.
    smoothed.process (target.data(), target.data());
    smoothed.reset();
    smoothed.process (measured.data(), target.data());
    plain.process (measured.data(), target.data());

    for (std::size_t b = 0; b < 32; ++b)
        REQUIRE_THAT (smoothed.gainsDb()[b], WithinAbs (plain.gainsDb()[b], 1.0e-5));
}

TEST_CASE ("Full reach keeps the boost range when the loud bands are the ones cut", "[gain][fullreach]")
{
    // Eleven loud bands 10 dB above the target's shape, four quiet ones 8 dB below, the rest
    // on it. The loud ones are cut, so the power-keeping offset lifts the whole curve; by
    // default the limits then apply again and the quiet bands' boost hits the ceiling. With
    // full reach the shape keeps its whole 18 dB and only the level moves.
    const std::vector<float> target (32, 0.0f);
    std::vector<float> measured (32, 0.0f);
    for (std::size_t b = 0; b < 11; ++b)
        measured[b] = 10.0f;
    for (std::size_t b = 22; b < 26; ++b)
        measured[b] = -8.0f;

    const auto spanOf = [&] (bool reach)
    {
        unfurl::GainComputer gc;
        prepare (gc);
        gc.setAmount (1.0f);
        gc.setFullReach (reach);
        gc.process (measured.data(), target.data());
        const auto [lo, hi] = std::minmax_element (gc.gainsDb().begin(), gc.gainsDb().end());
        REQUIRE (*lo >= -unfurl::GainComputer::fullReachGuardDb);
        REQUIRE (*hi <= unfurl::GainComputer::fullReachGuardDb);
        if (reach) // the default clips after the offset, so only full reach keeps the power exactly
            REQUIRE_THAT (powerChangeDb (measured, gc.gainsDb()), WithinAbs (0.0, 0.01));
        return *hi - *lo;
    };

    const auto standard = spanOf (false), full = spanOf (true);
    CHECK (full > standard + 3.0f);
    CHECK (full <= unfurl::GainComputer::maxCutDb + unfurl::GainComputer::maxBoostDb + 1.0e-3f);
}

TEST_CASE ("Full reach changes nothing when no band reaches a limit", "[gain][fullreach]")
{
    const auto target = slope (32, -10.0f, -0.7f);
    auto measured = target;
    for (std::size_t b = 0; b < measured.size(); ++b)
        measured[b] += 3.0f * std::sin (0.4f * static_cast<float> (b));

    unfurl::GainComputer standard, full;
    for (auto* gc : { &standard, &full })
    {
        prepare (*gc);
        gc->setAmount (0.7f);
    }
    full.setFullReach (true);
    standard.process (measured.data(), target.data());
    full.process (measured.data(), target.data());

    for (std::size_t b = 0; b < 32; ++b)
        REQUIRE_THAT (full.gainsDb()[b], WithinAbs (standard.gainsDb()[b], 1.0e-3));
}

TEST_CASE ("Full reach slides the limits towards the side that needs them", "[gain][fullreach]")
{
    // Every band but four needs a cut of up to 20 dB below the median; four need a small lift.
    // Centred on the median the cuts stop at 12 dB; slid, the curve uses the boost headroom
    // the lifts don't need, so the deepest cut, relative to the lifted bands, goes further.
    const std::vector<float> target (32, 0.0f);
    std::vector<float> measured (32, 0.0f);
    for (std::size_t b = 0; b < 32; ++b)
        measured[b] = b < 12 ? 20.0f : b < 28 ? 0.0f : -2.0f;

    const auto depthOf = [&] (bool reach)
    {
        unfurl::GainComputer gc;
        prepare (gc);
        gc.setAmount (1.0f);
        gc.setFullReach (reach);
        gc.process (measured.data(), target.data());
        return gc.gainsDb()[30] - gc.gainsDb()[4];
    };

    CHECK (depthOf (true) > depthOf (false) + 3.0f);
}

TEST_CASE ("Without band smoothing a single band's correction stays in that band", "[gain][precise]")
{
    // A flat balance with one band 6 dB up: smoothed, the cut spreads over five bands; without
    // smoothing only that band is cut, by the whole amount, and the power is still kept.
    const std::vector<float> target (32, -60.0f);
    auto measured = target;
    measured[12] += 6.0f;

    unfurl::GainComputer smooth, sharp;
    for (auto* gc : { &smooth, &sharp })
    {
        prepare (*gc);
        gc->setAmount (1.0f);
    }
    sharp.setBandSmoothing (false);
    smooth.process (measured.data(), target.data());
    sharp.process (measured.data(), target.data());

    const auto& s = sharp.gainsDb();
    const auto level = s[0];
    REQUIRE_THAT (s[12] - level, WithinAbs (-6.0, 1.0e-3));
    for (std::size_t b = 0; b < 32; ++b)
        if (b != 12)
            REQUIRE_THAT (s[b], WithinAbs (level, 1.0e-4));

    REQUIRE (smooth.gainsDb()[12] - smooth.gainsDb()[0] > -6.0f * 0.5f);
    REQUIRE (smooth.gainsDb()[11] < smooth.gainsDb()[0] - 0.5f);
    REQUIRE_THAT (powerChangeDb (measured, s), WithinAbs (0.0, 1.0e-3));
}

TEST_CASE ("Band smoothing is on by default", "[gain][precise]")
{
    const std::vector<float> target (32, -60.0f);
    auto measured = target;
    measured[12] += 6.0f;

    unfurl::GainComputer plain, explicitlyOn;
    for (auto* gc : { &plain, &explicitlyOn })
    {
        prepare (*gc);
        gc->setAmount (1.0f);
    }
    explicitlyOn.setBandSmoothing (true);
    plain.process (measured.data(), target.data());
    explicitlyOn.process (measured.data(), target.data());
    REQUIRE (plain.gainsDb() == explicitlyOn.gainsDb());
}

TEST_CASE ("Extreme finite band levels never latch Steady level gains to NaN", "[gain][steady][stability]")
{
    unfurl::GainComputer gc;
    gc.prepare (std::vector<float> (32, 2000.0f));
    gc.setAmount (1.0f);
    gc.setLevelSmoothing (0.95f);

    const std::vector<float> target (32, 0.0f);
    std::vector<float> huge (32, 360.0f);
    huge[0] = 365.0f;
    gc.process (huge.data(), target.data());

    for (auto g : gc.gainsDb())
        REQUIRE (std::isfinite (g));

    std::vector<float> extreme (32, 1.0e30f);
    extreme[1] = -1.0e30f;
    gc.process (extreme.data(), target.data());

    for (auto g : gc.gainsDb())
        REQUIRE (std::isfinite (g));

    // Following normal audio must remain finite (no NaN latched in heldMakeUp).
    const std::vector<float> normal (32, -20.0f);
    gc.process (normal.data(), target.data());
    for (auto g : gc.gainsDb())
        REQUIRE (std::isfinite (g));
}
