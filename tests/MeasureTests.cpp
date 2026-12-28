#include "ProgrammeMaterial.h"
#include "TestHelpers.h"

#include <CompareCore.h>
#include <MeasureCore.h>

#include <unfurl/BandLayout.h>
#include <unfurl/Fft.h>
#include <unfurl/GainComputer.h>
#include <unfurl/Squash.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

using Catch::Matchers::MessageMatches;
using Catch::Matchers::StartsWith;
using Catch::Matchers::WithinAbs;
namespace ms = unfurl::measure;

namespace
{
    constexpr double rate = 48000.0;
}

TEST_CASE ("Target error is zero for the target itself, at any level", "[measure]")
{
    const auto centres = ms::bandCentres (rate);
    const auto target = ms::targetBands (rate);
    auto shifted = target;
    for (auto& b : shifted)
        b -= 23.0;

    CHECK_THAT (ms::targetError (shifted, target, centres), WithinAbs (0.0, 1.0e-9));

    // A 3 dB step over the top quarter of the scored bands: the median ignores it, so it
    // reads as 3 dB times the root of the share of bands it covers.
    auto stepped = shifted;
    std::size_t scored = 0;
    for (std::size_t b = 0; b < centres.size(); ++b)
        if (centres[b] >= 40.0f && centres[b] <= 16000.0f)
            ++scored;
    std::size_t seen = 0, stepCount = 0;
    for (std::size_t b = 0; b < centres.size(); ++b)
        if (centres[b] >= 40.0f && centres[b] <= 16000.0f && ++seen > scored - scored / 4)
        {
            stepped[b] += 3.0;
            ++stepCount;
        }
    const auto expected = 3.0 * std::sqrt (static_cast<double> (stepCount) / static_cast<double> (scored));
    CHECK_THAT (ms::targetError (stepped, target, centres), WithinAbs (expected, 1.0e-6));
}

TEST_CASE ("The reachable floor is zero within the gain limits and counts only what they can't reach", "[measure]")
{
    const auto centres = ms::bandCentres (rate);
    const auto target = ms::targetBands (rate);

    // Bands off the target by less than the limits allow: every one is reachable.
    auto dry = target;
    for (std::size_t b = 0; b < dry.size(); ++b)
        dry[b] += (b % 3 == 0) ? 6.0 : (b % 3 == 1 ? -8.0 : 0.0);
    CHECK (ms::reachableFloor (dry, target, centres, 9.0, 12.0) < 0.01);

    // One scored band 25 dB too loud, with 12 dB of cut and 9 of boost: sliding the window,
    // the best leaves 4 dB on that band (the rest lifted 9); never more than without limits.
    dry = target;
    std::size_t loud = 0;
    for (std::size_t b = 0; b < centres.size(); ++b)
        if (centres[b] > 900.0f && loud == 0)
            loud = b;
    dry[loud] += 25.0;
    const auto floor = ms::reachableFloor (dry, target, centres, 9.0, 12.0);
    CHECK (floor > 0.1);
    CHECK (floor < ms::targetError (dry, target, centres));
    CHECK (ms::reachableFloor (dry, target, centres, 30.0, 30.0) < 0.01);
}

TEST_CASE ("The long-term bin spectrum reads as the long-term bands do", "[measure]")
{
    const auto vocal = testing::programme::vocal (rate, 4.0);
    const auto bands = ms::longTermBands (vocal, rate, 1.0);
    const auto bins = ms::longTermBinPowers (vocal, rate, 1.0);
    const auto read = ms::bandsAfterGains (bins, std::vector<double> (bands.size(), 0.0), rate);
    REQUIRE (read.size() == bands.size());
    for (std::size_t b = 0; b < bands.size(); ++b)
        CHECK_THAT (read[b], WithinAbs (bands[b], 0.01));
}

TEST_CASE ("The curve floor: no lower than the band floor, zero where the curve can reach", "[measure]")
{
    const auto centres = ms::bandCentres (rate);
    const auto target = ms::targetBands (rate);
    const auto vocal = testing::programme::vocal (rate, 4.0);
    const auto bins = ms::longTermBinPowers (vocal, rate, 1.0);
    const auto dry = ms::bandsAfterGains (bins, std::vector<double> (centres.size(), 0.0), rate);

    // Every band reading moves by a mix of gains within the limits, so the curve can never do
    // better than bands set one by one; and the search must improve on doing nothing.
    const auto bandFloor = ms::reachableFloor (dry, target, centres, 9.0, 12.0);
    const auto curve = ms::curveFloor (bins, target, rate, 9.0, 12.0);
    CHECK (curve >= bandFloor - 0.01);
    CHECK (curve < ms::targetError (dry, target, centres, &dry));

    // A target that is the dry spectrum through some gains within the limits is reachable
    // exactly, however its readings follow the neighbours' gains.
    std::vector<double> gains (centres.size());
    for (std::size_t b = 0; b < gains.size(); ++b)
        gains[b] = (b % 4 == 0) ? 8.0 : (b % 4 == 2 ? -10.0 : 0.0);
    const auto reachable = ms::bandsAfterGains (bins, gains, rate);
    CHECK (ms::curveFloor (bins, reachable, rate, 9.0, 12.0) < 0.05);
}

TEST_CASE ("THD+N reads a known distortion", "[measure]")
{
    const auto n = static_cast<std::size_t> (rate);
    auto s = testing::sine (n, 1000.0, rate, 0.5f);
    CHECK (ms::thdPlusNoiseDb (s, 1000.0, rate) < -120.0);

    // A third harmonic 40 dB down.
    const auto third = testing::sine (n, 3000.0, rate, 0.005f);
    for (std::size_t i = 0; i < n; ++i)
        s[i] += third[i];
    CHECK_THAT (ms::thdPlusNoiseDb (s, 1000.0, rate), WithinAbs (-40.0, 0.1));
}

TEST_CASE ("Inharmonic spurs are counted, harmonics are not", "[measure]")
{
    const auto n = static_cast<std::size_t> (2 * rate);
    auto s = testing::sine (n, 6997.0, rate, 0.5f);
    const auto harmonic = testing::sine (n, 2 * 6997.0, rate, 0.05f);   // -20 dB, ignored
    const auto alias = testing::sine (n, 3011.0, rate, 0.0005f);         // -60 dB, counted
    for (std::size_t i = 0; i < n; ++i)
        s[i] += harmonic[i] + alias[i];

    CHECK_THAT (ms::inharmonicDb (s, 6997.0, rate), WithinAbs (-60.0, 0.5));
}

TEST_CASE ("Impulse figures tell a pure delay from a linear-phase filter", "[measure]")
{
    ms::Signal delta (4800, 0.0f);
    delta[2400] = 1.0f;
    const auto clean = ms::impulseFigures (delta, 2400, rate);
    CHECK (clean.preRingEnergyDb < -200.0);
    CHECK (clean.preRingMs == 0.0);
    CHECK (clean.maxPhaseDeg < 0.01);

    // A symmetric (linear-phase) smoother rings before as much as after.
    ms::Signal symmetric (4800, 0.0f);
    for (int k = -20; k <= 20; ++k)
        symmetric[static_cast<std::size_t> (2400 + k)] = static_cast<float> (std::exp (-0.02 * k * k));
    const auto lin = ms::impulseFigures (symmetric, 2400, rate);
    CHECK (lin.preRingEnergyDb > -20.0);
    CHECK (lin.preRingMs > 0.1);
    CHECK (lin.maxPhaseDeg < 0.1);

    // The same response one sample late is a phase ramp, not pre-ringing.
    ms::Signal late (4800, 0.0f);
    late[2401] = 1.0f;
    CHECK (ms::impulseFigures (late, 2400, rate).maxPhaseDeg > 100.0);
}

// The scorecard rows that must never regress (docs/SCORECARD.md).

TEST_CASE ("Scorecard: Amount 0 nulls and the reported latency is exact, in every Quality mode", "[measure][scorecard]")
{
    const auto mix = ms::corpus::mix (rate, 4.0);

    for (const auto q : { unfurl::Quality::lowLatency, unfurl::Quality::normal, unfurl::Quality::high })
    {
        unfurl::ToneShaperParameters p;
        p.quality = q;
        p.amount = 0.0f;
        CHECK (ms::residualDb (ms::render ({ mix }, rate, p)[0], mix) < -120.0);

        p.amount = 0.5f;
        for (const auto r : { 44100.0, 48000.0, 96000.0 })
        {
            const auto in = ms::corpus::mix (r, 3.0);
            const auto raw = ms::render ({ in }, r, p, 256, false)[0];
            CHECK (unfurl::compare::findLag (in, raw, static_cast<long> (r / 2)) == unfurl::ToneShaper::latencyFor (q, r));
        }
    }
}

TEST_CASE ("Scorecard: the curve doesn't depend on input level", "[measure][scorecard]")
{
    const auto mix = ms::corpus::mix (rate, 6.0);
    const auto centres = ms::bandCentres (rate);
    unfurl::ToneShaperParameters p;
    p.squashDb = 6.0f;

    std::vector<std::vector<double>> changes;
    for (const auto gain : { 1.0f, 0.0158f })   // 0 and -36 dB
    {
        auto in = mix;
        for (auto& x : in)
            x *= gain;
        const auto before = ms::longTermBands (in, rate, 2.0);
        const auto after = ms::longTermBands (ms::render ({ in }, rate, p)[0], rate, 2.0);
        std::vector<double> change (before.size());
        for (std::size_t b = 0; b < change.size(); ++b)
            change[b] = after[b] - before[b];
        changes.push_back (change);
    }

    for (std::size_t b = 0; b < centres.size(); ++b)
        if (centres[b] >= 40.0f && centres[b] <= 16000.0f)
            CHECK_THAT (changes[1][b], WithinAbs (changes[0][b], 0.1));
}

TEST_CASE ("Scorecard: processing moves each source towards the target", "[measure][scorecard]")
{
    const auto centres = ms::bandCentres (rate);
    const auto target = ms::targetBands (rate);

    for (const auto& source : { ms::corpus::mix (rate, 8.0), ms::corpus::bumpedNoise (rate, 8.0, 0.1f) })
    {
        unfurl::ToneShaperParameters p;
        p.amount = 1.0f;
        const auto dry = ms::targetError (ms::longTermBands (source, rate, 3.0), target, centres);
        const auto wet = ms::targetError (ms::longTermBands (ms::render ({ source }, rate, p)[0], rate, 3.0), target, centres);
        CHECK (wet < 0.6 * dry);
    }
}

