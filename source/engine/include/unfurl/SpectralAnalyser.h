#pragma once

#include <unfurl/BandLayout.h>
#include <unfurl/Fft.h>
#include <unfurl/LevelFollower.h>
#include <unfurl/Realtime.h>

#include <cstddef>
#include <memory>
#include <vector>

namespace unfurl
{
    /** Analysis speeds: the attack and release of the measured balance. Fine control
        scales both times by 2^(-1.5 fine), so -1 is slower and +1 faster. */
    enum class Speed
    {
        fast = 0,
        medium = 1,
        slow = 2
    };

    struct AnalysisTimes
    {
        float attackSeconds;
        float releaseSeconds;
    };

    AnalysisTimes analysisTimes (Speed speed, float fine) noexcept;

    /** Turns one windowed frame's spectrum into band levels: power per bin, normalised so
        the bins sum to the frame's mean power whatever the window, then power density per
        band (BandLayout), in dB, optionally smoothed across neighbouring bands.

        Used by SpectralAnalyser and by the spectral processor, which analyses the same
        frames it applies its gains to. */
    class BandAnalysis
    {
    public:
        void prepare (const BandLayout& layout, const float* window);

        /** 0 is no smoothing; 1 averages each band equally with its two neighbours. */
        void setFrequencySmoothing (float amount) noexcept { smoothing = amount; }

        /** Adds one channel's spectrum (interleaved complex, fftSize + 2 floats) to the
            frame's bin powers; clear() first, then add every channel to analyse together. */
        void clear() noexcept;
        void addSpectrum (const float* spectrum, float channelWeight = 1.0f) noexcept;

        /** Writes the frame's band levels in dB (power density per band, dB re 1 per Hz). */
        void finish (float* bandDb) noexcept;

        const std::vector<float>& binPowers() const noexcept { return powers; }

    private:
        const BandLayout* bands = nullptr;
        std::vector<float> powers, densities, scratch;
        float normalisation = 1.0f;
        float smoothing = 0.0f;
    };

    /** The analysis engine on its own: frames the incoming audio (Hann window, hop of a
        quarter of the FFT size), measures each frame's band levels, and follows them over
        time (LevelFollower). Several channels can be analysed together (their powers add).

        prepare() allocates; everything else is real-time safe. */
    class SpectralAnalyser
    {
    public:
        struct Config
        {
            double sampleRate = 48000.0;
            std::size_t fftSize = 2048;
            BandLayout::Config bands {};
        };

        void prepare (const Config& config);
        void reset() noexcept;

        void setTimes (AnalysisTimes times) noexcept { follower.setTimes (times.attackSeconds, times.releaseSeconds); }
        void setFrequencySmoothing (float amount) noexcept { analysis.setFrequencySmoothing (amount); }
        void setGate (float gateDb) noexcept { follower.setGate (gateDb); }

        /** Pushes numSamples of each of numChannels channels; returns how many new frames
            were analysed. */
        int push (const float* const* channels, std::size_t numChannels, std::size_t numSamples) noexcept UNFURL_NONBLOCKING;
        int push (const float* mono, std::size_t numSamples) noexcept UNFURL_NONBLOCKING;

        /** The latest frame's band levels, and the followed (smoothed) levels, in dB. */
        const std::vector<float>& frameLevels() const noexcept { return frameDb; }
        const std::vector<float>& levels() const noexcept { return follower.levels(); }
        bool hasLevels() const noexcept { return follower.hasLevels(); }

        /** The latest frame's bin powers (its band levels are these read through layout()). */
        const std::vector<float>& frameBinPowers() const noexcept { return analysis.binPowers(); }

        const BandLayout& layout() const noexcept { return bands; }
        std::size_t hopSize() const noexcept { return hop; }

        static constexpr std::size_t maxChannels = 2;

    private:
        void analyseFrame (std::size_t numChannels) noexcept;

        BandLayout bands;
        BandAnalysis analysis;
        LevelFollower follower;
        std::unique_ptr<Fft> fft;

        std::vector<float> window, frame, spectrum, frameDb;
        std::vector<std::vector<float>> history;
        std::size_t size = 0, hop = 0, filled = 0, sinceFrame = 0, writePos = 0;
    };
} // namespace unfurl
