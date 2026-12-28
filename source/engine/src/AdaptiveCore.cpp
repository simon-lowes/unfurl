#include <unfurl/AdaptiveCore.h>

#include <unfurl/Decibels.h>

#include <algorithm>
#include <cmath>

namespace unfurl
{
    void AdaptiveCore::prepare (double sampleRate, std::size_t fftSize, const BandLayout::Config& config, const float* hannWindow)
    {
        bands.prepare (sampleRate, fftSize, config);
        analysis.prepare (bands, hannWindow);
        framesPerSecond = sampleRate / static_cast<double> (fftSize / 4);
        follower.prepare (bands.numBands(), framesPerSecond);
        // Mean band density, dB re 1 per Hz: about -85 dBFS of broadband signal at 48 kHz.
        follower.setGate (-130.0f);
        target.prepare (bands);
        std::vector<float> widths (bands.numBands());
        for (std::size_t b = 0; b < widths.size(); ++b)
            widths[b] = bands.bandwidthHz (b);
        gainComputer.prepare (widths);
        longTerm.prepare (widths, framesPerSecond);
        longTerm.setWindow (longTermSeconds);
        fit.prepare (bands, framesPerSecond);
        fit.setWindow (longTermSeconds);

        squash.prepare (widths, bands.binWidthHz(), sampleRate / static_cast<double> (fftSize / 4));

        focus.assign (bands.numBands(), 1.0f);
        focusLow = focusHigh = 0.0f;
        setFocus (0.0f, 1.0e9f);

        frameDb.assign (bands.numBands(), -150.0f);
        balanceDb.assign (bands.numBands(), 0.0f);
        realisedDb.assign (bands.numBands(), 0.0f);
        combinedDb.assign (bands.numBands(), 0.0f);
        binGainsDb.assign (bands.numBins(), 0.0f);
        binGainsLinear.assign (bands.numBins(), 1.0f);
        gainHistory.assign (lookAheadFrames * bands.numBands(), 0.0f);
        appliedDb.assign (bands.numBands(), 0.0f);
        historyIndex = 0;
        rawHistory.assign (lookAheadFrames * bands.numBands(), 0.0f);
        rawApplied.assign (bands.numBands(), 0.0f);
        rawIndex = 0;
    }

    void AdaptiveCore::reset() noexcept
    {
        follower.reset();
        gainComputer.reset();
        squash.reset();
        longTerm.reset();
        fit.reset();
        std::fill (frameDb.begin(), frameDb.end(), -150.0f);
        std::fill (balanceDb.begin(), balanceDb.end(), 0.0f);
        std::fill (combinedDb.begin(), combinedDb.end(), 0.0f);
        std::fill (binGainsDb.begin(), binGainsDb.end(), 0.0f);
        std::fill (binGainsLinear.begin(), binGainsLinear.end(), 1.0f);
        std::fill (gainHistory.begin(), gainHistory.end(), 0.0f);
        std::fill (appliedDb.begin(), appliedDb.end(), 0.0f);
        historyIndex = 0;
        std::fill (rawHistory.begin(), rawHistory.end(), 0.0f);
        std::fill (rawApplied.begin(), rawApplied.end(), 0.0f);
        rawIndex = 0;
    }

    void AdaptiveCore::setTimes (AnalysisTimes times) noexcept
    {
        follower.setTimes (times.attackSeconds, times.releaseSeconds);
        // Squash's reference follows the speed too: Medium's attack is the default.
        squash.setReferenceScale (times.attackSeconds / 0.25f);
    }

    void AdaptiveCore::setSteadyLevel (bool steady) noexcept
    {
        gainComputer.setLevelSmoothing (steady ? onePoleCoefficient (steadyLevelSeconds, framesPerSecond) : 0.0f);
    }

    void AdaptiveCore::setLongTermMatch (bool on) noexcept
    {
        // Each time it is switched on it starts afresh, from what it hears next.
        if (on && ! longTermOn)
        {
            longTerm.reset();
            fit.reset();
        }

        longTermOn = on;
    }

    void AdaptiveCore::setFullReach (bool on) noexcept
    {
        // Only the long-term trim gets the full range: the short-term gains keep theirs, so
        // they move no more than before (given it too, they nearly doubled their movement on
        // drums for no gain in the long-term balance).
        fullReachOn = on;
        longTerm.setFullReach (on);
    }

    void AdaptiveCore::setBandFit (bool on) noexcept
    {
        // Each time it is switched on it starts afresh.
        if (on && ! bandFitOn)
            fit.reset();

        bandFitOn = on;
    }

    void AdaptiveCore::setFocus (float lowHz, float highHz) noexcept
    {
        if (lowHz == focusLow && highHz == focusHigh)
            return;

        focusLow = lowHz;
        focusHigh = highHz;

        for (std::size_t b = 0; b < focus.size(); ++b)
        {
            // Octaves outside the range (a hair of tolerance, so the default range covers
            // every band exactly), faded with a raised cosine over half an octave.
            const auto hz = bands.centreHz (b);
            auto outside = 0.0f;
            if (hz < lowHz * 0.999f)
                outside = std::log2 (lowHz / hz);
            else if (hz > highHz * 1.001f)
                outside = std::log2 (hz / highHz);

            focus[b] = outside <= 0.0f ? 1.0f : outside >= 0.5f ? 0.0f : 0.5f + 0.5f * std::cos (static_cast<float> (pi) * outside / 0.5f);
        }

        gainComputer.setFocusWeights (focus.data());
        longTerm.setFocusWeights (focus.data());
    }