TEST_CASE ("The gain range probe reads the gains the display is sent, within the engine's limits", "[measure][gainrange]")
{
    // The old display's panel ended at +/-15 dB over 0.42 of its height either side of the middle.
    const auto edge = 15.0 / 0.42 * 0.5;
    const auto boostLimit = static_cast<double> (unfurl::GainComputer::fullReachGuardDb);
    const auto cutLimit = -static_cast<double> (unfurl::GainComputer::fullReachGuardDb + unfurl::Squash::maxRangeDb);
    const auto finite = [] (const ms::GainRange& r)
    { return std::isfinite (r.peakBoostDb) && std::isfinite (r.peakCutDb) && std::isfinite (r.offPanelShare); };

    for (const auto& [name, source] : { std::pair { "vocal", ms::corpus::vocal (rate, 6.0) }, std::pair { "bass", ms::corpus::bass (rate, 6.0) } })
    {
        INFO (name);

        // The defaults old sessions play with, at Amount 100%: never above the boost limit (no
        // Full reach), so their line always fitted the old panel.
        unfurl::ToneShaperParameters old;
        old.amount = 1.0f;
        const auto legacy = ms::gainRange (source, rate, old, edge);
        INFO ("defaults, Amount 100%: " << legacy.peakCutDb << " to " << legacy.peakBoostDb << " dB");
        REQUIRE (finite (legacy));
        const auto rendered = source.size() + static_cast<std::size_t> (unfurl::ToneShaper::latencyFor (old.quality, rate));
        CHECK (legacy.blocks == (rendered + 255) / 256);   // one reading after every block

        // The share counts only the blocks from Long-term match's 2 s warm-up to the input's end
        // (here 2 s to 6 s, both on a block boundary), not the latency's worth appended.
        REQUIRE (unfurl::LongTermMatch::warmUpSeconds == 2.0);
        CHECK (legacy.countedBlocks == static_cast<std::size_t> ((6.0 - 2.0) * rate) / 256);
        CHECK (legacy.peakBoostDb <= unfurl::GainComputer::maxBoostDb + 0.01);
        CHECK (legacy.peakBoostDb > 1.0);
        CHECK (legacy.peakCutDb >= -unfurl::GainComputer::maxCutDb - 0.01);
        CHECK (legacy.offPanelShare == 0.0);

        // A new instance's settings (Full reach), with Squash at its most: within the engine's
        // limits, and some of it beyond the old panel.
        unfurl::ToneShaperParameters fresh;
        fresh.amount = 1.0f;
        fresh.steadyLevel = true;
        fresh.longTermMatch = fresh.fullReach = fresh.preciseMatch = fresh.bandFit = true;
        fresh.clean = true;
        fresh.squashDb = unfurl::Squash::maxRangeDb;
        const auto wide = ms::gainRange (source, rate, fresh, edge);
        INFO ("a new instance, Amount 100%, Squash 12 dB: " << wide.peakCutDb << " to " << wide.peakBoostDb << " dB, " << wide.offPanelShare << " beyond the old panel");
        REQUIRE (finite (wide));
        CHECK (wide.peakBoostDb <= boostLimit + 0.01);
        CHECK (wide.peakCutDb >= cutLimit - 0.01);
        CHECK (wide.peakBoostDb > edge);
        CHECK (wide.offPanelShare > 0.0);
        CHECK (wide.offPanelShare <= 1.0);
    }

    // Counted from the warm-up, the warm-up's blocks no longer weigh more the shorter the source
    // (counting every block from a reset, as it did, they did): the bass at a new instance's
    // settings is past the old panel in all but the first few blocks after it (the trim
    // rising), at 6 s and 12 s alike. A source whose gains keep moving after the warm-up still
    // gives a different share at another length (the synthetic vocal does, full run and quick).
    unfurl::ToneShaperParameters fresh;
    fresh.amount = 1.0f;
    fresh.steadyLevel = true;
    fresh.longTermMatch = fresh.fullReach = fresh.preciseMatch = fresh.bandFit = true;
    fresh.clean = true;
    std::vector<double> shares;
    for (const auto seconds : { 6.0, 12.0 })
    {
        const auto r = ms::gainRange (ms::corpus::bass (rate, seconds), rate, fresh, edge);
        INFO (seconds << " s: " << r.offPanelShare << " of " << r.countedBlocks << " blocks counted, " << r.blocks << " in all");
        CHECK (r.offPanelShare > 0.99);
        CHECK (r.offPanelShare <= 1.0);
        shares.push_back (r.offPanelShare);
    }
    CHECK_THAT (shares[0], WithinAbs (shares[1], 0.005));
}

TEST_CASE ("The settled gains are the band gains averaged over the input's last seconds", "[measure][gainrange]")
{
    const auto source = ms::corpus::vocal (rate, 6.0);
    unfurl::ToneShaperParameters p;
    p.amount = 1.0f;

    // Averaged over the last 2 s: the blocks ending after 4 s, read here as the render goes.
    std::vector<double> sum;
    std::size_t blocks = 0, counted = 0;
    ms::render ({ source }, rate, p, 256, false, [&] (const unfurl::ToneShaper& shaper)
    {
        if ((++blocks) * 256 <= static_cast<std::size_t> (4.0 * rate))
            return;
        const auto& g = shaper.activePath().core (0).bandGainsDb();
        sum.resize (g.size(), 0.0);
        for (std::size_t b = 0; b < g.size(); ++b)
            sum[b] += g[b];
        ++counted;
    });
    REQUIRE (counted == static_cast<std::size_t> (2.0 * rate) / 256);

    const auto settled = ms::settledBandGains (source, rate, p, 2.0);
    REQUIRE (settled.size() == sum.size());
    auto any = 0.0;
    for (std::size_t b = 0; b < settled.size(); ++b)
    {
        CHECK_THAT (settled[b], WithinAbs (sum[b] / static_cast<double> (counted), 1.0e-9));
        any = std::max (any, std::abs (settled[b]));
    }
    CHECK (any > 1.0);

    // At Amount 0 nothing is applied.
    p.amount = 0.0f;
    for (const auto g : ms::settledBandGains (source, rate, p, 2.0))
        CHECK (g == 0.0);
}

TEST_CASE ("The Gain line probe hears what the engine applies, and the drawn line against it", "[measure][gainline]")
{
    // Every 9 Hz from 21 to 300 Hz, where the band centres are only a few of Normal's bins apart, the
    // first three band centres, and a few tones above (the scorecard's run uses more).
    std::vector<double> tones { 20.0, 57.9, 101.6, 400.0, 1000.0, 5000.0, 15000.0 };
    for (auto hz = 21.0; hz <= 300.0; hz += 9.0)
        tones.push_back (hz);
    std::sort (tones.begin(), tones.end());

    const auto worst = [] (const ms::GainLine& line, double above, bool drawn)
    {
        auto w = 0.0;
        for (const auto& t : line.tones)
            if (t.hz > above)
                w = std::max (w, std::abs ((drawn ? t.drawnDb : t.beforeDb) - t.heardDb));
        return w;
    };
    const auto rmsUpTo300 = [] (const ms::GainLine& line, bool drawn)
    {
        auto sum = 0.0;
        std::size_t n = 0;
        for (const auto& t : line.tones)
            if (t.hz <= 300.0)
            {
                const auto d = (drawn ? t.drawnDb : t.beforeDb) - t.heardDb;
                sum += d * d;
                ++n;
            }
        return std::sqrt (sum / static_cast<double> (std::max<std::size_t> (n, 1)));
    };

    // The method itself: at Amount 0 every gain is 0 dB, so every tone comes out as it went in,
    // in Normal and with Clean, and both lines are flat at 0.
    for (const auto clean : { false, true })
    {
        unfurl::ToneShaperParameters p;
        p.amount = 0.0f;
        p.clean = clean;
        p.sidechain = true;
        const auto line = ms::gainLineAgainstHeard (p, tones, 2.0);
        REQUIRE (line.tones.size() == tones.size());
        for (const auto& t : line.tones)
        {
            INFO ((clean ? "Clean, " : "Normal, ") << t.hz << " Hz: heard " << t.heardDb << " dB");
            CHECK_THAT (t.heardDb, WithinAbs (0.0, 0.01));
            CHECK (t.drawnDb == 0.0);
            CHECK (t.beforeDb == 0.0);
        }
    }

    // The defaults: the frame held lifts the two lowest bands (nothing in the key below 93.75
    // Hz). Above 300 Hz the line drawn now is within 0.02 dB of what is heard; up to 300 Hz it
    // is nearer it than the straight lines were (RMS), and its largest difference is smaller
    // (the line's at band 0's centre, where both lines draw the band's own value; the straight
    // lines' between the two lowest centres).
    unfurl::ToneShaperParameters plain;
    plain.sidechain = true;
    const auto normal = ms::gainLineAgainstHeard (plain, tones, 8.0);
    INFO ("defaults: largest step " << normal.largestStepDb << " dB; up to " << worst (normal, 0.0, true) << " dB off (before "
                                    << worst (normal, 0.0, false) << "), RMS to 300 Hz " << rmsUpTo300 (normal, true) << " (before "
                                    << rmsUpTo300 (normal, false) << ")");
    CHECK (normal.largestStepDb > 2.0);
    CHECK (worst (normal, 300.0, true) < 0.02);
    CHECK (worst (normal, 0.0, true) < 0.5);
    CHECK (rmsUpTo300 (normal, true) < rmsUpTo300 (normal, false));
    CHECK (worst (normal, 0.0, true) < worst (normal, 0.0, false));

    // Clean on the same frame (Clean changes how the gains are applied, not the analysis): its
    // shorter filter smooths the bins' gains further, so a tone hears the lowest bands further
    // from the line (the user guide's "more so with Clean").
    auto plainClean = plain;
    plainClean.clean = true;
    const auto normalClean = ms::gainLineAgainstHeard (plainClean, tones, 8.0);
    REQUIRE (normalClean.bandGainsDb.size() == normal.bandGainsDb.size());
    for (std::size_t b = 0; b < normal.bandGainsDb.size(); ++b)
        CHECK_THAT (normalClean.bandGainsDb[b], WithinAbs (normal.bandGainsDb[b], 1.0e-3));
    INFO ("with Clean: up to " << worst (normalClean, 0.0, true) << " dB off, RMS to 300 Hz " << rmsUpTo300 (normalClean, true));
    CHECK (rmsUpTo300 (normalClean, true) > rmsUpTo300 (normal, true));
    CHECK (worst (normalClean, 0.0, true) > worst (normal, 0.0, true));

    // A new instance's settings (Clean): Long-term match lifts the empty bottom further, a
    // steep frame whose lowest bands a tone hears blurred by several dB, by either line.
    unfurl::ToneShaperParameters fresh;
    fresh.steadyLevel = true;
    fresh.longTermMatch = fresh.fullReach = fresh.preciseMatch = fresh.bandFit = true;
    fresh.clean = true;
    fresh.sidechain = true;
    const auto clean = ms::gainLineAgainstHeard (fresh, tones);
    INFO ("a new instance: largest step " << clean.largestStepDb << " dB; up to " << worst (clean, 0.0, true) << " dB off (before "
                                          << worst (clean, 0.0, false) << "), RMS to 300 Hz " << rmsUpTo300 (clean, true) << " (before "
                                          << rmsUpTo300 (clean, false) << ")");
    CHECK (clean.largestStepDb > 10.0);
    CHECK (worst (clean, 0.0, true) > 2.0);
    CHECK (worst (clean, 300.0, true) < 0.3);
    CHECK (rmsUpTo300 (clean, true) < rmsUpTo300 (clean, false));
}

