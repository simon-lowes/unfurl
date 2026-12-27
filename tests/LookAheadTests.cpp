#include "CompareCore.h"
#include "MeasureCore.h"
#include "TestHelpers.h"

#include <unfurl/AdaptiveCore.h>
#include <unfurl/Biquad.h>
#include <unfurl/Decibels.h>
#include <unfurl/ToneShaper.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <vector>

using Catch::Matchers::WithinAbs;

namespace
{
    namespace ms = unfurl::measure;
    constexpr double rate = 48000.0;
    constexpr auto lookAheadFrames = unfurl::AdaptiveCore::lookAheadFrames;

    std::vector<float> hannOf (std::size_t size)
    {
        std::vector<float> hann (size);
        for (std::size_t i = 0; i < size; ++i)
            hann[i] = static_cast<float> (0.5 - 0.5 * std::cos (2.0 * testing::pi * static_cast<double> (i) / static_cast<double> (size)));
        return hann;
    }

    /** A spectrum that keeps changing (as LowLatencyTests feeds a core): noise on a tilt, its
        level swinging slowly, bins 0 to N/2 interleaved re/im. */
    void nextSpectrum (std::vector<float>& spectrum, unsigned& seed, int frame)
    {
        for (std::size_t k = 0; k < spectrum.size(); ++k)
        {
            seed = seed * 1664525u + 1013904223u;
            const auto tilt = 1.0f / (1.0f + static_cast<float> (k / 2));
            spectrum[k] = tilt * (static_cast<float> (seed >> 8) / 16777216.0f - 0.5f) * (1.0f + 0.8f * std::sin (0.05f * static_cast<float> (frame)));
        }
    }

    /** The per-bin gains (dB) the band layout draws through the given band gains. */
    std::vector<float> binGainsFor (const unfurl::AdaptiveCore& core, const std::vector<float>& bandDb)
    {
        std::vector<float> bins (core.layout().numBins());
        core.layout().bandGainsToBinGains (bandDb.data(), bins.data());
        return bins;
    }

    unfurl::ToneShaperParameters params (unfurl::Quality quality, unfurl::Phase phase, bool clean)
    {
        unfurl::ToneShaperParameters p;
        p.quality = quality;
        p.phase = phase;
        p.clean = clean;
        return p;
    }

    /** What a click adds to the processed output, from 0.2 s before it to 0.2 s after (as
        PhaseTests reads it): pink noise with a 1 kHz bump, the click 20 dB under the noise's
        peaks, Amount 100%, Speed Slow. */
    ms::ImpulseFigures clickResponse (unfurl::ToneShaperParameters p)
    {
        auto noise = testing::pinkNoise (static_cast<std::size_t> (rate * 4), 7, 0.1f);
        unfurl::Biquad bump;
        bump.setCoefficients (unfurl::Biquad::peak (rate, 1000.0, 1.4, 6.0));
        bump.process (noise.data(), noise.size());
        auto clicked = noise;
        const auto at = static_cast<std::size_t> (3.0 * rate);
        clicked[at] += 0.1f;

        p.amount = 1.0f;
        p.speed = unfurl::Speed::slow;
        const auto a = ms::render ({ noise }, rate, p)[0];
        const auto b = ms::render ({ clicked }, rate, p)[0];

        const auto from = at - static_cast<std::size_t> (0.2 * rate);
        const auto to = at + static_cast<std::size_t> (0.2 * rate);
        ms::Signal h (to - from);
        for (std::size_t i = from; i < to; ++i)
            h[i - from] = b[i] - a[i];
        return ms::impulseFigures (h, at - from, rate);
    }
}

