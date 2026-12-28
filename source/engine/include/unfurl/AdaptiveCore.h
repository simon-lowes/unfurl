#pragma once

#include <unfurl/BandFit.h>
#include <unfurl/BandLayout.h>
#include <unfurl/GainComputer.h>
#include <unfurl/LevelFollower.h>
#include <unfurl/LongTermMatch.h>
#include <unfurl/SpectralAnalyser.h>
#include <unfurl/Squash.h>
#include <unfurl/TargetCurve.h>

#include <vector>

namespace unfurl
{
    /** The adaptive part shared by every apply path: band analysis of a frame, the level
        follower, the target and the gain computer, for one FFT size and one group of
        channels analysed together. Feed it each frame's Hann-windowed spectra, then call
        update() for the new band gains. Real-time safe after prepare(). */
    class AdaptiveCore
    {
    public:
        void prepare (double sampleRate, std::size_t fftSize, const BandLayout::Config& bands, const float* hannWindow);
        void reset() noexcept;

        void setTimes (AnalysisTimes times) noexcept;
        void setSquash (float rangeDb, float character) noexcept { squash.setRange (rangeDb); squash.setCharacter (character); }

        /** The range Unfurl works in: bands outside it are left alone, fading over half an
            octave beyond each edge. */
        void setFocus (float lowHz, float highHz) noexcept;
        const std::vector<float>& focusWeights() const noexcept { return focus; }
        void setAmount (float amount) noexcept { gainComputer.setAmount (amount); longTerm.setAmount (amount); }

        /** Steady level: the power-keeping offset follows the signal over steadyLevelSeconds
            rather than frame by frame (GainComputer). Off by default, as before. */
        static constexpr float steadyLevelSeconds = 1.5f;
        void setSteadyLevel (bool steady) noexcept;

        /** Long-term match: a slow trim so the balance averaged over longTermSeconds lands
            where Amount says (LongTermMatch). Off by default, as before. */
        static constexpr double longTermSeconds = 6.0;
        void setLongTermMatch (bool on) noexcept;

        /** Full reach, a refinement of Long-term match (it does nothing without it): the
            long-term trim may use the whole boost and cut range, the limits bounding the
            curve's shape (slid to where they clip least) rather than the curve after its
            power-keeping offset (GainComputer::setFullReach()). Off by default, as before. */
        void setFullReach (bool on) noexcept;

        /** Precise, a refinement of Long-term match (it does nothing without it): the long-term
            aim isn't smoothed across bands (LongTermMatch::setPrecise()). Off by default, as
            before. */
        void setPreciseMatch (bool on) noexcept { longTerm.setPrecise (on); }

        /** Band fit, a refinement of Long-term match (it does nothing without it): the balance
            gains are corrected so the long-term spectrum, read band by band, moves by what each
            band was given, however the curve between band centres falls (BandFit). Off by
            default, as before. */
        void setBandFit (bool on) noexcept;

        /** Look-ahead: on (the default, as every earlier build played), the per-bin gains come
            from the band gains just worked out, so a path that applies a frame's gains to the
            frame it analysed (Normal and High) can move the EQ up to a frame before what it
            reacts to. Off, they come from the band gains of lookAheadFrames updates earlier
            (0 dB for the first lookAheadFrames updates after reset()): with the hop of a quarter
            of the FFT size (prepare()), those were worked out from audio ending where the frame
            they now reach begins, so no gain reaches audio before what it was worked out from.
            The band gains themselves (bandGainsDb()) are worked out the same way either way,
            with one difference: Long-term match measures what the short-term balance gains
            made of each frame with the ones that frame gets, so with it off those of
            lookAheadFrames updates earlier, and its trim makes up for the delay too. The last
            lookAheadFrames updates' gains are kept in both states, so it can be switched at any
            time without a reset; only the per-bin gains (binGains()) and what Long-term match
            measures follow it. */
        static constexpr std::size_t lookAheadFrames = 4;
        void setLookAhead (bool on) noexcept { lookAhead = on; }
        bool isLookAhead() const noexcept { return lookAhead; }

        void setHandles (const TargetHandles& handles) noexcept { target.setHandles (handles); }
        void setProfile (TargetProfile profile) noexcept { if (profile != target.profile()) target.setProfile (profile); }
        void setCapturedBase (const TargetCurve::Point* points, std::size_t count) noexcept { target.setCapturedBase (points, count); }

        void beginFrame() noexcept { analysis.clear(); }
        void addSpectrum (const float* spectrum, float weight) noexcept { analysis.addSpectrum (spectrum, weight); }