TEST_CASE ("The Gain line probe hears each tone as it is heard alone, whatever plays either side", "[measure][gainline]")
{
    // A steep frame held (Long-term match with Full reach lifts the key's empty bottom bands,
    // more than 10 dB from one band to the next) and tones 3 Hz apart where the bands are only
    // a few bins apart, as the scorecard plays them. A frame spreads each sample over the
    // whole frame (Clean's filter over a quarter of it either side), so a fit running to the
    // end of a tone's turn would hear this tone's end and the next one's onset: each tone in
    // the run is heard as the same tone played alone for 2 s, with Clean and in Normal, and so
    // in turns of 0.19 s, which leave just over the shortest stretch clear (0.1 s).
    for (const auto clean : { true, false })
    {
        unfurl::ToneShaperParameters p;
        p.steadyLevel = true;
        p.longTermMatch = p.fullReach = p.preciseMatch = p.bandFit = true;
        p.clean = clean;
        p.sidechain = true;

        const std::vector<double> run { 75.0, 78.0, 81.0, 84.0, 87.0 };
        const auto inRun = ms::gainLineAgainstHeard (p, run);
        const auto inShortTurns = ms::gainLineAgainstHeard (p, run, 20.0, 0.19);
        REQUIRE (inRun.tones.size() == run.size());
        REQUIRE (inShortTurns.tones.size() == run.size());
        INFO ((clean ? "Clean" : "Normal") << ": largest step " << inRun.largestStepDb << " dB");
        CHECK (inRun.largestStepDb > 10.0);

        for (const auto i : { std::size_t { 2 }, std::size_t { 3 } })
        {
            const auto alone = ms::gainLineAgainstHeard (p, { run[i] }, 20.0, 2.0);
            REQUIRE (alone.tones.size() == 1);
            INFO (run[i] << " Hz: heard alone " << alone.tones[0].heardDb << " dB, in the run " << inRun.tones[i].heardDb
                         << ", in 0.19 s turns " << inShortTurns.tones[i].heardDb << "; drawn " << alone.tones[0].drawnDb);
            CHECK_THAT (inRun.tones[i].drawnDb, WithinAbs (alone.tones[0].drawnDb, 0.001));   // the same frame, held
            CHECK_THAT (inRun.tones[i].heardDb, WithinAbs (alone.tones[0].heardDb, 0.01));
            CHECK_THAT (inShortTurns.tones[i].heardDb, WithinAbs (alone.tones[0].heardDb, 0.01));
        }
    }

    // Turns too short to leave 0.1 s clear of both neighbours' frames (2 x 2048 + 4800 samples
    // in Normal at 48 kHz, 2 x 4096 + 4800 in High), and times that aren't finite, are refused
    // before anything renders.
    unfurl::ToneShaperParameters p;
    p.sidechain = true;
    const std::vector<double> one { 100.0 };
    const auto refused = MessageMatches (StartsWith ("gainLineAgainstHeard() needs finite times"));
    CHECK_THROWS_MATCHES (ms::gainLineAgainstHeard (p, one, 0.0, 0.18), std::invalid_argument, refused);
    CHECK_THROWS_MATCHES (ms::gainLineAgainstHeard (p, one, 0.0, 0.0), std::invalid_argument, refused);
    CHECK_THROWS_MATCHES (ms::gainLineAgainstHeard (p, one, 0.0, std::numeric_limits<double>::infinity()), std::invalid_argument, refused);
    CHECK_THROWS_MATCHES (ms::gainLineAgainstHeard (p, one, std::numeric_limits<double>::quiet_NaN()), std::invalid_argument, refused);
    CHECK_NOTHROW (ms::gainLineAgainstHeard (p, one, 0.0, 0.19));

    auto high = p;
    high.quality = unfurl::Quality::high;
    CHECK_THROWS_MATCHES (ms::gainLineAgainstHeard (high, one, 0.0, 0.27), std::invalid_argument, refused);
    CHECK_NOTHROW (ms::gainLineAgainstHeard (high, one, 0.0, 0.28));

    // Without the key the gains would follow the tones, and Low latency's filters ring on after
    // a tone with no bound on how long: both refused, whatever the turn.
    auto noKey = p;
    noKey.sidechain = false;
    auto lowLatency = p;
    lowLatency.quality = unfurl::Quality::lowLatency;
    const auto unsupported = MessageMatches (StartsWith ("gainLineAgainstHeard() needs the sidechain on and Normal or High"));
    CHECK_THROWS_MATCHES (ms::gainLineAgainstHeard (noKey, one), std::invalid_argument, unsupported);
    CHECK_THROWS_MATCHES (ms::gainLineAgainstHeard (lowLatency, one), std::invalid_argument, unsupported);
    CHECK_THROWS_MATCHES (ms::gainLineAgainstHeard (lowLatency, one, 0.0, 2.0), std::invalid_argument, unsupported);
}

TEST_CASE ("Scorecard: Steady level stops a kick pumping the top end, and changes nothing when off", "[measure][scorecard][steady]")
{
    const auto kickNoise = ms::corpus::noiseAndKick (rate, 10.0);

    const auto swingAbove1k = [&] (const unfurl::ToneShaperParameters& p) {
        std::vector<double> track;
        std::size_t blocks = 0;
        ms::render ({ kickNoise }, rate, p, 256, true, [&] (const unfurl::ToneShaper& s) {
            if (++blocks < static_cast<std::size_t> (4.0 * rate / 256.0))
                return;
            const auto& core = s.activePath().core();
            const auto& gains = core.bandGainsDb();
            const auto& hz = core.layout().centresHz();
            double sum = 0.0;
            int n = 0;
            for (std::size_t b = 0; b < gains.size(); ++b)
                if (hz[b] >= 1000.0f && hz[b] <= 16000.0f)
                {
                    sum += gains[b];
                    ++n;
                }
            track.push_back (sum / n);
        });
        const auto [lo, hi] = std::minmax_element (track.begin(), track.end());
        return *hi - *lo;
    };

    for (const auto speed : { unfurl::Speed::fast, unfurl::Speed::medium })
    {
        unfurl::ToneShaperParameters p;
        p.speed = speed;
        const auto before = swingAbove1k (p);
        p.steadyLevel = true;
        const auto steady = swingAbove1k (p);
        CHECK (steady < (speed == unfurl::Speed::fast ? 1.0 : 0.6));
        CHECK (steady < 0.3 * before);
    }

    // Off is the default, and the output is exactly what it was without the option.
    unfurl::ToneShaperParameters defaults;
    REQUIRE_FALSE (defaults.steadyLevel);

    // Amount 0 still nulls with it on, in every Quality mode.
    const auto mix = ms::corpus::mix (rate, 4.0);
    for (const auto q : { unfurl::Quality::lowLatency, unfurl::Quality::normal, unfurl::Quality::high })
    {
        unfurl::ToneShaperParameters p;
        p.quality = q;
        p.amount = 0.0f;
        p.steadyLevel = true;
        CHECK (ms::residualDb (ms::render ({ mix }, rate, p)[0], mix) < -120.0);
    }
}

TEST_CASE ("Scorecard: a new instance's settings don't pump the top end once Long-term match has settled", "[measure][scorecard][longterm][steady]")
{
    // Steady, and Long-term with Full reach, Precise and Band fit, as a new instance has them.
    // Long-term match takes about ten seconds to settle after a reset, so only the second
    // half of 24 s is scored.
    const auto kickNoise = ms::corpus::noiseAndKick (rate, 24.0);

    for (const auto speed : { unfurl::Speed::fast, unfurl::Speed::medium })
    {
        unfurl::ToneShaperParameters p;
        p.speed = speed;
        p.steadyLevel = p.longTermMatch = p.fullReach = p.preciseMatch = p.bandFit = true;

        std::vector<double> track;
        std::size_t blocks = 0;
        ms::render ({ kickNoise }, rate, p, 256, true, [&] (const unfurl::ToneShaper& s) {
            if (++blocks < static_cast<std::size_t> (12.0 * rate / 256.0))
                return;
            const auto& core = s.activePath().core();
            const auto& gains = core.bandGainsDb();
            const auto& hz = core.layout().centresHz();
            double sum = 0.0;
            int n = 0;
            for (std::size_t b = 0; b < gains.size(); ++b)
                if (hz[b] >= 1000.0f && hz[b] <= 16000.0f)
                {
                    sum += gains[b];
                    ++n;
                }
            track.push_back (sum / n);
        });
        const auto [lo, hi] = std::minmax_element (track.begin(), track.end());
        CHECK (*hi - *lo < (speed == unfurl::Speed::fast ? 1.0 : 0.5));
    }
}

TEST_CASE ("Scorecard: the balance follows a change at the Speed's pace; Steady level slows only the level offset", "[measure][scorecard][respond][steady]")
{
    // The balance switches between dark and bright every 8 s; the two changes are scored.
    std::array<double, 2> balanceT90 {};

    for (const auto speed : { unfurl::Speed::fast, unfurl::Speed::medium })
    {
        unfurl::ToneShaperParameters p;
        p.speed = speed;
        const auto plain = ms::responsiveness (p, rate, 8.0, 3);
        p.steadyLevel = true;
        const auto steady = ms::responsiveness (p, rate, 8.0, 3);

        // The material really changes the balance, and the gains follow it at the Speed's pace.
        CHECK (plain.shape.changeDb > 2.0);
        CHECK (plain.shape.t50 > 0.03);   // not half covered at once
        CHECK (plain.shape.t90 < (speed == unfurl::Speed::fast ? 0.4 : 1.4));

        // Steady level holds the level offset still over seconds (its job), and leaves the
        // balance's pace alone.
        CHECK (steady.shape.t90 < 1.1 * plain.shape.t90 + 0.02);
        CHECK (steady.gains.t90 > plain.gains.t90);

        balanceT90[speed == unfurl::Speed::fast ? 0 : 1] = plain.shape.t90;
    }

    // Fast follows faster than Medium.
    CHECK (balanceT90[0] < 0.5 * balanceT90[1]);

    // The same on the synthetic drums (the changes spread through the bar, the beat's own
    // movement taken out), at Fast with Steady level: five changes, about 6.2 s apart (6 s and
    // a fifth of the drums' one-second bar: 1163 blocks). With sections a quarter and a half
    // second longer the changes fall elsewhere in the bar, and the times must not move with
    // them: scored as before d53ee82, with the gains' ripple with the beat counted as landing,
    // t90 ran from 0.08 to 0.54 s over these three lengths.
    unfurl::ToneShaperParameters p;
    p.speed = unfurl::Speed::fast;
    p.steadyLevel = true;
    std::vector<double> drumsT90;
    for (const auto seconds : { 6.0, 6.25, 6.5 })
    {
        INFO ("sections of " << seconds << " s");
        const auto drums = ms::responsiveness (p, rate, seconds, 6, true);
        CHECK (drums.shape.changeDb > 1.0);
        CHECK (drums.shape.t50 > 0.03);
        CHECK (drums.shape.t90 > 0.15);
        CHECK (drums.shape.t90 < 0.4);
        drumsT90.push_back (drums.shape.t90);
    }
    const auto [fastest, slowest] = std::minmax_element (drumsT90.begin(), drumsT90.end());
    CHECK (*slowest - *fastest < 0.06);
}

