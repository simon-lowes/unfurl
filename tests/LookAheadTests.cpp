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
#include <utility>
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

    /** Stereo audio through a ToneShaper in 512-sample blocks, given each set of parameters
        from the block that starts at its sample (the first at 0): the left channel's output. */
    using Changes = std::vector<std::pair<std::size_t, unfurl::ToneShaperParameters>>;
    std::vector<float> renderChanges (std::vector<float> left, std::vector<float> right, const Changes& changes)
    {
        unfurl::ToneShaper shaper;
        shaper.prepare (rate, 512, 2);
        for (std::size_t i = 0; i + 512 <= left.size(); i += 512)
        {
            for (const auto& [at, p] : changes)
                if (at == i)
                    shaper.setParameters (p);
            float* ch[] = { left.data() + i, right.data() + i };
            shaper.process (ch, 2, 512);
        }
        return left;
    }

    std::vector<float> renderSwitch (const std::vector<float>& left, const std::vector<float>& right, const unfurl::ToneShaperParameters& before,
                                     const unfurl::ToneShaperParameters& after, std::size_t at)
    {
        return renderChanges (left, right, { { 0, before }, { at, after } });
    }

    /** The first sample after the silent run that follows from (where a switch's gap ends). */
    std::size_t gapEnd (const std::vector<float>& out, std::size_t from)
    {
        auto i = from;
        while (i < out.size() && out[i] != 0.0f)
            ++i;
        while (i < out.size() && out[i] == 0.0f)
            ++i;
        return i;
    }

    /** How much more the EQ lifts below 300 Hz than above 3 kHz over [from, from + length), in
        dB: the output's power in each band against the input's latency samples earlier, each
        through the same fourth-order filters run from the start (so they have settled). */
    double eqTiltDb (const std::vector<float>& out, const std::vector<float>& in, std::size_t latency, std::size_t from, std::size_t length)
    {
        const auto power = [&] (const std::vector<float>& x, std::size_t delay, const unfurl::Biquad::Coefficients& c)
        {
            unfurl::Biquad a, b;
            a.setCoefficients (c);
            b.setCoefficients (c);
            double sum = 0.0;
            for (std::size_t i = 0; i < from + length; ++i)
            {
                const auto y = b.process (a.process (i >= delay ? x[i - delay] : 0.0f));
                if (i >= from)
                    sum += static_cast<double> (y) * y;
            }
            return sum;
        };

        const auto low = unfurl::Biquad::lowPass (rate, 300.0), high = unfurl::Biquad::highPass (rate, 3000.0);
        return 10.0 * std::log10 ((power (out, 0, low) / power (in, latency, low)) / (power (out, 0, high) / power (in, latency, high)));
    }
}