TEST_CASE ("With Look-ahead off the core applies the band gains of four updates earlier; on, the latest", "[lookahead][core]")
{
    // Look-ahead changes only which band gains the per-bin gains are drawn from: what the core
    // works out is the same, update for update, and with it off the per-bin gains are the
    // band gains worked out lookAheadFrames updates earlier (0 dB for the first ones).
    STATIC_REQUIRE (lookAheadFrames == 4);
    const std::size_t fft = 1024;
    const auto hann = hannOf (fft);

    const auto longTerm = GENERATE (false, true);
    CAPTURE (longTerm);

    unfurl::AdaptiveCore on, off;
    for (auto* c : { &on, &off })
    {
        c->prepare (rate, fft, {}, hann.data());
        c->setSquash (6.0f, 0.5f);
        c->setLongTermMatch (longTerm);
        c->setFullReach (longTerm);
        c->setBandFit (longTerm);
    }
    REQUIRE (on.isLookAhead());
    off.setLookAhead (false);
    REQUIRE_FALSE (off.isLookAhead());

    const std::vector<float> flat (on.layout().numBands(), 0.0f);
    std::vector<float> spectrum (fft + 2);
    unsigned seed = 1;

    // Twice: from prepare(), then from reset(), which starts the earlier gains at 0 dB again.
    for (const auto afterReset : { false, true })
    {
        CAPTURE (afterReset);
        if (afterReset)
        {
            on.reset();
            off.reset();
        }

        std::vector<std::vector<float>> worked;
        for (int frame = 0; frame < 40; ++frame)
        {
            nextSpectrum (spectrum, seed, frame);
            for (auto* c : { &on, &off })
            {
                c->beginFrame();
                c->addSpectrum (spectrum.data(), 1.0f);
            }

            {
                testing::AllocationCounter counter;
                on.update();
                off.update();
                REQUIRE (counter.count() == 0);
            }

            CAPTURE (frame);
            REQUIRE (off.bandGainsDb() == on.bandGainsDb());
            worked.push_back (on.bandGainsDb());

            const auto k = worked.size() - 1;
            const auto& earlier = k >= lookAheadFrames ? worked[k - lookAheadFrames] : flat;
            REQUIRE (off.appliedBandGainsDb() == earlier);
            REQUIRE (off.binGainsInDb() == binGainsFor (off, earlier));
            REQUIRE (on.appliedBandGainsDb() == on.bandGainsDb());
            REQUIRE (on.binGainsInDb() == binGainsFor (on, on.bandGainsDb()));
            for (std::size_t b = 0; b < off.binGains().size(); ++b)
                REQUIRE (off.binGains()[b] == unfurl::dbToGain (off.binGainsInDb()[b]));
        }

        // The gains move from update to update, so the checks above could fail.
        REQUIRE_FALSE (worked[39] == worked[39 - lookAheadFrames]);
        REQUIRE_FALSE (worked[lookAheadFrames] == flat);
    }
}

TEST_CASE ("Look-ahead switches at any update: off gives the gains of four updates earlier at once, on the latest", "[lookahead][core]")
{
    const std::size_t fft = 1024;
    const auto hann = hannOf (fft);
    unfurl::AdaptiveCore core, reference;
    for (auto* c : { &core, &reference })
        c->prepare (rate, fft, {}, hann.data());

    std::vector<float> spectrum (fft + 2);
    unsigned seed = 5;
    std::vector<std::vector<float>> worked;

    for (int frame = 0; frame < 40; ++frame)
    {
        // Off from update 9, on again from 17, off from 26 (each switch between updates).
        const auto ahead = ! ((frame >= 9 && frame < 17) || frame >= 26);
        core.setLookAhead (ahead);

        nextSpectrum (spectrum, seed, frame);
        for (auto* c : { &core, &reference })
        {
            c->beginFrame();
            c->addSpectrum (spectrum.data(), 1.0f);
            c->update();
        }

        CAPTURE (frame, ahead);
        REQUIRE (core.bandGainsDb() == reference.bandGainsDb());
        worked.push_back (reference.bandGainsDb());
        const auto k = worked.size() - 1;
        REQUIRE (core.appliedBandGainsDb() == (ahead ? worked[k] : worked[k - lookAheadFrames]));
        REQUIRE (core.binGainsInDb() == binGainsFor (core, core.appliedBandGainsDb()));
    }
}