TEST_CASE ("Responsiveness on the drums: the median over drum phases, t90 read off r smoothed", "[measure][respond]")
{
    // balanceSwitches() can start the drums later in their pattern; at no offset it is the plain
    // call, and noise ignores the offset.
    const auto plain = ms::corpus::balanceSwitches (rate, 2.0, 2, true);
    CHECK (ms::corpus::balanceSwitches (rate, 2.0, 2, true, 0.0) == plain);
    CHECK (ms::corpus::balanceSwitches (rate, 2.0, 2, false, 0.4) == ms::corpus::balanceSwitches (rate, 2.0, 2));
    const auto later = ms::corpus::balanceSwitches (rate, 2.0, 2, true, 0.4);
    REQUIRE (later.size() == plain.size());

    // With 0.4 s the drums are the plain call's 0.4 s further on: through the dark section, once
    // the tilts (which start afresh) have settled, each sample is the plain one 19200 samples
    // later, up to the level each stretch is set to (the rest is -149 dB here; a sample either
    // way leaves -9 dB).
    {
        const auto shift = static_cast<std::size_t> (0.4 * rate);
        const auto from = static_cast<std::size_t> (0.05 * rate);
        const auto to = static_cast<std::size_t> (1.5 * rate);
        double cross = 0.0, power = 0.0, own = 0.0;
        for (auto i = from; i < to; ++i)
        {
            cross += static_cast<double> (later[i]) * plain[i + shift];
            power += static_cast<double> (plain[i + shift]) * plain[i + shift];
            own += static_cast<double> (later[i]) * later[i];
        }
        REQUIRE (power > 0.0);
        const auto scale = cross / power;
        double residual = 0.0;
        for (auto i = from; i < to; ++i)
        {
            const auto d = later[i] - scale * plain[i + shift];
            residual += d * d;
        }
        CHECK (residual < 1.0e-10 * own);
    }

    unfurl::ToneShaperParameters p;
    p.speed = unfurl::Speed::fast;
    p.steadyLevel = true;
    const auto one = ms::responsiveness (p, rate, 6.0, 6, true);

    // Smoothing moves t90 only, and later: r falls ever more slowly, so its average over the
    // 0.5 s around a block lies above it. Not far here, where r falls steeply through 0.1
    // (0.10 s at Fast).
    const auto smoothed = ms::responsiveness (p, rate, 6.0, 6, true, 1, 0.5);
    for (const auto shapeOnly : { false, true })
    {
        const auto& a = shapeOnly ? one.shape : one.gains;
        const auto& b = shapeOnly ? smoothed.shape : smoothed.gains;
        CHECK (b.t50 == a.t50);
        CHECK (b.changeDb == a.changeDb);
        CHECK (b.t90 - a.t90 > 0.05);
        CHECK (b.t90 - a.t90 < 0.15);
    }

    // drumPhases renders the drums that many times, render k started a further k (10 + 1/3) s
    // in for three, and each figure is the median over the renders: the middle of single renders
    // started 0, 10.333 and 20.667 s in (drumOffsetSeconds). Their changes in size differ by about
    // 1%, the first render's the largest, so a median that kept the largest or the smallest, or
    // the first render alone (the offsets lost), would show.
    const auto three = ms::responsiveness (p, rate, 6.0, 6, true, 3);
    const std::array<ms::Responsiveness, 3> singles { one, ms::responsiveness (p, rate, 6.0, 6, true, 1, 0.0, 10.0 + 1.0 / 3),
                                                      ms::responsiveness (p, rate, 6.0, 6, true, 1, 0.0, 2.0 * (10.0 + 1.0 / 3)) };
    for (const auto shapeOnly : { false, true })
    {
        INFO ("shape only: " << shapeOnly);
        const auto of = [shapeOnly] (const ms::Responsiveness& r) -> const ms::ResponseTimes& { return shapeOnly ? r.shape : r.gains; };
        const auto sorted = [&] (double ms::ResponseTimes::* figure)
        {
            std::array<double, 3> values {};
            for (std::size_t k = 0; k < singles.size(); ++k)
                values[k] = of (singles[k]).*figure;
            std::sort (values.begin(), values.end());
            return values;
        };
        CHECK (of (three).t50 == sorted (&ms::ResponseTimes::t50)[1]);
        CHECK (of (three).t90 == sorted (&ms::ResponseTimes::t90)[1]);
        const auto changes = sorted (&ms::ResponseTimes::changeDb);
        CHECK (of (three).changeDb == changes[1]);
        CHECK (changes[0] < changes[1]);
        CHECK (changes[1] < changes[2]);
        CHECK (of (three).changeDb != of (one).changeDb);
    }

    // The median over three drum phases is still the Speed's pace.
    CHECK (three.shape.changeDb > 1.0);
    CHECK (three.shape.t50 > 0.03);
    CHECK (three.shape.t90 > 0.15);
    CHECK (three.shape.t90 < 0.4);

    // On noise there is no beat to move: drumPhases and the offset change nothing.
    const auto noise = ms::responsiveness (p, rate, 4.0, 3);
    const auto noisePhases = ms::responsiveness (p, rate, 4.0, 3, false, 3);
    const auto noiseLater = ms::responsiveness (p, rate, 4.0, 3, false, 1, 0.0, 10.0);
    CHECK (noisePhases.shape.t90 == noise.shape.t90);
    CHECK (noisePhases.gains.t50 == noise.gains.t50);
    CHECK (noiseLater.shape.t90 == noise.shape.t90);
    CHECK (noiseLater.gains.t50 == noise.gains.t50);
}

TEST_CASE ("The EQ as heard renders the sections responsiveness() does, rounded to whole blocks", "[measure][respond]")
{
    // responsiveness() reads the gains after every 256-sample block and rounds each section to
    // whole blocks, so each change falls on a block's start. The as-heard probe must render the
    // same sections, or its lead (responsiveness()'s t50 less its own) would compare different
    // material. 224 blocks less 100 samples round to 224 blocks (57344 samples, 56 steps of
    // 1024); cut down to whole blocks they would be 223, which no step of 1024 divides. So that
    // section must give exactly what 224 whole blocks give, computed and as heard.
    unfurl::ToneShaperParameters p;
    p.speed = unfurl::Speed::fast;
    const auto whole = 224.0 * 256.0 / rate;
    const auto offBlock = (224.0 * 256.0 - 100.0) / rate;   // rounds to 224 blocks

    const auto computed = ms::responsiveness (p, rate, whole, 2);
    const auto computedOff = ms::responsiveness (p, rate, offBlock, 2);
    const auto heard = ms::heardResponsiveness (p, rate, whole, 2, 1024);
    const auto heardOff = ms::heardResponsiveness (p, rate, offBlock, 2, 1024);

    const auto same = [] (const ms::ResponseTimes& a, const ms::ResponseTimes& b)
    { return a.t50 == b.t50 && a.t90 == b.t90 && a.changeDb == b.changeDb; };
    CHECK (same (computedOff.gains, computed.gains));
    CHECK (same (computedOff.shape, computed.shape));
    CHECK (same (heardOff.gains, heard.gains));
    CHECK (same (heardOff.shape, heard.shape));
    CHECK (heardOff.lead == heard.lead);

    // The lead is the computed t50 on that material less the heard one, and there is a change.
    CHECK (heard.lead == computed.shape.t50 - heard.shape.t50);
    CHECK (heard.shape.changeDb > 1.0);
}

TEST_CASE ("The EQ as heard refuses sections that leave no change to score", "[measure][respond]")
{
    // As heard, a change is scored against each band's mean over the clicks from 1.1 to 0.1 s
    // ahead of it and ahead of the next change, so it takes two sections, each at least
    // 1.1 s + H long (56896 samples). With fewer or shorter ones nothing would be scored: every
    // time would read the section's length, and the lead a computed time less that. The probe
    // refuses them before rendering anything; the message says it is this check, not the
    // off-grid one.
    unfurl::ToneShaperParameters p;
    p.speed = unfurl::Speed::fast;

    // Section lengths (seconds) that the probe rounds to exactly these numbers of samples.
    const auto seconds = [] (std::size_t samples)
    {
        const auto s = static_cast<double> (samples) / rate;
        REQUIRE (static_cast<std::size_t> (std::llround (s * rate / 256.0)) * 256 == samples);
        return s;
    };
    const auto steps55 = seconds (55 * 1024), steps56 = seconds (56 * 1024);
    const auto blocks222 = seconds (222 * 256), blocks223 = seconds (223 * 256);
    const auto noChange = MessageMatches (StartsWith ("heardResponsiveness: these sections leave no change to score"));

    // One section: no change at all.
    CHECK_THROWS_MATCHES (ms::heardResponsiveness (p, rate, 4.0, 1, 512), std::invalid_argument, noChange);

    // In steps of 1024: 55 (56320 samples), short of 56896, against 56 (the shortest that
    // scores a change). The lead then compares two real times: those sections are longer than
    // the second of blocks responsiveness() scores each change against, so it has a change to
    // score in them too.
    CHECK_THROWS_MATCHES (ms::heardResponsiveness (p, rate, steps55, 3, 1024), std::invalid_argument, noChange);
    const auto heard = ms::heardResponsiveness (p, rate, steps56, 2, 1024);
    CHECK (heard.shape.changeDb > 1.0);
    CHECK (ms::responsiveness (p, rate, steps56, 2).shape.changeDb > 1.0);

    // In steps of 256, as in the full run: 223 blocks (57088 samples), the shortest the probe
    // takes at any step, against 222 (56832), short of 56896 at any step. The same holds there:
    // responsiveness() has a change to score in them too.
    CHECK_THROWS_MATCHES (ms::heardResponsiveness (p, rate, blocks222, 2, 256), std::invalid_argument, noChange);
    const auto shortest = ms::heardResponsiveness (p, rate, blocks223, 2, 256);
    CHECK (shortest.shape.changeDb > 1.0);
    CHECK (ms::responsiveness (p, rate, blocks223, 2).shape.changeDb > 1.0);
}