TEST_CASE ("With Look-ahead off the core applies the band gains of four updates earlier; on, the latest", "[lookahead][core]")
{
    // Look-ahead changes which band gains the per-bin gains are drawn from: what the core works
    // out is the same, update for update, and with it off the per-bin gains are the band gains
    // worked out lookAheadFrames updates earlier (0 dB for the first ones). (These 40 updates
    // are inside Long-term match's warm-up; once it measures, its trim follows the gains each
    // frame gets, so it can differ: the Long-term match case below.)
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
    unfurl::AdaptiveCore onLeft, onRight, offLeft, offRight, soloLeft, soloRight;
    for (auto* c : { &onLeft, &onRight, &offLeft, &offRight, &soloLeft, &soloRight })
        c->prepare (rate, fft, {}, hann.data());
    offLeft.setLookAhead (false);
    offRight.setLookAhead (false);

    std::vector<float> left (fft + 2), right (fft + 2);
    unsigned seedLeft = 3, seedRight = 4;
    std::vector<std::vector<float>> linkedLeft, linkedRight, unlinkedLeft, unlinkedRight;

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

        // The same two sides unlinked, for what the link changes.
        for (auto [c, spectrum] : { std::pair { &soloLeft, &left }, std::pair { &soloRight, &right } })
        {
            c->beginFrame();
            c->addSpectrum (spectrum->data(), 1.0f);
            c->updateBands();
            c->updateBins();
        }

        CAPTURE (frame);
        REQUIRE (offLeft.bandGainsDb() == onLeft.bandGainsDb());
        REQUIRE (offRight.bandGainsDb() == onRight.bandGainsDb());
        linkedLeft.push_back (onLeft.bandGainsDb());
        linkedRight.push_back (onRight.bandGainsDb());
        unlinkedLeft.push_back (soloLeft.bandGainsDb());
        unlinkedRight.push_back (soloRight.bandGainsDb());
        if (linkedLeft.size() > lookAheadFrames)
        {
            const auto k = linkedLeft.size() - 1 - lookAheadFrames;
            REQUIRE (offLeft.appliedBandGainsDb() == linkedLeft[k]);
            REQUIRE (offRight.appliedBandGainsDb() == linkedRight[k]);
            // The linked ones, not the two sides' own: where those differ, the link moved them.
            if (unlinkedLeft[k] != unlinkedRight[k])
            {
                REQUIRE_FALSE (offLeft.appliedBandGainsDb() == unlinkedLeft[k]);
                REQUIRE_FALSE (offRight.appliedBandGainsDb() == unlinkedRight[k]);
            }
        }
    }

    // The link really drew the sides together: the largest difference between their gains is
    // smaller linked than unlinked (by 1 - 0.6 = 0.4 of it, were the link the only thing).
    const auto widest = [] (const std::vector<float>& a, const std::vector<float>& b)
    {
        float most = 0.0f;
        for (std::size_t i = 0; i < a.size(); ++i)
            most = std::max (most, std::abs (a[i] - b[i]));
        return most;
    };
    const auto linkedApart = widest (linkedLeft.back(), linkedRight.back());
    const auto unlinkedApart = widest (unlinkedLeft.back(), unlinkedRight.back());
    CAPTURE (linkedApart, unlinkedApart);
    REQUIRE (unlinkedApart > 0.1f);
    REQUIRE (linkedApart > 0.0f);
    REQUIRE (linkedApart < 0.6f * unlinkedApart);
}