    void AdaptiveCore::updateBands() noexcept
    {
        analysis.finish (frameDb.data());
        const auto analysed = follower.process (frameDb.data());
        squash.process (frameDb.data());

        // Until there is something to measure the balance gains stay at 0 dB.
        if (follower.hasLevels())
            gainComputer.process (follower.levels().data(), target.bandsDb().data());

        const auto& raw = gainComputer.gainsDb();

        // The short-term balance gains the frame just analysed gets: this update's or, with
        // look-ahead off, those of lookAheadFrames updates earlier (updateBins() applies all of
        // its gains that late). Every update's are kept, gated or not, so this history keeps
        // step with the one updateBins() keeps.
        const auto numBands = raw.size();
        const auto rawSlot = rawHistory.begin() + static_cast<std::ptrdiff_t> (rawIndex * numBands);
        std::copy (rawSlot, rawSlot + static_cast<std::ptrdiff_t> (numBands), rawApplied.begin());
        std::copy (raw.begin(), raw.end(), rawSlot);
        rawIndex = (rawIndex + 1) % lookAheadFrames;
        const auto& given = lookAhead ? raw : rawApplied;

        if (longTermOn)
        {
            // Gated frames (silence, fades) don't count towards the long-term balance.
            if (analysed && follower.hasLevels())
            {
                // The long-term balance is measured with the short-term gains this frame gets.
                // With band fit, what they made of it is measured through the applied curve,
                // not taken as set.
                if (bandFitOn)
                {
                    fit.realisedOnFrame (analysis.binPowers().data(), given.data(), realisedDb.data());
                    fit.addFrame (analysis.binPowers().data());
                }

                longTerm.process (frameDb.data(), bandFitOn ? realisedDb.data() : given.data(), target.bandsDb().data());
            }

            // With full reach the gains already carry a power-keeping offset beyond the
            // limits, so only the wide guard applies here too.
            const auto lowest = fullReachOn ? -GainComputer::fullReachGuardDb : -GainComputer::maxCutDb;
            const auto highest = fullReachOn ? GainComputer::fullReachGuardDb : GainComputer::maxBoostDb;
            const auto& trim = longTerm.trimDb();

            // Band fit: the trim lands in the long-term spectrum as meant.
            if (bandFitOn)
                fit.apply (raw.data(), trim.data(), focus.data(), longTerm.importance().data(), balanceDb.data());
            else
                for (std::size_t b = 0; b < balanceDb.size(); ++b)
                    balanceDb[b] = raw[b] + trim[b] * focus[b];

            for (auto& g : balanceDb)
                g = std::clamp (g, lowest, highest);
        }
        else
        {
            std::copy (raw.begin(), raw.end(), balanceDb.begin());
        }

        const auto& balance = balanceDb;
        const auto& reduction = squash.reductionDb();

        for (std::size_t b = 0; b < combinedDb.size(); ++b)
            combinedDb[b] = balance[b] + reduction[b] * focus[b];
    }

    void AdaptiveCore::link (AdaptiveCore& a, AdaptiveCore& b, float amount) noexcept
    {
        amount = std::clamp (amount, 0.0f, 1.0f);
        if (amount <= 0.0f || a.combinedDb.size() != b.combinedDb.size())
            return;

        // Each moves the amount of the way to the mean; at 1 both are the mean exactly.
        for (std::size_t k = 0; k < a.combinedDb.size(); ++k)
        {
            const auto x = a.combinedDb[k], y = b.combinedDb[k];
            const auto mean = 0.5f * (x + y);

            if (amount >= 1.0f)
            {
                a.combinedDb[k] = b.combinedDb[k] = mean;
            }
            else
            {
                a.combinedDb[k] = x + amount * (mean - x);
                b.combinedDb[k] = y + amount * (mean - y);
            }
        }
    }

    void AdaptiveCore::updateBins() noexcept
    {
        if (! binGainsWanted)
            return;

        // The gains of lookAheadFrames updates ago leave the history and this update's take
        // their place, whether look-ahead is on or not, so it can be switched at any time.
        // These are the gains after any stereo link (link() runs before this).
        const auto numBands = combinedDb.size();
        const auto slot = gainHistory.begin() + static_cast<std::ptrdiff_t> (historyIndex * numBands);
        std::copy (slot, slot + static_cast<std::ptrdiff_t> (numBands), appliedDb.begin());
        std::copy (combinedDb.begin(), combinedDb.end(), slot);
        historyIndex = (historyIndex + 1) % lookAheadFrames;

        bands.bandGainsToBinGains ((lookAhead ? combinedDb : appliedDb).data(), binGainsDb.data());

        for (std::size_t k = 0; k < binGainsDb.size(); ++k)
            binGainsLinear[k] = dbToGain (binGainsDb[k]);
    }
} // namespace unfurl