TEST_CASE ("The EQ as heard refuses a step that puts changes or clicks off its grid", "[measure][respond]")
{
    // Each click is read alone only if a render carries one every 2H, so the step must divide
    // 2H; and each change falls on a grid point (H + m * step) only if the section and H are
    // both multiples of the step. A 4 s section is 192000 samples, not a multiple of 1024;
    // 4.096 s is 24 steps of 8192, but H (4096) isn't one. Refused before rendering anything.
    unfurl::ToneShaperParameters p;
    p.speed = unfurl::Speed::fast;
    const auto offGrid = MessageMatches (StartsWith ("heardResponsiveness: the section's length must be a multiple"));
    CHECK_THROWS_MATCHES (ms::heardResponsiveness (p, rate, 4.0, 3, 1024), std::invalid_argument, offGrid);
    CHECK_THROWS_MATCHES (ms::heardResponsiveness (p, rate, 4.096, 3, 8192), std::invalid_argument, offGrid);
    CHECK_THROWS_MATCHES (ms::heardGains (p, rate, ms::corpus::balanceSwitches (rate, 1.0, 2), 3000), std::invalid_argument,
                          MessageMatches (StartsWith ("heardGains: the step must divide")));
}

TEST_CASE ("The EQ as heard reads 0 dB where Unfurl changes nothing", "[measure]")
{
    // At Amount 0 every gain is 0 dB, so every click must come out reading flat in every apply
    // path: a check of the probe's band reading and alignment. Each click comes out as a lone,
    // delayed sample here, so whether the clicks are kept apart and each window holds a whole
    // response is checked where the EQ isn't flat (the next test).
    const auto key = ms::corpus::balanceSwitches (rate, 1.0, 2);
    const auto centres = ms::bandCentres (rate);

    struct Path { unfurl::Quality quality; bool clean; };
    for (const auto path : { Path { unfurl::Quality::lowLatency, false }, Path { unfurl::Quality::normal, false },
                             Path { unfurl::Quality::high, false }, Path { unfurl::Quality::normal, true } })
    {
        unfurl::ToneShaperParameters p;
        p.quality = path.quality;
        p.clean = path.clean;
        p.amount = 0.0f;

        // 2 s, a click every 4096 samples from 4096 until 4096 short of the end.
        const auto heard = ms::heardGains (p, rate, key, 4096);
        REQUIRE (heard.size() == 22);

        for (const auto& gains : heard)
        {
            REQUIRE (gains.size() == centres.size());
            for (std::size_t b = 0; b < gains.size(); ++b)
                if (centres[b] >= 40.0f && centres[b] <= 16000.0f)
                    CHECK_THAT (gains[b], WithinAbs (0.0, 0.01));
        }
    }

    // Settings under which a click would read more than the EQ (Colour: not linear for given
    // gains; auto-gain: a gain the output sets; Delta and a Mix below 100%: some of the dry
    // signal) are refused, each of them.
    unfurl::ToneShaperParameters coloured, autoGain, delta, mixed;
    coloured.colour = 0.3f;
    autoGain.autoGain = true;
    delta.delta = true;
    mixed.mix = 0.9f;
    for (const auto& refused : { coloured, autoGain, delta, mixed })
        CHECK_THROWS_AS (ms::heardGains (refused, rate, key, 4096), std::invalid_argument);
}

TEST_CASE ("The EQ as heard reads each click whole and alone where the EQ isn't flat", "[measure]")
{
    // Away from Amount 0 a click comes out spread (in High's standard path up to H - 1 samples
    // either side of it, against a read window of H either side), so the grid's reading could
    // catch a neighbour's response (2H away in the same render) or cut off part of its own. So
    // the same click is rendered alone, and must read as the grid reads it through the same
    // window (no neighbour reaches it), and that window zero-padded to four times the length
    // must read as a window four times as long (nothing of its own lies outside it), each all
    // but exactly. The long window then reads within 0.005 dB of the grid: only its finer
    // reading of the bands differs. At Amount 50%, where respond.heard.* is measured, and 100%,
    // Fast, in every path measured, away from a change in balance and while the EQ follows one.
    const auto key = ms::corpus::balanceSwitches (rate, 1.0, 2);   // dark, then bright from 1 s
    const auto centres = ms::bandCentres (rate);
    const auto half = unfurl::ToneShaper::fftSizeFor (unfurl::Quality::high, rate);   // H
    REQUIRE (half == 4096);

    // The grid's window (2H points) and one four times as long.
    unfurl::BandLayout gridLayout, longLayout;
    gridLayout.prepare (rate, 2 * half, {});
    longLayout.prepare (rate, 8 * half, {});
    unfurl::Fft gridFft (2 * half), longFft (8 * half);

    // Band gains (dB) of out through a window centred on tau, read as heardGains() reads its
    // window, with only the samples within keep of tau (the rest zero).
    const auto read = [&] (const unfurl::BandLayout& layout, unfurl::Fft& fft, const ms::Signal& out, std::size_t tau, std::size_t keep)
    {
        const auto size = fft.size();
        const auto w = size / 2;
        std::vector<float> frame (size, 0.0f), spectrum (size + 2), powers (size / 2 + 1, 1.0f);
        std::vector<float> flat (layout.numBands()), densities (layout.numBands());
        std::copy (out.begin() + static_cast<std::ptrdiff_t> (tau - keep), out.begin() + static_cast<std::ptrdiff_t> (tau + keep),
                   frame.begin() + static_cast<std::ptrdiff_t> (w - keep));
        layout.binPowersToBandDensities (powers.data(), flat.data());
        fft.forward (frame.data(), spectrum.data());
        for (std::size_t k = 0; k < powers.size(); ++k)
            powers[k] = spectrum[2 * k] * spectrum[2 * k] + spectrum[2 * k + 1] * spectrum[2 * k + 1];
        layout.binPowersToBandDensities (powers.data(), densities.data());

        std::vector<double> gains (densities.size());
        for (std::size_t b = 0; b < gains.size(); ++b)
            gains[b] = 10.0 * std::log10 (std::max (static_cast<double> (densities[b]), 1.0e-30) / static_cast<double> (flat[b]));
        return gains;
    };

    const ms::Channels keyChannels { key };

    struct Path { unfurl::Quality quality; bool clean; };
    for (const auto amount : { 0.5f, 1.0f })
    for (const auto path : { Path { unfurl::Quality::lowLatency, false }, Path { unfurl::Quality::normal, false },
                             Path { unfurl::Quality::high, false }, Path { unfurl::Quality::normal, true } })
    {
        unfurl::ToneShaperParameters p;
        p.quality = path.quality;
        p.clean = path.clean;
        p.speed = unfurl::Speed::fast;
        p.amount = amount;

        // A click every H samples from H, so one every 2H in each of the two renders.
        const auto heard = ms::heardGains (p, rate, key, half);
        REQUIRE (heard.size() == 22);

        auto keyed = p;
        keyed.sidechain = true;

        // Grid point m is the click at (m + 1) H (its long window inside the key): two away from
        // the change at 1 s (0.68 s into the dark section, and 0.62 s after the change), one
        // 61 ms ahead of it (look-ahead) and three while the EQ follows it (24, 109, 195 ms).
        for (const std::size_t m : { 7u, 10u, 11u, 12u, 13u, 18u })
        {
            const auto tau = (m + 1) * half;
            ms::Signal click (key.size(), 0.0f);
            click[tau] = 1.0f;
            const auto out = ms::render ({ click }, rate, keyed, 256, true, {}, {}, &keyChannels)[0];

            const auto alone = read (gridLayout, gridFft, out, tau, half);
            const auto padded = read (longLayout, longFft, out, tau, half);
            const auto longer = read (longLayout, longFft, out, tau, 4 * half);

            double lowest = 1.0e9, highest = -1.0e9;
            for (std::size_t b = 0; b < centres.size(); ++b)
            {
                if (centres[b] < 40.0f || centres[b] > 16000.0f)
                    continue;
                CHECK_THAT (heard[m][b], WithinAbs (alone[b], 1.0e-4));
                CHECK_THAT (padded[b], WithinAbs (longer[b], 1.0e-4));
                CHECK_THAT (heard[m][b], WithinAbs (longer[b], 0.005));
                lowest = std::min (lowest, longer[b]);
                highest = std::max (highest, longer[b]);
            }

            // The EQ there really isn't flat, so there is something to catch or cut off.
            CHECK (highest - lowest > 1.0);
        }
    }
}

TEST_CASE ("Scorecard: as heard, Normal's look-ahead brings the balance to the music before Low latency does, from the same gains", "[measure][scorecard][respond]")
{
    // Low latency runs Normal's analysis on the side and computes exactly its gains; Normal
    // applies each frame's gains to that frame, about half a frame ahead of when the analysis
    // has heard it all, while Low latency applies them through its filters (fitted to them at
    // the band centres), which glide to them after the frame. Fast, the balance switching every
    // 4 s (a multiple of 512 samples), a click every 512 samples.
    unfurl::ToneShaperParameters lowLatency;
    lowLatency.quality = unfurl::Quality::lowLatency;
    lowLatency.speed = unfurl::Speed::fast;
    auto normal = lowLatency;
    normal.quality = unfurl::Quality::normal;

    // The same gains, block for block, without a key.
    const auto material = ms::corpus::balanceSwitches (rate, 4.0, 3);
    const auto gainsOf = [&] (const unfurl::ToneShaperParameters& p)
    {
        std::vector<std::vector<float>> history;
        ms::render ({ material }, rate, p, 256, false, [&] (const unfurl::ToneShaper& s)
                    { history.push_back (s.activePath().core().bandGainsDb()); });
        return history;
    };
    const auto lowLatencyGains = gainsOf (lowLatency);
    REQUIRE (lowLatencyGains.size() == material.size() / 256);
    REQUIRE (lowLatencyGains == gainsOf (normal));

    const auto heardLowLatency = ms::heardResponsiveness (lowLatency, rate, 4.0, 3, 512);
    const auto heardNormal = ms::heardResponsiveness (normal, rate, 4.0, 3, 512);

    // The switches really move the balance the music gets.
    CHECK (heardLowLatency.shape.changeDb > 2.0);
    CHECK (heardNormal.shape.changeDb > 2.0);

    // From the same gains, Normal's balance reaches the music sooner: by at least 0.01 s, and
    // by at least half of what the full run measures (0.032 s, respond.heard.t50.shape.fast.*).
    constexpr double fullRunGap = 0.032;
    CHECK (heardLowLatency.shape.t50 - heardNormal.shape.t50 >= std::max (0.01, 0.5 * fullRunGap));

    // Normal's EQ reaches the music ahead of its computed gains (look-ahead: +0.021 s here, two
    // 512-sample steps), Low latency's after them (its filters glide after the frame: -0.011 s
    // here). Their signs, not their difference: with the computed gains identical, the two
    // leads differ by exactly the gap checked above.
    CHECK (heardNormal.lead >= 0.01);
    CHECK (heardLowLatency.lead < 0.0);
}