TEST_CASE ("With Look-ahead off a stereo-linked pair applies the linked gains of four updates earlier", "[lookahead][core][stereo]")
{
    // AdaptiveCore::link() moves the band gains between updateBands() and updateBins(), so the
    // gains kept for later are the linked ones, as the ones applied at once are with it on.
    const std::size_t fft = 1024;
    const auto hann = hannOf (fft);
    unfurl::AdaptiveCore onLeft, onRight, offLeft, offRight;
    for (auto* c : { &onLeft, &onRight, &offLeft, &offRight })
        c->prepare (rate, fft, {}, hann.data());
    offLeft.setLookAhead (false);
    offRight.setLookAhead (false);

    std::vector<float> left (fft + 2), right (fft + 2);
    unsigned seedLeft = 3, seedRight = 4;
    std::vector<std::vector<float>> linkedLeft, linkedRight;

    for (int frame = 0; frame < 30; ++frame)
    {
        nextSpectrum (left, seedLeft, frame);
        nextSpectrum (right, seedRight, frame + 17);
        for (auto [l, r] : { std::pair { &onLeft, &onRight }, std::pair { &offLeft, &offRight } })
        {
            l->beginFrame();
            l->addSpectrum (left.data(), 1.0f);
            r->beginFrame();
            r->addSpectrum (right.data(), 1.0f);
            l->updateBands();
            r->updateBands();
            unfurl::AdaptiveCore::link (*l, *r, 0.6f);
            l->updateBins();
            r->updateBins();
        }

        CAPTURE (frame);
        REQUIRE (offLeft.bandGainsDb() == onLeft.bandGainsDb());
        REQUIRE (offRight.bandGainsDb() == onRight.bandGainsDb());
        linkedLeft.push_back (onLeft.bandGainsDb());
        linkedRight.push_back (onRight.bandGainsDb());
        if (linkedLeft.size() > lookAheadFrames)
        {
            const auto k = linkedLeft.size() - 1 - lookAheadFrames;
            REQUIRE (offLeft.appliedBandGainsDb() == linkedLeft[k]);
            REQUIRE (offRight.appliedBandGainsDb() == linkedRight[k]);
        }
    }

    // The link really moved them: the two sides' gains differ less than unlinked ones would.
    REQUIRE_FALSE (linkedLeft.back() == linkedRight.back());
}

TEST_CASE ("Look-ahead is on by default, reaches Normal's and High's cores, and Low latency ignores it", "[lookahead]")
{
    REQUIRE (unfurl::ToneShaperParameters {}.lookAhead);
    REQUIRE (unfurl::AdaptiveCore {}.isLookAhead());

    for (const auto quality : { unfurl::Quality::lowLatency, unfurl::Quality::normal, unfurl::Quality::high })
    {
        unfurl::ToneShaper shaper;
        shaper.prepare (rate, 256, 2);
        auto p = params (quality, unfurl::Phase::linear, false);
        p.lookAhead = false;
        shaper.setParameters (p);
        CAPTURE (static_cast<int> (quality));
        REQUIRE (shaper.activePath().core().isLookAhead() == (quality == unfurl::Quality::lowLatency));
        // The latency doesn't change.
        REQUIRE (shaper.latencySamples() == unfurl::ToneShaper::latencyFor (quality, rate));
    }

    // Low latency renders the same to the sample with it off, in both phases and with Clean
    // (which it ignores too).
    const auto input = ms::corpus::mix (rate, 4.0);
    for (const auto phase : { unfurl::Phase::linear, unfurl::Phase::minimum })
        for (const auto clean : { false, true })
        {
            auto p = params (unfurl::Quality::lowLatency, phase, clean);
            p.amount = 1.0f;
            p.speed = unfurl::Speed::fast;
            const auto on = ms::render ({ input }, rate, p)[0];
            p.lookAhead = false;
            REQUIRE (ms::render ({ input }, rate, p)[0] == on);
        }
}

TEST_CASE ("With Look-ahead off, as heard, the EQ the music gets doesn't move before a change reaches it", "[lookahead][measure][respond]")
{
    // Two sidechain keys, the same until a change and then not (heardEarlyChangeDb()). With
    // Look-ahead off every click before the change is shaped by gains worked out from audio
    // before it, so the two read the same to the bit; on, a frame's gains reach back over the
    // frame, so the EQ the music gets starts to move ahead of the change.
    const auto quality = GENERATE (unfurl::Quality::normal, unfurl::Quality::high);
    const auto clean = GENERATE (false, true);
    auto p = params (quality, unfurl::Phase::linear, clean);
    p.speed = unfurl::Speed::fast;

    const auto ahead = ms::heardEarlyChangeDb (p, rate, 512);
    p.lookAhead = false;
    const auto behind = ms::heardEarlyChangeDb (p, rate, 512);
    p.phase = unfurl::Phase::minimum;
    const auto behindMinimum = ms::heardEarlyChangeDb (p, rate, 512);

    INFO ((quality == unfurl::Quality::high ? "High" : "Normal") << (clean ? ", Clean" : "") << ": on " << ahead << " dB, off " << behind << " dB");
    REQUIRE (behind == 0.0);
    REQUIRE (behindMinimum == 0.0);
    // With a click every 512 samples, 0.09 dB the least (Normal with Clean) and 0.84 dB the
    // most (High); every 256 (the full measurement) 0.28 and 1.10 dB.
    REQUIRE (ahead > 0.05);
}