        /** Finishes the frame: measures it, follows the levels and recomputes the gains.
            The same as updateBands() then updateBins(). */
        void update() noexcept { updateBands(); updateBins(); }

        /** The first half of update(): the band gains (bandGainsDb()), not yet the per-bin
            gains. Between the two halves link() may pull two cores' band gains together. */
        void updateBands() noexcept;

        /** The second half of update(): the per-bin gains from the band gains (when wanted). */
        void updateBins() noexcept;

        /** Stereo link: moves each core's band gains (bandGainsDb(), from which the per-bin
            gains are worked out) the given share of the way to the two cores' mean, in dB: 0
            leaves both as they are (nothing is touched), 1 gives both the mean. Call between
            updateBands() and updateBins(), so the gains look-ahead keeps (setLookAhead()) are
            the linked ones. Only the gains change; what each core measures and learns (levels,
            the long-term trim) stays its own. */
        static void link (AdaptiveCore& a, AdaptiveCore& b, float amount) noexcept;

        const BandLayout& layout() const noexcept { return bands; }
        const TargetCurve& targetCurve() const noexcept { return target; }
        const std::vector<float>& frameLevels() const noexcept { return frameDb; }
        /** The latest frame's power per bin (before any gains). */
        const std::vector<float>& frameBinPowers() const noexcept { return analysis.binPowers(); }
        const std::vector<float>& levels() const noexcept { return follower.levels(); }
        /** The band gains worked out from the latest frame: the balance gains plus Squash's
            reduction. With look-ahead on they are the gains applied; off, those come from
            lookAheadFrames updates later (appliedBandGainsDb()). */
        const std::vector<float>& bandGainsDb() const noexcept { return combinedDb; }
        /** The band gains the per-bin gains come from: bandGainsDb() with look-ahead on; with it
            off, the bandGainsDb() of lookAheadFrames updates earlier. Only paths that want the
            per-bin gains (setBinGainsWanted()) keep the earlier ones; Low latency's cores never
            turn look-ahead off. */
        const std::vector<float>& appliedBandGainsDb() const noexcept { return lookAhead ? combinedDb : appliedDb; }
        /** The balance gains applied (with the long-term trim when that is on). */
        const std::vector<float>& balanceGainsDb() const noexcept { return balanceDb; }
        const std::vector<float>& longTermTrimDb() const noexcept { return longTerm.trimDb(); }
        const std::vector<float>& bandFitDb() const noexcept { return fit.correctionDb(); }
        const std::vector<float>& squashDb() const noexcept { return squash.reductionDb(); }
        const std::vector<float>& deviationDb() const noexcept { return gainComputer.deviationDb(); }

        /** Whether update() works out the per-bin gains (on unless turned off). A path that
            applies the band gains some other way (the low-latency filters) turns them off;
            they then keep their last values. Nothing else update() does depends on them. */
        void setBinGainsWanted (bool wanted) noexcept { binGainsWanted = wanted; }

        /** Per-bin linear gains from the latest band gains. */
        const std::vector<float>& binGains() const noexcept { return binGainsLinear; }
        const std::vector<float>& binGainsInDb() const noexcept { return binGainsDb; }

    private:
        BandLayout bands;
        BandAnalysis analysis;
        LevelFollower follower;
        TargetCurve target;
        GainComputer gainComputer;
        Squash squash;
        LongTermMatch longTerm;
        BandFit fit;
        bool fullReachOn = false;
        bool bandFitOn = false;
        bool longTermOn = false;
        bool binGainsWanted = true;
        bool lookAhead = true;

        std::vector<float> frameDb, balanceDb, realisedDb, combinedDb, binGainsDb, binGainsLinear, focus;

        // Look-ahead off: the band gains of the last lookAheadFrames updates, a row of numBands
        // each (row historyIndex is the oldest, written lookAheadFrames updates ago), and the
        // row the per-bin gains then come from.
        std::vector<float> gainHistory, appliedDb;
        std::size_t historyIndex = 0;
        // The same for the short-term balance gains (before the long-term trim and Squash, and
        // the core's own, not linked), which Long-term match measures the frame against: row
        // rawIndex is the oldest, and rawApplied the row the frame then gets. Written by every
        // updateBands(), as gainHistory is by every updateBins() that works out per-bin gains,
        // so the two keep step wherever look-ahead matters.
        std::vector<float> rawHistory, rawApplied;
        std::size_t rawIndex = 0;
        float focusLow = 0.0f, focusHigh = 0.0f;
        double framesPerSecond = 100.0;
    };
} // namespace unfurl