TEST_CASE ("Scorecard: Long-term match reaches the target further, and changes nothing when off", "[measure][scorecard][longterm]")
{
    const auto target = ms::targetBands (rate);
    const auto centres = ms::bandCentres (rate);

    // Drums and mix: Amount 100% used to end further from the target than 50%. With the
    // option it ends clearly closer than either.
    for (const auto& source : { ms::corpus::drums (rate, 8.0), ms::corpus::mix (rate, 8.0) })
    {
        const auto dry = ms::longTermBands (source, rate, 3.0);
        const auto score = [&] (const unfurl::ToneShaperParameters& p)
        { return ms::targetError (ms::longTermBands (ms::render ({ source }, rate, p)[0], rate, 3.0), target, centres, &dry); };

        unfurl::ToneShaperParameters p;
        p.amount = 0.5f;
        const auto half = score (p);
        p.amount = 1.0f;
        const auto full = score (p);
        p.longTermMatch = true;
        const auto matched = score (p);
        CHECK (matched < 0.8 * full);
        CHECK (matched < 0.85 * half);
    }

    // Every source of the corpus: with the option, Amount 100% is never further from the
    // target than 50%, and 50% never further than the unprocessed source.
    for (const auto& source : { ms::corpus::vocal (rate, 8.0), ms::corpus::drums (rate, 8.0), ms::corpus::bass (rate, 8.0),
                                ms::corpus::mix (rate, 8.0), ms::corpus::bumpedNoise (rate, 8.0, 0.1f) })
    {
        const auto dry = ms::longTermBands (source, rate, 3.0);
        unfurl::ToneShaperParameters p;
        p.longTermMatch = true;
        p.amount = 0.5f;
        const auto half = ms::targetError (ms::longTermBands (ms::render ({ source }, rate, p)[0], rate, 3.0), target, centres, &dry);
        p.amount = 1.0f;
        const auto full = ms::targetError (ms::longTermBands (ms::render ({ source }, rate, p)[0], rate, 3.0), target, centres, &dry);
        CHECK (half < ms::targetError (dry, target, centres, &dry));
        CHECK (full <= half + 0.05);
    }

    // Off is the default.
    unfurl::ToneShaperParameters defaults;
    REQUIRE_FALSE (defaults.longTermMatch);

    // Loudness independence holds with it on.
    const auto mix = ms::corpus::mix (rate, 8.0);
    {
        unfurl::ToneShaperParameters p;
        p.longTermMatch = true;
        std::vector<std::vector<double>> changes;
        for (const auto gain : { 1.0f, 0.125f, 0.015625f })
        {
            auto in = mix;
            for (auto& x : in)
                x *= gain;
            const auto before = ms::longTermBands (in, rate, 3.0);
            const auto after = ms::longTermBands (ms::render ({ in }, rate, p)[0], rate, 3.0);
            std::vector<double> change (before.size());
            for (std::size_t b = 0; b < change.size(); ++b)
                change[b] = after[b] - before[b];
            changes.push_back (change);
        }
        for (std::size_t l = 1; l < changes.size(); ++l)
            for (std::size_t b = 0; b < centres.size(); ++b)
                if (centres[b] >= 40.0f && centres[b] <= 16000.0f)
                    CHECK (std::abs (changes[l][b] - changes[0][b]) < 0.1);
    }

    // Amount 0 still nulls with it on, in every Quality mode.
    for (const auto q : { unfurl::Quality::lowLatency, unfurl::Quality::normal, unfurl::Quality::high })
    {
        unfurl::ToneShaperParameters p;
        p.quality = q;
        p.amount = 0.0f;
        p.longTermMatch = true;
        CHECK (ms::residualDb (ms::render ({ mix }, rate, p)[0], ms::corpus::mix (rate, 8.0)) < -120.0);
    }
}

TEST_CASE ("Scorecard: Full reach takes Long-term match closer to the target, and changes nothing alone", "[measure][scorecard][fullreach]")
{
    const auto target = ms::targetBands (rate);
    const auto centres = ms::bandCentres (rate);

    // With Long-term match: every source ends at least as close at Amount 100% (vocal, drums
    // and bass clearly closer), 100% is never further than 50%, and 50% never further than
    // without it.
    struct Case { ms::Signal source; double gain; };
    const Case cases[] { { ms::corpus::vocal (rate, 8.0), 0.3 }, { ms::corpus::drums (rate, 8.0), 0.8 }, { ms::corpus::bass (rate, 8.0), 2.0 },
                         { ms::corpus::mix (rate, 8.0), -0.05 }, { ms::corpus::bumpedNoise (rate, 8.0, 0.1f), -0.05 } };
    for (const auto& c : cases)
    {
        const auto dry = ms::longTermBands (c.source, rate, 3.0);
        const auto score = [&] (const unfurl::ToneShaperParameters& p)
        { return ms::targetError (ms::longTermBands (ms::render ({ c.source }, rate, p)[0], rate, 3.0), target, centres, &dry); };

        unfurl::ToneShaperParameters p;
        p.longTermMatch = true;
        p.amount = 0.5f;
        const auto half = score (p);
        p.amount = 1.0f;
        const auto full = score (p);
        p.fullReach = true;
        const auto reachFull = score (p);
        p.amount = 0.5f;
        const auto reachHalf = score (p);
        CHECK (reachFull <= full - c.gain);
        CHECK (reachFull <= reachHalf + 0.05);
        CHECK (reachHalf <= half + 0.05);
    }

    // Off is the default, and on its own (Long-term match off) it changes nothing at all.
    unfurl::ToneShaperParameters defaults;
    REQUIRE_FALSE (defaults.fullReach);
    const auto drums = ms::corpus::drums (rate, 6.0);
    for (const auto q : { unfurl::Quality::lowLatency, unfurl::Quality::normal, unfurl::Quality::high })
    {
        unfurl::ToneShaperParameters p;
        p.quality = q;
        p.amount = 1.0f;
        const auto plain = ms::render ({ drums }, rate, p)[0];
        p.fullReach = true;
        const auto alone = ms::render ({ drums }, rate, p)[0];
        REQUIRE (plain == alone);
    }

    // Loudness independence and the null at Amount 0 hold with both on.
    const auto mix = ms::corpus::mix (rate, 8.0);
    {
        unfurl::ToneShaperParameters p;
        p.longTermMatch = true;
        p.fullReach = true;
        std::vector<std::vector<double>> changes;
        for (const auto gain : { 1.0f, 0.125f, 0.015625f })
        {
            auto in = mix;
            for (auto& x : in)
                x *= gain;
            const auto before = ms::longTermBands (in, rate, 3.0);
            const auto after = ms::longTermBands (ms::render ({ in }, rate, p)[0], rate, 3.0);
            std::vector<double> change (before.size());
            for (std::size_t b = 0; b < change.size(); ++b)
                change[b] = after[b] - before[b];
            changes.push_back (change);
        }
        for (std::size_t l = 1; l < changes.size(); ++l)
            for (std::size_t b = 0; b < centres.size(); ++b)
                if (centres[b] >= 40.0f && centres[b] <= 16000.0f)
                    CHECK (std::abs (changes[l][b] - changes[0][b]) < 0.1);
    }

    for (const auto q : { unfurl::Quality::lowLatency, unfurl::Quality::normal, unfurl::Quality::high })
    {
        unfurl::ToneShaperParameters p;
        p.quality = q;
        p.amount = 0.0f;
        p.longTermMatch = true;
        p.fullReach = true;
        CHECK (ms::residualDb (ms::render ({ mix }, rate, p)[0], mix) < -120.0);
    }
}

TEST_CASE ("Scorecard: Precise takes Long-term match and Full reach closer still, and changes nothing alone", "[measure][scorecard][precise]")
{
    const auto target = ms::targetBands (rate);
    const auto centres = ms::bandCentres (rate);

    // With Long-term match and Full reach: every source ends closer at Amount 100% (drums and
    // mix by 0.3 dB or more), and 100% is never further than 50%.
    struct Case { ms::Signal source; double gain; };
    const Case cases[] { { ms::corpus::vocal (rate, 8.0), 0.2 }, { ms::corpus::drums (rate, 8.0), 0.3 }, { ms::corpus::bass (rate, 8.0), 0.2 },
                         { ms::corpus::mix (rate, 8.0), 0.3 }, { ms::corpus::bumpedNoise (rate, 8.0, 0.1f), 0.15 } };
    for (const auto& c : cases)
    {
        const auto dry = ms::longTermBands (c.source, rate, 3.0);
        const auto score = [&] (const unfurl::ToneShaperParameters& p)
        { return ms::targetError (ms::longTermBands (ms::render ({ c.source }, rate, p)[0], rate, 3.0), target, centres, &dry); };

        unfurl::ToneShaperParameters p;
        p.longTermMatch = true;
        p.fullReach = true;
        p.amount = 1.0f;
        const auto reachFull = score (p);
        p.preciseMatch = true;
        const auto fineFull = score (p);
        p.amount = 0.5f;
        const auto fineHalf = score (p);
        CHECK (fineFull <= reachFull - c.gain);
        CHECK (fineFull <= fineHalf + 0.05);
    }

    // Off is the default, and on its own (Long-term match off) it changes nothing at all.
    unfurl::ToneShaperParameters defaults;
    REQUIRE_FALSE (defaults.preciseMatch);
    const auto drums = ms::corpus::drums (rate, 6.0);
    for (const auto q : { unfurl::Quality::lowLatency, unfurl::Quality::normal, unfurl::Quality::high })
    {
        unfurl::ToneShaperParameters p;
        p.quality = q;
        p.amount = 1.0f;
        p.fullReach = true;
        const auto plain = ms::render ({ drums }, rate, p)[0];
        p.preciseMatch = true;
        const auto alone = ms::render ({ drums }, rate, p)[0];
        REQUIRE (plain == alone);
    }

    // Loudness independence and the null at Amount 0 hold with it on.
    const auto mix = ms::corpus::mix (rate, 8.0);
    {
        unfurl::ToneShaperParameters p;
        p.longTermMatch = true;
        p.fullReach = true;
        p.preciseMatch = true;
        std::vector<std::vector<double>> changes;
        for (const auto gain : { 1.0f, 0.125f, 0.015625f })
        {
            auto in = mix;
            for (auto& x : in)
                x *= gain;
            const auto before = ms::longTermBands (in, rate, 3.0);
            const auto after = ms::longTermBands (ms::render ({ in }, rate, p)[0], rate, 3.0);
            std::vector<double> change (before.size());
            for (std::size_t b = 0; b < change.size(); ++b)
                change[b] = after[b] - before[b];
            changes.push_back (change);
        }
        for (std::size_t l = 1; l < changes.size(); ++l)
            for (std::size_t b = 0; b < centres.size(); ++b)
                if (centres[b] >= 40.0f && centres[b] <= 16000.0f)
                    CHECK (std::abs (changes[l][b] - changes[0][b]) < 0.1);
    }

    for (const auto q : { unfurl::Quality::lowLatency, unfurl::Quality::normal, unfurl::Quality::high })
    {
        unfurl::ToneShaperParameters p;
        p.quality = q;
        p.amount = 0.0f;
        p.longTermMatch = true;
        p.preciseMatch = true;
        CHECK (ms::residualDb (ms::render ({ mix }, rate, p)[0], mix) < -120.0);
    }
}