TEST_CASE ("The early-change probe refuses what the as-heard probe refuses, before rendering", "[lookahead][measure]")
{
    unfurl::ToneShaperParameters p;
    p.speed = unfurl::Speed::fast;
    using Catch::Matchers::MessageMatches;
    using Catch::Matchers::StartsWith;
    CHECK_THROWS_MATCHES (ms::heardEarlyChangeDb (p, rate, 3000), std::invalid_argument,
                          MessageMatches (StartsWith ("heardEarlyChangeDb: the step must divide")));
    CHECK_THROWS_MATCHES (ms::heardEarlyChangeDb (p, rate, 0), std::invalid_argument,
                          MessageMatches (StartsWith ("heardEarlyChangeDb: the step must divide")));
    for (const auto refuse : { 0, 1, 2, 3 })
    {
        auto q = p;
        if (refuse == 0) q.colour = 0.2f;
        if (refuse == 1) q.autoGain = true;
        if (refuse == 2) q.delta = true;
        if (refuse == 3) q.mix = 0.5f;
        CAPTURE (refuse);
        CHECK_THROWS_MATCHES (ms::heardEarlyChangeDb (q, rate, 512), std::invalid_argument,
                              MessageMatches (StartsWith ("heardEarlyChangeDb: Colour, auto-gain, Delta")));
    }
}

TEST_CASE ("With Look-ahead off and Phase Minimum, nothing reaches the music ahead of a click", "[lookahead][phase]")
{
    // On, a frame's gains move because the frame holds the click, and that reaches the whole
    // frame, the audio before the click too; off, the gains a frame gets were worked out before
    // it began. What is left is the filter itself: in the standard frame its response wraps
    // around the frame a little; with Clean, the zero-padded frame keeps it whole, so nothing
    // but rounding arrives early.
    const auto quality = GENERATE (unfurl::Quality::normal, unfurl::Quality::high);
    const auto clean = GENERATE (false, true);
    auto p = params (quality, unfurl::Phase::minimum, clean);

    const auto on = clickResponse (p);
    p.lookAhead = false;
    const auto off = clickResponse (p);

    INFO ((quality == unfurl::Quality::high ? "High" : "Normal") << (clean ? ", Clean" : "") << ": pre-ringing on " << on.preRingEnergyDb
          << " dB, off " << off.preRingEnergyDb << " dB");
    REQUIRE (off.preRingMs == 0.0);
    REQUIRE (off.preRingEnergyDb <= on.preRingEnergyDb - 3.0);
    REQUIRE (off.preRingEnergyDb <= (clean ? -100.0 : -60.0));

    // Linear phase still rings before a click either way: that is the filter's own symmetric
    // response, not the gains.
    auto linear = params (quality, unfurl::Phase::linear, clean);
    linear.lookAhead = false;
    REQUIRE (clickResponse (linear).preRingEnergyDb > -40.0);
}

