#pragma once

#include <unfurl/BandLayout.h>
#include <unfurl/GainComputer.h>
#include <unfurl/LevelFollower.h>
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
        void setAmount (float amount) noexcept { gainComputer.setAmount (amount); }

        /** Steady level: the power-keeping offset follows the signal over steadyLevelSeconds
            rather than frame by frame (GainComputer). Off by default, as before. */
        static constexpr float steadyLevelSeconds = 1.5f;
        void setSteadyLevel (bool steady) noexcept;
        void setHandles (const TargetHandles& handles) noexcept { target.setHandles (handles); }

        void beginFrame() noexcept { analysis.clear(); }
        void addSpectrum (const float* spectrum, float weight) noexcept { analysis.addSpectrum (spectrum, weight); }

        /** Finishes the frame: measures it, follows the levels and recomputes the gains. */
        void update() noexcept;

        const BandLayout& layout() const noexcept { return bands; }
        const TargetCurve& targetCurve() const noexcept { return target; }
        const std::vector<float>& frameLevels() const noexcept { return frameDb; }
        const std::vector<float>& levels() const noexcept { return follower.levels(); }
        /** The gains applied: the balance gains plus Squash's reduction. */
        const std::vector<float>& bandGainsDb() const noexcept { return combinedDb; }
        const std::vector<float>& balanceGainsDb() const noexcept { return gainComputer.gainsDb(); }
        const std::vector<float>& squashDb() const noexcept { return squash.reductionDb(); }
        const std::vector<float>& deviationDb() const noexcept { return gainComputer.deviationDb(); }

        /** Per-bin linear gains from the latest band gains. */
        const std::vector<float>& binGains() const noexcept { return binGainsLinear; }

    private:
        BandLayout bands;
        BandAnalysis analysis;
        LevelFollower follower;
        TargetCurve target;
        GainComputer gainComputer;
        Squash squash;

        std::vector<float> frameDb, combinedDb, binGainsDb, binGainsLinear, focus;
        float focusLow = 0.0f, focusHigh = 0.0f;
        double framesPerSecond = 100.0;
    };
} // namespace unfurl