TEST_CASE ("Scorecard: Band fit takes Long-term match, Full reach and Precise closer still, and changes nothing alone", "[measure][scorecard][bandfit]")
{
    const auto target = ms::targetBands (rate);
    const auto centres = ms::bandCentres (rate);

    // With Long-term match, Full reach and Precise: the corpus ends closer at Amount 100% (by
    // 1 dB or more summed over the five sources, on this shorter material), no source ends
    // more than 0.05 dB further, and 100% is never further than 50%.
    const ms::Signal sources[] { ms::corpus::vocal (rate, 8.0), ms::corpus::drums (rate, 8.0), ms::corpus::bass (rate, 8.0),
                                 ms::corpus::mix (rate, 8.0), ms::corpus::bumpedNoise (rate, 8.0, 0.1f) };
    double fineSum = 0.0, fitSum = 0.0;
    for (const auto& source : sources)
    {
        const auto dry = ms::longTermBands (source, rate, 3.0);
        const auto score = [&] (const unfurl::ToneShaperParameters& p)
        { return ms::targetError (ms::longTermBands (ms::render ({ source }, rate, p)[0], rate, 3.0), target, centres, &dry); };

        unfurl::ToneShaperParameters p;
        p.longTermMatch = p.fullReach = p.preciseMatch = true;
        p.amount = 1.0f;
        const auto fineFull = score (p);
        p.bandFit = true;
        const auto fitFull = score (p);
        p.amount = 0.5f;
        const auto fitHalf = score (p);
        CHECK (fitFull <= fineFull + 0.05);
        CHECK (fitFull <= fitHalf + 0.05);
        fineSum += fineFull;
        fitSum += fitFull;
    }
    CHECK (fitSum <= fineSum - 1.0);

    // Off is the default, and on its own (Long-term match off) it changes nothing at all.
    unfurl::ToneShaperParameters defaults;
    REQUIRE_FALSE (defaults.bandFit);
    const auto drums = ms::corpus::drums (rate, 6.0);
    for (const auto q : { unfurl::Quality::lowLatency, unfurl::Quality::normal, unfurl::Quality::high })
    {
        unfurl::ToneShaperParameters p;
        p.quality = q;
        p.amount = 1.0f;
        p.fullReach = p.preciseMatch = true;
        const auto plain = ms::render ({ drums }, rate, p)[0];
        p.bandFit = true;
        const auto alone = ms::render ({ drums }, rate, p)[0];
        REQUIRE (plain == alone);
    }

    // Loudness independence and the null at Amount 0 hold with it on.
    const auto mix = ms::corpus::mix (rate, 8.0);
    {
        unfurl::ToneShaperParameters p;
        p.longTermMatch = p.fullReach = p.preciseMatch = p.bandFit = true;
        std::vector<std::vector<double>> changes;
        for (const auto gain : { 1.0f, 0.125f, 0.015625f })
        {
            auto in = mix;
            for (auto& x : in)
                x *= gain;
            const auto before = ms::longTermBands (in, rate, 3.0);
            const auto after = ms::longTermBands (ms::render ({ in }, rate, p)[0], rate, 3.0);
            std::vector<double> change (before.size());
            for (std::size_t b = 0; b < change.size(); ++b)
                change[b] = after[b] - before[b];
            changes.push_back (change);
        }
        for (std::size_t l = 1; l < changes.size(); ++l)
            for (std::size_t b = 0; b < centres.size(); ++b)
                if (centres[b] >= 40.0f && centres[b] <= 16000.0f)
                    CHECK (std::abs (changes[l][b] - changes[0][b]) < 0.1);
    }

    for (const auto q : { unfurl::Quality::lowLatency, unfurl::Quality::normal, unfurl::Quality::high })
    {
        unfurl::ToneShaperParameters p;
        p.quality = q;
        p.amount = 0.0f;
        p.longTermMatch = p.fullReach = p.preciseMatch = p.bandFit = true;
        CHECK (ms::residualDb (ms::render ({ mix }, rate, p)[0], mix) < -120.0);
    }
}

TEST_CASE ("Scorecard: a target profile steers a source towards its own curve; Universal is the default", "[measure][scorecard][profile]")
{
    const auto centres = ms::bandCentres (rate);

    // The vocal, chosen as Vocal, ends closer to the Vocal curve than the same vocal through
    // Universal does, at Amount 50% and 100%.
    {
        const auto source = ms::corpus::vocal (rate, 8.0);
        const auto own = ms::targetBands (rate, {}, unfurl::TargetProfile::vocal);
        const auto dry = ms::longTermBands (source, rate, 3.0);
        const auto score = [&] (const unfurl::ToneShaperParameters& p)
        { return ms::targetError (ms::longTermBands (ms::render ({ source }, rate, p)[0], rate, 3.0), own, centres, &dry); };

        for (const auto amount : { 0.5f, 1.0f })
        {
            unfurl::ToneShaperParameters p;
            p.amount = amount;
            const auto universal = score (p);
            p.profile = unfurl::TargetProfile::vocal;
            const auto vocal = score (p);
            CHECK (vocal < universal - 0.5);
            CHECK (vocal < ms::targetError (dry, own, centres, &dry));
        }
    }

    // Every profile moves a broadband source (drums) towards its own curve.
    {
        const auto source = ms::corpus::drums (rate, 8.0);
        const auto dry = ms::longTermBands (source, rate, 3.0);
        for (const auto profile : { unfurl::TargetProfile::vocal, unfurl::TargetProfile::bass, unfurl::TargetProfile::drums,
                                    unfurl::TargetProfile::mix })
        {
            const auto own = ms::targetBands (rate, {}, profile);
            unfurl::ToneShaperParameters p;
            p.amount = 1.0f;
            const auto universal = ms::targetError (ms::longTermBands (ms::render ({ source }, rate, p)[0], rate, 3.0), own, centres, &dry);
            p.profile = profile;
            const auto chosen = ms::targetError (ms::longTermBands (ms::render ({ source }, rate, p)[0], rate, 3.0), own, centres, &dry);
            CHECK (chosen < universal - 0.5);
        }
    }

    // At a new instance's settings (Steady, the four long-term options and Clean), Amount
    // 100%, the vocal, the bass and the mix end at least 1 dB closer to their own curves
    // through their own profiles (Full mix for the mix) than through Universal (scorecard
    // row 16).
    for (const auto profile : { unfurl::TargetProfile::vocal, unfurl::TargetProfile::bass, unfurl::TargetProfile::mix })
    {
        const auto source = profile == unfurl::TargetProfile::vocal ? ms::corpus::vocal (rate, 20.0)
                            : profile == unfurl::TargetProfile::bass ? ms::corpus::bass (rate, 20.0)
                                                                     : ms::corpus::mix (rate, 20.0);
        const auto own = ms::targetBands (rate, {}, profile);
        const auto dry = ms::longTermBands (source, rate, 5.0);
        const auto score = [&] (const unfurl::ToneShaperParameters& p)
        { return ms::targetError (ms::longTermBands (ms::render ({ source }, rate, p)[0], rate, 5.0), own, centres, &dry); };

        unfurl::ToneShaperParameters p;
        p.amount = 1.0f;
        p.steadyLevel = true;
        p.longTermMatch = p.fullReach = p.preciseMatch = p.bandFit = true;
        p.clean = true;
        const auto universal = score (p);
        p.profile = profile;
        const auto chosen = score (p);
        INFO ("profile " << static_cast<int> (profile) << ": " << universal << " dB through Universal, " << chosen << " through its own");
        CHECK (chosen < universal - 1.0);
    }

    // Universal is the default, and the target every earlier session used.
    unfurl::ToneShaperParameters defaults;
    REQUIRE (defaults.profile == unfurl::TargetProfile::universal);
    REQUIRE (ms::targetBands (rate) == ms::targetBands (rate, {}, unfurl::TargetProfile::universal));
}

TEST_CASE ("Scorecard: a captured reference pulls another source towards it; Captured without a curve is Universal", "[measure][scorecard][capture]")
{
    const auto centres = ms::bandCentres (rate);
    const auto reference = ms::corpus::mix (rate, 8.0);
    const auto source = ms::corpus::drums (rate, 8.0);
    const auto curve = ms::captureCurve (reference, rate);
    REQUIRE (curve.size() == 32);

    const auto referenceBands = ms::longTermBands (reference, rate, 3.0);
    const auto dry = ms::longTermBands (source, rate, 3.0);
    const auto before = ms::targetError (dry, referenceBands, centres, &dry);
    const auto score = [&] (const unfurl::ToneShaperParameters& p)
    { return ms::targetError (ms::longTermBands (ms::render ({ source }, rate, p, 256, true, {}, curve)[0], rate, 3.0), referenceBands, centres, &dry); };

    unfurl::ToneShaperParameters p;
    p.amount = 1.0f;
    p.profile = unfurl::TargetProfile::captured;
    CHECK (score (p) < 0.8 * before);
    p.longTermMatch = true;
    p.fullReach = true;
    CHECK (score (p) < 0.4 * before);

    // No curve captured: the Captured profile plays exactly as Universal.
    unfurl::ToneShaperParameters universal;
    auto captured = universal;
    captured.profile = unfurl::TargetProfile::captured;
    CHECK (ms::render ({ source }, rate, universal) == ms::render ({ source }, rate, captured));
}

TEST_CASE ("Scorecard: Capture from a file learns the same curve as Capture from the same audio played through", "[measure][scorecard][capture][file]")
{
    for (const auto& reference : { ms::corpus::mix (rate, 6.0), ms::corpus::vocal (rate, 6.0), ms::corpus::bass (rate, 6.0) })
    {
        const auto played = ms::captureCurve (reference, rate);
        const auto fromFile = ms::captureFileCurve (reference, rate);
        REQUIRE (played.size() == 32);
        REQUIRE (fromFile.size() == played.size());
        for (std::size_t i = 0; i < played.size(); ++i)
            CHECK (fromFile[i].db == played[i].db);
    }
}