TEST_CASE ("With Look-ahead off, as heard, the EQ follows a change one frame later and no longer ahead of the analysis", "[lookahead][measure][respond]")
{
    // Every gain the music gets arrives exactly one frame (the FFT size) later, so the heard
    // times move by that, within a grid step; the computed gains don't move, so the lead (their
    // t50 less the heard one) turns from positive to negative.
    const auto quality = GENERATE (unfurl::Quality::normal, unfurl::Quality::high);
    auto p = params (quality, unfurl::Phase::linear, false);
    p.speed = unfurl::Speed::fast;
    constexpr std::size_t step = 512;

    const auto on = ms::heardResponsiveness (p, rate, 4.0, 4, step);
    p.lookAhead = false;
    const auto off = ms::heardResponsiveness (p, rate, 4.0, 4, step);

    const auto frame = static_cast<double> (unfurl::ToneShaper::fftSizeFor (quality, rate)) / rate;
    const auto grid = static_cast<double> (step) / rate;
    INFO ("t50 on " << on.gains.t50 << " s, off " << off.gains.t50 << " s; shape on " << on.shape.t50 << " s, off " << off.shape.t50
          << " s; lead on " << on.lead << " s, off " << off.lead << " s");
    CHECK (on.lead > 0.0);
    CHECK (off.lead < 0.0);
    CHECK_THAT (off.gains.t50 - on.gains.t50, WithinAbs (frame, grid + 1.0e-9));
    CHECK_THAT (off.shape.t50 - on.shape.t50, WithinAbs (frame, grid + 1.0e-9));
    CHECK_THAT (off.lead - on.lead, WithinAbs (-frame, grid + 1.0e-9));
    // The same switches, the same change: only when it arrives differs.
    CHECK_THAT (off.shape.changeDb, WithinAbs (on.shape.changeDb, 0.05));
}

TEST_CASE ("At Amount 0, Look-ahead off renders what on does, at the same latency", "[lookahead][latency]")
{
    const auto quality = GENERATE (unfurl::Quality::normal, unfurl::Quality::high);
    const auto phase = GENERATE (unfurl::Phase::linear, unfurl::Phase::minimum);
    const auto clean = GENERATE (false, true);
    const auto input = ms::corpus::mix (rate, 4.0);

    auto p = params (quality, phase, clean);
    p.amount = 0.0f;
    const auto on = ms::render ({ input }, rate, p)[0];
    p.lookAhead = false;
    const auto off = ms::render ({ input }, rate, p)[0];

    // With no gain worked out, the gains of four hops earlier are no gain too.
    REQUIRE (off == on);
    REQUIRE (ms::residualDb (off, input) < -120.0);

    // The latency reported is the same, and so is the delay measured, at Amount 50% too, where
    // the gains move.
    unfurl::ToneShaper shaper;
    shaper.prepare (rate, 256, 1);
    shaper.setParameters (p);
    const auto reported = shaper.latencySamples();
    p.lookAhead = true;
    shaper.setParameters (p);
    REQUIRE (shaper.latencySamples() == reported);
    REQUIRE (reported == unfurl::ToneShaper::latencyFor (quality, rate));

    p.lookAhead = false;
    p.amount = 0.5f;
    const auto raw = ms::render ({ input }, rate, p, 256, false)[0];
    REQUIRE (unfurl::compare::findLag (input, raw, static_cast<long> (rate / 2)) == reported);
}

TEST_CASE ("Switching Look-ahead while running neither allocates nor upsets the output", "[lookahead][realtime]")
{
    const auto quality = GENERATE (unfurl::Quality::normal, unfurl::Quality::high);
    const auto phase = GENERATE (unfurl::Phase::linear, unfurl::Phase::minimum);
    const auto clean = GENERATE (false, true);

    unfurl::ToneShaper shaper;
    shaper.prepare (rate, 512, 2);
    auto p = params (quality, phase, clean);
    p.amount = 1.0f;
    p.speed = unfurl::Speed::fast;
    shaper.setParameters (p);

    auto left = testing::pinkNoise (48000 * 2, 1, 0.3f);
    auto right = testing::pinkNoise (48000 * 2, 2, 0.3f);

    testing::AllocationCounter counter;
    float peak = 0.0f;

    for (std::size_t i = 0; i + 512 <= left.size(); i += 512)
    {
        // Every four blocks, against the hop in Normal and High alike.
        p.lookAhead = (i / 2048) % 2 == 0;
        shaper.setParameters (p);
        float* ch[] = { left.data() + i, right.data() + i };
        shaper.process (ch, 2, 512);
        for (std::size_t k = i; k < i + 512; ++k)
            peak = std::max ({ peak, std::abs (left[k]), std::abs (right[k]) });
    }

    REQUIRE (counter.count() == 0);
    REQUIRE (std::isfinite (peak));
    REQUIRE (peak < 2.0f);
}