TEST_CASE ("With Look-ahead off, Long-term match lands the long-term balance where it does with Look-ahead on", "[lookahead][core][longterm]")
{
    // Long-term match trims the short-term gains so that, averaged in power over seconds, the
    // change they make lands where Amount asks (LongTermMatch). It reads that change from each
    // frame and the short-term gains the frame gets. With Look-ahead off a frame gets those of
    // four updates earlier, and on a source whose level swings they are not this update's (the
    // short-term gains cut a band hardest when it is loudest), so the trim must be measured
    // against them. Both states hear the same frames and aim at the same long-term balance, so
    // each band's long-term change, read from the per-bin gains each frame got, should agree.
    const auto bandFit = GENERATE (false, true);
    CAPTURE (bandFit);
    const std::size_t fft = 2048;   // Normal's at 48 kHz
    const auto hann = hannOf (fft);

    // Each state with Long-term match, Full reach, Precise and Band fit or not, and without, at
    // Fast with Fine at +1, the quickest the controls go.
    unfurl::AdaptiveCore on, off, onPlain, offPlain;
    for (auto* c : { &on, &off, &onPlain, &offPlain })
    {
        c->prepare (rate, fft, {}, hann.data());
        c->setTimes (unfurl::analysisTimes (unfurl::Speed::fast, 1.0f));
        c->setAmount (1.0f);
        const auto longTerm = c == &on || c == &off;
        c->setLongTermMatch (longTerm);
        c->setFullReach (longTerm);
        c->setPreciseMatch (longTerm);
        c->setBandFit (longTerm && bandFit);
    }
    off.setLookAhead (false);
    offPlain.setLookAhead (false);

    const auto& layout = on.layout();
    const auto bins = layout.numBins();
    const auto numBands = layout.numBands();
    std::vector<float> spectrum (fft + 2);
    unsigned seed = 9;

    // Each bin's power, and what each core's gains left of it, summed over 8 s once Long-term
    // match has warmed up (2 s) and filled its window (6 s).
    const auto updatesPerSecond = rate / static_cast<double> (fft / 4);
    const auto settled = static_cast<int> (std::round (12.0 * updatesPerSecond));
    const auto updates = static_cast<int> (std::round (20.0 * updatesPerSecond));
    std::vector<double> in (bins), outOn (bins), outOff (bins), outOnPlain (bins), outOffPlain (bins);
    const std::pair<const unfurl::AdaptiveCore*, std::vector<double>*> outs[] { { &on, &outOn }, { &off, &outOff }, { &onPlain, &outOnPlain }, { &offPlain, &outOffPlain } };

    for (int u = 0; u < updates; ++u)
    {
        // Noise on a tilt whose low end swings by 20 dB, loud for 20 updates and quiet for 20
        // (a beat of 0.43 s), the swing fading out between 200 and 800 Hz.
        const auto loud = u % 40 < 20;
        for (std::size_t i = 0; i < spectrum.size(); ++i)
        {
            seed = seed * 1664525u + 1013904223u;
            const auto bin = i / 2;
            const auto hz = static_cast<float> (bin) * layout.binWidthHz();
            const auto depth = std::clamp (std::log2 (800.0f / std::max (hz, 1.0f)) / 2.0f, 0.0f, 1.0f);
            const auto swing = std::pow (10.0f, (loud ? 0.5f : -0.5f) * depth);
            spectrum[i] = swing * (static_cast<float> (seed >> 8) / 16777216.0f - 0.5f) / std::sqrt (1.0f + static_cast<float> (bin));
        }

        for (auto* c : { &on, &off, &onPlain, &offPlain })
        {
            c->beginFrame();
            c->addSpectrum (spectrum.data(), 1.0f);
            c->update();
        }

        if (u < settled)
            continue;

        // The same frame for every core; each frame is shaped by the per-bin gains of its update.
        const auto& powers = on.frameBinPowers();
        for (std::size_t k = 0; k < bins; ++k)
        {
            in[k] += powers[k];
            for (const auto& [core, out] : outs)
                (*out)[k] += powers[k] * std::pow (10.0, core->binGainsInDb()[k] / 10.0);
        }
    }

    // Each band's long-term change in dB, read from those sums as the analysis reads a band.
    const auto changeDb = [&] (const std::vector<double>& out)
    {
        std::vector<float> binsIn (bins), binsOut (bins), bandsIn (numBands), bandsOut (numBands);
        for (std::size_t k = 0; k < bins; ++k)
        {
            binsIn[k] = static_cast<float> (in[k]);
            binsOut[k] = static_cast<float> (out[k]);
        }
        layout.binPowersToBandDensities (binsIn.data(), bandsIn.data());
        layout.binPowersToBandDensities (binsOut.data(), bandsOut.data());
        std::vector<double> change (numBands);
        for (std::size_t b = 0; b < numBands; ++b)
            change[b] = 10.0 * std::log10 (static_cast<double> (bandsOut[b]) / static_cast<double> (bandsIn[b]));
        return change;
    };
    const auto widest = [&] (const std::vector<double>& a, const std::vector<double>& b)
    {
        auto most = 0.0;
        for (std::size_t i = 0; i < a.size(); ++i)
            most = std::max (most, std::abs (a[i] - b[i]));
        return most;
    };

    // Without the trim, the gains meeting later audio move the long-term balance by more than
    // 2 dB in some band: that is what the trim has to make up. With it, Look-ahead off lands
    // within 0.3 dB of on in every band (measured against this update's gains, as before this
    // was fixed, it missed by 3.8 dB).
    const auto apartPlain = widest (changeDb (outOnPlain), changeDb (outOffPlain));
    const auto apart = widest (changeDb (outOn), changeDb (outOff));
    CAPTURE (apartPlain, apart);
    REQUIRE (apartPlain > 2.0);
    REQUIRE (apart < 0.3);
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
    // The most at the click a sample before the change (it reads clicks 1 to 128 samples
    // before it as well as the grid's): 0.62 dB the least (Normal with Clean) and 1.34 dB the
    // most (High), whatever the grid's step.
    REQUIRE (ahead > 0.5);

    if (quality == unfurl::Quality::normal && ! clean)
    {
        // The grid's step no longer sets the figure: the full measurement's 256 reads the same.
        p.lookAhead = true;
        p.phase = unfurl::Phase::linear;
        REQUIRE (ms::heardEarlyChangeDb (p, rate, 256) == ahead);
    }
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
    // Every gain the music gets arrives one frame (the FFT size, four hops) later, so the heard
    // times move by that. The probe reports the first click on its grid past each threshold, so
    // a time read on it can move by a step either way: the shift is checked to within a step of
    // one frame, and at a step of 256 samples, half Normal's hop, three or five hops would fail
    // in Normal as in High. The computed gains don't move, so the lead (their t50 less the heard
    // one) turns from positive to negative.
    const auto quality = GENERATE (unfurl::Quality::normal, unfurl::Quality::high);
    auto p = params (quality, unfurl::Phase::linear, false);
    p.speed = unfurl::Speed::fast;
    constexpr std::size_t step = 256;

    const auto on = ms::heardResponsiveness (p, rate, 4.0, 4, step);
    p.lookAhead = false;
    const auto off = ms::heardResponsiveness (p, rate, 4.0, 4, step);

    const auto frame = static_cast<double> (unfurl::ToneShaper::fftSizeFor (quality, rate)) / rate;
    const auto grid = static_cast<double> (step) / rate;
    REQUIRE (grid < frame / static_cast<double> (lookAheadFrames));   // a hop more or less is outside the tolerance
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

TEST_CASE ("With Look-ahead off, a switch while playing stays silent until the new path's gains reach the music", "[lookahead][switch]")
{
    // A change of Quality, Clean or Stereo while playing fades out, resets the new path, holds
    // silent while it fills and fades back in. Normal and High with Look-ahead off apply each
    // frame's gains one FFT size after it, so the new path's first frames carry none: the hold
    // lasts one FFT size more, so the music comes back with the EQ in place, as it does with
    // Look-ahead on, not unshaped with the EQ sweeping in over the next FFT size.
    const auto change = GENERATE (0, 1, 2, 3, 4);
    auto before = params (unfurl::Quality::normal, unfurl::Phase::linear, false);
    before.amount = 1.0f;
    auto after = before;
    if (change == 0) after.quality = unfurl::Quality::high;
    if (change == 1) before.quality = unfurl::Quality::lowLatency;
    if (change == 2) after.clean = true;
    if (change == 3) after.stereo = unfurl::StereoMode::leftRight;
    if (change == 4) after.quality = unfurl::Quality::lowLatency;   // Low latency ignores Look-ahead
    CAPTURE (change);

    // White noise, far brighter than the target, so the EQ tilts it steeply.
    const auto left = testing::whiteNoise (48000 * 3, 11, 0.2f);
    const auto right = testing::whiteNoise (48000 * 3, 12, 0.2f);
    constexpr std::size_t at = 48128;   // a block boundary a second in

    const auto on = renderSwitch (left, right, before, after, at);
    auto beforeOff = before, afterOff = after;
    beforeOff.lookAhead = afterOff.lookAhead = false;
    const auto off = renderSwitch (left, right, beforeOff, afterOff, at);

    const auto gapOn = gapEnd (on, at), gapOff = gapEnd (off, at);
    const auto latency = static_cast<std::size_t> (unfurl::ToneShaper::latencyFor (after.quality, rate));
    CAPTURE (gapOn, gapOff, latency);
    REQUIRE (gapOn > at);
    REQUIRE (gapOn < at + latency + 2048);

    if (change == 4)
    {
        // The same gap, and from it on the same output, sample for sample.
        REQUIRE (gapOff == gapOn);
        REQUIRE (std::equal (off.begin() + static_cast<std::ptrdiff_t> (gapOn), off.end(), on.begin() + static_cast<std::ptrdiff_t> (gapOn)));
        return;
    }

    // One FFT size longer: the time the first gains worked out take to reach the music.
    REQUIRE (gapOff - gapOn == latency);

    // The EQ the music gets once the 10 ms fade-in is done (and the band filters have settled),
    // and again one FFT size later: the same as with Look-ahead on, and nowhere near flat.
    const auto fadeIn = static_cast<std::size_t> (0.01 * rate);
    for (const auto later : { std::size_t { 0 }, latency })
    {
        const auto tiltOn = eqTiltDb (on, left, latency, gapOn + fadeIn + 256 + later, 1024);
        const auto tiltOff = eqTiltDb (off, left, latency, gapOff + fadeIn + 256 + later, 1024);
        CAPTURE (later, tiltOn, tiltOff);
        CHECK (tiltOn > 6.0);
        CHECK_THAT (tiltOff, WithinAbs (tiltOn, 1.0));
    }
}

TEST_CASE ("Look-ahead turned off during a switch's hold makes it as long as off throughout; turned on, it stays so", "[lookahead][switch]")
{
    // The hold checks Look-ahead every block: turned off part-way through, the frames worked out
    // from then on carry no gains, so it lasts as long as with Look-ahead off from the start;
    // turned on part-way through, the frames already worked out carry none, so it stays long.
    auto on = params (unfurl::Quality::normal, unfurl::Phase::linear, false);
    on.amount = 1.0f;
    auto off = on;
    off.lookAhead = false;
    auto onHigh = on, offHigh = off;
    onHigh.quality = offHigh.quality = unfurl::Quality::high;

    const auto left = testing::whiteNoise (48000 * 3, 21, 0.2f);
    const auto right = testing::whiteNoise (48000 * 3, 22, 0.2f);
    constexpr std::size_t at = 48128;
    // Half way through High's hold of 4096 samples (it starts at the block after the 10 ms
    // fade-out, 48640), after two of its first four frames.
    constexpr std::size_t during = at + 512 + 2048;
    const auto latency = static_cast<std::size_t> (unfurl::ToneShaper::latencyFor (unfurl::Quality::high, rate));

    const auto gapOn = gapEnd (renderChanges (left, right, { { 0, on }, { at, onHigh } }), at);
    const auto gapOff = gapEnd (renderChanges (left, right, { { 0, off }, { at, offHigh } }), at);
    REQUIRE (gapOff - gapOn == latency);

    const auto turnedOff = renderChanges (left, right, { { 0, on }, { at, onHigh }, { during, offHigh } });
    const auto turnedOn = renderChanges (left, right, { { 0, off }, { at, offHigh }, { during, onHigh } });
    CHECK (gapEnd (turnedOff, at) == gapOff);
    CHECK (gapEnd (turnedOn, at) == gapOff);

    // Turned off part-way, the music still comes back with the EQ in place.
    const auto onRender = renderChanges (left, right, { { 0, on }, { at, onHigh } });
    const auto fadeIn = static_cast<std::size_t> (0.01 * rate);
    const auto tiltOn = eqTiltDb (onRender, left, latency, gapOn + fadeIn + 256, 1024);
    const auto tiltTurnedOff = eqTiltDb (turnedOff, left, latency, gapOff + fadeIn + 256, 1024);
    CAPTURE (tiltOn, tiltTurnedOff);
    CHECK (tiltOn > 6.0);
    CHECK_THAT (tiltTurnedOff, WithinAbs (tiltOn, 1.0));
}