namespace
{
    void writeWav (const std::string& path, const std::vector<std::vector<float>>& channels, bool asFloat, int sampleRate)
    {
        const auto frames = channels[0].size();
        const auto chans = static_cast<std::uint32_t> (channels.size());
        const std::uint32_t bits = asFloat ? 32 : 16, frameBytes = chans * bits / 8;
        const auto dataBytes = static_cast<std::uint32_t> (frames * frameBytes);
        std::ofstream f (path, std::ios::binary);
        const auto u16 = [&] (std::uint32_t v) { f.put (static_cast<char> (v & 0xff)); f.put (static_cast<char> ((v >> 8) & 0xff)); };
        const auto u32 = [&] (std::uint32_t v) { u16 (v & 0xffff); u16 (v >> 16); };
        f.write ("RIFF", 4); u32 (36 + 8 + dataBytes + 1); f.write ("WAVE", 4);
        f.write ("LIST", 4); u32 (1); f.put ('x'); f.put (0); // an odd-sized chunk to skip, padded
        f.write ("fmt ", 4); u32 (16); u16 (asFloat ? 3 : 1); u16 (chans); u32 (static_cast<std::uint32_t> (sampleRate));
        u32 (static_cast<std::uint32_t> (sampleRate) * frameBytes); u16 (frameBytes); u16 (bits);
        f.write ("data", 4); u32 (dataBytes);
        for (std::size_t i = 0; i < frames; ++i)
            for (const auto& ch : channels)
            {
                if (asFloat)
                {
                    std::uint32_t word;
                    std::memcpy (&word, &ch[i], sizeof word);
                    u32 (word);
                }
                else
                    u16 (static_cast<std::uint32_t> (static_cast<std::uint16_t> (static_cast<std::int16_t> (std::lround (ch[i] * 32768.0f)))));
            }
    }
}

TEST_CASE ("The WAV reader reads 16-bit and float files and mixes channels to mono", "[measure]")
{
    const auto dir = std::filesystem::temp_directory_path();
    const auto pcmPath = (dir / "unfurl_measure_pcm16.wav").string();
    const auto floatPath = (dir / "unfurl_measure_float.wav").string();

    writeWav (pcmPath, { { 0.5f, -0.25f, 0.0f }, { 0.0f, 0.25f, -1.0f } }, false, 44100);
    double sr = 0.0;
    const auto pcm = ms::readWavMono (pcmPath, sr);
    CHECK (sr == 44100.0);
    REQUIRE (pcm.size() == 3);
    CHECK_THAT (pcm[0], WithinAbs (0.25, 1.0e-4));
    CHECK_THAT (pcm[1], WithinAbs (0.0, 1.0e-4));
    CHECK_THAT (pcm[2], WithinAbs (-0.5, 1.0e-4));

    writeWav (floatPath, { { 0.1234f, -0.75f } }, true, 48000);
    const auto flt = ms::readWavMono (floatPath, sr);
    CHECK (sr == 48000.0);
    REQUIRE (flt.size() == 2);
    CHECK (flt[0] == 0.1234f);
    CHECK (flt[1] == -0.75f);

    CHECK (ms::readWavMono ((dir / "unfurl_measure_missing.wav").string(), sr).empty());
    std::filesystem::remove (pcmPath);
    std::filesystem::remove (floatPath);
}

TEST_CASE ("The WAV writer writes what the reader reads, to the bit", "[measure]")
{
    const auto path = (std::filesystem::temp_directory_path() / "unfurl_measure_written.wav").string();
    const ms::Signal written { 0.0f, 1.0e-30f, -0.333333f, 0.999f, -1.0f, 0.5f };

    REQUIRE (ms::writeWavMono (path, written, 48000.0));
    double sr = 0.0;
    CHECK (ms::readWavMono (path, sr) == written);
    CHECK (sr == 48000.0);
    std::filesystem::remove (path);
}

TEST_CASE ("The perceptual renders start from the defaults old sessions play with", "[measure]")
{
    const auto settings = ms::renderSettings();
    REQUIRE (settings.size() >= 3);
    CHECK (settings[0].id == "default");

    const unfurl::ToneShaperParameters plain;
    const auto& p = settings[0].parameters;
    CHECK (p.amount == plain.amount);
    CHECK (p.quality == plain.quality);
    CHECK (p.speed == plain.speed);
    CHECK (p.phase == plain.phase);
    CHECK (! p.steadyLevel);
    CHECK (! p.longTermMatch);
    CHECK (! p.clean);
    CHECK (p.squashDb == 0.0f);
    CHECK (p.colour == 0.0f);

    // A new instance's settings are rendered too, as the scorecard describes them.
    const auto fresh = std::find_if (settings.begin(), settings.end(), [] (const auto& s) { return s.id == "newinstance"; });
    REQUIRE (fresh != settings.end());
    CHECK (fresh->parameters.steadyLevel);
    CHECK (fresh->parameters.longTermMatch);
    CHECK (fresh->parameters.fullReach);
    CHECK (fresh->parameters.preciseMatch);
    CHECK (fresh->parameters.bandFit);
    CHECK (fresh->parameters.clean);

    // Fast is rendered as old sessions, a new instance and a new instance nudged slower play it.
    const auto find = [&] (const char* id)
    {
        const auto it = std::find_if (settings.begin(), settings.end(), [id] (const auto& s) { return s.id == id; });
        REQUIRE (it != settings.end());
        return it->parameters;
    };
    const auto fastNew = find ("fastnewinstance");
    CHECK (fastNew.speed == unfurl::Speed::fast);
    CHECK (fastNew.steadyLevel);
    CHECK (fastNew.longTermMatch);
    CHECK (fastNew.clean);
    CHECK (fastNew.speedFine == 0.0f);

    const auto fastFine = find ("fastfine");
    CHECK (fastFine.speed == unfurl::Speed::fast);
    CHECK (fastFine.longTermMatch);
    CHECK (fastFine.speedFine < 0.0f);
    const auto times = unfurl::analysisTimes (fastFine.speed, fastFine.speedFine);
    const auto medium = unfurl::analysisTimes (unfurl::Speed::medium, 0.0f);
    CHECK (times.releaseSeconds > unfurl::analysisTimes (unfurl::Speed::fast, 0.0f).releaseSeconds);
    CHECK (times.releaseSeconds < medium.releaseSeconds);

    const auto fastSteady = find ("faststeady");
    CHECK (fastSteady.speed == unfurl::Speed::fast);
    CHECK (fastSteady.steadyLevel);
    CHECK (! fastSteady.longTermMatch);
}

TEST_CASE ("The real recordings are present, 12 s at 48 kHz and not silent", "[measure]")
{
    for (const char* name : { "real_vocal.wav", "real_drums.wav", "real_bass.wav", "real_mix.wav" })
    {
        double sr = 0.0;
        const auto s = ms::readWavMono (ms::realCorpusDirectory() + "/" + name, sr);
        INFO (name);
        CHECK (sr == rate);
        CHECK (s.size() == static_cast<std::size_t> (12.0 * rate));
        float peak = 0.0f;
        for (const auto x : s)
            peak = std::max (peak, std::abs (x));
        CHECK (peak > 0.5f);
    }
}

TEST_CASE ("Scorecard: on real recordings, processing moves towards the target and the long-term options further", "[measure][scorecard][real]")
{
    const auto centres = ms::bandCentres (rate);
    const auto target = ms::targetBands (rate);

    for (const char* name : { "real_mix.wav", "real_drums.wav" })
    {
        double sr = 0.0;
        const auto excerpt = ms::readWavMono (ms::realCorpusDirectory() + "/" + name, sr);
        REQUIRE (! excerpt.empty());
        auto looped = excerpt;
        looped.insert (looped.end(), excerpt.begin(), excerpt.end());
        const auto skip = static_cast<double> (excerpt.size()) / rate;

        const auto dryBands = ms::longTermBands (looped, rate, skip);
        const auto score = [&] (const unfurl::ToneShaperParameters& p)
        { return ms::targetError (ms::longTermBands (ms::render ({ looped }, rate, p)[0], rate, skip), target, centres, &dryBands); };

        unfurl::ToneShaperParameters p;
        p.amount = 1.0f;
        const auto dry = ms::targetError (dryBands, target, centres, &dryBands);
        const auto full = score (p);
        p.longTermMatch = p.fullReach = p.preciseMatch = p.bandFit = true;
        const auto all = score (p);
        INFO (name << ": " << dry << " dB unprocessed, " << full << " at Amount 100%, " << all << " with the long-term options");
        CHECK (full < 0.65 * dry);
        CHECK (all < 0.25 * dry);
        CHECK (all < full);
    }
}

TEST_CASE ("Scorecard: the real master starts nearer the Full mix curve than Universal, and Full mix takes it nearer still", "[measure][scorecard][real][profile]")
{
    const auto centres = ms::bandCentres (rate);
    const auto universal = ms::targetBands (rate);
    const auto mix = ms::targetBands (rate, {}, unfurl::TargetProfile::mix);

    double sr = 0.0;
    const auto excerpt = ms::readWavMono (ms::realCorpusDirectory() + "/real_mix.wav", sr);
    REQUIRE (! excerpt.empty());
    auto looped = excerpt;
    looped.insert (looped.end(), excerpt.begin(), excerpt.end());
    const auto skip = static_cast<double> (excerpt.size()) / rate;
    const auto dryBands = ms::longTermBands (looped, rate, skip);

    // A released master is nearer the published mean spectrum of released music than the
    // Universal curve (3.34 against 5.30 dB in tools/measure): this guards the Full mix
    // curve's sign and units.
    const auto fromUniversal = ms::targetError (dryBands, universal, centres, &dryBands);
    const auto fromMix = ms::targetError (dryBands, mix, centres, &dryBands);
    INFO ("unprocessed: " << fromUniversal << " dB from Universal, " << fromMix << " from Full mix");
    CHECK (fromMix < fromUniversal - 1.0);

    // At a new instance's settings, Amount 100%, Full mix takes it nearer the Full mix curve
    // than it started (0.36 against 3.34 dB in tools/measure), and at least 1 dB nearer than
    // Universal does (scorecard row 16).
    const auto score = [&] (const unfurl::ToneShaperParameters& p)
    { return ms::targetError (ms::longTermBands (ms::render ({ looped }, rate, p)[0], rate, skip), mix, centres, &dryBands); };
    unfurl::ToneShaperParameters p;
    p.amount = 1.0f;
    p.steadyLevel = true;
    p.longTermMatch = p.fullReach = p.preciseMatch = p.bandFit = true;
    p.clean = true;
    const auto viaUniversal = score (p);
    p.profile = unfurl::TargetProfile::mix;
    const auto viaMix = score (p);
    INFO ("against Full mix: " << fromMix << " dB unprocessed, " << viaUniversal << " through Universal, " << viaMix << " through Full mix");
    CHECK (viaMix < fromMix);
    CHECK (viaMix < viaUniversal - 1.0);
}
